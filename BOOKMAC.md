# BookMac 1.0.0 · Basilisk II and SheepShaver

This release combines the BookMac audio, serial, interrupt and timer repairs
with the shared framebuffer scanner, ARM64 translation and optional pacing.
It targets 64-bit Raspberry Pi OS on the Pi 5 with SDL2 and GTK. It does
not change CPU clocks, the governor, display refresh rate or networking.
The native settings are independent for each emulator.

## Using the release

In Emulator Manager 2.10.0, choose the emulator's **Settings (Performance)**
tray entry. On older versions clear **No GUI** and launch the emulator.
Open **Performance** and choose **Start**. **File → Save**
also writes settings. Quit without saving to discard changes. **Restore
defaults** affects only this tab. Once saved, the options apply on subsequent
launches even when **No GUI** is checked. Only run one guest per writable
disk. Shut down the guest before changing builds.

Direct users can launch the built Unix executable with `--nogui false`.
On BookMac, the executables in the two installation directories have the
suffix `.bin`. SheepShaver's older **JIT Compiler** tab controls the guest's
68K dynamic recompiler. Use **Performance** for the ARM64 translator.

### Tuning

The defaults favor selective translation and timer pacing. Start there.
For compatibility testing, uncheck **Enable ARM64 JIT**. To compare the
threaded scanner, also uncheck **Synchronize 8-bit redraws**. If a guest
depends on frequent polling, test with the two timer options off. Advanced
switches keep their saved values while unavailable. The audio, serial,
timer recovery and shutdown safeguards remain active in every mode.

| Preference | Default | Effect |
| --- | --- | --- |
| `bmjit` | true | Translate recognized rendering loops and indexed spans. Other code uses the existing interpreter. |
| `bmblocks` | false | Experimental general block translation with guarded links. Replaces the selective path and can slow games. Try only on a copy of your disk. |
| `bmtextures` | true | Combine eligible texture operations with the selective translator. |
| `bmregisters` | false | Translate eligible register saves and loads with the selective translator. |
| `bmvbl` | true | Scan eligible indexed SDL2 modes at vertical blank. Other modes retain threaded redraw. |
| `bmpresent` | true | SheepShaver only. Recheck completed packed copies with selective JIT and synchronized video. Limit uploads to one per vertical blank. |
| `bmidle` | false | After 60 clean threaded scans, defer at most one scan at a time while asleep. Needs the existing idle wait feature. |
| `bmticks` | true | Yield on recognized near-term TickCount waits. |
| `bmadaptive` | true | Yield on repeated reads of a learned, advancing timer. |
| `bmblit` | false | Pace rapid full-screen copies with selective JIT and synchronized redraw. Can reduce throughput in Duke 3D. |

These are ordinary boolean preferences, for example `--bmjit false`.
No migration is needed for older preference files. The startup log reports
the selected mode as `pixels`, `1` (general), or `0` (interpreter).
For development, explicit `MACEMU_*` environment settings take precedence.
Setting `MACEMU_ARM64_LEAF` takes ownership of the whole translation group,
including copy pacing. Unset those variables to test the UI.
The [engineering notes](BOOKMAC-HISTORY.md) and [earlier results](ARM64-RESULTS.md)
describe historical configurations and experimental paths.

## Build and test

Use a clean checkout on 64-bit Linux with glibc 2.30 or newer. The
validated platform used Debian Bookworm, GCC 12, GTK2 and SDL2. Keep the
source trees together so the shared-file symlinks work.

```sh
sudo apt-get update
sudo apt-get install git build-essential autoconf automake pkg-config perl libsdl2-dev libgtk2.0-dev libmpfr-dev libgmp-dev
git clone --branch bookmac https://github.com/spc6486/macemu.git
cd macemu
./build-bookmac.sh
```

The script builds sequentially and runs both regression suites. It uses
`-DBOOKMAC_COMBINED` and the Basilisk II cold-reset flag. The upstream
configure summary for JIT refers to the older backend. The script checks
for the combined profile and runs the new ARM64 tests separately. Outputs
are `SheepShaver/src/Unix/SheepShaver` and `BasiliskII/src/Unix/BasiliskII`.
Installation is a separate step. Keep a verified rollback copy of the
previous binaries, settings and writable disks. Test with your own ROM and
a disposable disk before replacing installed binaries. Keep symbols for
Emulator Manager. Advanced profiles must match each exact build, including
verification of PowerPC register offsets. Rebuilt hashes may differ.

## Validation on BookMac

The comparison below used two temperature-controlled runs per emulator,
game and build. The same System 7.5.5 image was freshly copied for each
run. The governor was ondemand at 600–2400 MHz. The tests used actual
Doom II attract playback (18 seconds) and Duke 3D Demo 1 (15 seconds),
with cooldowns between launches. One additional window lost power
telemetry and was repeated. CPU is emulator process utilization with
100% equal to one core. Power is the whole device. Visible updates use
the median change count across seven texture strips. They cannot measure
engine FPS or long-term thermal behavior.

| Guest and demo | Updates/s, old → new | CPU %, old → new | Watts, old → new | Updates/J, old → new |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II · Doom II | 31.59 → 31.87 | 87.6 → 73.7 | 9.45 → 9.29 | 3.34 → 3.43 |
| Basilisk II · Duke 3D | 50.43 → 54.30 | 100.9 → 100.5 | 9.93 → 10.18 | 5.08 → 5.33 |
| SheepShaver · Doom II | 26.21 → 31.40 | 88.7 → 75.7 | 9.22 → 9.27 | 2.84 → 3.39 |
| SheepShaver · Duke 3D | 47.10 → 52.43 | 101.2 → 100.1 | 10.04 → 9.86 | 4.69 → 5.32 |

The 17 comparison launches and six additional option checks exited
cleanly with active HDMI audio and zero measured underruns. No translator
mismatches were reported. The experimental general-block path reached
37.71 updates/s in a single Basilisk II Duke check. Keep it off for
this workload. These tests cover a small sample of classic Mac software.
They compare complete builds, including display and timing differences.

The separate fixed-work comparison ran 72 checksum-verified synthetic
trials during development. Compared with the previous experimental JIT,
Basilisk II's median CPU time fell from 130.02 to 122.51 ms on the loop
and from 246.47 to 224.69 ms on the linked trace. SheepShaver's timings
were within 2% on those tests. These kernels exercise general translation.
They do not establish a general application speedup for the default profile.

### Tested Linux ARM64 binaries

| Build | SHA-256 |
| --- | --- |
| Basilisk II | `a2f3c6c7d7ddbfe334220a2ceaddd34a83ee54f61d518e18eb605c9febbf60d7` |
| SheepShaver | `34fd3d53c1ecb6eec304bdaa1d2c6425f84e867c017df52e1326971618d240b8` |
