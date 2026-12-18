// Exercise the same flag word shared by Execute68k and TriggerInterrupt.
#include "sysdeps.h"
#include "../kpx_cpu/src/cpu/spcflags.hpp"
#include <atomic>
#include <thread>
#include <cstdio>

int main() {
    alignas(128) basic_spcflags flags;
    constexpr unsigned rounds=500000;
    alignas(128) std::atomic<unsigned> start(0);
    alignas(128) std::atomic<unsigned> ready(0);
    unsigned lost=0, stale=0, missed=0;
    std::thread irq([&] {
        for (unsigned i=1;i<=rounds;++i) {
            while (start.load(std::memory_order_acquire)!=i) {}
            for (int k=0;k<12;k++) {
                flags.set(SPCFLAG_CPU_TRIGGER_INTERRUPT);
                std::atomic_signal_fence(std::memory_order_seq_cst);
            }
            ready.store(i,std::memory_order_release);
        }
    });
    for (unsigned i=1;i<=rounds;++i) {
        flags.init(i&1 ? SPCFLAG_CPU_EXEC_RETURN : 0);
        start.store(i,std::memory_order_release);
        for (unsigned j=0;j<(i%96);++j) asm volatile("nop");
        if (i&1) flags.clear(SPCFLAG_CPU_EXEC_RETURN);
        else flags.set(SPCFLAG_CPU_EXEC_RETURN);
        while (ready.load(std::memory_order_acquire)!=i) {}
        if (i&1) stale+=flags.test(SPCFLAG_CPU_EXEC_RETURN);
        else lost+=!flags.test(SPCFLAG_CPU_EXEC_RETURN);
        missed+=!flags.test(SPCFLAG_CPU_TRIGGER_INTERRUPT);
    }
    irq.join();
    printf("%u races: lost returns %u, stale returns %u, missed interrupts %u\n",
           rounds,lost,stale,missed);
    return lost || stale || missed;
}
