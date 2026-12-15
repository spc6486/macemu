#ifndef MACEMU_TICK_WAIT_H
#define MACEMU_TICK_WAIT_H

#include <stdint.h>
#include <stdlib.h>

// An experimental interpreter hint. Leave other host timers and JITs alone.
#if defined(__linux__) && defined(__aarch64__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 30) && !defined(USE_CPU_EMUL_SERVICES)
#define MACEMU_HAVE_TICK_WAIT 1
#endif
#endif

#if defined(BOOKMAC_TIMING_RELEASE) && (defined(SHEEPSHAVER) || !defined(MACEMU_HAVE_TICK_WAIT) || defined(USE_JIT))
#error "BOOKMAC_TIMING_RELEASE requires the Linux ARM64 Basilisk II interpreter with glibc 2.30+"
#endif

static inline bool tick_wait_enabled()
{
	const char *s = getenv("MACEMU_TICK_WAIT");
	#ifdef BOOKMAC_TIMING_RELEASE
	if (!s) return true;
#endif
	return s && s[0] == '1' && !s[1];
}

// Require repeated polls of a fixed, near-future deadline. Every wait must
// be followed by fresh guest execution. Never advance the guest clock.
struct TickPoll {
	uint32_t site = 0, tick = 0, deadline = 0;
	unsigned repeats = 0;
	bool observe(uint32_t pc, uint32_t now, uint32_t target, bool valid, unsigned threshold = 16)
	{
		if (!valid || target <= now || target - now > 2) {
			repeats = 0;
			return false;
		}
		if (!repeats || pc != site || now != tick || deadline != target) {
			site = pc; tick = now; deadline = target; repeats = 1;
			return false;
		}
		if (repeats < threshold) ++repeats;
		return repeats == threshold;
	}
};

// The Unix tick scheduler and this check use the same microsecond clock.
// Stay awake on both sides of the interrupt. Reject stale or missing hints.
static inline bool tick_wait_window(uint64_t now, uint64_t next)
{
	return next > now && next - now >= 3500 && next - now <= 14500;
}

extern void tick_wait_set_deadline(uint64_t next);
extern void tick_wait_once();
#endif
