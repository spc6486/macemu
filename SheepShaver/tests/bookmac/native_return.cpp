#include "../../src/kpx_cpu/native_return.h"
#include <cassert>
#include <cstdio>
int main() {
    assert(stale_native_return(0x4188e20d,6,0xff800007,true,0));
    assert(!stale_native_return(0x4188e20d,6,6,true,0));
    assert(!stale_native_return(0x4188e20d,7,0xff800007,true,0));
    assert(!stale_native_return(0x4188e20d,6,0xff800007,false,0));
    assert(!stale_native_return(0x4188e20d,6,0xff800007,true,1));
    assert(!stale_native_return(0,6,0xff800007,true,0));
    puts("PASS guarded native interrupt return");
}
