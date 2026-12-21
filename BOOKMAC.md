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

## Synchronized SDL2 display builds and optional idle pacing

Both options default off in generic builds. In a checkout containing
the display changes, configure each emulator as above. From its clean
`src/Unix` build directory, use the corresponding command below.
`-DBOOKMAC_VBL_SCAN` selects synchronized scans for eligible modes in
the SheepShaver test build and the BookMac Basilisk II release.
Idle pacing stays off. Use the Basilisk II cold reset flag only if
the RAM disk warning above is acceptable.

```sh
make -j1 CXX="g++ -DBOOKMAC_TIMING_RELEASE -DBOOKMAC_VBL_SCAN" SheepShaver
make -j1 CXX="g++ -DBOOKMAC_COLD_RESET -DBOOKMAC_TIMING_RELEASE -DBOOKMAC_VBL_SCAN" BasiliskII
```

Set `MACEMU_VBL_SCAN=0` to restore the threaded scan for a session.
Each build above logs the selected scan, size and depth for each mode.
Only an exact value of `1` enables either option via the environment.
The VBL choice requires no JIT. Run each emulator's BookMac test script
to exercise both the generic and BookMac defaults.

* `MACEMU_VBL_SCAN=1` moves the indexed framebuffer comparison into
  SheepShaver's `VideoVBL` or Basilisk II's `VideoInterrupt`, immediately
  before the texture upload. This requires a
  direct 8-bit surface, a shadow, no VOSF and at most one tick per refresh.
  The refresh thread continues processing input and palettes. A new
  mode rechecks eligibility. The headless SDL2 presentation test covers
  late writes, palette damage, mode guards and the default.
* `MACEMU_IDLE_PACING=1` lets either emulator omit at most one consecutive
  comparison after 60 clean scans. A relaxed guest sleep hint is set only
  around the Unix condition wait. Input, palette changes, new modes and
  dirty comparisons reset the history. The hint cannot postpone input
  polling, audio service or guest interrupts. A timer-driven redraw
  starting during an idle deferral can take one extra refresh. This path
  requires Linux AArch64, the threaded static scanner, 8-bit or deeper
  pixels and no additional frame skipping. A VBL-owned mode bypasses it.
  The counter `idle_scan_skips` records actual deferrals.

### BookMac measurements, December 19–20, 2026

With the physical display off, first check for guest animations. After
Dark's Fish! kept presenting more than 53 times per second. Turning off
automatic activation in the guest eliminated the sustained CPU rise.
The idle experiment used the same quiet System 7.5.5 disk in both arms.

With no translator compiled in, two 25-second pairs per recording in
opposite orders gave these averages. The display metric is the median
number of changes per second on seven sampled strips at presentation.
It measures delivered content and does not measure game logic speed.
A thermally limited Duke pair was repeated after cooling.

| Basilisk II | Threaded | Synchronized | Device watts, threaded / synchronized |
| --- | ---: | ---: | ---: |
| Doom II demo | 29.57 | 33.95 | 9.50 / 9.49 |
| Duke 3D recording | 43.68 | 49.00 | 9.72 / 9.72 |

For idle pacing, discard the first 90 samples of each four-minute run.
Two runs per setting per emulator with HDMI off gave the following
mean process CPU percentages of one core and device power.

| Emulator | Original CPU | Paced CPU | Scans skipped/s | Watts, original / paced |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II | 6.09 | 5.03 | 29.2 | 3.20 / 3.18 |
| SheepShaver | 10.88 | 10.57 | 27.5 | 3.24 / 3.25 |

No comparisons were deferred during the eight measured gameplay windows
with pacing enabled. These trials support a modest idle CPU reduction.
They do not establish a power saving or bound all input latency.

### SheepShaver synchronized scans, December 21, 2026

The interpreter build above ran the Doom II attract demo and the Duke
3D recording on BookMac with idle pacing disabled. Each comparison used
a fresh copy of System 7.5.5, the same read-only games image, 640×480
video, the ondemand governor at 600–2400 MHz, 49% brightness and 10%
volume. The third configuration used the candidate executable with
`MACEMU_VBL_SCAN=0` to isolate the effect of moving the scan.

For each 30-second recording, count changes at SDL presentation on each
of seven 320-pixel strips, then take the median rate. Each cell below
averages three runs paired by round with no active thermal or voltage
flags in either recording. The metric samples delivered pixel changes.
Panel refresh and game logic speed require different measurements.

| Demo | Installed changes/s | Synchronized changes/s | Change | Device W, installed / synchronized | Process CPU, % of one core |
| --- | ---: | ---: | ---: | ---: | ---: |
| Doom II | 25.78 | 30.25 | +17.3% | 9.36 / 9.17 | 88.81 / 88.90 |
| Duke 3D | 44.22 | 52.49 | +18.7% | 9.79 / 9.81 | 101.26 / 101.15 |

All six paired results favored synchronized scans. Duke's recording
varied in scene progression, with gains ranging from 9.8% to 26.6%.
Four of 21 runs reported a soft thermal limit, all in Duke. The first
round of three was repeated after longer cooldowns. One additional
threaded control had a single flagged sample. Restricting the analysis
to complete three-way rounds, the same binary with scanning off and on
averaged 25.42 and 30.25 changes/s for Doom (three rounds) and 42.32
and 51.18 for Duke (two rounds).

All 21 launches had nonzero audio samples, zero measured underruns
and clean exits. CPU and device power were similar overall. These short
sessions do not establish sustained thermal savings. Production deployment
would also require qualifying the new executable hash for Emulator
Manager's optional PowerPC register monitoring.
