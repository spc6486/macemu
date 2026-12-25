// Included in a64leaf. Native ABI: X0 register file, X1 data, X2 NZ result.
// W3-W14 guest values, W15-W17 scratch. Never borrow platform register X18.
// The complete transfer must fit in aligned ordinary RAM. Exclude Mac low
// memory and addresses spanning the 32-bit limit. No I/O. Stage indexed stores until all guards pass.
inline const uint8_t *ram_word(const uint8_t *host, Word base, Word size, Word addr) {
    if (!host || addr<base || addr-base<4096 || (addr&3) ||
        size<4 || addr-base>size-4) return nullptr;
    return host+(addr-base);
}

// MOVEM.L and LMW/STMW both map an ordered subset of the integer
// register file to a packed sequence of big-endian words. Specialize
// the order and offsets, never a guest pointer or an operand value.
struct RegisterMoves {
    using Fn = void (*)(Word *, uint8_t *);
    struct Entry {
        Page page;
        Word mask=0;
        bool load=false;
        bool compile(Word bits,bool read) {
            Word *p=page.begin(2+3*32);
            if (!p) return false;
            *p++=landing;
            unsigned n=0;
            for (unsigned i=0;bits;) {
                if (!(bits&1)) { bits>>=1; ++i; continue; }
                unsigned src=read?n:i, dst=read?i:n;
                unsigned from=read?1:0, to=1-from;
                if ((bits&15)==15) {
                    *p++=0x3cc00000u|(src<<14)|(from<<5); // LDUR Q0
                    *p++=0x6e200800u;                     // REV32 V0.16B
                    *p++=0x3c800000u|(dst<<14)|(to<<5);   // STUR Q0
                    bits>>=4; i+=4; n+=4;
                } else {
                    *p++=0xb9400002u|(src<<10)|(from<<5); // LDR W2
                    *p++=0x5ac00842u;                     // REV W2
                    *p++=0xb9000002u|(dst<<10)|(to<<5);   // STR W2
                    bits>>=1; ++i; ++n;
                }
            }
            *p++=ret;
            return page.seal(p);
        }
    };
    Entry slots[64];
    static Mode select() {
        const char *s=getenv("MACEMU_REGISTER_JIT");
        if (!s || strcmp(s,"1") || !multi_enabled()) return Off;
        const char *m=getenv("MACEMU_ARM64_LEAF");
        if (m && !strcmp(m,"pixels")) return Native;
        return mode()==Verify ? Verify : Off;
    }
    static Word reverse16(Word v) {
        v=((v&0x5555)<<1)|((v>>1)&0x5555);
        v=((v&0x3333)<<2)|((v>>2)&0x3333);
        v=((v&0x0f0f)<<4)|((v>>4)&0x0f0f);
        return __builtin_bswap16(v);
    }
    static bool valid(Word base,Word size,Word addr,unsigned bytes) {
        return bytes>=16 && bytes<=128 && !(addr&3) && size>=4096+bytes &&
            base<=~Word(0)-(size-1) && addr>=base && addr-base>=4096 && addr-base<=size-bytes;
    }
    Fn get(Word mask,bool load) {
        if (!mask) return nullptr;
        unsigned key=((mask*0x9e3779b9u)>>27)*2+load;
        // Limit executable memory and never recompile on a collision.
        for (unsigned k=0;k<8;k++) {
            Entry &e=slots[(key+2*k)&63];
            if (!e.mask) {
                e.mask=mask; e.load=load;
                if (!e.compile(mask,load)) return nullptr;
            }
            if (e.mask==mask && e.load==load)
                return e.page.failed ? nullptr : reinterpret_cast<Fn>(e.page.code);
        }
        return nullptr;
    }
};
struct Writer {
    Word *p;
    explicit Writer(Word *start):p(start) { *p++=landing; }
    void constant(unsigned r, Word v) {
        *p++=mov16(r,v);
        if (v>>16) *p++=mov16(r,v>>16,true);
    }
    void copy(unsigned d, unsigned s) { *p++=0x2a0003e0|(s<<16)|d; }
    Word *reload[12]={};
    void load(unsigned r,unsigned g) { reload[r-3]=p; *p++=0xb9400000|(g<<10)|r; }
    void save(unsigned r,unsigned g) { *p++=0xb9000000|(g<<10)|r; }
    unsigned owners[12]={}, used=0;
    Word dirty=0, pinned=0;
    bool exhausted=false;
    unsigned reg(unsigned guest,bool read=true) {
        for (unsigned i=0;i<used;i++) if (owners[i]==guest) return i+3;
        // Raster blocks can recycle clean inputs. Keep every modified
        // value until the final RAM check and pin this instruction's
        // operands, including any aliased destination.
        if (used==12) {
            for (unsigned i=0;pinned && i<used;i++) {
                if ((dirty|pinned)&(Word(1)<<owners[i])) continue;
                owners[i]=guest;
                if (read) load(i+3,guest);
                return i+3;
            }
            exhausted=true;
            return 3; // discard the unpublished block
        }
        owners[used++]=guest;
        if (read) load(used+2,guest);
        return used+2;
    }
    unsigned output(unsigned guest) {
        dirty|=Word(1)<<guest;
        return reg(guest,false);
    }
    void flush() {
        for (unsigned i=0;i<used;i++)
            if (dirty&(Word(1)<<owners[i])) save(i+3,owners[i]);
    }
    void read_be(unsigned r,unsigned offset=0) {
        *p++=0xb9400020|(offset<<10)|r;
        *p++=0x5ac00800|(r<<5)|r;
    }
    void finish(unsigned count, Word disp, unsigned cond, bool compare) {
        *p++=0xb900004f; // str w15,[x2]
        if (compare) {
            *p++=0xd53b4210; // mrs x16,nzcv
            *p++=0xb9000850; // str w16,[x2,#8]
        } else *p++=0x710001ff; // cmp w15,#0
        constant(16,count+disp);
        constant(17,count);
        *p++=0x1a910200|(cond<<12); // csel w0,w16,w17,cond
        *p++=ret;
    }
};

// Sample matched native and interpreter executions on the same inputs.
// The interpreter owns guest state during each trial. Skip slow slots for
// a finite interval and retrain after replacement or a changed workload.
struct Cost {
    unsigned calls=0, pairs=0, slow=0, skip=0;
    static bool fp_candidate(unsigned size) { return size>6; }
    bool allowed() {
        if (!skip) return true;
        --skip; return false;
    }
    bool trial() { return (++calls&1023)==0; }
    static uint64_t now() {
        uint64_t v;
        asm volatile("isb; mrs %0,cntvct_el0" : "=r"(v) :: "memory");
        return v;
    }
    bool record(uint64_t native,uint64_t reference) {
        if (!native || !reference) return false;
        // Require headroom for dispatch and preflight outside the sample.
        slow+=native>=reference-reference/8;
        if (++pairs<16) return false;
        if (slow>=12) skip=65536;
        slow=pairs=0;
        return skip!=0;
    }
};
// Negative hints only. A hit always runs the interpreter, so code
// replacement cannot reuse old instructions or RAM mappings.
struct LoopFilter {
    // Require consecutive visits to a candidate before paying for lookup.
    // The hint can only select fallback. Native code still validates memory.
    Word recent=1; // valid 68K instruction addresses are even
    bool revisit(Word pc) {
        Word last=recent;
        recent=pc;
        return last==pc;
    }
    Word site=0, address=0;
    bool seen=false;
    bool repeated(Word pc,Word addr) {
        if (seen && site==pc && address==addr) return true;
        seen=true;
        site=pc;
        address=addr;
        return false;
    }
};
// Keep the matched control independent of the multi-block switch.
// Both paths classify the same loops. Only the enabled path translates.
// A selective run leaves mode() Off for the general block caches.
inline bool pixels_only() {
    static const bool only=[] {
        const char *s=getenv("MACEMU_ARM64_LEAF");
        return s && !strcmp(s,"pixels");
    }();
    return only;
}
enum class PixelMode { Off, Control, Standard, All };
inline PixelMode pixel_mode() {
    static const PixelMode on=[] {
        const char *s=getenv("MACEMU_PIXEL_LOOPS");
        if (s && !strcmp(s,"control")) return PixelMode::Control;
        if (s && !strcmp(s,"1")) return PixelMode::Standard;
        if (s && !strcmp(s,"all")) return PixelMode::All;
        return PixelMode::Off;
    }();
    return on;
}

enum class SpanMode { Off, Combined, Only };

// The selective 68K translator only enters on these words. Any
// bit absent from their union rules out every kernel. A possible hit
// still needs the exact opcode, sequence and operand checks below.
struct MPixelEntry {
    enum : Word {
        Span=0x3018, Rows=0x2818, Column=0x1c31, Masked=0x2a02, Quad=0x2a01,
        Reject=0xffffu & ~(Span | Rows | Column | Masked | Quad)
    };
};
inline SpanMode indexed_spans() {
    static const SpanMode mode=[] {
        const char *s=getenv("MACEMU_INDEXED_SPANS");
        if (s && !strcmp(s,"only")) return SpanMode::Only;
        if (s && !strcmp(s,"1")) return SpanMode::Combined;
        return SpanMode::Off;
    }();
    return mode;
}

inline bool texture_dispatch() {
    static const bool on=[] {
        const char *s=getenv("MACEMU_TEXTURE_DISPATCH");
        return s && !strcmp(s,"1") && multi_enabled() && pixel_mode()==PixelMode::All &&
            indexed_spans()!=SpanMode::Only && (pixels_only() || mode()==Verify);
    }();
    return on;
}

// Four masked 12-bit indices. The low word of D6 is signed in the
// palette lookup. Each SUB.L supplies the borrow to the following SUBX.
struct MQuad {
    Page page;
    enum : Word { Length=108, Instructions=36 };
    static bool matches(const uint8_t *code) {
        static const uint8_t group[]={
            0x2a,1,2,0x85,0xfc,0,0,0x3f,0xed,0x9d,0x94,0x83,0x93,0x84,
            0x1c,0x32,0x58,0,0x1e,0x30,0x60,0,0xe0,0x9f};
        static const uint8_t end[]={0x23,7,0x59,0x80,0xb0,0xbc,0,0,0,3,0x6c,0x94};
        for (unsigned i=0;i<4;i++) if (memcmp(code+24*i,group,24)) return false;
        return !memcmp(code+96,end,12);
    }
    bool compile() {
        Word *p=page.begin(25);
        if (!p) return false;
        *p++=landing;
        *p++=0x29408c02; *p++=0x29419404; // LDP D1..D4
        for (unsigned i=0;i<4;i++) {
            *p++=0x13826846; *p++=0x12002cc6; // ROR #26, AND #4095
            *p++=0x6b040063; *p++=0x5a050042; // SUBS D2,D3 then SBC D1,D4
            *p++=0xb9000026|(i<<10);
        }
        *p++=0x29020c22; *p++=ret;
        return page.seal(p);
    }
    struct Result { Word addr, bits, x, n, z, v, c, delta; };
    bool run(Word *f,const uint8_t *ram,Word base,Word size,Word pc,Result &out,bool repeat=false) {
        if (!ram || size<4096+Length || base>~Word(0)-(size-1) || pc<base ||
            pc-base<4096 || (pc&1) || pc-base>size-Length ||
            (!repeat && !matches(ram+(pc-base)))) return false;
        Word dst=f[9]-4;
        if ((dst&1) || dst<base || dst-base<4096 || dst-base>size-4 ||
            (dst>=pc ? dst-pc<Length : pc-dst<4)) return false;
        if (page.failed || (!page.code && !compile())) return false;
        Word temp[6];
        reinterpret_cast<void(*)(const Word*,Word*)>(page.code)(f,temp);
        Word d6=f[6], packed=0;
        for (unsigned i=0;i<4;i++) {
            Word index=f[10]+temp[i];
            if (index<base || index-base<4096 || index-base>=size) return false;
            d6=(d6&~255u)|ram[index-base];
            Word colour=f[8]+Word(int16_t(d6));
            if (colour<base || colour-base<4096 || colour-base>=size) return false;
            packed|=Word(ram[colour-base])<<(8*i); // four MOVE.B / ROR.L #8
        }
        // One store follows all reads. Commit only once the last lookup
        // succeeds. X comes from SUBQ, NZVC from CMP.L #3,D0.
        Word old=f[0], count=old-4, cmp=count-3;
        f[0]=count; f[1]=temp[4]; f[2]=temp[5]; f[5]=temp[3];
        f[6]=d6; f[7]=packed; f[9]=dst;
        out={dst,packed,Word(old<4),cmp>>31,Word(!cmp),count&~cmp&0x80000000u?1u:0u,
             Word(count<3),int32_t(count)>=3?0u:Word(Length)};
        return true;
    }
};

