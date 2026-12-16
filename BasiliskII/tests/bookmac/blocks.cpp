#include "../../src/include/arm64_leaf.h"
#ifdef MACEMU_ARM64_LEAF
#include <cassert>
#include <random>
#include <cstdio>
using namespace a64leaf;
int main() {
    std::mt19937 rand(755);
    Word f[16]={}, nz;
    for (unsigned cond: {0x66f8,0x6706}) {
        MBlock b;
        unsigned ops[]={0xe19a,0x1404,cond};
        auto fetch=[&](unsigned i){return ops[i];};
        for (int i=1;i<32;i++) assert(!b.ready(fetch));
        assert(b.ready(fetch));
        for (int i=0;i<100000;i++) {
            Word x=f[2]=rand(), y=f[4]=rand();
            Word delta=b.run(f,nullptr,nz);
            assert(f[2]==((x<<8)|(y&255)));
            assert(nz==Word(int8_t(y)));
            assert(delta==6+((cond==0x66f8?!!nz:!nz)?int8_t(cond):0));
        }
        ops[1]=0x4e75;
        assert(!b.ready(fetch));
    }
    alignas(4) uint8_t ram[4100]={};
    ram[4096]=0x80; ram[4099]=1;
    for (Word offset: {0u,4092u,4097u,4100u,0xfffffffcu})
        assert(!ram_word(ram,0,sizeof ram,offset));
    auto addr=ram_word(ram,0x10000,sizeof ram,0x11000);
    assert(addr==ram+4096);
    MBlock load;
    unsigned seq[]={0x2011,0x2200,0x4841,0x4a81,0x6604};
    for (int i=0;i<32;i++) load.ready([&](unsigned j){return seq[j];});
    assert(load.base==9 && load.run(f,addr,nz)==14);
    assert(f[0]==0x80000001 && f[1]==0x18000 && nz==f[1]);
    struct Insn { Word opcode; };
    Insn code[]={{0x80640000},{0x3883ffff},{0x7ca41a14},{0x7cc521d6},{0x4bfffff1}};
    PBlock p;
    bool ok;
    Word g[32]={}, lr=0;
    for (int i=0;i<32;i++) p.ready(code,5);
    assert(p.n==5 && p.branch);
    g[4]=0x11001;
    p.run(400,g,lr,ram,0x10000,sizeof ram,ok);
    assert(!ok && lr==0 && g[3]==0);
    for (int i=0;i<100000;i++) {
        Word x=rand();
        for (int j=0;j<4;j++) ram[4096+j]=x>>(24-8*j);
        g[4]=0x11000;
        assert(p.run(400,g,lr,ram,0x10000,sizeof ram,ok)==400);
        assert(ok && lr==420 && g[3]==x && g[4]==x-1 &&
            g[5]==x+x-1 && g[6]==g[5]*g[4]);
    }
    code[0].opcode++;
    assert(!p.ready(code,5));
    Insn batch[]={{0x80640000},{0x80a40004},{0x48000008}};
    PBlock multi;
    for (int i=0;i<32;i++) multi.ready(batch,3);
    assert(multi.loads==2 && multi.branch);
    g[4]=0x11000;
    g[3]=42;
    multi.run(100,g,lr,ram,0x10000,sizeof ram,ok);
    assert(!ok && g[3]==42);
    alignas(4) uint8_t pair[4104]={};
    pair[4099]=7; pair[4100]=9;
    assert(multi.run(100,g,lr,pair,0x10000,sizeof pair,ok)==116);
    assert(ok && g[3]==7 && g[5]==0x09000000);
    batch[0].opcode=0x80840000; // overwrites the base
    PBlock hazard;
    for (int i=0;i<64;i++) assert(!hazard.ready(batch,3));
    puts("68K and PPC block tests passed");
}
#endif
