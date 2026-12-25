#include "../../src/include/tick_wait.h"
#include <cassert>
#include <cstdio>
int main()
{
	BlitPoll blit;
	assert(!blit.observe(100000,true));
	assert(!blit.observe(110000,true));
	assert(!blit.observe(120000,true));
	assert(blit.observe(130000,true)==1000);
	assert(!blit.observe(140000,false));
	assert(blit.observe(153000,true)==500);
	assert(!blit.observe(168000,true));
	assert(!blit.observe(178000,true));
	assert(!blit.observe(179000,true));
	assert(!blit.observe(500,true));
	unsetenv("MACEMU_ADAPTIVE_PACING");
	assert(!adaptive_pacing_enabled());
	setenv("MACEMU_ADAPTIVE_PACING","10",1);
	assert(!adaptive_pacing_enabled());
	setenv("MACEMU_ADAPTIVE_PACING","1",1);
	assert(adaptive_pacing_enabled());
	CounterPoll counter;
	uint64_t now=10000;
	uint32_t value=UINT32_MAX-1;
	auto sample=[&](bool eligible=true) {
		return counter.observe(128,8192,value,now+=10,eligible);
	};
	// Static values, irregular updates and isolated reads never wait.
	for (int i=0;i<800;i++) assert(!sample());
	for (int i=0;i<3;i++) { now+=7000; ++value; assert(!sample()); }
	auto burst=[&]() {
		for (int i=0;i<23;i++) assert(!sample());
		return sample();
	};
	assert(burst()==100); counter.feedback(true);
	assert(burst()==200); counter.feedback(true);
	assert(burst()==400); counter.feedback(false);
	assert(burst()==100);
	assert(!sample(false));
	for (int i=0;i<20;i++) { burst(); counter.feedback(true); }
	assert(counter.spent==4800 && !burst());
	value+=3;
	assert(!sample() && !burst() && !counter.confidence);
	for (int i=0;i<3;i++) { now+=9000; ++value; assert(!sample()); }
	assert(!counter.observe(128,8196,value,now+=10,true));
	assert(!counter.confidence);
	for (int i=0;i<3;i++) { now+=9000; ++value; assert(!sample()); }
	assert(!counter.observe(136,8192,value,now+=10,true));
	assert(!counter.confidence);
	assert(!counter.observe(136,8192,value,1,true));
	assert(!counter.observe(136,8192,value,100000,true));
	puts("PASS adaptive pacing confidence, wrap, budget, signals and resets");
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
