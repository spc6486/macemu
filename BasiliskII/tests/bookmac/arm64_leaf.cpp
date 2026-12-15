#include "../../src/include/arm64_leaf.h"
#ifdef MACEMU_ARM64_LEAF
#include <cassert>
#include <random>
#include <cstdio>
using namespace a64leaf;
struct Op { Word opcode; };
int main() {
    std::mt19937 random(755);
    PPC p;
    M68K m;
    unsigned checked=0;
    for (unsigned op=0; op<=65535; ++op) {
        Word regs[8], got=0;
        for (auto &r: regs) r=random();
        bool move=(op&0xf100)==0x7000;
        unsigned base=op&~7u;
        unsigned pair=op&0xf1f8;
        bool expected=pair==0x2000 || pair==0xb180 || pair==0xc080 || pair==0x8080 ||
                      base==0x4280 || move || base==0x4840 || base==0x4680 || base==0x48c0;
        assert(m.run(op,regs,got)==expected);
        if (!expected) continue;
        ++checked;
        Word x=regs[op&7];
        Word ref=move ? Word(int8_t(op)) : base==0x4840 ? (x<<16)|(x>>16) :
                 base==0x4680 ? ~x : Word(int16_t(x));
        Word y=regs[(op>>9)&7];
        if (pair==0x2000) ref=x;
        if (pair==0xb180) ref=x^y;
        if (pair==0xc080) ref=x&y;
        if (pair==0x8080) ref=x|y;
        if (base==0x4280) ref=0;
        assert(m.dst(op)==((move || pair==0x2000 || pair==0xc080 || pair==0x8080) ?
                           ((op>>9)&7) : op&7));
        assert(got==ref);
    }
    assert(checked==2336);
    const Word kinds[]={14,15,24,25,26,27,31,21};
    const unsigned xo[]={266,40,444,316,28,60};
    for (unsigned i=0;i<2048;++i) {
        bool accept=false;
        for (unsigned x:xo) accept |= i==2*x;
        assert(PPC::supported((31u<<26)|i)==accept);
        assert(PPC::supported((21u<<26)|i)==!(i&1));
    }
    for (int t=0;t<4096;++t) {
        Op ops[9]={};
        Word ref[32], file[32];
        for (int i=0;i<32;++i) ref[i]=file[i]=random();
        unsigned n=1+t%8;
        for (unsigned i=0;i<n;++i) {
            Word k=kinds[random()%8],a=random()%32,d=random()%32,v=random()&65535;
            if (k==31) {
                unsigned b=random()%32, x=xo[random()%6];
                v=(b<<11)|(x<<1);
                if (x==266) ref[d]=ref[a]+ref[b];
                if (x==40) ref[d]=ref[b]-ref[a];
                if (x==444) ref[a]=ref[d]|ref[b];
                if (x==316) ref[a]=ref[d]^ref[b];
                if (x==28) ref[a]=ref[d]&ref[b];
                if (x==60) ref[a]=ref[d]&~ref[b];
            }
            if (k==21) {
                v &= ~1u;
                unsigned sh=v>>11, first=(v>>6)&31, last=(v>>1)&31;
                Word mask=0;
                for (unsigned bit=first;;bit=(bit+1)%32) {
                    mask |= 0x80000000u>>bit;
                    if (bit==last) break;
                }
                ref[a]=((ref[d]<<sh)|(ref[d]>>((32-sh)%32)))&mask;
            }
            ops[i].opcode=(k<<26)|(d<<21)|(a<<16)|v;
            if (k==14) ref[d]=(a?ref[a]:0)+int16_t(v);
            if (k==15) ref[d]=(a?ref[a]:0)+(v<<16);
            if (k==24) ref[a]=ref[d]|v;
            if (k==25) ref[a]=ref[d]|(v<<16);
            if (k==26) ref[a]=ref[d]^v;
            if (k==27) ref[a]=ref[d]^(v<<16);
        }
        // Reuse a PC for new guest bytes. A stale translation would fail here.
        for (int i=0;i<31;++i) assert(!p.run(4096,ops,n+1,file));
        assert(p.run(4096,ops,n+1,file)==n);
        assert(!memcmp(ref,file,sizeof(file)));
    }
    m.page.failed=true;
    Word regs[8]={}, v;
    assert(!m.run(0x7000,regs,v));
    puts("PASS 65536 68K opcodes, 4096 rewritten PPC prefixes, fallback");
}
#else
int main() { return 77; }
#endif
