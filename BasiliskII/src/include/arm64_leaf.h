// Experimental Linux AArch64 leaf translator. No guest addresses in native code.
#ifndef MACEMU_ARM64_LEAF_H
#define MACEMU_ARM64_LEAF_H
#if defined(__linux__) && defined(__aarch64__) && defined(__AARCH64EL__) && !defined(USE_JIT) && !defined(BOOKMAC_TIMING_RELEASE)
#define MACEMU_ARM64_LEAF 1
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
namespace a64leaf {
using Word = uint32_t;

// One emitter per interpreter thread. Leaf functions never call out or re-enter.
// A page is never both executable and writable. Publication failure is sticky.
struct Page {
    Word *code = nullptr;
    size_t bytes = 0;
    bool failed = false;
    Page() = default;
    Page(const Page &) = delete;
    Page &operator=(const Page &) = delete;
    ~Page() { if (code) munmap(code, bytes); }
    Word *begin(size_t words) {
        if (failed) return nullptr;
        failed = true;
        if (!code) {
            long n = sysconf(_SC_PAGESIZE);
            if (n <= 0 || words > size_t(n)/4) return nullptr;
            bytes = n;
            void *mem = mmap(nullptr, bytes, PROT_READ|PROT_WRITE,
                             MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
            if (mem == MAP_FAILED) return nullptr;
            code = static_cast<Word *>(mem);
        } else if (words > bytes/4 || mprotect(code, bytes, PROT_READ|PROT_WRITE)) {
            return nullptr;
        }
        return code;
    }
    bool seal(Word *end) {
        __builtin___clear_cache(reinterpret_cast<char *>(code), reinterpret_cast<char *>(end));
        if (mprotect(code, bytes, PROT_READ|PROT_EXEC)) return false;
        failed = false;
        return true;
    }
};
constexpr Word landing = 0xd503245f, ret = 0xd65f03c0; // BTI c, RET
inline Word mov16(unsigned rd, Word value, bool high = false) {
    return (high ? 0x72a00000u : 0x52800000u) | ((value & 65535) << 5) | rd;
}
enum Mode { Off, Native, Verify, Adaptive, Transfers, Combined };
inline Mode mode() {
    const char *s = getenv("MACEMU_ARM64_LEAF");
    if (s && !strcmp(s, "combined")) return Combined;
    if (s && !strcmp(s, "transfers")) return Transfers;
    if (s && !strcmp(s, "adaptive")) return Adaptive;
    if (s && !strcmp(s, "verify")) return Verify;
    return s && !strcmp(s, "1") ? Native : Off;
}

// Multi-block execution is independently opt-in. No successor pointer is
// retained across dispatches. Each edge revalidates its destination.
inline bool multi_enabled() {
    static const bool on=[] {
        const char *s=getenv("MACEMU_MULTI_BLOCK");
        return s && !strcmp(s,"1");
    }();
    return on;
}

// The single control decodes identical candidates without following edges.
inline bool multi_candidates() {
    static const bool enabled=[] {
        const char *s=getenv("MACEMU_MULTI_BLOCK");
        return s && (!strcmp(s,"1") || !strcmp(s,"single"));
    }();
    return enabled;
}

// Prefix consists solely of non-recording register and immediate integer operations.
// Cache keys include all native inputs except for the register file.
struct PPC {
    static constexpr unsigned limit = 8;
    struct Slot {
        Page page;
        Word ops[limit];
        unsigned length = 0, hits = 0;
        bool compile() {
            Word *p = page.begin(2 + limit*6);
            if (!p) return false;
            *p++ = landing;
            for (unsigned i=0; i<length; ++i) {
                Word op=ops[i], kind=op>>26, d=(op>>21)&31, a=(op>>16)&31;
                if (kind==31) {
                    unsigned xo=op&2047, b=(op>>11)&31;
                    bool arithmetic=xo==532 || xo==80;
                    *p++ = 0xb9400001u | ((arithmetic?a:d)<<10);
                    *p++ = 0xb9400002u | (b<<10);
                    *p++ = binary(xo);
                    *p++ = 0xb9000001u | ((arithmetic?d:a)<<10);
                    continue;
                }
                if (kind==21) { // RLWINM, MSB-first mask may wrap
                    unsigned sh=(op>>11)&31, mb=(op>>6)&31, me=(op>>1)&31;
                    Word left=~Word(0)>>mb, right=~Word(0)<<(31-me);
                    Word mask=mb<=me ? left&right : left|right;
                    *p++ = 0xb9400001u | (d<<10);
                    *p++ = 0x13810021u | (((32-sh)&31)<<10); // ROR
                    *p++ = mov16(2,mask);
                    *p++ = mov16(2,mask>>16,true);
                    *p++ = 0x0a020021u;
                    *p++ = 0xb9000001u | (a<<10);
                    continue;
                }
                bool add = kind==14 || kind==15;
                Word src=add?a:d, dst=add?d:a;
                Word imm = op & 65535;
                if (kind&1) imm <<= 16;
                else if (add && (imm&32768)) imm |= 0xffff0000u;
                *p++ = add && !src ? mov16(1,0) : 0xb9400001u | (src<<10); // LDR W1,[X0,#4*src]
                *p++ = mov16(2,imm);
                if (imm>>16) *p++ = mov16(2,imm>>16,true);
                *p++ = add ? 0x0b020021u : kind<26 ? 0x2a020021u : 0x4a020021u;
                *p++ = 0xb9000001u | (dst<<10);
            }
            *p++ = ret;
            return page.seal(p);
        }
    } slots[256];
    // Match all eleven low bits, excluding record and overflow variants.
    static Word binary(unsigned xo) {
        switch (xo) {
        case 266<<1: return 0x0b020021u; // add
        case 40<<1:  return 0x4b010041u; // subf (B - A)
        case 444<<1: return 0x2a020021u; // or
        case 316<<1: return 0x4a020021u; // xor
        case 28<<1:  return 0x0a020021u; // and
        case 60<<1:  return 0x0a220021u; // andc
        default: return 0;
        }
    }
    static bool extended(Word op) { return op>>26==31 || op>>26==21; }
    static bool supported(Word op) {
        unsigned k=op>>26;
        return (k==31 && binary(op&2047)) || (k==21 && !(op&1)) || k==14 || k==15 || (k>=24 && k<=27);
    }
    template<class Decoded>
    unsigned run(Word pc, const Decoded *di, unsigned size, Word *regs) {
        if (!size || !supported(di[0].opcode)) return 0;
        Slot &s=slots[((pc>>2)^(pc>>10))&255];
        if (s.page.failed) return 0;
        unsigned n=0;
        bool same=true;
        while (n<size && n<limit && supported(di[n].opcode)) {
            Word op=di[n].opcode;
            if (n>=s.length || s.ops[n]!=op) same=false;
            s.ops[n++]=op;
        }
        if (!same || s.length!=n) { s.length=n; s.hits=0; }
        if (s.hits<32 && (++s.hits<32 || !s.compile())) return 0;
        reinterpret_cast<void(*)(Word *)>(s.page.code)(regs);
        return n;
    }
};

// One lazy page of opcode-specific register leaves. Always fetch the guest word
// first. Rewritten guest code therefore selects a different operation immediately.
#include "arm64_block.inc"
struct M68K {
    Page page;
    static int index(Word op) {
        if ((op&0xf100)==0x7000) return op&255; // MOVEQ
        switch (op&0xf1f8) {
        case 0xb180: return 259; // EOR.L
        case 0xc080: return 260; // AND.L
        case 0x8080: return 261; // OR.L
        case 0x2000: return 262; // MOVE.L Dm,Dn
        }
        switch (op&0xfff8) {
        case 0x4280: return 263; // CLR.L
        case 0x4840: return 256; // SWAP
        case 0x4680: return 257; // NOT.L Dn
        case 0x48c0: return 258; // EXT.L Dn
        default: return -1;
        }
    }
    bool compile() {
        Word *p=page.begin(264*3);
        if (!p) return false;
        for (unsigned i=0;i<264;i++) {
            *p++=landing;
            if (i<256) {
                *p++=i<128 ? mov16(0,i) : 0x12800000u | ((255-i)<<5); // MOVN
            } else {
                static const Word code[]={0x13804000,0x2a2003e0,0x13003c00,
                    0x4a010000,0x0a010000,0x2a010000,0x2a0103e0,0x52800000};
                *p++=code[i-256];
            }
            *p++=ret;
        }
        return page.seal(p);
    }
    static unsigned dst(Word op) {
        int i=index(op);
        return i<256 || (i>=260 && i<=262) ? (op>>9)&7 : op&7;
    }
    bool run(Word op, Word *reg, Word &value) {
        int i=index(op);
        if (i<0 || page.failed || (!page.code && !compile())) return false;
        unsigned src=i==259 ? (op>>9)&7 : op&7;
        value=reinterpret_cast<Word(*)(Word,Word)>(page.code+3*i)(reg[dst(op)],reg[src]);
        return true;
    }
};
}
#endif
#endif
