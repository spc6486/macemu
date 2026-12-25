#include "../../src/include/packed_display.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static unsigned presents;
static bool submit() { ++presents; return false; }
static bool clean() { ++presents; return true; }
static bool reset() { a64leaf::packed_display().cancel(); return true; }

int main() {
    struct Op { uint32_t opcode; };
    Op code[]={{0xdc050008},{0x34e7ffff},{0x7c634a14},{0x7ca52214},
               {0xdc1f0008},{0x7fff2214},{0x4082ff88}};
    uint32_t f[32]={};
    const uint32_t base=0x50000000, pitch=672, width=640, height=480;
    f[4]=pitch+32;
    f[5]=base+(height-2)*pitch+width-8+f[4];
    f[31]=f[5]+pitch;
    auto &slot=a64leaf::packed_display();
    auto arm=[&] { slot.arm(base,width,height,pitch,submit); };
    assert(!slot.finish(code,7,f));
    arm();
    for (Op &op:code) {
        op.opcode^=1;
        assert(!slot.finish(code,7,f));
        op.opcode^=1;
    }
    assert(!slot.finish(code,6,f));
    for (unsigned i: {4u,5u,7u,31u}) {
        ++f[i]; assert(!slot.finish(code,7,f)); --f[i];
    }
    assert(slot.finish(code,7,f) && presents==1);
    assert(!slot.finish(code,7,f));
    arm(); slot.cancel();
    assert(!slot.finish(code,7,f));
    arm(); slot.arm(base+8,width,height,pitch,submit);
    assert(!slot.finish(code,7,f));
    arm(); slot.arm(UINT32_MAX-63,width,height,pitch,submit);
    assert(!slot.present);
    slot.arm(base,width,1,pitch,submit);
    assert(!slot.present);
    slot.arm(base,width,height,320,submit);
    assert(!slot.present);
    slot.arm(base,0,height,pitch,submit);
    assert(!slot.present && presents==1);
    slot.arm(base,width,height,pitch,clean,false,true);
    assert(slot.finish(code,7,f) && slot.finish(code,7,f));
    assert(!slot.finish(code,7,f) && presents==3);
    slot.arm(base,width,height,pitch,submit,false,true);
    assert(slot.finish(code,7,f) && !slot.finish(code,7,f) && presents==4);
    slot.arm(base,width,height,pitch,reset,false,true);
    assert(slot.finish(code,7,f) && !slot.present);
    slot.arm(base,width,height,pitch,nullptr,true);
    assert(slot.finish(code,7,f) && slot.finish(code,7,f) && presents==4);
    slot.cancel();
    assert(!slot.finish(code,7,f));
    puts("PASS packed completion, code, bounds, tracking, bounded retries and reset");
}