// An SRW / LBZX / CMPLWI column has two possible entry blocks. Opaque
// pixels take STBUX, transparent ones advance the address without a store.
struct PMasked {
    Page page;
    static bool entry(Word a,Word b,Word c,Word d) {
        return a==0x7cc05430 && b==0x7c0700ae && c==0x280000ff &&
               (d==0x41a20028 || d==0x4082ffe0);
    }
    static bool matches(const uint8_t *ram,Word base,Word size,Word pc) {
        if (!ram || size<4096+64 || base>~Word(0)-(size-1) || pc<base ||
            (pc&3) || pc-base<4096 || pc-base>size-64) return false;
        // The fallthrough at +32 is never executed here.
        static const Word code[]={0x7cc05430,0x7c0700ae,0x280000ff,0x41a20028,
            0x7c0400ae,0x7c0859ee,0x7cc61a14,0x42200008,0,
            0x7cc05430,0x7c0700ae,0x280000ff,0x4082ffe0,
            0x7cc61a14,0x7d085a14,0x4200ffc4};
        for (unsigned i=0;i<16;i++) if (i!=8) {
            Word op;
            memcpy(&op,ram+(pc-base)+4*i,4);
            if (__builtin_bswap32(op)!=code[i]) return false;
        }
        return true;
    }
    bool compile() {
        // X0 GPRs, X1 RAM, W2 base, W3 size. LSRV X uses the low six
        // bits of r10 and a zero-extended r6 for PPC shifts of 32..63.
        // Check [4096,size) before each LDRB. 256 skips, -1 falls back.
        static const Word ops[]={
            landing,0xb9401804,0xb9402805,0xb9401c06,0xb9401007,
            0x9ac52484,0x0b0400c4,0x4b020084,0x7140049f,0x54000203,
            0x6b03009f,0x540001c2,0x38644824,0x7103fc9f,0x54000120,
            0x0b0400e4,0x4b020084,0x7140049f,0x540000e3,0x6b03009f,
            0x540000a2,0x38644820,ret,0x52802000,ret,0x12800000,ret};
        Word *p=page.begin(sizeof ops/sizeof *ops);
        if (!p) return false;
        memcpy(p,ops,sizeof ops);
        return page.seal(p+sizeof ops/sizeof *ops);
    }
    struct State { Word cr, ctr, addr, next; bool skip; };
    // Caller matches both paths once per dispatch. No guest pointer
    // survives a pixel and each write precedes the next texture read.
    unsigned run(Word *f,const uint8_t *ram,Word base,Word size,Word pc,
                 const Word *decoded,State &s,bool so) {
        if (page.failed || (!page.code && !compile())) return 0;
        Word value=reinterpret_cast<Word(*)(const Word*,const uint8_t*,Word,Word)>
            (page.code)(f,ram,base,size);
        if (value>256) return 0;
        const Word dst=f[8]+f[11];
        const bool skip=value==256;
        if (!skip && (dst<base || dst-base<4096 || dst-base>=size || dst-pc<64 ||
            (decoded[dst>>17]&(1u<<((dst>>12)&31))))) return 0;
        f[0]=skip ? 255 : value; f[6]+=f[3]; f[8]=dst;
        s.skip=skip; s.addr=dst;
        s.cr=(s.cr&0x0fffffffu)|(((skip?2u:8u)|Word(so))<<28);
        --s.ctr;
        s.next=pc+(skip?(s.ctr?0:64):(s.ctr?36:32));
        return skip?7:8;
    }
};

// Four MOVE.W / indexed MOVE.L / two stores groups followed by DBRA.
// Stage all four table reads before writing either destination. Fall
// back when a store could change a later read or the code being run.
struct MSpan {
    Page page;
    static bool matches(const uint8_t *code) {
        static const uint8_t group[]={0x30,0x18,0x2c,0x33,0x0c,0x00,
                                      0x23,0x86,0x70,0x00,0x22,0xc6};
        static const uint8_t tail[]={0x51,0xc9,0xff,0xce};
        for (unsigned i=0;i<4;i++)
            if (memcmp(code+i*12,group,12)) return false;
        return !memcmp(code+48,tail,4);
    }
    bool compile() {
        // X0 register file, X1 checked table pointers, X2 pending
        // big-endian row, W3 last index (including D0's high half).
        static const Word ops[]={
            landing,0xa9401424,0xa9411c26, // LDP x4..x7
            0xb9400084,0xb94000a5,0xb94000c6,0xb94000e7, // LDR
            0x29001444,0x29011c46, // STP raw pixels
            0x5ac008e7,0xb9001807,0xb9000003, // D6, D0
            0x29441404,0x79400806,0x11002084,0x110040a5, // A0+8, A1+16
            0x510004c6,0x29041404,0x79000806,ret // DBRA decrements D1.W
        };
        Word *start=page.begin(sizeof ops/sizeof *ops);
        if (!start) return false;
        memcpy(start,ops,sizeof ops);
        return page.seal(start+sizeof ops/sizeof *ops);
    }
    struct Result { Word row,other; uint8_t pixels[16]; };
    bool run(Word *f,const uint8_t *ram,Word base,Word size,Word pc,
             Word frame,Word length,Result &r,bool repeat=false) {
        // A repeated DBRA can skip the opcode match only within this
        // dispatch. The output guards exclude the whole instruction range.
        if (!ram || size<4096+52 || base>~Word(0)-(size-1) ||
            pc<base || (pc&1) || pc-base>size-52 ||
            (!repeat && !matches(ram+(pc-base)))) return false;
        auto valid=[&](Word addr,Word width) {
            return addr>=base && addr-base>=4096 && addr-base<=size-width;
        };
        auto output=[&](Word addr) {
            return valid(addr,16) || (frame && length>=16 && addr>=frame &&
                   addr-frame<=length-16 && addr<=~Word(0)-15);
        };
        r.row=f[9]; r.other=r.row+Word(int16_t(f[7]));
        auto apart=[](Word a,Word n,Word dst) {
            return a>=dst ? a-dst>=16 : dst-a>=n;
        };
        auto independent=[&](Word a,Word n) {
            return apart(a,n,r.row) && apart(a,n,r.other);
        };
        if (((f[8]|r.row|r.other)&1) || !output(r.row) || !output(r.other) ||
            !apart(r.row,16,r.other) || !independent(pc,52) ||
            !valid(f[8],8) || !independent(f[8],8)) return false;
        const uint8_t *entries[4], *in=ram+(f[8]-base);
        Word index=0;
        for (unsigned i=0;i<4;i++) {
            index=(f[0]&0xffff0000u)|(Word(in[i*2])<<8)|in[i*2+1];
            Word addr=f[11]+(index<<2);
            if ((addr&1) || !valid(addr,4) || !independent(addr,4)) return false;
            entries[i]=ram+(addr-base);
        }
        if (page.failed || (!page.code && !compile())) return false;
        reinterpret_cast<void(*)(Word*,const uint8_t**,uint8_t*,Word)>(page.code)
            (f,entries,r.pixels,index);
        return true;
    }
};

// DBRA rendering kernels. Check the full instruction stream on entry.
// No store in the bounded batch may alias the matched code.
struct MPixel {
    Page page;
    static bool matches(const uint8_t *code,bool texture,bool masked=false) {
        // LSR.L D4,D5 indexes the texture. A transparent texel skips
        // the palette load and store, but still advances the column.
        // Compare fixed-size guest byte strings, including extension
        // words and branch displacements. The caller bounds the read.
        static const uint8_t column[]={
            0x2a,0x02, 0xe8,0xad, 0x1c,0x31, 0x58,0x00, 0xbc,0x3c,
            0xff,0xff, 0x67,0x04, 0x14,0xb0, 0x60,0x00, 0xd5,0xc3,
            0xd4,0x80, 0x51,0xc9, 0xff,0xe8};
        static const uint8_t lookup[]={
            0x1c,0x31, 0x48,0x00, 0x14,0xb0, 0x60,0x00, 0xd4,0x80,
            0xd9,0x87, 0xd5,0xcb, 0xc8,0x83, 0x51,0xc9, 0xff,0xee};
        static const uint8_t double_row[]={
            0x28,0x18, 0xe1,0x9c, 0x14,0x04, 0xe1,0x9a, 0x14,0x04,
            0xe1,0x9a, 0xe1,0x9c, 0x14,0x04, 0xe1,0x9a, 0x14,0x04,
            0x22,0xc2, 0x24,0xc2, 0xe1,0x9c, 0x14,0x04, 0xe1,0x9a,
            0x14,0x04, 0xe1,0x9a, 0xe1,0x9c, 0x14,0x04, 0xe1,0x9a,
            0x14,0x04, 0x22,0xc2, 0x24,0xc2, 0x51,0xc9, 0xff,0xd0};
        if (masked) return memcmp(code,column,sizeof column)==0;
        if (texture) return memcmp(code,lookup,sizeof lookup)==0;
        return memcmp(code,double_row,sizeof double_row)==0;
    }
    bool compile(bool texture,bool masked=false) {
        Word *p=page.begin(48);
        if (!p) return false;
        *p++=landing;
        if (masked) {
            // ADD.L D0,D2 defines all flags including X.
            *p++=0xb9400803; *p++=0xb9400005;
            *p++=0x2b050063; *p++=0xb9000803;
            *p++=0xd53b4203; *p++=0xb9000423; // NZCV
        } else if (texture) {
            // ADD.L D0,D2 / ADDX.L D7,D4 / AND.L D3,D4. Preserve X.
            *p++=0xb9400803; *p++=0xb9401004;
            *p++=0xb9400005; *p++=0xb9401c06; *p++=0xb9400c07;
            *p++=0x2b050063; *p++=0x3a060084; *p++=0x1a9f37e5;
            *p++=0x0a070084; *p++=0xb9000803; *p++=0xb9001004;
            *p++=0xb9000425;
        } else {
            // The caller has already checked and loaded the source. Pass it
            // in W2 so D4 need not be reloaded. ZIP1 duplicates the four
            // bytes and EXT swaps word lanes for the pair of guest stores.
            *p++=0xb9001002; // str w2,[x0,#16] (D4)
            *p++=0x1e270040; // fmov s0,w2
            *p++=0x0e003800; // zip1 v0.8b,v0.8b,v0.8b
            *p++=0xbd000800; // str s0,[x0,#8] (final D2)
            *p++=0x2e002000; // ext v0.8b,v0.8b,v0.8b,#4
            *p++=0xfd000020; // str d0,[x1] (high word first)
        }
        // DBRA only touches the low half of D1. Match the load and store
        // widths across loop iterations and leave both flags and D1.hi alone.
        *p++=0x79400803; *p++=0x51000463; *p++=0x79000803;
        *p++=0x53003c60; *p++=ret;
        return page.seal(p);
    }
    struct Result {
        Word data[2], nz, x, delta, carry, overflow;
        bool skip;
        void store_rows(uint8_t *top,uint8_t *bottom) const {
            uint64_t pixels=__builtin_bswap64((uint64_t(data[0])<<32)|data[1]);
            memcpy(top,&pixels,8);
            memcpy(bottom,&pixels,8);
        }
    };
    bool run(bool texture,Word *f,const uint8_t *ram,Word base,Word size,Word pc,Result &r,
             Word frame,Word length,unsigned long &candidates,bool masked=false,bool repeat=false) {
        unsigned bytes=masked?26:texture?20:50;
        if (!ram || size<4096+bytes || pc-base>size-bytes ||
            (!repeat && !matches(ram+(pc-base),texture,masked))) return false;
        ++candidates;
        if (pixel_mode()!=PixelMode::All && (masked || pixel_mode()!=PixelMode::Standard)) return false;
        auto valid=[&](Word addr,unsigned width) {
            return addr-base>=4096 && addr-base<=size-width && addr>=base &&
                   addr<=~Word(0)-(width-1);
        };
        auto output=[&](Word addr,unsigned width) {
            bool video=frame && addr>=frame && length>=width && addr-frame<=length-width &&
                       addr<=~Word(0)-(width-1);
            return (valid(addr,width) || video) && (addr>=pc ? addr-pc>=bytes : pc-addr>=width);
        };
        Word value,offset=f[4];
        r.skip=false;
        r.carry=r.overflow=0;
        if (texture) {
            if (masked) offset=(f[4]&32)?0:f[2]>>(f[4]&31);
            Word index=f[9]+offset;
            if (!valid(index,1) || !output(f[10],1)) return false;
            value=(f[6]&~255u)|ram[index-base];
            Word src=f[8]+Word(int16_t(value));
            r.skip=masked && uint8_t(value)==255;
            if (!r.skip) {
                if (!valid(src,1)) return false;
                r.data[0]=ram[src-base];
            }
        } else {
            if (((f[8]|f[9]|f[10])&1) || !valid(f[8],4) ||
                !output(f[9],8) || !output(f[10],8) ||
                (f[9]<f[10]?f[10]-f[9]:f[9]-f[10])<8) return false;
            memcpy(&value,ram+(f[8]-base),4);
            value=__builtin_bswap32(value);
        }
        if (page.failed || (!page.code && !compile(texture,masked))) return false;
        if (texture) { f[6]=value; f[10]+=masked?f[3]:f[11]; if (masked) f[5]=offset; }
        else { f[8]+=4; f[9]+=8; f[10]+=8; }
        Word low=reinterpret_cast<Word(*)(Word*,Word*,Word)>(page.code)(f,r.data,value);
        r.delta=low==65535?bytes:0;
        r.nz=texture?f[4]:f[2];
        if (masked) {
            r.nz=f[2];
            r.x=r.carry=(r.data[1]>>29)&1;
            r.overflow=(r.data[1]>>28)&1;
        } else if (texture) r.x=r.data[1];
        return true;
    }
};

