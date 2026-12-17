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
    constexpr uint32_t base = 0x68ffe000, native = 0x68fff400, m68k = 0x68fff100;
    assert(stale_native_area(base,native,m68k,m68k));
    assert(!stale_native_area(base,native,native,m68k));
    assert(!stale_native_area(base,m68k,m68k,m68k));
    assert(!stale_native_area(base,native,m68k,0));
    assert(!stale_native_area(base,native,0,m68k));
    assert(!stale_native_area(base,native+4,m68k,m68k));
    assert(stale_native_level(0x820,0x821));
    assert(!stale_native_level(0x821,0x821));
    assert(!stale_native_level(0x820,0x822));
    assert(!stale_native_level(0x820,0x820));
    assert(!stale_native_level(0x020,0x021));
    assert(nested_irq_level(0x820)==0x821);
    assert(nested_irq_level(0x20)==0x21);
    assert(nested_irq_level(0xabc00020)==0xabc00021);
    constexpr uint32_t top=0x5050ffc0, stack=0x17c6f3de;
    assert(stale_irq_stack(top,top,top,stack,stack,0x10000000,0x8000000));
    assert(!stale_irq_stack(top,top,stack,stack,stack,0x10000000,0x8000000));
    assert(!stale_irq_stack(top,top,top,stack,stack+2,0x10000000,0x8000000));
    assert(!stale_irq_stack(top,top,top,stack,stack,0x10000000,0x1000000));
    assert(!stale_irq_stack(top,top,top,top,top,0x10000000,0x8000000));
    puts("PASS guarded native interrupt return");
}
