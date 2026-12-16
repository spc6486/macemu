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
#endif
