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
    puts("68K block tests passed");
}
#endif
