// Shared Linux ARM64 profile for the two Unix front ends.
// Include after prefs.h. Keep the legacy JIT preference independent.
#ifndef BOOKMAC_PREFS_H
#define BOOKMAC_PREFS_H

#include <cstdlib>
#include <cstdio>
#if !defined(__linux__) || !defined(__AARCH64EL__) || defined(USE_JIT) || defined(BOOKMAC_TIMING_RELEASE)
#error "BookMac combined requires a little-endian Linux ARM64 interpreter build"
#endif

// One list supplies the parser, defaults and both GTK front ends.
#ifdef SHEEPSHAVER
#define BOOKMAC_PRESENT_OPTION(X) X(bmpresent, true, "Recheck completed display copies")
#else
#define BOOKMAC_PRESENT_OPTION(X)
#endif
#define BOOKMAC_OPTIONS(X) \
    X(bmjit, true, "Enable ARM64 JIT") \
    X(bmblocks, false, "Use general CPU blocks instead of selective JIT (experimental)") \
    X(bmtextures, true, "Combine texture operations") \
    X(bmregisters, false, "Translate register transfers") \
    X(bmvbl, true, "Synchronize 8-bit redraws with vertical blank") \
    BOOKMAC_PRESENT_OPTION(X) \
    X(bmidle, false, "Reduce background scans while the guest sleeps") \
    X(bmticks, true, "Yield during short TickCount waits") \
    X(bmadaptive, true, "Adapt to repeated timer reads") \
    X(bmblit, false, "Pace rapid full-screen copies")

// Called once, after the editor returns and before starting guest threads.
// Explicit benchmark environment settings remain authoritative.
static inline void bookmac_apply()
{
    const bool jit = PrefsFindBool("bmjit");
    const bool full = jit && PrefsFindBool("bmblocks");
    const bool selective = jit && !full;
    const bool sync = PrefsFindBool("bmvbl");
    auto option = [](const char *name, bool enabled) {
        return setenv(name, enabled ? "1" : "0", 0) == 0;
    };
    // A developer-supplied translator mode owns the entire JIT group.
    if (!getenv("MACEMU_ARM64_LEAF")) {
        if (setenv("MACEMU_ARM64_LEAF", full ? "1" : selective ? "pixels" : "0", 0) ||
            !option("MACEMU_MULTI_BLOCK", jit) ||
            setenv("MACEMU_PIXEL_LOOPS", jit ? "all" : "0", 0) ||
            !option("MACEMU_INDEXED_SPANS", jit) ||
            !option("MACEMU_TEXTURE_DISPATCH", selective && PrefsFindBool("bmtextures")) ||
            !option("MACEMU_REGISTER_JIT", selective && PrefsFindBool("bmregisters")) ||
#ifdef SHEEPSHAVER
            !option("MACEMU_PACK_PRESENT", selective && sync && PrefsFindBool("bmpresent")) ||
            !option("MACEMU_PACK_RECHECK", selective && sync && PrefsFindBool("bmpresent")) ||
#endif
            !option("MACEMU_BLIT_PACING", selective && sync && PrefsFindBool("bmblit")))
            std::perror("BookMac JIT options");
    }
    if (!option("MACEMU_VBL_SCAN", sync) ||
        !option("MACEMU_IDLE_PACING", PrefsFindBool("bmidle")) ||
        !option("MACEMU_TICK_WAIT", PrefsFindBool("bmticks")) ||
        !option("MACEMU_ADAPTIVE_PACING", PrefsFindBool("bmadaptive")))
        std::perror("BookMac timing options");
    // Recovery is independent of performance choices.
#ifdef SHEEPSHAVER
    if (!option("MACEMU_RETRY_VIA", true)) std::perror("BookMac interrupt recovery");
#endif
    auto setting = [](const char *name) { const char *s = getenv(name); return s ? s : "0"; };
    std::fprintf(stderr, "BookMac 1.0.0  ARM64=%s  VBL=%s  ticks=%s  adaptive=%s  idle=%s  copies=%s\n",
        setting("MACEMU_ARM64_LEAF"), setting("MACEMU_VBL_SCAN"), setting("MACEMU_TICK_WAIT"),
        setting("MACEMU_ADAPTIVE_PACING"), setting("MACEMU_IDLE_PACING"),
        setting("MACEMU_BLIT_PACING"));
}
#endif
