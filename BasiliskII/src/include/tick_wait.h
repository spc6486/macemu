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

static inline bool adaptive_pacing_enabled()
{
	const char *s = getenv("MACEMU_ADAPTIVE_PACING");
	return s && s[0]=='1' && !s[1];
}

// Only short, side-effect-free counter accessors submit observations.
// Learn a ticking word from three unit increments before allowing a
// burst of repeated reads to yield. No guest instruction is skipped.
struct CounterPoll {
	uint32_t pc=0, address=0, value=0;
	uint64_t changed=0, last=0;
	unsigned confidence=0, repeated=0, step=0, spent=0;

	unsigned observe(uint32_t site, uint32_t addr, uint32_t word, uint64_t now, bool eligible) {
		if (!last || pc!=site || address!=addr || now<last || now-changed>60000) {
			pc=site; address=addr; value=word; last=changed=now;
			confidence=repeated=step=spent=0;
			return 0;
		}
		const uint64_t age=now-changed, gap=now-last;
		last=now;
		if (word!=value) {
			if (word-value==1 && age>=6000 && age<=55000 && gap<30000) {
				if (confidence<3) ++confidence;
			} else confidence=0;
			value=word; changed=now; repeated=step=spent=0;
			return 0;
		}
		if (!eligible || gap>2000) {
			repeated=step=0;
			return 0;
		}
		if (confidence<3 || spent>=4800 || ++repeated<24) return 0;
		repeated=0;
		unsigned us=100u<<step;
		if (us>4800-spent) us=4800-spent;
		spent+=us;
		return us;
	}

	void feedback(bool timeout) {
		if (!timeout) step=0;
		else if (step<2) ++step;
	}
};

extern void pace_counter(uint32_t site, uint32_t addr, uint32_t value);

inline bool blit_pacing_enabled()
{
#if defined(MACEMU_HAVE_TICK_WAIT) && !defined(BOOKMAC_TIMING_RELEASE)
	static const bool on=[] {
		const char *s=getenv("MACEMU_BLIT_PACING");
		return s && s[0]=='1' && !s[1];
	}();
	return on;
#else
	return false;
#endif
}

// Only consider guest loops completing full screen copies consistently
// faster than the display. An interruptible yield never advances a clock.
struct BlitPoll {
	uint64_t last=0;
	unsigned streak=0;
	unsigned observe(uint64_t now,bool eligible) {
		uint64_t interval=now-last;
		last=now;
		if (interval<2000 || interval>=14500) {
			streak=0;
			return 0;
		}
		if (streak<3) ++streak;
		if (streak<3 || !eligible) return 0;
		unsigned slack=(14500-interval)/3;
		return slack<100 ? 0 : slack<1000 ? slack : 1000;
	}
};
extern void pace_blit();
#endif