// The two sign paths converge on the same fourteen-instruction sample.
// A decoded three-word entry is just a hint. Revalidate all 88 bytes
// in RAM, including the alternate branch, on every dispatch.
struct PSample {
    Page page;
    static bool entry(Word first,Word second,Word last) {
        return first==0x7fc32670 && second==0x5463003b && last==0x41800010;
    }
    static bool matches(const uint8_t *ram,Word base,Word size,Word pc) {
        static const uint8_t code[]={
            0x7f,0xc3,0x26,0x70, 0x54,0x63,0x00,0x3b, 0x41,0x80,0x00,0x10,
            0x7c,0x63,0x58,0x2e, 0x7c,0x63,0x00,0xd0, 0x48,0x00,0x00,0x0c,
            0x7c,0x63,0x00,0xd0, 0x7c,0x63,0x58,0x2e, 0x7f,0xde,0xea,0x14,
            0x7c,0xbc,0x19,0xd6, 0x7c,0xdb,0x19,0xd6, 0x7c,0xb4,0x2a,0x14,
            0x7c,0xd5,0x32,0x14, 0x84,0x9f,0xff,0xfc, 0x7c,0xa0,0xcc,0x30,
            0x7c,0xd3,0xbc,0x30, 0x7c,0x03,0xc0,0x30, 0x7e,0x73,0xd2,0x14,
            0x7c,0x03,0x98,0xae, 0x7c,0x04,0x00,0xae, 0x7c,0x12,0xb1,0xee,
            0x42,0x00,0xff,0xac};
        return ram && !(pc&3) && size>=4096+sizeof code && base<=~Word(0)-(size-1) &&
               pc>=base && pc-base>=4096 && pc-base<=size-sizeof code &&
               !memcmp(ram+(pc-base),code,sizeof code);
    }
    bool compile_sample() {
        // W1 multiplier, X2 temporary output. Use 64-bit variable shifts
        // of zero-extended words for PPC's six-bit counts, including
        // counts 32..63 that produce zero in the low word.
        static const Word ops[]={
            landing,0x294d9404,0x294a1c06,0xb9405c08,0x294c2809,0xb940680b,
            0x1b0118a5,0x1b011c86, // MADD r5,r6 (mod 2^32)
            0x9aca24a4,0x9ac824c7, // LSRV x4,x7
            0x0b0b00e7,0x9ac92088, // ADD r19, LSLV r3
            0x29001845,0x29011c48,ret
        };
        Word *start=page.begin(sizeof ops/sizeof *ops);
        if (!start) return false;
        memcpy(start,ops,sizeof ops);
        return page.seal(start+sizeof ops/sizeof *ops);
    }
    struct State { Word addr, value, carry, cr, ctr; };
    // Requires a successful matches() on batch entry. No host addresses
    // survive a lap. The store cannot alias any byte of the loop.
    unsigned run(Word *f,const uint8_t *host,Word base,Word size,Word pc,
                 const Word *decoded,State &s,bool so) {
        Word dst=f[18]+f[22], next=f[31]-4;
        if (dst<base || dst-base<4096 || dst-base>=size || dst-pc<88 ||
            (decoded[dst>>17]&(1u<<((dst>>12)&31)))) return 0;
        // SRAWI #4, RLWINM. and BLT select two different signed
        // lookup paths. Negation and addition wrap modulo 2^32.
        Word old=f[30], offset=Word(int32_t(old)>>4)&~3u;
        bool neg=old>>31;
        auto entry=ram_word(host,base,size,f[11]+(neg?-offset:offset));
        auto table=ram_word(host,base,size,next);
        if (!entry || !table) return 0;
        Word factor,colours,tmp[4];
        memcpy(&factor,entry,4);
        memcpy(&colours,table,4);
        factor=__builtin_bswap32(factor);
        if (!neg) factor=-factor;
        colours=__builtin_bswap32(colours);
        if (page.failed || (!page.code && !compile_sample())) return 0;
        reinterpret_cast<void(*)(const Word*,Word,Word*)>(page.code)(f,factor,tmp);
        auto readable=[&](Word a) { return a>=base && a-base>=4096 && a-base<size; };
        Word src=tmp[2]+tmp[3];
        if (!readable(src)) return 0;
        Word palette=colours+host[src-base];
        if (!readable(palette)) return 0;
        // Both LBZXs target r0. No architectural state changes until
        // every reference has passed its guard.
        f[0]=host[palette-base]; f[3]=tmp[2]; f[4]=colours;
        f[5]=tmp[0]; f[6]=tmp[1]; f[18]=dst; f[19]=tmp[3];
        f[30]+=f[29]; f[31]=next;
        s.addr=dst; s.value=f[0];
        s.carry=neg && (old&15);
        Word field=(neg?8u:offset?4u:2u)|Word(so);
        s.cr=(s.cr&0x0fffffffu)|(field<<28);
        --s.ctr;
        return neg?19:20;
    }
};

