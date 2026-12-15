# SheepShaver and Basilisk II on BookMac

The `bookmac` branch starts at [kanjitalk755/macemu revision 23ea263](https://github.com/kanjitalk755/macemu/commit/23ea263e01198b5726657d48ecf89125484548c9).
This is the source base used for the BookMac production build. The fork's
`master` branch tracks upstream separately.

## Build on Raspberry Pi 5

Tested on 64-bit Debian 12 (Bookworm) with GCC 12, SDL2, GTK2 and the
PowerPC interpreter. Run these commands on the Linux target. Keep the
whole repository together because SheepShaver uses symlinks to BasiliskII
sources. A ROM and disk image are unnecessary for the build and automated
tests.

```sh
sudo apt-get update
sudo apt-get install git build-essential autoconf automake pkg-config perl libsdl2-dev libgtk2.0-dev
git clone --branch bookmac https://github.com/spc6486/macemu.git
cd macemu
cd SheepShaver/src/Unix
CPPFLAGS=-DMEM_BULK ./autogen.sh --enable-sdl-video=yes --enable-sdl-audio=yes --with-bincue
make -j3 SheepShaver
cd ../../..
./SheepShaver/tests/bookmac/run.sh
```

Check the configure summary for SDL major version 2 with audio and video,
BINCUE enabled, JIT disabled and real addressing. Output is
`SheepShaver/src/Unix/SheepShaver`. Building and testing leave your
installed emulator alone. For a first boot, use your own compatible ROM
and disposable copies of your disks and preferences. Never open the same
writable image in two emulators.

## Basilisk II on Raspberry Pi 5

Use the same build dependencies plus `libmpfr-dev` and `libgmp-dev`.
From the repository root on the Pi, build in a clean checkout.

```sh
cd BasiliskII/src/Unix
CPPFLAGS=-DMEM_BULK ./autogen.sh --enable-sdl-video=yes --enable-sdl-audio=yes --with-bincue
make -j1 CXX="g++ -DBOOKMAC_COLD_RESET" BasiliskII
cd ../../..
./BasiliskII/tests/bookmac/run.sh
```

The BookMac target uses direct addressing, UAE 2021, MPFR and SDL2.
The test runner uses the shared audio and serial fixtures with Basilisk II's
own headers and guest address mapping. The output binary is
`BasiliskII/src/Unix/BasiliskII`. Emulator Manager only enables internal
telemetry for verified executable hashes. Check the new build's symbols
and update the monitor profile when deploying a different executable.

For live testing, use a disposable writable system disk, a read-only games
disk and a separate preferences file. Check playback at both the stream
and sink monitor, quit the game, restart in Finder, verify Gateway replies
and repeat playback. Test normal Finder shutdown and verify the wrapper's
exit status. Keep production disks closed during these tests.

## What changed

- An SDL watchdog checks pending audio requests every 10 ms. After an
  80 ms timeout it wakes the callback to play silence for the missed block.
  Shutdown signals cancellation before joining the watchdog or closing SDL.
- Guest reset wakes the callback before acquiring the SDL audio lock,
  clears stale mixer state and pending audio interrupts, and drains old
  semaphore posts. Late interrupts cannot call a missing guest component.
- On Linux with pthread cancellation, reset closes the serial workers and
  forgets deferred tasks that belonged to the previous guest heap. The next
  open allocates new tasks. Closing a port can cancel workers blocked in
  host reads or writes.

Both SDL2 builds now use the same reset hooks. Basilisk II discards its
68k serial tasks on Linux restart, just as SheepShaver does for PowerPC.

The BookMac build opts into `BOOKMAC_COLD_RESET`. It clears volatile
Mac RAM before creating the new boot globals, as a power cycle would.
This avoids carrying the previous guest heap into the next boot.
Disk images, ROM and saved PRAM are separate. **Do not enable this
option if a guest RAM disk must survive Restart.** Omit the CXX override
for the standard warm restart behavior. Use a clean build when switching.

## Regression checks

The script uses temporary executables, the SDL dummy driver and a private
pseudo-terminal. Each executable has a 20-second timeout. A hang, failed
assertion or compiler error produces a nonzero exit code.

- The audio harness supplies simulated interrupt hooks and withholds the
  guest response. With the watchdog absent, 50 cycles must reset, accept
  another request and shut down without leaving a blocked callback.
- The Unix serial harness blocks 25 reads and 25 writes. Each close must
  cancel the pending operation. A reopened port must transfer a byte to
  simulated guest RAM. This exercises worker cancellation and reopening.
  Guest deferred-task replacement is covered by the live check below.

## Live restart check

1. Boot System 7.5.5 with EmuSerialGateway and a working serial bridge.
   Verify battery and brightness replies and known audible game playback.
2. For a stress run, use an isolated test PTY to hold a read or suspend
   output for a write. Choose Restart in Finder. Verify that the request
   is still pending at entry to `XSERDPort::close` in the guest reset path.
3. At `AudioReset` after serial teardown, check that the port is closed
   and the pending flags and deferred task addresses are zero. Check the
   first new serial request for initialized task records.
4. Verify Gateway replies and playback on the emulator stream and the
   selected output monitor after every restart. Alternate read and write
   stalls three times each. Finish with a normal guest shutdown.

The December 2026 BookMac run passed all six guest restarts and shut down
with exit status zero. Short audio underruns recovered. Long-running
intermittent playback loss remains a separate investigation.

## SDL2 framebuffer checks

The SDL2 static refresh path shared by the two emulators compares the
visible bytes of each row first. For changed rows it compares individual
64-pixel spans in memory order, accumulating the existing 64×64 damage
rectangles. The scanner leaves the event pump, refresh schedule, palette
changes and guest CPU timing alone. Both test runners exercise the shared
scanner. A standalone check from the repository root requires no ROM or SDL.

```sh
c++ -O2 -std=c++11 BasiliskII/tests/bookmac/framebuffer.cpp -o /tmp/framebuffer-test
/tmp/framebuffer-test
```

Compare renders at 8, 16 and 32 bits, especially changes at the last
pixel of a row. In a live test measure CPU time by thread, guest ticks,
presentation intervals and audio at the playback monitor. Check that the
Finder display returns after a guest depth switch. Match brightness and
record thermal throttling before comparing input power.

## Experimental TickCount waits

On ARM64 Linux with glibc 2.30 or newer and the threaded Unix timers,
set `MACEMU_TICK_WAIT=1` in the environment of one test launch to enable
the interpreter experiment. Normal builds default to standard execution.
The setting is read once per process. Use a fresh process between trials.
No preference file or desktop service changes are required.

For the Basilisk II timing candidate, configure a fresh tree as above,
then use the following build command in BasiliskII/src/Unix.

```sh
make -j2 CXX="g++ -DBOOKMAC_COLD_RESET -DBOOKMAC_TIMING_RELEASE" BasiliskII
bash ../../tests/bookmac/run.sh
g++ -std=c++11 -O2 -DBOOKMAC_TIMING_RELEASE ../../tests/bookmac/tick_wait.cpp -o check-release
./check-release
nm -C BasiliskII | grep tick_wait_count
if strings BasiliskII | grep -q MACEMU_ARM64_LEAF; then exit 1; fi
sha256sum BasiliskII
```

This configuration enables the 68K wait by default and excludes experimental
translation. Set `MACEMU_TICK_WAIT=0` before launch to disable the wait.
Only an unset value or the exact value `1` enables it in this build.
Changing compiler flags requires rebuilding objects from scratch.
Keep SheepShaver on the normal build.

The detector is narrowly scoped to the 68K and PowerPC sequences observed
in Glider PRO. It uses instruction patterns and register values, without
fixed guest code addresses. It requires repeated polls at the same
site with the same tick value and a deadline one or two ticks ahead.
68K waits start after 16 matching polls. PPC requires a fresh 256 matching
polls before each wait to limit how often it yields.
On 68K it checks the instructions surrounding the TickCount trap and
the RAM deadline. On PPC it matches an executed tick load and the taken
comparison branch at the return site. Unsupported loops are left alone.
The detector does not predict a deadline across a tick counter wrap.

A matching poll can wait on the Unix idle condition, with a monotonic
timeout of 500 microseconds. SheepShaver publishes its next scheduled
tick to the CPU thread. Only attempt a PPC wait when the next tick is
3.5 to 14.5 ms away. Outside this window, including when a scheduling hint
is missing or expired, the guest continues executing normally. Normal
interrupts signal the condition. Scheduler latency can exceed the timeout.
No guest clock is advanced or instruction bypassed. The diagnostic symbol
`tick_wait_count` counts attempted waits, not elapsed sleep time.

Test opt-in and default launches on disposable images. Compare desktop,
music playback, moving gameplay, frame interval tails, input, mode changes
and clean shutdown. Check for a zero wait delta outside the recognized
loop. Compare CPU-intensive software separately before wider use. A new
binary needs independent symbol verification before it can be added to
Emulator Manager's production telemetry profiles.

### Experimental Linux AArch64 register translation

Use a fresh build and disposable disks. The default is the existing
interpreter. The switch is independent of the polling experiment and of
the historical dyngen or UAE compiler options. No additional build
dependency is required on little-endian Linux AArch64.

* With `MACEMU_ARM64_LEAF=verify`, generated code computes a shadow result.
  The interpreter still commits guest state. A mismatch increments
  `leaf_errors` and disables translation for the CPU thread.
* With `MACEMU_ARM64_LEAF=1`, eligible instructions commit native results.
  Other values disable the experiment. `leaf_ops` counts guest operations
  completed through the emitter in either enabled mode. Check for an
  increasing count in a verification run before drawing conclusions.
  The mismatch counter is meaningful in verification mode only.

The shared arm64_leaf.h emitter uses page-size-aware anonymous storage.
Only the emulation thread owns each page. Writes occur with execution
disabled and the instruction cache is synchronized before execution.
Publication failure leaves the affected slot on its interpreter path.
No generated function accesses guest memory, calls helpers or branches
into another generated block.

SheepShaver translates up to eight leading register instructions from ADDI,
ADDIS, ORI, ORIS, XORI, XORIS, ADD, SUBF, AND, ANDC, OR, XOR and RLWINM
without record or overflow updates after 32 observations. Decoded opcode sequences are
checked on reuse. The final instruction, all remaining instructions and
the block interrupt checks remain in the interpreter. Active tracing and
instrumented blocks bypass translation. Each thread has up to 256 code
pages. Separately, range invalidation now checks the whole active list
for byte overlap, including interior edits and partial final instructions.
This favors cache correctness at the potential cost of more scanning.

Basilisk II uses a lazily generated page of integer functions for MOVEQ,
SWAP, EXT.L, NOT.L, CLR.L, MOVE.L, AND.L, OR.L and EOR.L on data
registers. `leaf_extended` counts newly supported operations in both
emulators, including operations checked in verification mode. Each opcode is fetched normally.
Guest flags, unchanged X, PC updates, tick checks and exception handling
remain in the CPU loop. Full MMU, debugger and flight recorder builds
retain the original dispatch. Both experiments cover a small instruction
subset. They are unsuitable for inferring full translator performance.

The Linux test runners include opcode selection, arithmetic, changed
guest bytes at a reused PC, and publication fallback. The SheepShaver
runner also checks cache invalidation across hash boundaries. For games,
use Doom II's moving attract demo and Duke Nukem 3D's Options → Play
Recording → Duke Files → Demo 1. Confirm in-game motion from multiple
captures. Exclude logos, menus, dialogs and stationary views from
performance reports. Keep display, thermal and guest settings comparable.

### Experimental SheepShaver VIA retry

On Linux AArch64 with the threaded timer configuration above, set
`MACEMU_RETRY_VIA=1` for one test process. The default is off. This is
independent of the tick wait and register translator. Nested execution
can clear the CPU interrupt request while the outer handler still owns
the saved registers. Remember a pending VIA request in that case. After
restoring registers, check the real interrupt flags again. If VIA remains
pending, set the normal handler flag for the next execution boundary.
Multiple nested requests coalesce. The retry never increments guest
ticks directly or recursively invokes the handler.

Compare `via_retries`, guest ticks, frame gaps and audio with each wait
setting. Confirm that a serviced request is not redelivered. Include
guest resets, shutdown, audio and serial activity in longer testing
before considering this change for a default build.
