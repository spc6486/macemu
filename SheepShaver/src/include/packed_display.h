// A clean VBL may leave one presentation opportunity for the next
// completed packed blit. Owned by the emulation/SDL renderer thread.
#ifndef SHEEPSHAVER_PACKED_DISPLAY_H
#define SHEEPSHAVER_PACKED_DISPLAY_H
#include <stdint.h>
namespace a64leaf {
struct PackedDisplay {
    // True only when an eligible scan found no changed pixels.
    using Present = bool (*)();
    Present present = nullptr;
    uint32_t top=0, bottom=0, generation=0;
    bool watch=false, retry=false;

    void cancel() { present=nullptr; watch=retry=false; ++generation; }
    void arm(uint32_t base, uint32_t width, uint32_t height, uint32_t pitch,
             Present submit,bool track=false,bool second=false) {
        cancel();
        if (!base || width < 8 || width > pitch || height < 2 ||
            pitch > (UINT32_MAX-base)/height) return;
        bottom = base+(height-1)*pitch+width-8;
        top = bottom-pitch;
        present = submit;
        watch=track;
        retry=second;
    }
    // The packed loop pipelines its last pair of STFDU stores into
    // this tail. Both output pointers have already advanced by r4.
    template<class Insn>
    bool finish(const Insn *di, unsigned n, const uint32_t *regs) {
        if ((!present && !watch) || n!=7 || regs[7] || regs[5]-regs[4]!=top ||
            regs[31]-regs[4]!=bottom) return false;
        static const uint32_t tail[]={0xdc050008,0x34e7ffff,0x7c634a14,0x7ca52214,
                                     0xdc1f0008,0x7fff2214,0x4082ff88};
        for (unsigned i=0;i<n;i++) if (di[i].opcode!=tail[i]) return false;
        if (present) {
            auto submit=present;
            const uint32_t epoch=generation;
            const bool again=retry;
            present=nullptr;
            retry=false;
            // Never rearm across a VBL, cancellation or mode change.
            if (submit() && again && generation==epoch) present=submit;
        }
        return true;
    }
};
inline PackedDisplay &packed_display() {
    static thread_local PackedDisplay display;
    return display;
}
}
#endif