// Classify once per PPC decode lifetime. All operands and destination
// pages are checked again before running the selected native body.
struct PPixel {
    Page page;
    enum Kind { None, Texture6, Texture7, Advance, Pair, Column, Affine, Eight, Pack, Kinds };
    template<class D> static unsigned classify(const D *di,unsigned n) {
        if (n==13 && di[0].opcode==0x85430004) {
            static const Word tail[]={0xdc050008,0x7d405378,0x7d4b5378,0x5140c22e,
                0x514b422e,0x5140863e,0x900c0000,0x514b800e,0x916c0004,
                0xdc1f0008,0xc80c0000,0x4200ffd0};
            for (unsigned i=1;i<n;i++) if (di[i].opcode!=tail[i-1]) return None;
            return Pack;
        }
        if (n==43 && di[0].opcode==0x7c054814) {
            // Unrolled column with eight table reads and strided stores.
            static const Word body[]={
                0x7c054814,0x541f3e7e,0x7c1f58ae,0x7fe64814,0x7fc44814,0x7fa84814,
                0x57ff3e7e,0x553c3e7e,0x7fff58ae,0x7c0a00ae,0x7f7e2814,0x7f5e3014,
                0x7f3e4014,0x57bd3e7e,0x7d3e2014,0x577b3e7e,0x575a3e7e,0x57393e7e,
                0x57de3e7e,0x7fbd58ae,0x7feaf8ae,0x7f9c58ae,0x7f6bd8ae,0x7f4bd0ae,
                0x7f2bc8ae,0x7fcbf0ae,0x30e7fff8,0x7faae8ae,0x7f6ad8ae,0x7f4ad0ae,
                0x7f2ac8ae,0x7f8ae0ae,0x7fde50ae,0x9f8c0a00,0x9bac0140,0x9bec0280,
                0x980c03c0,0x9bcc0500,0x9b2c0640,0x2c070008,0x9b4c0780,0x9b6c08c0,
                0x4bffff54};
            for (unsigned i=0;i<n;i++) if (di[i].opcode!=body[i]) return None;
            return Eight;
        }
        if (n==7 && di[0].opcode==0x88880000) {
            // LBZ / ADDIC / CMPWI / LBZX / ADDIC / STBU / B
            const Word rest[]={0x30e7ffff,0x2c07ffff,0x7ca4f8ae,0x31080001,0x9ca90140,0x4bffffe4};
            for (unsigned i=1;i<n;i++) if (di[i].opcode!=rest[i-1]) return None;
            return Column;
        }
        if (n==10 && di[0].opcode==0x7c888670) {
            // Signed fixed-point coordinates, texture and palette reads.
            const Word rest[]={0x7c608670,0x7c0051d6,0x7c003214,0x7c0800ae,0x7c0900ae,
                               0x7c07f9ee,0x7c635a14,0x7c846214,0x4200ffdc};
            for (unsigned i=1;i<n;i++) if (di[i].opcode!=rest[i-1]) return None;
            return Affine;
        }
        if (n==11 && di[10].opcode==0x4200ffd8) {
            // Two SRW / LBZX / LBZX / ADD / STBUX groups, then BDNZ.
            const Word group[]={0x7cc05430,0x7c0700ae,0x7c0400ae,0x7cc61a14,0x7c0849ee};
            for (unsigned i=0;i<10;i++) if (di[i].opcode!=group[i%5]) return None;
            return Pair;
        }
        if (n==7 && (di[0].opcode==0x54ab353e || di[0].opcode==0x54ab3cfe)) {
            // RLWINM / SUBFC / SUBFE / LBZX / LBZX / STBU / BDNZ
            const Word rest[]={0x7cc93010,0x7caa2910,0x7d8858ae,0x7d8c20ae,0x9d87ffff,0x4200ffe8};
            for (unsigned i=1;i<n;i++) if (di[i].opcode!=rest[i-1]) return None;
            return di[0].opcode==0x54ab353e?Texture6:Texture7;
        }
        if (n==8 && di[0].opcode==0x30060004) {
            // Two word stores, advance pointer, decrement the stack counter.
            const Word rest[]={0x90080000,0x90860000,0x80010020,0x3400ffff,
                               0x90010020,0x80c80000,0x4082ffe4};
            for (unsigned i=1;i<n;i++) if (di[i].opcode!=rest[i-1]) return None;
            return Advance;
        }
        return None;
    }
    // Match store order. The first four coordinates are based on r9,
    // the next four on r9+r4. All reads precede the first guest store.
    static unsigned colour(unsigned i) {
        static const unsigned regs[]={28,29,31,0,30,25,26,27};
        return regs[i];
    }
    bool compile_pack() {
        // Duplicate four source bytes. Return the raw LFD payload in
        // X0 without converting floating-point values or touching FPSCR.
        Word *p=page.begin(12);
        if (!p) return false;
        *p++=landing;
        // X1 points to the checked big-endian source, not a stack copy.
        *p++=0xb9400025; *p++=0x5ac008a5; // ldr w5,[x1] / rev w5,w5
        *p++=0x1e2700a0; *p++=0x0e003800; // fmov s0,w5 / zip1
        // Store the doubled lanes directly, avoiding two vector-to-
        // integer transfers. Guest GPRs are host-order words.
        *p++=0xb9002805; // str w5,[x0,#40] (r10)
        *p++=0xbd002c00; // str s0,[x0,#44] (r11)
        *p++=0x0d009000; // st1 {v0.s}[1],[x0] (r0)
        *p++=0x9e660000; *p++=ret;
        return page.seal(p);
    }
    bool compile_eight() {
        Word *p=page.begin(80);
        if (!p) return false;
        *p++=landing;
        *p++=0xb9402403; *p++=0xb9401004; // r9 and r4
        *p++=0x0b040065; // second base
        for (unsigned i=0;i<8;i++) {
            unsigned base=i<4?3:5;
            if (i%4) {
                static const unsigned delta[]={0,8,6,5};
                *p++=0xb9400006|(delta[i%4]<<10);
                *p++=0x0b060007|(base<<5);
                base=7;
            }
            *p++=0x53197c07|(base<<5); // top seven bits
            *p++=0x38674827; // byte from x1 texture
            *p++=0x38674847; // byte from x2 palette
            *p++=0xb9000007|(colour(i)<<10);
        }
        *p++=0x0b0400a5; *p++=0xb9002405; // r9 += 2*r4
        *p++=0xb9401c06; *p++=0x710020c6; *p++=0xb9001c06;
        *p++=0x1a9f37e0; *p++=ret;
        return page.seal(p);
    }
    bool compile(unsigned kind) {
        Word *p=page.begin(24);
        if (!p) return false;
        *p++=landing;
        if (kind==Column) {
            // --r7, ++r8 with carry, r9 += 320. Load both colour bytes.
            *p++=0xb9401c03; *p++=0x51000463; *p++=0xb9001c03;
            *p++=0xb9402004; *p++=0x31000484; *p++=0xb9002004;
            *p++=0xb9402405; *p++=0x110500a5; *p++=0xb9002405;
            *p++=0x29401023; *p++=0x29021003; *p++=0x1a9f37e0;
        } else if (kind==Affine) {
            // r3 += r11, r4 += r12, r7 += r31. r8 and r0 remain live.
            *p++=0xb9400c03; *p++=0xb9401004;
            *p++=0xb9402c05; *p++=0xb9403006;
            *p++=0x0b050063; *p++=0x0b060084;
            *p++=0xb9000c03; *p++=0xb9001004;
            *p++=0xb9401c03; *p++=0xb9407c04;
            *p++=0x0b040063; *p++=0xb9001c03;
            *p++=0xb9400023; *p++=0xb9400424;
            *p++=0xb9002003; *p++=0xb9000004;
            *p++=0x2a1f03e0;
        } else if (kind==Pair) {
            // Both texture reads have passed their guards. Advance the
            // fixed-point coordinate and destination by two steps.
            *p++=0xb9401803; *p++=0xb9400c04;
            *p++=0xb9402005; *p++=0xb9402406;
            *p++=0x0b040463; *p++=0x0b0604a5;
            *p++=0xb9001803; *p++=0xb9002005;
            *p++=0xb9400424; *p++=0xb9000004; // last pixel in r0
            *p++=0x2a1f03e0;
        } else if (kind==Advance) {
            *p++=0xb9401803; *p++=0x11001063; *p++=0xb9001803; // r6 += 4
            *p++=0xb9400024; *p++=0x71000484; // subs w4,count,#1
            *p++=0xb9000004; *p++=0x1a9f37e0; // r0 and CA
        } else {
            *p++=0xb9401803; *p++=0xb9402404; // r6, r9
            *p++=0xb9401405; *p++=0xb9402806; // r5, r10
            *p++=0x6b040063; *p++=0x7a0600a5; // subs / sbcs
            *p++=0x1a9f37e7; // capture CA before the pointer update
            *p++=0xb9001803; *p++=0xb9001405;
            *p++=0xb9401c03; *p++=0x51000463; *p++=0xb9001c03; // --r7
            *p++=0xb9400024; *p++=0xb9002c04; // index to r11
            *p++=0xb9400424; *p++=0xb9003004; // pixel to r12
            *p++=0x2a0703e0;
        }
        *p++=ret;
        return page.seal(p);
    }
    struct State {
        Word addr[3], values[8], carry, cr, ctr;
        bool eight=false, packed=false;
        uint64_t previous, result;
        Word frame=0, length=0;
        uint8_t *display=nullptr;
        bool on_screen(Word at) const {
            return display && frame && length>=8 && at>=frame &&
                   at-frame<=length-8 && at<=~Word(0)-7;
        }
        uint64_t payload(unsigned i) const {
            return __builtin_bswap64(i==1?result:previous);
        }
        // Resolved anew for each packed pair. The verifier independently
        // resolves each guest address when comparing interpreter output.
        bool top_video, bottom_video;
        bool pair=false;
        void commit(uint8_t *host,Word base,bool advance) const {
            if (packed) {
                uint8_t *top=top_video ? display+(addr[0]-frame) : host+(addr[0]-base);
                uint8_t *bottom=bottom_video ? display+(addr[2]-frame) : host+(addr[2]-base);
                uint64_t row=__builtin_bswap64(previous), scratch=__builtin_bswap64(result);
                memcpy(top,&row,8);
                memcpy(host+(addr[1]-base),&scratch,8);
                memcpy(bottom,&row,8);
                return;
            }
            if (eight) {
                uint8_t *column=host+(addr[0]-base);
                for (unsigned i=0;i<8;i++) column[320*i]=uint8_t(values[i]);
                return;
            }
            if (!advance) {
                host[addr[0]-base]=uint8_t(values[0]);
                if (pair) host[addr[1]-base]=uint8_t(values[1]);
                return;
            }
            for (unsigned i=0;i<3;i++) {
                Word be=__builtin_bswap32(values[i]);
                memcpy(host+(addr[i]-base),&be,4);
            }
        }
        bool matches(const uint8_t *host,Word base,bool advance) const {
            if (packed) {
                for (unsigned i=0;i<3;i++) {
                    uint64_t be=payload(i);
                    const uint8_t *out=on_screen(addr[i]) ? display+(addr[i]-frame) : host+(addr[i]-base);
                    if (memcmp(out,&be,8)) return false;
                }
                return true;
            }
            if (eight) {
                for (unsigned i=0;i<8;i++) if (host[addr[0]+320*i-base]!=values[i]) return false;
                return true;
            }
            if (!advance) return host[addr[0]-base]==values[0] &&
                (!pair || host[addr[1]-base]==values[1]);
            for (unsigned i=0;i<3;i++) {
                Word be;
                memcpy(&be,host+(addr[i]-base),4);
                if (__builtin_bswap32(be)!=values[i]) return false;
            }
            return true;
        }
    };
    bool run(unsigned kind,Word *f,const uint8_t *host,Word base,Word size,
             const Word *decoded,State &s,bool so) {
        if (!host || size<=4096 || base>~Word(0)-(size-1)) return false;
        auto writable=[&](Word addr) {
            return addr>=base && addr-base>=4096 && addr-base<size &&
                   !(decoded[addr>>17]&(1u<<((addr>>12)&31)));
        };
        bool advance=kind==Advance;
        Word input[2]={};
        s.packed=kind==Pack;
        if (s.packed) {
            auto src=ram_word(host,base,size,f[3]+4);
            if (!src) return false;
            // STFDU, scratch STW pair, STFDU, LFD. The scratch
            // resource must be independent of both output rows.
            s.addr[0]=f[5]+8; s.addr[1]=f[12]; s.addr[2]=f[31]+8;
            // Aligned eight-byte stores never straddle a guest page.
            if (((s.addr[0]|s.addr[1]|s.addr[2])&7) ||
                s.addr[0]==s.addr[1] || s.addr[2]==s.addr[1]) return false;
            auto checked=[&](Word addr,bool video) {
                if (!video && (addr<base || addr-base<4096 || addr-base>size-8)) return false;
                return !(decoded[addr>>17]&(1u<<((addr>>12)&31)));
            };
            s.top_video=s.on_screen(s.addr[0]);
            s.bottom_video=s.on_screen(s.addr[2]);
            if (s.on_screen(s.addr[1]) || !checked(s.addr[1],false) ||
                !checked(s.addr[0],s.top_video) || !checked(s.addr[2],s.bottom_video)) return false;
            if (page.failed || (!page.code && !compile_pack())) return false;
            s.result=reinterpret_cast<uint64_t(*)(Word*,const uint8_t*)>(page.code)(f,src);
            f[3]+=4; f[5]+=8; f[31]+=8;
            --s.ctr;
            return true;
        }
        s.eight=kind==Eight;
        if (s.eight) {
            if (f[11]<base || f[11]-base<4096 || f[11]-base>size-128 ||
                f[10]<base || f[10]-base<4096 || f[10]-base>size-256) return false;
            // The 2241-byte span touches at most two 4 KiB guest pages.
            // RAM is contiguous, so checking both ends covers every store.
            Word first=f[12]+2560, last=first+7*320;
            if (last<first || !writable(first) || !writable(last)) return false;
            s.addr[0]=first; // The verified stride is fixed by the matched block.
            if (page.failed || (!page.code && !compile_eight())) return false;
            s.carry=reinterpret_cast<Word(*)(Word*,const uint8_t*,const uint8_t*)>
                (page.code)(f,host+(f[11]-base),host+(f[10]-base));
            f[12]+=2560;
            for (unsigned i=0;i<8;i++) s.values[i]=f[colour(i)];
            Word field=(int32_t(f[7])<8?8u:f[7]==8?2u:4u)|Word(so);
            s.cr=(s.cr&0x0fffffffu)|(field<<28);
            return true;
        }
        s.pair=kind==Pair;
        if (kind==Column || kind==Affine) {
            Word src=f[8];
            if (kind==Affine) {
                input[0]=Word(int32_t(f[4])>>16);
                src=input[0]+Word(int32_t(f[3])>>16)*f[10]+f[6];
            }
            if (src<base || src-base<4096 || src-base>=size) return false;
            Word index=host[src-base];
            Word palette=index+(kind==Column?f[31]:f[9]);
            if (palette<base || palette-base<4096 || palette-base>=size) return false;
            if (kind==Column) input[0]=index;
            input[1]=s.values[0]=host[palette-base];
            s.addr[0]=kind==Column?f[9]+320:f[7]+f[31];
            if (!writable(s.addr[0])) return false;
        } else if (s.pair) {
            if (!f[9]) return false;
            unsigned sh=f[10]&63;
            for (unsigned i=0;i<2;i++) {
                Word x=f[6]+i*f[3];
                Word src=f[7]+(sh>=32?0:x>>sh);
                if (src<base || src-base<4096 || src-base>=size) return false;
                Word palette=f[4]+host[src-base];
                if (palette<base || palette-base<4096 || palette-base>=size) return false;
                // The second lookup must not see a stale pre-store byte.
                if (i && (src==s.addr[0] || palette==s.addr[0])) return false;
                s.addr[i]=f[8]+(i+1)*f[9];
                if (!writable(s.addr[i])) return false;
                input[i]=s.values[i]=host[palette-base];
            }
        } else if (advance) {
            Word ptr=s.addr[0]=f[8], dst=s.addr[1]=f[6], count=s.addr[2]=f[1]+32;
            if (ptr==dst || count==ptr || count==dst) return false;
            for (unsigned i=0;i<3;i++)
                if (!ram_word(host,base,size,s.addr[i]) || !writable(s.addr[i])) return false;
            Word be;
            memcpy(&be,host+(count-base),4);
            input[0]=__builtin_bswap32(be);
            s.values[0]=dst+4; s.values[1]=f[4];
        } else {
            unsigned sh=kind==Texture6?6:7;
            input[0]=((f[5]<<sh)|(f[5]>>(32-sh)))&((1u<<(sh+6))-1);
            Word src=f[8]+input[0];
            if (src<base || src-base<4096 || src-base>=size) return false;
            Word palette=f[4]+host[src-base];
            if (palette<base || palette-base<4096 || palette-base>=size) return false;
            s.addr[0]=f[7]-1;
            if (!writable(s.addr[0])) return false;
            input[1]=s.values[0]=host[palette-base];
        }
        if (page.failed || (!page.code && !compile(kind))) return false;
        Word ca=reinterpret_cast<Word(*)(Word*,const Word*)>(page.code)(f,input);
        if (kind==Affine) {
            // Only the second SRAWI sets the final XER carry. Recover
            // the original coordinate modulo 2^32 after the ADD.
            Word x=f[3]-f[11];
            s.carry=(x>>31) && (x&65535);
        } else if (!s.pair) s.carry=ca;
        if (kind==Column) {
            Word field=(int32_t(f[7])<-1?8u:f[7]==~Word(0)?2u:4u)|Word(so);
            s.cr=(s.cr&0x0fffffffu)|(field<<28);
            return true;
        }
        if (advance) {
            s.values[2]=f[0];
            Word field=(int32_t(f[0])<0?8u:f[0]?4u:2u)|Word(so);
            s.cr=(s.cr&0x0fffffffu)|(field<<28);
            return true;
        }
        --s.ctr;
        return true;
    }
};

// Translate the repeated 13-instruction packed-row body as one leaf.
// Only enter when all inputs are in RAM and both output spans are in a
// distinct live framebuffer. The scalar path remains the fallback.
struct PPackedBatch {
    Page page;
    static const unsigned capacity=16;
    struct Scratch {
        uint8_t top[8*capacity], bottom[8*capacity], tmp[8];
    };
    bool compile() {
        // X0 GPRs, X1 source, X2/X3 rows, X4 guest scratch, X5 flags,
        // X6 raw FPR0, W7 limit. Keep the previous LFD payload in V1
        // in guest byte order. Never use floating-point arithmetic.
        static const Word ops[]={
            landing, 0x2a1f03e8,0xfd4000c1,0x0e200821, // count=0, LDR D1, REV64
            0x88dffca9,0x35000169, // LDAR W9,[X5], CBNZ finish
            0xbc404420,0x1e26000a,0x0e003800, // LDR S0 post, FMOV W10, ZIP1
            0xfc008441,0xfd000080,0xfc008461, // previous row, new scratch, previous row
            0x0ea01c01,0x11000508,0x6b07011f,0x54fffea3, // V1=V0, ++count, B.LO
            0x340000e8,0x5ac0094a,0x0e200821, // skip empty, REV W10, REV64
            0xb900280a,0xbd002c01,0x0d009001,0xfd0000c1, // r10,r11,r0,FPR0
            0x2a0803e0,ret
        };
        Word *start=page.begin(sizeof ops/sizeof *ops);
        if (!start) return false;
        memcpy(start,ops,sizeof ops);
        return page.seal(start+sizeof ops/sizeof *ops);
    }
    unsigned run(Word *f,uint8_t *ram,Word base,Word size,const Word *decoded,
                 PPixel::State &s,const Word *pending,unsigned limit,Scratch *shadow) {
        unsigned n=s.ctr<limit?s.ctr:limit;
        if (n<2 || n>capacity || !ram || !pending || !decoded ||
            size<4096+4*n || base>~Word(0)-(size-1) || !s.display || !s.frame ||
            s.length<8*n || s.frame>~Word(0)-(s.length-1) ||
            (base<=s.frame ? s.frame-base<size : base-s.frame<s.length)) return 0;
        Word source=f[3]+4, a=f[5]+8, b=f[31]+8, tmp=f[12];
        auto writable=[&](Word addr) {
            return !(decoded[addr>>17] & (1u<<((addr>>12)&31)));
        };
        auto row=[&](Word addr) {
            return addr>=s.frame && addr-s.frame<=s.length-8*n &&
                   writable(addr) && writable(addr+8*n-1);
        };
        // Each range spans at most two guest pages. No output may
        // change any later source, the other row, or decoded code.
        if ((source&3) || ((a|b|tmp)&7) || !row(a) || !row(b) ||
            (a>b?a-b:b-a)<8*n || tmp<base || tmp-base<4096 ||
            tmp-base>size-8 || !writable(tmp) || source<base ||
            source-base<4096 || source-base>size-4*n ||
            (source>=tmp ? source-tmp<8 : tmp-source<4*n)) return 0;
        if (page.failed || (!page.code && !compile())) return 0;
        s.addr[0]=a; s.addr[1]=tmp; s.addr[2]=b;
        s.result=s.previous;
        using Kernel = Word(*)(Word*,const uint8_t*,uint8_t*,uint8_t*,uint8_t*,
                               const Word*,uint64_t*,Word);
        Word done=reinterpret_cast<Kernel>(page.code)(f,ram+(source-base),
            shadow?shadow->top:s.display+(a-s.frame),
            shadow?shadow->bottom:s.display+(b-s.frame),
            shadow?shadow->tmp:ram+(tmp-base),pending,&s.result,n);
        f[3]+=4*done; f[5]+=8*done; f[31]+=8*done;
        s.ctr-=done;
        return done;
    }
    static bool matches(const uint8_t *ram,Word base,const PPixel::State &s,
                        const Scratch &shadow,unsigned done) {
        return !memcmp(shadow.top,s.display+(s.addr[0]-s.frame),8*done) &&
               !memcmp(shadow.bottom,s.display+(s.addr[2]-s.frame),8*done) &&
               !memcmp(shadow.tmp,ram+(s.addr[1]-base),8);
    }
};

