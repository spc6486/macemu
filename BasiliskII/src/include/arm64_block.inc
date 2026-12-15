// Included in a64leaf. Native ABI: X0 register file, X1 data, X2 NZ result.
// W3-W14 guest values, W15-W17 scratch. Never borrow platform register X18.
// The complete transfer must fit in aligned ordinary RAM. Exclude Mac low
// memory and addresses spanning the 32-bit limit. No I/O or stores.
inline const uint8_t *ram_word(const uint8_t *host, Word base, Word size, Word addr) {
    if (!host || addr<base || addr-base<4096 || (addr&3) ||
        size<4 || addr-base>size-4) return nullptr;
    return host+(addr-base);
}
struct Writer {
    Word *p;
    explicit Writer(Word *start):p(start) { *p++=landing; }
    void constant(unsigned r, Word v) {
        *p++=mov16(r,v);
        if (v>>16) *p++=mov16(r,v>>16,true);
    }
    void copy(unsigned d, unsigned s) { *p++=0x2a0003e0|(s<<16)|d; }
    void load(unsigned r,unsigned g) { *p++=0xb9400000|(g<<10)|r; }
    void save(unsigned r,unsigned g) { *p++=0xb9000000|(g<<10)|r; }
    unsigned owners[12]={}, used=0;
    Word dirty=0;
    unsigned reg(unsigned guest,bool read=true) {
        for (unsigned i=0;i<used;i++) if (owners[i]==guest) return i+3;
        // At most four operations with three operands each.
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
    void read_be(unsigned r) {
        *p++=0xb9400020|r;
        *p++=0x5ac00800|(r<<5)|r;
    }
    void finish(unsigned count, Word disp, unsigned cond) {
        *p++=0xb900004f; // str w15,[x2]
        *p++=0x710001ff; // cmp w15,#0
        constant(16,count+disp);
        constant(17,count);
        *p++=0x1a910200|(cond<<12); // csel w0,w16,w17,cond
        *p++=ret;
    }
};

struct MBlock {
    static constexpr unsigned limit=5;
    unsigned n=0, hits=0;
    uint16_t words[limit]={};
    Page page;
    int base=-1;
    static bool memory(unsigned op) {
        return (op&0xfff8)==0x4a90 || (op&0xf1f8)==0x2010;
    }
    static bool accepts(unsigned op) {
        return memory(op) || (op&0xf100)==0x7000 || (op&0xf1f8)==0x2000 ||
               (op&0xf1f8)==0x1000 || (op&0xfff8)==0x4840 ||
               (op&0xfff8)==0xe198 || (op&0xfff8)==0x4a80 ||
               (op&0xfff8)==0x4a40 || (op&0xfff8)==0x4a00;
    }
    bool compile() {
        Word *start=page.begin(80);
        if (!start) return false;
        Writer w(start);
        for (unsigned i=0;i<n-1;i++) {
            unsigned op=words[i], src=op&7, dest=(op>>9)&7;
            if (memory(op)) {
                w.read_be(15);
                if ((op>>12)==2) w.copy(w.output(dest),15);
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
        unsigned b=words[n-1];
        w.flush();
        w.finish(2*n,Word(int8_t(b)),(b>>8)==0x67?0:1);
        return page.seal(w.p);
    }
    // Recheck the exact guest bytes, including branch displacement. Never
    // recycle executable pages on collisions or churn on self-modifying code.
    template<class Fetch>
    bool ready(Fetch read) {
        if (n) {
            for (unsigned i=0;i<n;i++) if (read(i)!=words[i]) return false;
            return !page.failed;
        }
        if (++hits<32 || page.failed) return false;
        hits=0; base=-1;
        for (unsigned i=0;i<limit;i++) {
            unsigned op=words[i]=read(i);
            if (i && ((op&0xfe00)==0x6600) && (op&255) && !(op&1)) {
                // ROL sets carry. Only allow it before a flag-defining op.
                if ((words[i-1]&0xfff8)==0xe198) return false;
                n=i+1;
                return compile();
            }
            if (memory(op)) {
                if (base>=0) return false;
                base=8+(op&7);
            }
            if (!accepts(op)) break;
        }
        return false;
    }
    Word run(Word *file,const void *data,Word &nz) {
        return reinterpret_cast<Word(*)(Word*,const void*,Word*)>(page.code)(file,data,&nz);
    }
};
