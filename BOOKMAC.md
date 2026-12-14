# SheepShaver on BookMac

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

The SDL backend is shared. Rebuilding BasiliskII from this branch also
includes the shared SDL changes. Validation here covers SheepShaver on
Linux with SDL2. The external BookMac monitoring services are independent.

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