struct MBlock {
    Cost cost;
    static constexpr unsigned limit=10;
    unsigned n=0, hits=0;
    uint16_t words[limit]={}, encoded[limit]={};
    void snapshot() {
        for (unsigned i=0;i<n;i++) encoded[i]=__builtin_bswap16(words[i]);
    }
    // Caller has checked the complete instruction window lies in RAM.
    // Compare only the translated span, including extension words.
    bool matches(const uint8_t *ram,bool scaled) {
        if (!n || page.failed || (!scaled && indexed(words[0]) && (words[1]&0x0600)))
            return false;
        if (memcmp(ram,encoded,2*n)) return miss();
        misses=0;
        return true;
    }
    Page page;
    unsigned misses=0;
    bool miss() {
        if (++misses==8192) { n=hits=misses=0; }
        return false;
    }
    int base=-1;
    bool extended=false, arithmetic=false;
    static bool cmp(unsigned op) { return (op&0xf1f8)==0xb080; }
    bool comparison=false, dbra=false;
    // The high half of X0 carries the final W3 value. Only a successor
    // starting with the matching GPR load can use the alternate entry.
    struct Carry { unsigned guest=32; Word value=0; };
    unsigned owner=32, alternate=0;
    static bool rotate(unsigned op) { return (op&0xfff8)==0xe198; }
    // ROL.L #8,Dn followed by MOVE.B Dm,Dn discards the rotated byte
    // and defines all flags except X. Stop before the first unrelated op.
    bool pack_pairs(unsigned pairs) {
        snapshot();
        cost=Cost{};
        Word *start=page.begin(64);
        if (!start) return false;
        Writer w(start);
        for (unsigned i=0;i<pairs;i+=2) {
            unsigned dn=words[i]&7, dm=words[i+1]&7;
            unsigned dst=w.reg(dn), src=w.reg(dm);
            *w.p++=0x53001c0f|(src<<5); // uxtb w15,src
            *w.p++=0x2a002000|(dst<<16)|(15<<5)|w.output(dn); // orr dst,w15,dst,lsl #8
        }
        if (pairs+2==n) w.copy(15,w.reg(words[pairs]&7)); // TST.L
        else *w.p++=0x13001def; // sxtb w15,w15
        w.flush();
        if (pairs<n) {
            unsigned branch=words[n-1];
            w.finish(2*n,Word(int8_t(branch)),(branch>>8)==0x67?0:1,false);
        } else {
            *w.p++=0xb900004f;
            w.constant(0,2*n);
            *w.p++=ret;
        }
        return page.seal(w.p);
    }
    unsigned count() const { return n-unsigned(extended)-unsigned(dbra); }
    static bool entry(unsigned op) {
        if ((op>>12)-1u<3u) {
            unsigned ea=op&0x1f8;
            return ea==0x18 || ea==0x28 || ea==0x30;
        }
        return rotate(op) || cmp(op) || (op>>8)==0x4a;
    }
    static bool displaced(unsigned op) {
        unsigned kind=op&0xf1f8;
        return kind==0x1028 || kind==0x2028 || kind==0x3028;
    }
    static bool indexed(unsigned op) {
        return (op&0xf1f8)==0x1030 || (op&0xf1f8)==0x3030 || (op&0xf1f8)==0x2030 || (op&0xfff8)==0x4ab0;
    }
    static bool math(unsigned op) {
        return (op&0xf1f8)==0xd080 || (op&0xf1f8)==0x9080;
    }
    Word address(const Word *file) const {
        Word addr=file[base];
        if (extended) {
            if (displaced(words[0])) return addr+Word(int16_t(words[1]));
            unsigned ext=words[1];
            Word idx=file[ext>>12];
            if (!(ext&0x800)) idx=Word(int16_t(idx));
            addr+=(idx<<((ext>>9)&3))+Word(int8_t(ext));
        }
        return addr;
    }
    static bool post(unsigned op) {
        return (op&0xf1f8)==0x1018 || (op&0xf1f8)==0x3018 || (op&0xf1f8)==0x2018;
    }
    const uint8_t *operand(const uint8_t *host,Word start,Word size,const Word *file) const {
        Word addr=address(file);
        if (words[0]>>12==1)
            return host && addr>=start && addr-start>=4096 && addr-start<size ? host+(addr-start) : nullptr;
        if (words[0]>>12==3)
            return host && !(addr&1) && addr>=start && addr-start>=4096 &&
                   addr-start<size && size-(addr-start)>=2 ? host+(addr-start) : nullptr;
        return ram_word(host,start,size,addr);
    }
    static bool memory(unsigned op) {
        return post(op) || displaced(op) || indexed(op) || (op&0xfff8)==0x4a90 || (op&0xf1f8)==0x2010;
    }
    static bool accepts(unsigned op) {
        return cmp(op) || math(op) || memory(op) || (op&0xf1f8)==0xc080 || (op&0xf1f8)==0x8080 ||
               (op&0xf1f8)==0xb180 || (op&0xf100)==0x7000 || (op&0xf1f8)==0x2000 ||
               (op&0xf1f8)==0x1000 || (op&0xfff8)==0x4840 ||
               (op&0xfff8)==0xe198 || (op&0xfff8)==0x4a80 ||
               (op&0xfff8)==0x4a40 || (op&0xfff8)==0x4a00;
    }
    bool compile() {
        snapshot();
        cost=Cost{};
        Word *start=page.begin(128);
        if (!start) return false;
        Writer w(start);
        for (unsigned i=0;i<n-1-unsigned(dbra);i++) {
            unsigned op=words[i], src=op&7, dest=(op>>9)&7;
            if (memory(op)) {
                if (indexed(op) || displaced(op)) ++i;
                if ((op>>12)==1) {
                    *w.p++=0x3940002f; // ldrb w15,[x1]
                    w.reg(dest); // preserve the high 24 bits
                    *w.p++=0x33001de0|w.output(dest); // bfi Dn,w15,#0,#8
                    *w.p++=0x13001def; // sxtb w15,w15
                } else if ((op>>12)==3) {
                    *w.p++=0x7940002f; // ldrh w15,[x1]
                    *w.p++=0x5ac005ef; // rev16 w15,w15
                    w.reg(dest);
                    *w.p++=0x33003de0|w.output(dest); // bfi Dn,w15,#0,#16
                    *w.p++=0x13003def; // sxth w15,w15 for N/Z
                } else w.read_be(15);
                if (post(op)) {
                    unsigned width=(op>>12)==2?4:((op>>12)==3 || src==7)?2:1;
                    unsigned r=w.reg(8+src);
                    *w.p++=0x11000000|(width<<10)|(r<<5)|w.output(8+src);
                }
                if ((op>>12)==2) w.copy(w.output(dest),15);
                continue;
            }
            if (cmp(op)) {
                unsigned lhs=w.reg(dest), rhs=w.reg(src);
                *w.p++=0x6b00000f|(rhs<<16)|(lhs<<5); // subs w15,Dn,Dm
                continue;
            }
            if (math(op) || (op>>12)==8 || (op>>12)==12 || (op>>12)==11) {
                if ((op>>12)==11) { unsigned tmp=src; src=dest; dest=tmp; }
                unsigned a=w.reg(dest), b=w.reg(src);
                bool sub=(op>>12)==9;
                Word code=math(op)?(sub?0x6b000000:0x2b000000):
                    (op>>12)==12?0x0a000000:(op>>12)==8?0x2a000000:0x4a000000;
                *w.p++=code|(b<<16)|(a<<5)|15;
                if (math(op)) {
                    // 68K X is carry on addition, borrow on subtraction.
                    *w.p++=sub?0x1a9f27f0:0x1a9f37f0; // cset w16,cc/cs
                    *w.p++=0xb9000450; // str w16,[x2,#4]
                }
                w.copy(w.output(dest),15);
                continue;
            }
            if ((op>>12)==7) {
                w.constant(15,Word(int8_t(op)));
                w.copy(w.output(dest),15);
                continue;
            }
            w.copy(15,w.reg(src));
            if ((op>>12)==2) w.copy(w.output(dest),15);
            else if ((op>>12)==1) {
                w.copy(16,w.reg(dest));
                *w.p++=0x33001df0; // bfi w16,w15,#0,#8
                w.copy(w.output(dest),16);
                *w.p++=0x13001def; // sxtb w15,w15
            } else if ((op&0xff00)==0x4a00) {
                if (!(op&128)) *w.p++=(op&64)?0x13003def:0x13001def;
            } else {
                unsigned shift=(op>>12)==14?24:16;
                *w.p++=0x138f01ef|(shift<<10);
                w.copy(w.output(src),15);
            }
        }
        if (dbra) {
            unsigned d=words[n-2]&7, r=w.reg(d);
            *w.p++=0xb900004f; // condition codes come from the preceding op
            *w.p++=0x53003c10|(r<<5); // uxth w16,Dn
            *w.p++=0x71000611; // subs w17,w16,#1
            *w.p++=0x33003e20|w.output(d); // bfi Dn,w17,#0,#16
            w.flush();
            w.constant(16,2*(n-1)+Word(int16_t(words[n-1])));
            w.constant(17,2*n);
            *w.p++=0x1a912200; // csel w0,w16,w17,cs
            *w.p++=ret;
            return page.seal(w.p);
        }
        unsigned b=words[n-1];
        w.flush();
        // CMP uses subtraction flags. ARM C means no borrow.
        static constexpr unsigned cond[]={0,0,8,9,2,3,1,0,7,6,5,4,10,11,12,13};
        w.finish(2*n,Word(int8_t(b)),cond[(b>>8)&15],comparison);
#ifdef MACEMU_68K_CARRY
        if (w.used && multi_enabled()) {
            owner=w.owners[0];
            w.p[-1]=0xaa038000; // orr x0,x0,x3,lsl #32
            *w.p++=ret;
            if (w.reload[0]==start+1) {
                // Both entry points fall through to the same body. There
                // are no PC-relative instructions in this straight-line code.
                memmove(start+3,start+2,sizeof(Word)*(w.p-start-2));
                start[2]=landing;
                alternate=2;
                ++w.p;
            }
        }
#endif
        return page.seal(w.p);
    }
    // Recheck the exact guest bytes, including branch displacement. Never
    // run stale code. Retire a cold mapping after sustained conflicts.
    template<class Fetch>
    bool ready(Fetch read,bool scaled=false) {
        if (n) {
            if (!scaled && indexed(words[0]) && (words[1]&0x0600)) return false;
            for (unsigned i=0;i<n;i++) if (read(i)!=words[i]) return miss();
            misses=0;
            return !page.failed;
        }
        if (++hits<32 || page.failed) return false;
        owner=32; alternate=0;
        hits=0; base=-1; extended=arithmetic=comparison=dbra=false;
        if (rotate(read(0))) {
            for (unsigned i=0;i+1<limit;i+=2) {
                unsigned a=read(i);
                if (!rotate(a)) break;
                unsigned b=read(i+1);
                // Aliasing reads the rotated value, so leave it interpreted.
                if ((b&0xf1f8)!=0x1000 ||
                    ((b>>9)&7)!=(a&7) || (b&7)==(a&7)) break;
                words[i]=a; words[i+1]=b;
                n+=2;
            }
            if (!n) return false;
            unsigned pairs=n;
            if (n<limit) {
                unsigned last=read(n);
                bool test=(last&0xfff8)==0x4a80;
                unsigned branch=test?read(n+1):last;
                if ((branch&0xfe00)==0x6600 && (branch&255) && !(branch&1)) {
                    if (test) words[n++]=last;
                    words[n++]=branch;
                }
            }
            return pack_pairs(pairs);
        }
        for (unsigned i=0;i<limit;i++) {
            unsigned op=words[i]=read(i);
            if (i && (op&0xfff8)==0x51c8 && i+1<limit) {
                if (!(extended && i==2) && (cmp(words[i-1]) || math(words[i-1]) || rotate(words[i-1])))
                    return false;
                if ((words[i+1]=read(i+1))&1) return false;
                dbra=true;
                n=i+2;
                return compile();
            }
            if (i && (op>>12)==6 && ((op>>8)&15)>=2 && (op&255) && !(op&1)) {
                comparison=!(extended && i==2) && cmp(words[i-1]);
                // TST also defines every condition. CMP W15,#0 produces
                // N/Z, clears V and sets C (the inverse of 68K borrow).
                if (!comparison && (op&0xfe00)!=0x6600 &&
                    (i!=1 || (words[0]&0xfff8)!=0x4a80)) return false;
                // ROL sets carry. Only allow it before a flag-defining op.
                if (!(extended && i==2) &&
                    ((words[i-1]&0xfff8)==0xe198 || math(words[i-1]))) return false;
                n=i+1;
                return compile();
            }
            if (memory(op)) {
                if (base>=0 || (i && post(op))) return false;
                base=8+(op&7);
                if (indexed(op) || displaced(op)) {
                    // Only a leading d16 or brief extension. 68000/010 ignore
                    // scale bits, and full-format addressing stays interpreted.
                    if (i) return false;
                    words[1]=read(1);
                    if (indexed(op) && (words[1]&(scaled?0x0100:0x0700))) return false;
                    extended=true;
                    ++i;
                }
            }
            if (!accepts(op)) break;
            arithmetic |= math(op);
        }
        return false;
    }
    Word run(Word *file,const void *data,Word &nz, Word *extend=nullptr, Word *flags=nullptr,
             Carry *carry=nullptr) {
        Word result[3]={};
        unsigned skip=carry && carry->guest==owner ? alternate : 0;
        auto fn=reinterpret_cast<uint64_t(*)(Word*,const void*,Word*,Word)>(page.code+skip);
        uint64_t out=fn(file,data,result,skip?carry->value:0);
        if (carry) { carry->guest=owner; carry->value=Word(out>>32); }
        Word delta=Word(out);
        nz=result[0];
        // Return 68K V:C in bits 1:0. CMP leaves X alone.
        if (flags) *flags=comparison ? (((result[2]>>27)&2)|(((result[2]>>29)&1)^1)) : 0;
        if (extend && arithmetic) *extend=result[1];
        return delta;
    }
};

