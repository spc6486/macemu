// A clean VBL may leave one presentation opportunity for the next
// completed packed blit. Owned by the emulation/SDL renderer thread.
#ifndef SHEEPSHAVER_PACKED_DISPLAY_H
#define SHEEPSHAVER_PACKED_DISPLAY_H
#include <stdint.h>
namespace a64leaf {
struct PackedDisplay {
    using Present = void (*)();
    Present present = nullptr;
    uint32_t top, bottom;

    void cancel() { present = nullptr; }
    void arm(uint32_t base, uint32_t width, uint32_t height, uint32_t pitch, Present submit) {
        cancel();
        if (!base || width < 8 || width > pitch || height < 2 ||
            pitch > (UINT32_MAX-base)/height) return;
        bottom = base+(height-1)*pitch+width-8;
        top = bottom-pitch;
        present = submit;
    }
    // The packed loop pipelines its last pair of STFDU stores into
    // this tail. Both output pointers have already advanced by r4.
    template<class Insn>
    bool finish(const Insn *di, unsigned n, const uint32_t *regs) {
        if (!present || n!=7 || regs[7] || regs[5]-regs[4]!=top ||
            regs[31]-regs[4]!=bottom) return false;
        static const uint32_t tail[]={0xdc050008,0x34e7ffff,0x7c634a14,0x7ca52214,
                                     0xdc1f0008,0x7fff2214,0x4082ff88};
        for (unsigned i=0;i<n;i++) if (di[i].opcode!=tail[i]) return false;
        auto submit=present;
        cancel();
        submit();
        return true;
    }
};
inline PackedDisplay &packed_display() {
    static thread_local PackedDisplay display;
    return display;
}
}
#endif
