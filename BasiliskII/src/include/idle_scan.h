#ifndef MACEMU_IDLE_SCAN_H
#define MACEMU_IDLE_SCAN_H

// Called by the redraw thread only. One omitted scan at most, following
// a second of consecutive clean scans. A new mode starts at full rate.
struct IdleScan {
	unsigned clean = 0;
	bool deferred = false;

	void reset() { clean = 0; deferred = false; }
	void observed(bool changed) {
		if (changed) reset();
		else if (clean < 60) ++clean;
	}
	bool defer(bool sleeping) {
		if (!sleeping || clean < 60 || deferred) {
			deferred = false;
			return false;
		}
		return deferred = true;
	}
};

#if defined(__linux__) && defined(__aarch64__) && defined(HAVE_PTHREAD_COND_INIT)
#include <atomic>
#include <cstdlib>
// A relaxed hint only. Never use this to synchronize memory access.
inline std::atomic<bool> &guest_idle_hint()
{
	static std::atomic<bool> sleeping{false};
	return sleeping;
}
inline bool idle_scan_enabled()
{
	static const bool enabled = []() {
		const char *value = std::getenv("MACEMU_IDLE_PACING");
		return value && value[0] == '1' && !value[1];
	}();
	return enabled;
}
#define MACEMU_IDLE_HINT 1
#endif

#endif