// Double precision register chains. At most one arithmetic instruction,
// in first position, followed by bit-preserving moves and sign operations.
struct FBlock {
    Cost cost;
    Page page;
    unsigned n=0,hits=0;
    static constexpr unsigned max_fp=16;
    Word ops[max_fp]={};
    static bool math(Word op) {
        if ((op>>26)!=63 || (op&1)) return false;
        return (op&2047)==42 || (op&2047)==40 || ((op&63)==50 && !(op&0xf800));
    }
    static bool unary(Word op) {
        if ((op>>26)!=63 || (op&0x1f0000)) return false;
        unsigned xo=op&2047;
        return xo==144 || xo==80 || xo==528 || xo==272;
    }
    static unsigned rhs(Word op) { return (op>>((op&63)==50 && math(op)?6:11))&31; }
    static bool small_integer(uint64_t v) {
        unsigned exp=(v>>52)&2047;
        if (!(v<<1)) return true;
        if (exp<1023 || exp>1048) return false;
        return !(v&((uint64_t(1)<<(1075-exp))-1));
    }
    template<class D> bool ready(const D *di,unsigned size) {
        if (size<3 || page.failed) return false;
        if (n) {
            if (size<=n) return false;
            for(unsigned i=0;i<n;i++) if (di[i].opcode!=ops[i]) return false;
            return true;
        }
        if (++hits<32) return false;
        hits=0;
        while(n<max_fp && n+1<size) {
            Word op=di[n].opcode;
            if (!unary(op) && (n || !math(op))) break;
            ops[n++]=op;
        }
        if (n<2) { n=0; return false; }
        Word *code=page.begin(4*max_fp+4);
        if (!code) return false;
        Writer w(code);
        for (unsigned i=0;i<n;i++) {
            Word op=ops[i],xo=op&2047;
            if (math(op)) {
                *w.p++=0xfd400000|(((op>>16)&31)<<10);
                *w.p++=0xfd400001|(rhs(op)<<10);
                *w.p++=xo==42?0x1e612800:xo==40?0x1e613800:0x1e610800;
                *w.p++=0xfd000020; // save arithmetic result for FPRF
            } else {
                // STR leaves the previous result in D0. Keep every guest
                // store visible while forwarding its bits to the next unary op.
                if (!i || ((ops[i-1]>>21)&31)!=rhs(op))
                    *w.p++=0xfd400000|(rhs(op)<<10);
                if (xo==528 || xo==272) *w.p++=0x1e60c000;
                if (xo==80 || xo==272) *w.p++=0x1e614000;
            }
            *w.p++=0xfd000000|(((op>>21)&31)<<10);
        }
        *w.p++=ret;
        return page.seal(w.p);
    }
    bool run(void *regs,Word &status) {
        Word op=ops[0];
        uint64_t result=0;
        if (math(op)) {
            uint64_t a,b;
            auto bytes=static_cast<uint8_t*>(regs);
            memcpy(&a,bytes+8*((op>>16)&31),8);
            memcpy(&b,bytes+8*rhs(op),8);
            if ((status&255) || !small_integer(a) || !small_integer(b)) return false;
        }
        reinterpret_cast<void(*)(void*,uint64_t*)>(page.code)(regs,&result);
        if (math(op)) {
            Word kind=(result<<1)?(result>>63?8:4):(result>>63?18:2);
            status=(status&~0x1f000u)|(kind<<12);
        }
        return true;
    }
};

