// Exercise the real Unix worker threads with a private PTY and simulated guest RAM.
#include "serial_unix.cpp"
#include <atomic>
#include <cassert>
#include <pty.h>

static uint8 guest[4096];
#ifdef SHEEPSHAVER
uint8 gKernelData[0x2000]{};
decltype(VMBaseDiff) VMBaseDiff = reinterpret_cast<uintptr>(guest);
#else
decltype(MEMBaseDiff) MEMBaseDiff = reinterpret_cast<uintptr>(guest);
#endif
static std::atomic<bool> entered(false);
static std::atomic<bool> completed(false);

void Set_pthread_attr(pthread_attr_t *attr, int) { assert(!pthread_attr_init(attr)); }
void SetInterruptFlag(uint32 flag) { assert(flag == INTFLAG_SERIAL); }
void TriggerInterrupt() { completed = true; }

// Mark entry into the blocking call, then let libc perform the actual I/O.
extern "C" ssize_t __real_read(int, void *, size_t);
extern "C" ssize_t __real_write(int, const void *, size_t);
extern "C" ssize_t __wrap_read(int fd, void *buf, size_t n)
{
    if (buf == guest + 1024) entered = true;
    return __real_read(fd, buf, n);
}
extern "C" ssize_t __wrap_write(int fd, const void *buf, size_t n)
{
    if (buf == guest + 1024) entered = true;
    return __real_write(fd, buf, n);
}

int main()
{
    int master, slave;
    char name[128];
    assert(!openpty(&master, &slave, name, nullptr, nullptr));
    XSERDPort port(name);
    const uint32 pb = 256;
    WriteMacInt32(pb + ioBuffer, 1024);
    WriteMacInt32(pb + ioReqCount, 1);
    port.input_dt = 512;
    port.output_dt = 640;
    for (int i = 0; i < 50; ++i) {
        const bool input = i % 2 == 0;
        const uint16 config = baud9600 | data8 | noParity | stop10;
        assert(port.open(config) == noErr);
        entered = completed = false;
        if (input) {
            // The master sends nothing. The input worker must wait.
            assert(port.prime_in(pb, 0) == 1);
        } else {
            assert(!tcflow(slave, TCOOFF));
            assert(port.prime_out(pb, 0) == 1);
        }
        for (int j = 0; j < 1000 && !entered; ++j) usleep(1000);
        assert(entered);
        usleep(10000);
        assert(!completed);
        assert(port.close() == noErr);
        assert(!completed);
        if (!input) assert(!tcflow(slave, TCOON));

        // Verify new workers can deliver a real byte after cancellation.
        assert(port.open(config) == noErr);
        guest[1024] = 0;
        assert(port.prime_in(pb, 0) == 1);
        assert(write(master, "X", 1) == 1);
        for (int j = 0; j < 1000 && !completed; ++j) usleep(1000);
        assert(completed && guest[1024] == 'X');
        assert(port.close() == noErr);
    }
    close(master);
    close(slave);
    puts("PASS: 25 blocked reads, 25 blocked writes and 50 successful reopens");
}
