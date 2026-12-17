#include "timer.cpp"
#include <atomic>
#include <cassert>
#include <unistd.h>

#ifdef PRECISE_TIMING_POSIX
static std::atomic<unsigned> fired(0);
void SetInterruptFlag(uint32 flag) { assert(flag==INTFLAG_TIMER); }
void TriggerInterrupt() { ++fired; }
int timer_cmp_time(tm_time_t a, tm_time_t b) {
    if (a.tv_sec!=b.tv_sec) return a.tv_sec<b.tv_sec?-1:1;
    return (a.tv_nsec>b.tv_nsec)-(a.tv_nsec<b.tv_nsec);
}

static void arm(unsigned delay) {
    pthread_mutex_lock(&wakeup_time_lock);
    clock_gettime(CLOCK_REALTIME,&wakeup_time);
    wakeup_time.tv_sec+=delay;
    publish_deadline();
}
#endif
int main() {
#ifdef PRECISE_TIMING_POSIX
    for (unsigned round=0;round<20;round++) {
        TimerInit();
        assert(timer_thread_active);
        for (unsigned i=0;i<250;i++) {
            unsigned before=fired.load();
            arm(60);
            if (i%2) usleep(10);
            if (i%3==0) TimerReset();
            arm(0);
            for (int j=0;j<2000 && fired==before;j++) usleep(50);
            assert(fired==before+1);
        }
        arm(60);
        TimerReset();
        TimerExit();
        assert(!timer_thread_active);
    }
    assert(fired==5000);
    puts("PASS 5000 timer advances and 20 timer shutdowns");
#endif
}
