#ifndef MACEMU_NATIVE_RETURN_H
#define MACEMU_NATIVE_RETURN_H
#include <stdint.h>

// Only the observed Old World transition. Other ROMs, nested handlers
// and legitimate changes to interrupt state must remain untouched.
inline bool stale_native_return(uint32_t layout, uint32_t before, uint32_t after,
                                bool in_68k, uint32_t nesting) {
    return layout == 0x4188e20d && before == 6 && after == 0xff800007 &&
           in_68k && nesting == 0;
}

// Only called for a confirmed stale native return. The observed Old
// World ROM selects a different register save area on each mode switch.
// A subsequent native interrupt must not write into the 68K save area.
inline bool stale_native_area(uint32_t base, uint32_t saved, uint32_t current,
                              uint32_t m68k) {
    return saved == base + 0x1400 && m68k == base + 0x1100 && current == m68k;
}

// In this Old World save frame, r25 carries the emulated 68K SR high
// byte. Restrict recovery to the level-one mask left by the aborted IRQ.
inline bool stale_native_level(uint32_t before, uint32_t after) {
    return before == 0x820 && after == 0x821;
}
// A nested level-one interrupt may change only the interrupt mask.
// Preserve the emulator flags above the 68K status byte.
inline uint32_t nested_irq_level(uint32_t saved) {
    return (saved & ~7u) | 1u;
}
// Both copies must have moved together from the alternate IRQ stack
// into guest RAM. The caller also verifies ROM, mode, area and level.
inline bool stale_irq_stack(uint32_t top, uint32_t saved, uint32_t saved_r1,
                            uint32_t current, uint32_t current_r1,
                            uint32_t base, uint32_t size) {
    return saved == top && saved_r1 == top && current != top &&
           current == current_r1 && !(current & 1) &&
           current >= base && current-base >= 4096 && current-base < size;
}
#endif