// Translate up to twelve operations and optionally consume a direct branch.
// Group adjacent LWZs only while their common base is unchanged.
struct PBlock {
    Word modified=0, inputs=0, body_words=0;
    uint8_t retained[12]={}, reload_at[12]={};
    unsigned retained_count=0;
    Cost cost;
    static constexpr unsigned limit=16;
    Word ops[limit+1]={};
    struct Store {
        Word offset, value;
        void commit(uint8_t *host, unsigned width) const {
            if (width==1) host[offset]=uint8_t(value);
            else { Word v=__builtin_bswap32(value); memcpy(host+offset,&v,4); }
        }
        bool matches(const uint8_t *host, unsigned width) const {
            if (width==1) return host[offset]==uint8_t(value);
            Word v; memcpy(&v,host+offset,4);
            return __builtin_bswap32(v)==value;
        }
    };
    unsigned store_width=0;
    static unsigned store_size(Word op) {
        if (op>>26!=31) return 0;
        switch (op&2047) {
            case 302: case 366: return 4; // STWX, STWUX
            case 430: case 494: return 1; // STBX, STBUX
            default: return 0;
        }
    }
    struct Span { const uint8_t *host; Word base, last; Store pending; Word carry; };
    static_assert(sizeof(Span)==32,"AArch64 RAM descriptor");
    bool guarded=false;
    static bool unary_integer(Word op) {
        // NEG without OE, EXTSB, EXTSH. Reject reserved RB and record forms.
        if (op>>26!=31 || (op&0xf800)) return false;
        unsigned xo=op&2047;
        return xo==208 || xo==1908 || xo==1844;
    }
    static bool direct_loop(Word end,unsigned size) {
        if (size<4 || size>17) return false;
        Word delta=0u-4*(size-1);
        return end==(0x48000000u|(delta&0x03fffffc)) ||
               end==(0x42000000u|(delta&0xfffc));
    }
    static bool arithmetic_entry(Word op) {
        return rotate(op) || (op>>26==31 && ((op&2047)==532 || (op&2047)==470));
    }
    unsigned n=0, hits=0;
    unsigned loads=0;
    bool stable_address=false, writes_carry=false;
    static bool raster_entry(Word op,Word next) {
        // Shifted two-table lookups and fixed-point texture steps.
        if (op>>26!=31) return false;
        unsigned xo=op&2047;
        if (xo==48 || xo==1072) return byte_load(next);
        return (xo==532 || xo==20) && (rotate(next) ||
            (next>>26==31 && (next&2047)==470));
    }
    Word *chain=nullptr;
    bool counted_store=false;
    Word repeat_store(Word *file,uint8_t *target,const Word *pending,Word &ctr) const {
        if (!chain || !counted_store || ctr<=31 || !pending || *pending) return 0;
        Word laps=reinterpret_cast<Word(*)(Word*,void*,const Word*)>(chain)(file,target,pending);
        ctr-=laps;
        return laps;
    }
    Word repeat(Word *file,const uint8_t *data,const Word *pending) const {
        if (!chain || counted_store || !data || !pending || *pending) return 0;
        return reinterpret_cast<Word(*)(Word*,const void*,const Word*)>(chain)(file,data,pending);
    }
    bool branch=false, conditional=false;
    static Word branch_target(Word pc,Word op,Word &ctr,Word cr,Word &lr) {
        unsigned bo=(op>>21)&31, bi=(op>>16)&31;
        bool count=(bo&4) || ((--ctr!=0)!=bool(bo&2));
        bool flag=(bo&16) || (((cr>>(31-bi))&1)==((bo>>3)&1));
        if (op&1) lr=pc+4;
        return count && flag ? ((op&2)?0:pc)+Word(int16_t(op&0xfffc)) : pc+4;
    }
    Page page;
    unsigned misses=0;
    bool miss() {
        if (++misses==8192) { n=hits=misses=0; branch=false; }
        return false;
    }
    static bool indexed(Word op) { return op>>26==31 && ((op&2047)==174 || (op&2047)==46 || half_load(op)); }
    static bool half_load(Word op) {
        unsigned k=op>>26;
        return k==40 || k==42 || (k==31 && ((op&2047)==558 || (op&2047)==686));
    }
    static bool byte_load(Word op) { return indexed(op) && (op&2047)==174; }
    static bool rotate(Word op) {
        return !(op&1) && (op>>26==20 || op>>26==21);
    }
    static bool load_op(Word op) { return op>>26==32 || indexed(op) || op>>26==34 || half_load(op); }
    static Word operands(Word op) {
        Word mask=(Word(1)<<((op>>21)&31))|(Word(1)<<((op>>16)&31));
        if (op>>26==31) mask|=Word(1)<<((op>>11)&31);
        return mask;
    }
    bool compile(bool raster) {
        // At most 18 words per guarded load plus register loads and spills.
        Word *start=page.begin(384);
        if (!start) return false;
        Writer w(start);
        Word *store_begin=nullptr;
        unsigned store_src=0;
        Word *exits[3*limit];
        unsigned n_exits=0;
        auto reject=[&](unsigned condition) {
            exits[n_exits++]=w.p;
            *w.p++=0x54000000|condition;
        };
        for (unsigned i=0;i<n-unsigned(branch);i++) {
            Word op=ops[i], k=op>>26, d=(op>>21)&31, a=(op>>16)&31, b=(op>>11)&31;
            if (raster) w.pinned=operands(op);
            if (guarded && (k==33 || byte_load(op) || store_size(op))) {
                if (store_size(op)) store_begin=w.p;
                // Compute the effective address in guest width. No guest
                // state is committed until every RAM check has passed.
                unsigned base=a?w.reg(a):31;
                if (k==33) w.constant(17,Word(int16_t(op)));
                unsigned idx=k==33?17:w.reg(b);
                *w.p++=0x0b00000f|(idx<<16)|(base<<5);
                *w.p++=0xb9400850; // ldr w16,[x2,#8]
                *w.p++=0x4b1001ef; // sub w15,w15,w16
                *w.p++=0x714005ff; // cmp w15,#4096
                reject(3); // lo
                *w.p++=0xb9400c51; // ldr w17,[x2,#12]
                *w.p++=0x6b1101ff;
                reject(8); // hi
                if (store_size(op)) {
                    if (store_width==4) { *w.p++=0x720005ff; reject(1); }
                    unsigned src=w.reg(d);
                    store_src=src;
                    *w.p++=0xb900104f; // offset, [x2,#16]
                    *w.p++=0xb9001440|src; // value, [x2,#20]
                    if (op&64) *w.p++=0x0b1001e0|w.output(a);
                    continue;
                }
                if (k==33) {
                    *w.p++=0x720005ff; // tst w15,#3
                    reject(1);
                    *w.p++=0x0b1001e0|w.output(a);
                }
                unsigned out=w.output(d);
                *w.p++=0xf9400050;
                *w.p++=(k==33?0xb86f6a00:0x386f6a00)|out;
                if (k==33) *w.p++=0x5ac00800|(out<<5)|out;
            } else if (half_load(op)) {
                unsigned out=w.output(d);
                *w.p++=0x79400020|out; // ldrh
                *w.p++=0x5ac00400|(out<<5)|out; // rev16
                if (k==42 || (k==31 && (op&2047)==686)) *w.p++=0x13003c00|(out<<5)|out; // sxth
            } else if (k==32 || (indexed(op) && !byte_load(op))) w.read_be(w.output(d),i);
            else if (k==34 || byte_load(op)) *w.p++=0x39400020|w.output(d); // ldrb
            else if (rotate(op)) {
                // PPC bit zero is the MSB. MB > ME wraps around both ends.
                unsigned mb=(op>>6)&31, me=(op>>1)&31;
                Word hi=~Word(0)>>mb, lo=~Word(0)<<(31-me);
                Word mask=mb<=me ? hi&lo : hi|lo;
                unsigned src=w.reg(d);
                unsigned dst=w.reg(a,k==20);
                *w.p++=0x1380000f|(src<<16)|(((32-b)&31)<<10)|(src<<5); // ror
                w.constant(16,mask);
                *w.p++=0x0a1001ef; // and w15,w15,w16
                if (k==20) {
                    *w.p++=0x0a300000|(dst<<5)|dst; // bic dst,dst,w16
                    *w.p++=0x2a0f0000|(dst<<5)|w.output(a);
                } else w.copy(w.output(a),15);
            }
            else if (unary_integer(op)) {
                bool neg=(op&2047)==208;
                unsigned src=w.reg(neg?a:d), out=w.output(neg?d:a);
                if (neg) *w.p++=0x4b0003e0|(src<<16)|out;
                else *w.p++=((op&2047)==1908?0x13001c00:0x13003c00)|(src<<5)|out;
            }
            else if (k==31) {
                unsigned xo=op&2047;
                bool add=xo==532 || xo==20, mul=xo==470, sub=xo==80;
                unsigned src=w.reg(add||mul||sub?a:d), rhs=w.reg(b);
                unsigned out=w.output(add||mul||sub?d:a);
                if (sub) { unsigned t=src; src=rhs; rhs=t; }
                if (xo==48 || xo==1072) {
                    // PPC uses six count bits. A zero-extended 64-bit shift
                    // followed by truncation gives zero for counts 32..63.
                    *w.p++=(xo==48?0x9ac02000:0x9ac02400)|(rhs<<16)|(src<<5)|out;
                    w.copy(out,out);
                    continue;
                }
                Word code=xo==20?0x2b000000:add?0x0b000000:mul?0x1b007c00:sub?0x4b000000:
                    xo==632?0x4a000000:xo==56?0x0a000000:0x2a000000;
                *w.p++=code|(rhs<<16)|(src<<5)|out;
                if (xo==20) {
                    *w.p++=0x1a9f37ef; // cset w15,cs
                    *w.p++=0xb900184f; // stage XER CA until all RAM checks pass
                }
            } else {
                bool add=k==14 || k==15;
                unsigned src=add&&!a?31:w.reg(add?a:d);
                Word imm=(k&1)?op<<16:add?Word(int16_t(op)):op&65535;
                w.constant(15,imm);
                *w.p++=(add?0x0b0f0000:0x2a0f0000)|(src<<5)|w.output(add?d:a);
            }
        }
        unsigned a=(ops[0]>>16)&31, b=(ops[0]>>11)&31;
        if (w.exhausted) return false;
        stable_address=!conditional && !guarded && loads && (!a || !(w.dirty&(Word(1)<<a))) &&
                       (!indexed(ops[0]) || !(w.dirty&(Word(1)<<b)));
        Word *body_end=w.p;
        w.flush();
        modified=w.dirty;
        inputs=loads?((a?Word(1)<<a:0)|(indexed(ops[0])?Word(1)<<b:0)):0;
        body_words=guarded?0:Word(w.p-start-1);
        retained_count=raster || body_words>100 ? 0 : w.used;
        for (unsigned i=0;i<retained_count;i++) {
            retained[i]=w.owners[i];
            reload_at[i]=w.reload[i]?unsigned(w.reload[i]-start):0;
        }
        if (guarded) w.constant(0,1);
        *w.p++=ret;
        chain=nullptr;
        // Only reuse a checked store address on a pure integer BDNZ
        // back-edge. No input register for the address may be modified.
        counted_store=false;
        if (store_begin && conditional && !loads && body_end-start<90 &&
            ops[n-1]==(0x42000000u|((0u-4*(n-1))&0xfffc))) {
            Word st=ops[n-2];
            unsigned ra=(st>>16)&31, rb=(st>>11)&31;
            counted_store=!(st&64) && (!ra || !(w.dirty&(Word(1)<<ra))) &&
                          !(w.dirty&(Word(1)<<rb));
            if (counted_store) body_end=store_begin;
        }
        if ((branch && stable_address && body_end-start<90) || counted_store) {
            // Second entry chains a direct self-edge only. Keep inputs in
            // W3-W14, reload guest RAM and poll special flags on every lap.
            chain=w.p;
            *w.p++=landing;
            for (auto load:w.reload) if (load) *w.p++=*load;
            w.constant(17,0);
            Word *loop=w.p;
            *w.p++=0x88dffc50; // ldar w16,[x2]
            Word *stop=w.p++;
            for (Word *q=start+1;q<body_end;q++) {
                bool input=false;
                for (auto load:w.reload) input|=load==q;
                if (!input) *w.p++=*q;
            }
            if (counted_store) {
                if (store_width==1) *w.p++=0x39000020|store_src; // strb
                else {
                    *w.p++=0x5ac00810|(store_src<<5); // rev w16,src
                    *w.p++=0xb9000030; // str w16,[x1]
                }
            }
            *w.p++=0x11000631; // add w17,w17,#1
            *w.p++=0x71007e3f; // cmp w17,#31
            Word back=Word(loop-w.p)&0x7ffff;
            *w.p++=0x54000003|(back<<5);
            *stop=0x35000010|(Word(w.p-stop)<<5);
            Word *empty=w.p++;
            w.flush();
            *empty=0x34000011|(Word(w.p-empty)<<5);
            w.copy(0,17);
            *w.p++=ret;
        }
        if (guarded) {
            for (unsigned i=0;i<n_exits;i++) *exits[i]|=Word(w.p-exits[i])<<5;
            w.constant(0,0);
            *w.p++=ret;
        }
        return page.seal(w.p);
    }
    uint64_t matched=0;
    template<class Decoded>
    bool ready(const Decoded *di,unsigned size,bool raster=false,uint64_t id=0) {
        if (!size || page.failed) return false;
        if (n) {
            if (branch ? size!=n : size<=n) return miss();
            if (id && id==matched) { misses=0; return true; }
            for (unsigned i=0;i<n;i++) if (ops[i]!=di[i].opcode) return miss();
            matched=id;
            misses=0;
            return true;
        }
        if (++hits<32) return false;
        cost=Cost{};
        matched=0; hits=loads=store_width=0; branch=conditional=false; writes_carry=false; guarded=raster || arithmetic_entry(di[0].opcode);
        bool base_valid=true;
        Word touched=0;
        for (unsigned i=0;i<size && i<=limit;i++) {
            Word op=ops[i]=di[i].opcode, k=op>>26, xo=op&2047;
            // Leave pixel writes to the interpreter.
            if (raster && store_size(op)) break;
            if (guarded && (k==34 || k==40 || k==42)) break;
            // Consume only a direct self-edge or BDNZ to this prefix.
            if (raster && i+1==size && op!=(0x48000000u|((0u-4*i)&0x03fffffc)) &&
                op!=(0x42000000u|((0u-4*i)&0xfffc))) break;
            if (i && (k==18 || k==16) && i+1==size) {
                branch=true; conditional=k==16; n++; break;
            }
            if (store_width || i==(raster?limit:12u) || i+1==size) break;
            if (__builtin_popcount(touched|operands(op))>12) break;
            if (raster) {
                // Track outputs across instructions. LWZU writes both
                // fields. Raster blocks never stage pixel stores.
                bool ra=rotate(op) || (unary_integer(op) && xo!=208) || k==24 || k==25 ||
                    (k==31 && (xo==888 || xo==632 || xo==56 || xo==48 || xo==1072));
                touched|=k==33?operands(op):Word(1)<<((op>>(ra?16:21))&31);
            } else touched|=operands(op);
            if (store_size(op) && (guarded || byte_load(ops[0]))) {
                if ((op&64) && !(op&0x1f0000)) break;
                store_width=store_size(op);
                guarded=true;
                ++n;
            } else if (guarded && (k==33 || byte_load(op))) {
                unsigned a=(op>>16)&31;
                if (k==33 && (!a || a==((op>>21)&31))) break;
                ++loads;
                ++n;
            } else if (load_op(op)) {
                if (i && (!base_valid || loads!=i || k!=32 || ops[0]>>26!=32 ||
                    ((op^ops[0])&0x1f0000) ||
                    int16_t(op)!=int16_t(ops[0])+int(4*i))) break;
                unsigned a=(op>>16)&31;
                if (a && a==((op>>21)&31)) base_valid=false;
                ++loads;
                ++n;
            } else if (raster && k==31 && xo==20) {
                writes_carry=true;
                ++n;
            } else if (rotate(op) || unary_integer(op) || k==14 || k==15 || k==24 || k==25 ||
                (k==31 && (xo==532 || xo==470 || xo==888 || xo==80 || xo==632 || xo==56 || xo==48 || xo==1072))) n++;
            else break;
        }
        if ((guarded && !store_width && (!loads || n<(raster?3u:5u))) || n<2 || (indexed(ops[0]) && n<3)) { n=0; return false; }
        return compile(raster);
    }
    void execute(Word *file, const uint8_t *data) const {
        reinterpret_cast<void(*)(Word*,const void*)>(page.code)(file,data);
    }
    Word run(Word pc,Word *file,Word &link,const uint8_t *host,Word base,Word size,
             bool &ok,const uint8_t **validated=nullptr, Store *pending=nullptr,
             Word *counter=nullptr,Word cr=0,Word *carry=nullptr) {
        ok=false;
        if ((writes_carry && !carry) || (conditional && !counter)) return pc;
        const uint8_t *data=nullptr;
        Word op=ops[0];
        if (!guarded && load_op(op)) {
            unsigned a=(op>>16)&31;
            Word addr=(a?file[a]:0)+(indexed(op)?file[(op>>11)&31]:Word(int16_t(op)));
            data=ram_word(host,base,size,addr&~Word(3));
            if (!data || (op>>26!=34 && !byte_load(op) && (addr&(half_load(op)?1:3)))) return pc;
            if (loads>1) {
                Word last=addr+4*(loads-1);
                if (last<addr || !ram_word(host,base,size,last)) return pc;
            }
            data+=addr&3;
        }
        if (validated) *validated=data;
        if (guarded) {
            // Aligned base and length make the final aligned word safe.
            if (!host || (base&3) || (size&3) || size<=4096 || base>~Word(0)-(size-1))
                return pc;
            if (store_width && !pending) return pc;
            Span span{host,base,size-1,{},0};
            if (!reinterpret_cast<Word(*)(Word*,const void*,Span*)>(page.code)(file,data,&span))
                return pc;
            if (writes_carry) *carry=span.carry;
            if (store_width) *pending=span.pending;
        } else execute(file,data);
        ok=true;
        if (!branch) return pc+4*n;
        Word br=ops[n-1], disp=br&0x03fffffc;
        if (conditional) return branch_target(pc+4*(n-1),br,*counter,cr,link);
        if (disp&0x02000000) disp|=0xfc000000;
        if (br&1) link=pc+4*n;
        return ((br&2)?0:pc+4*(n-1))+disp;
    }
};

// A two- or three-block PowerPC cycle. Only relocate straight-line native bodies
// produced for pure GPR operations and validated, invariant RAM reads.
// All bodies flush guest registers before the next interrupt check.
struct PPair {
    Page page;
    uint64_t first=0,second=0,third=0;
    static constexpr unsigned laps=8;
    unsigned saved[3*laps+1]={};
    static bool edge(const PBlock &b,Word from,Word to) {
        if (!b.n || !b.branch || b.guarded || b.store_width || b.conditional ||
            !b.body_words || b.page.failed || !b.matched) return false;
        Word op=b.ops[b.n-1];
        if ((op&0xfc000003)!=0x48000000) return false;
        Word d=op&0x03fffffc;
        return from+4*(b.n-1)+(d&0x02000000?d|0xfc000000:d)==to;
    }
    bool ready(const PBlock &a,const PBlock &b,Word pc,Word target,
               const PBlock *c=nullptr,Word last=0) {
        if (page.failed || !edge(a,pc,target) || !edge(b,target,c?last:pc) ||
            (c && !edge(*c,last,pc)) ||
            ((a.modified|b.modified|(c?c->modified:0)) &
             (a.inputs|b.inputs|(c?c->inputs:0)))) return false;
        if (first==a.matched && second==b.matched && third==(c?c->matched:0)) return true;
        const PBlock *parts[]={&a,&b,c};
        unsigned width=c?3:2, words=a.body_words+b.body_words+(c?c->body_words:0);
        // A collision falls back. Do not toggle page permissions in hot loops.
        if (first || words>100) return false;
        Word *p=page.begin(4+laps*(5*width+words));
        if (!p) return false;
        *p++=landing;
        Word *stops[3*laps];
        for (unsigned i=0;i<width*laps;i++) {
            const PBlock &part=*parts[i%width];
            *p++=mov16(15,i);
            *p++=0xf9400050; // ldr x16,[x2]
            *p++=0x88dffe10; // ldar w16,[x16]
            stops[i]=p++;
            *p++=0xf9400441+((i%width)<<10); // ldr x1,[x2,#8, #16 or #24]
            // Both bodies flush dirty state before the interrupt poll.
            // Only non-recycling allocations preserve register identity.
            const auto &prev=*parts[(i+width-1)%width];
            saved[i+1]=saved[i];
            for (unsigned j=1;j<=part.body_words;j++) {
                bool skip=false;
                if (i) for (unsigned r=0;r<part.retained_count && r<prev.retained_count;r++)
                    if (part.reload_at[r]==j && part.retained[r]==prev.retained[r]) skip=true;
                if (skip) ++saved[i+1];
                else *p++=part.page.code[j];
            }
        }
        *p++=mov16(15,width*laps);
        for (unsigned i=0;i<width*laps;i++)
            *stops[i]=0x35000010|(Word(p-stops[i])<<5);
        *p++=0x2a0f03e0; // mov w0,w15
        *p++=ret;
        if (!page.seal(p)) return false;
        first=a.matched; second=b.matched; third=c?c->matched:0;
        return true;
    }
    Word run(Word *file,const Word *flags,const uint8_t *a,const uint8_t *b,const uint8_t *c=nullptr) const {
        const void *args[]={flags,a,b,c};
        return reinterpret_cast<Word(*)(Word*,const void*,const void**)>(page.code)(file,nullptr,args);
    }
};

