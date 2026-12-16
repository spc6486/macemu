#include "../../src/kpx_cpu/src/cpu/ppc/twi.hpp"
#include <cassert>
#include <cstdio>
int main() {
    assert(!twi_taken(0x0f030000,0));
    assert(twi_taken(0x0f030000,1));
    assert(twi_taken(0x0f030000,0xffffffff));
    for (unsigned i=0;i<65536;i++) {
        uint32_t x=uint32_t(int16_t(i));
        assert(twi_taken(4u<<21|i,x));
        assert(!twi_taken(27u<<21|i,x));
        assert(twi_taken(16u<<21|i,0)==(int16_t(i)>0));
        assert(twi_taken(2u<<21|i,0)==(i!=0));
    }
    puts("PASS PowerPC immediate trap predicates");
}
