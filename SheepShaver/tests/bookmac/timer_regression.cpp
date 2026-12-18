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

static void arm(unsigned delay, long ns=0) {
    pthread_mutex_lock(&wakeup_time_lock);
    clock_gettime(CLOCK_REALTIME,&wakeup_time);
    wakeup_time.tv_nsec+=ns;
    wakeup_time.tv_sec+=delay+wakeup_time.tv_nsec/1000000000;
    wakeup_time.tv_nsec%=1000000000;
    publish_deadline();
}
#endif
int main() {
#ifdef PRECISE_TIMING_POSIX
    for (unsigned i=0; i<1000; ++i) {
        TMDesc *last = new TMDesc{};
        TMDesc *middle = new TMDesc{};
        middle->next = last;
        tmDescList = new TMDesc{};
        tmDescList->next = middle;
        TimerWalk outer;
        TMDesc *first = outer.take();
        {
            TimerWalk nested;
            assert(nested.take()==first);
            free_desc(first);
            free_desc(middle);
            assert(nested.take()==last && !nested.take());
        }
        assert(outer.take()==last);
        TimerWalk reset;
        TimerReset();
        assert(!reset.take() && !outer.take());
    }
    puts("PASS 1000 nested timer removals and resets");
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
    for (unsigned i=0;i<10;i++) {
        TimerInit();
        assert(timer_thread_active);
        unsigned before=fired.load();
        arm(0,20000000);
        if (i%2) TimerReset();
        else arm(60);
        usleep(30000);
        assert(fired==before);
        arm(0,5000000);
        for (int j=0;j<2000 && fired==before;j++) usleep(50);
        assert(fired==before+1);
        arm(60);
        TimerExit();
        assert(!timer_thread_active && fired==before+1);
    }
    TimerInit();
    unsigned start=fired.load();
    arm(0);
    // Deliberately ignore delivery until the worker has raised it again.
    for (int n=0;n<1000 && fired<start+2;n++) usleep(1000);
    assert(fired>=start+2);
    TimerReset();
    unsigned stopped=fired.load();
    usleep(120000);
    assert(fired==stopped);
    TimerExit();
    assert(timer_irq_retries>=1);
    puts("PASS lost timer notification retried and reset stops retries");
    puts("PASS postpone, reset, timed expiry and shutdown with armed deadline");
#else
#error This regression requires the POSIX timer implementation
#endif
}