// Short, straight-line PowerPC transfers. X0 points to the GPRs, X1 to
// raw FPR bits, and X2 to checked host pointers and guest addresses.
// No guest pointer is embedded in a published translation.
struct TransferBlock {
    static constexpr unsigned limit=16;
    struct Ref { uint8_t *ptr; Word addr; };
    static_assert(sizeof(Ref)==16,"AArch64 transfer layout");
    struct Access { unsigned ra,rb,bytes; Word disp; bool indexed,store; };
    struct Args {
        Ref *cached;
        Ref refs[limit];
        // Verification maps stores and reads on the same page to one copy.
        uint8_t *original[limit];
    };
    // Stack prefixes normally use only SP and TOC. Cache checked
    // references, never contents or permission to write decoded pages.
    struct FrameMap {
        Ref refs[limit];
        uint8_t *host=nullptr;
        Word base,size,sp,toc;
        unsigned stores;
    } map;
    bool frame_only=false;
    Word ops[limit]={};
    Access access[limit]={};
    Page page;
    unsigned n=0,hits=0,misses=0,fp_count=0,loads=0;
    bool prologue=false, epilogue=false, multiple=false, packing=false;
    static bool combine(Word op) {
        return PBlock::rotate(op) || (op>>26==31 && (op&2047)==888);
    }
    static bool mfcr(Word op) { return (op&0xfc1fffff)==0x7c000026; }
    static bool fp(Word op) {
        unsigned k=op>>26;
        if (k==31) {
            unsigned xo=op&2047;
            return xo==1198 || xo==1262 || xo==1454 || xo==1518;
        }
        return k==50 || k==51 || k==54 || k==55;
    }
    Word frame=0;
    bool add_carry=false;
    static bool frame_entry(Word op,Word next) {
        return (op==0x60000000 && next>>16==0x8001) ||
            (op>>16==0x8001 && (next>>16==0x3021 || next>>16==0x3821));
    }
    static bool entry(Word op,Word next) {
        return frame_entry(op,next) || op==0x7c0802a6 || fp(op) ||
            ((op>>26==32 || op>>26==33) && fp(next));
    }
    template<class D> bool restore_frame(const D *di,unsigned size) {
        // [nop] lwz r0,disp(r1); addi[c] r1,r1,frame; mtlr r0;
        // lmw rN,disp(r1). Leave the return branch to the interpreter.
        unsigned j=di[0].opcode==0x60000000;
        if (size<j+5) return false;
        Word link=di[j].opcode, add=di[j+1].opcode, load=di[j+3].opcode;
        unsigned d=(load>>21)&31;
        if (link>>16!=0x8001 || (add>>16!=0x3021 && add>>16!=0x3821) ||
            di[j+2].opcode!=0x7c0803a6 || load>>26!=46 || ((load>>16)&31)!=1 ||
            d<2 || d>28 || int16_t(add)<=0 || (add&3)) return false;
        frame=add&65535;
        add_carry=add>>16==0x3021;
        n=j+4;
        for (unsigned i=0;i<n;i++) {
            ops[i]=di[i].opcode;
            access[i]={};
        }
        access[j]={1,0,4,Word(int16_t(link)),false,false};
        access[j+3]={1,0,4*(32-d),frame+Word(int16_t(load)),false,false};
        loads=2;
        multiple=true;
        return compile();
    }
    bool decode(Word op,Word &dirty) {
        unsigned k=op>>26,d=(op>>21)&31,a=(op>>16)&31,b=(op>>11)&31;
        bool floating=fp(op),idx=k==31;
        if (prologue) {
            if (!n || (n==1 && mfcr(op))) {
                access[n]={};
                dirty|=Word(1)<<d;
                return true;
            }
            if (k==47 && !multiple && a==1 && !(dirty&2)) {
                access[n]={1,0,4*(32-d),Word(int16_t(op)),false,true};
                multiple=true;
                return true;
            }
            if (op>>16==0x9421 && !(dirty&2)) { // stwu r1,disp(r1)
                access[n]={1,0,4,Word(int16_t(op)),false,true};
                dirty|=2;
                return true;
            }
        }
        if (!prologue && combine(op)) {
            packing=true;
            access[n]={};
            dirty|=Word(1)<<a;
            return true;
        }
        if (!floating && k!=32 && k!=33 && k!=34 && k!=36) return false;
        bool update=idx?(op&64):(k&1);
        bool store=idx?(op&256):(k==36 || k==54 || k==55);
        if (update && (!a || (!floating && a==d))) return false;
        // Preflight addresses must depend only on the original inputs.
        if ((a && (dirty&(Word(1)<<a))) || (idx && (dirty&(Word(1)<<b)))) return false;
        access[n]={a,b,floating?8u:k==34?1u:4u,Word(int16_t(op)),idx,store};
        if (update) dirty|=Word(1)<<a;
        if (!store && !floating) dirty|=Word(1)<<d;
        fp_count+=floating;
        loads+=!store;
        return true;
    }
    bool compile() {
        Word *start=page.begin(320);
        if (!start) return false;
        Writer w(start);
        for (unsigned i=0;i<n;i++) {
            Word op=ops[i], d=(op>>21)&31;
            const Access &r=access[i];
            if (combine(op)) {
                unsigned a=(op>>16)&31, b=(op>>11)&31;
                *w.p++=0xb9400005|(d<<10); // source
                if (op>>26==31) {
                    *w.p++=0xb9400006|(b<<10);
                    *w.p++=0x2a0600a5; // orr w5,w5,w6
                } else {
                    unsigned mb=(op>>6)&31, me=(op>>1)&31;
                    Word hi=~Word(0)>>mb, lo=~Word(0)<<(31-me);
                    w.constant(6,mb<=me?hi&lo:hi|lo);
                    *w.p++=0x138500a5|(((32-b)&31)<<10); // ror w5,w5,#shift
                    *w.p++=0x0a0600a5;
                    if (op>>26==20) {
                        *w.p++=0xb9400007|(a<<10);
                        *w.p++=0x0a2600e7; // bic w7,w7,w6
                        *w.p++=0x2a0700a5;
                    }
                }
                w.save(5,a);
                continue;
            }
            if (!r.bytes) {
                if (epilogue) continue; // SP and LR commit after both loads
                w.save(i?4:3,d); // incoming CR and LR precede all memory ops
                continue;
            }
            *w.p++=0xf9400043|(i<<11); // ldr x3,[x2,#16*i]
            if (op>>26==47 || op>>26==46) {
                // One lane per guest word. The preflight covers the
                // entire span. Never read or write past the last GPR.
                unsigned reg=d;
                for (;reg+4<=32;reg+=4) {
                    Word file=reg<<14, ram=((reg-d)<<14)|(3<<5);
                    *w.p++=0x3cc00000|(r.store?file:ram); // ldur q0
                    *w.p++=0x6e200800;                     // rev32 v0.16b
                    *w.p++=0x3c800000|(r.store?ram:file); // stur q0
                }
                for (;reg<32;reg++) {
                    Word file=reg<<10, ram=((reg-d)<<10)|(3<<5);
                    *w.p++=0xb9400004|(r.store?file:ram);
                    *w.p++=0x5ac00884;
                    *w.p++=0xb9000004|(r.store?ram:file);
                }
                continue;
            }
            bool wide=r.bytes==8;
            Word src=(wide?0xf9400024:0xb9400004)|(d<<10);
            Word mem=wide?0xf9400064:r.bytes==1?0x39400064:0xb9400064;
            *w.p++=r.store?src:mem;
            if (r.bytes!=1) *w.p++=wide?0xdac00c84:0x5ac00884;
            *w.p++=(r.store?mem:src)&~0x400000u; // corresponding STR
            if (r.indexed?(op&64):((op>>26)&1)) {
                *w.p++=0xb9400844|(i<<12);
                w.save(4,r.ra);
            }
        }
        *w.p++=ret;
        return page.seal(w.p);
    }
    uint64_t matched=0;
    template<class D> bool ready(const D *di,unsigned size,uint64_t id=0) {
        if (page.failed || size<3) return false;
        if (n) {
            if (id && id==matched && size>n) { misses=0; return true; }
            bool same=size>n;
            for (unsigned i=0;same && i<n;i++) same=di[i].opcode==ops[i];
            if (!same) {
                if (++misses>=8192) n=hits=misses=0;
                return false;
            }
            matched=id;
            misses=0;
            return true;
        }
        if (++hits<32) return false;
        matched=0;
        hits=fp_count=loads=0;
        prologue=di[0].opcode==0x7c0802a6;
        epilogue=frame_entry(di[0].opcode,di[1].opcode);
        map.host=nullptr;
        frame_only=epilogue || prologue;
        if (epilogue) return restore_frame(di,size);
        multiple=packing=false;
        Word dirty=0;
        while (n<limit && n+1<size && decode(di[n].opcode,dirty)) {
            const Access &r=access[n];
            if (r.indexed || r.ra>2) frame_only=false;
            ops[n]=di[n].opcode;
            ++n;
        }
        if (n<2 || (!fp_count && !prologue)) { n=0;return false; }
        return compile();
    }
    bool prepare(Args &args,const Word *regs,uint8_t *host,Word base,Word size,
                 const Word *decoded,bool checking) {
        if (!host || !decoded || (base&4095) || (size&4095) || size<=4096 ||
            base>~Word(0)-(size-1)) return false;
        args.cached=nullptr;
        if (frame_only && map.host==host && map.base==base && map.size==size &&
            map.sp==regs[1] && map.toc==regs[2]) {
            for (unsigned mask=map.stores;mask;mask&=mask-1) {
                Word addr=map.refs[__builtin_ctz(mask)].addr;
                if (decoded[addr>>17]&(Word(1)<<((addr>>12)&31))) return false;
            }
            if (!checking) { args.cached=map.refs; return true; }
            memcpy(args.refs,map.refs,n*sizeof(Ref));
        } else {
            if (!validate(args,regs,host,base,size,decoded)) return false;
        }
        if (checking) mirror_stores(args);
        return true;
    }
    bool validate(Args &args,const Word *regs,uint8_t *host,Word base,Word size,
                  const Word *decoded) {
        unsigned stores=0;
        for (unsigned i=0;i<n;i++) {
            const Access &r=access[i];
            if (!r.bytes) { args.refs[i]={}; continue; }
            Word addr=(r.ra?regs[r.ra]:0)+(r.indexed?regs[r.rb]:r.disp);
            Word off=addr-base;
            unsigned align=(ops[i]>>26==47 || ops[i]>>26==46)?4:r.bytes;
            if (off<4096 || off>=size || (off&(align-1)) ||
                (off&4095)>4096-r.bytes) return false;
            if (r.store && (decoded[addr>>17]&(Word(1)<<((addr>>12)&31)))) return false;
            if (r.store) stores|=1u<<i;
            args.refs[i]={host+off,addr};
        }
        if (frame_only) {
            memcpy(map.refs,args.refs,n*sizeof(Ref));
            map.base=base; map.size=size; map.sp=regs[1]; map.toc=regs[2];
            map.host=host; map.stores=stores;
        }
        return true;
    }
    void mirror_stores(Args &args) const {
        static thread_local uint8_t mirror[limit][4096];
        for (unsigned i=0;i<n;i++) args.original[i]=args.refs[i].ptr;
        for (unsigned i=0;i<n;i++) {
            Ref &r=args.refs[i];
            if (!access[i].store || r.ptr!=args.original[i]) continue;
            memcpy(mirror[i],r.ptr-(r.addr&4095),4096);
            for (unsigned j=0;j<n;j++)
                if ((args.refs[j].addr>>12)==(r.addr>>12))
                    args.refs[j].ptr=mirror[i]+(args.refs[j].addr&4095);
        }
    }
    void execute(Word *file,void *fpr,Args &args,Word link=0,Word cr=0) const {
        reinterpret_cast<void(*)(Word*,void*,Ref*,Word,Word)>(page.code)(file,fpr,args.cached?args.cached:args.refs,link,cr);
        if (epilogue) file[1]+=frame;
    }
    bool matches(const Args &args) const {
        for (unsigned i=0;i<n;i++)
            if (access[i].store && memcmp(args.original[i],args.refs[i].ptr,access[i].bytes))
                return false;
        return true;
    }
};
