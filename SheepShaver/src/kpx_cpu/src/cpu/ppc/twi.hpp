#pragma once
#include <stdint.h>

// PowerPC trap word immediate. The immediate is sign extended before
// both signed and unsigned comparisons.
inline bool twi_taken(uint32_t op, uint32_t value) {
    uint32_t imm=uint32_t(int16_t(op)), mask=(op>>21)&31;
    return ((mask&16) && int32_t(value)<int32_t(imm)) ||
           ((mask&8) && int32_t(value)>int32_t(imm)) ||
           ((mask&4) && value==imm) ||
           ((mask&2) && value<imm) || ((mask&1) && value>imm);
}
