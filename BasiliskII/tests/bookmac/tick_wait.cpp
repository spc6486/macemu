#include "../../src/include/tick_wait.h"
#include <cassert>
#include <cstdio>
int main()
{
	assert(!tick_wait_window(20000, 0));
	assert(!tick_wait_window(20000, 19999));
	assert(!tick_wait_window(20000, 23499));
	assert(tick_wait_window(20000, 23500));
	assert(tick_wait_window(20000, 34500));
	assert(!tick_wait_window(20000, 34501));
	TickPoll p;
	for (unsigned i = 0; i < 15; ++i) assert(!p.observe(16, 10, 12, true));
	assert(p.observe(16, 10, 12, true));
	assert(p.observe(16, 10, 12, true));
	assert(!p.observe(16, 10, 12, false));
	assert(!p.observe(16, 10, 12, true));
	for (unsigned i = 0; i < 100; ++i) {
		assert(!p.observe(16, 10, 10, true));
		assert(!p.observe(16, 10, 13, true));
		assert(!p.observe(16, UINT32_MAX, 1, true));
		assert(!p.observe(i, 10, 12, true));
	}
	for (unsigned i = 0; i < 20; ++i) p.observe(16, 10, 12, true);
	assert(!p.observe(16, 11, 12, true));
	for (unsigned i = 0; i < 20; ++i) p.observe(16, 11, 12, true);
	assert(!p.observe(16, 11, 13, true));
	for (unsigned i = 0; i < 20; ++i) p.observe(16, 11, 13, true);
	assert(!p.observe(32, 11, 13, true));
	for (unsigned round = 0; round < 2; ++round) {
		p.repeats = 0;
		for (unsigned i = 0; i < 255; ++i)
			assert(!p.observe(20, 30, 31, true, 256));
		assert(p.observe(20, 30, 31, true, 256));
	}
	unsetenv("MACEMU_TICK_WAIT");
	#ifdef BOOKMAC_TIMING_RELEASE
	assert(tick_wait_enabled());
#else
	assert(!tick_wait_enabled());
#endif
	setenv("MACEMU_TICK_WAIT", "0", 1);
	assert(!tick_wait_enabled());
	setenv("MACEMU_TICK_WAIT", "10", 1);
	assert(!tick_wait_enabled());
	setenv("MACEMU_TICK_WAIT", "1", 1);
	assert(tick_wait_enabled());
	puts("PASS tick poll thresholds, site, deadlines, wrap, interrupts and opt-in");
}
