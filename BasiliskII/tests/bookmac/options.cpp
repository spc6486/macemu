// Run as a fresh process so dispatch tables cannot cache an earlier choice.
#include <cassert>
#include <map>
#include <string>
static std::map<std::string, bool> prefs;
static bool PrefsFindBool(const char *name) { return prefs.at(name); }
#include "../../src/include/bookmac_prefs.h"
#include "../../src/include/arm64_leaf.h"
#include "../../src/include/tick_wait.h"
#include "../../src/include/idle_scan.h"

int main(int argc, char **argv)
{
    assert(argc == 2);
#define DEFAULT_VALUE(name, enabled, caption) prefs[#name] = enabled;
    BOOKMAC_OPTIONS(DEFAULT_VALUE)
#undef DEFAULT_VALUE
    const std::string mode = argv[1];
    const bool off = mode == "off", general = mode == "general", custom = mode == "custom";
    if (off)
        for (auto &pair : prefs) pair.second = false;
    if (general) prefs.at("bmblocks") = true;
    if (custom) {
        prefs.at("bmidle") = prefs.at("bmregisters") = prefs.at("bmblit") = true;
        prefs.at("bmtextures") = false;
    }
    if (mode == "override") {
        setenv("MACEMU_ARM64_LEAF", "verify", 1);
        setenv("MACEMU_VBL_SCAN", "0", 1);
        bookmac_apply();
        assert(a64leaf::mode() == a64leaf::Verify);
        assert(!strcmp(getenv("MACEMU_VBL_SCAN"), "0"));
        return 0;
    }
    bookmac_apply();
    auto on = [](const char *s) { return getenv(s) && !strcmp(getenv(s), "1"); };
    assert(a64leaf::multi_enabled() == !off);
    assert(a64leaf::pixels_only() == (!off && !general));
    assert(a64leaf::mode() == (general ? a64leaf::Native : a64leaf::Off));
    assert(a64leaf::texture_dispatch() == (!custom && !off && !general));
    assert((a64leaf::RegisterMoves::select() == a64leaf::Native) == custom);
    assert(on("MACEMU_VBL_SCAN") == !off);
    assert(tick_wait_enabled() == !off && adaptive_pacing_enabled() == !off);
    assert(idle_scan_enabled() == custom && blit_pacing_enabled() == custom);
#ifdef SHEEPSHAVER
    assert(on("MACEMU_RETRY_VIA"));
    assert(on("MACEMU_PACK_PRESENT") == (!off && !general));
    assert(on("MACEMU_PACK_RECHECK") == (!off && !general));
#endif
}
