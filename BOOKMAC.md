# SheepShaver and Basilisk II on BookMac

For the **combined 1.0.0 release**, use the [current build and settings
guide](BOOKMAC-COMBINED.md). The following engineering notes cover the
earlier individual builds and their test flags.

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

### Experimental Linux AArch64 blocks

Build in a fresh tree using the Linux instructions above, omitting
BOOKMAC_TIMING_RELEASE, USE_JIT and the legacy compiler switches. Use a
disposable guest. On little-endian Linux ARM64, set MACEMU_TICK_WAIT=1
and MACEMU_RETRY_VIA=1 to match the timing experiments. The switches
below default to off. Testing these builds does not require changing the
installed emulator or production monitoring profiles.

* MACEMU_ARM64_LEAF=verify runs native code on a register copy and commits
  interpreter results. Inspect block_ops, block_loads and block_errors
  using symbols and process memory. Errors disable translation on that
  thread. Confirm that operations and loads advance during gameplay.
* MACEMU_ARM64_LEAF=adaptive times a matched native and interpreter
  execution every 1,024 eligible calls. The interpreter commits that sample.
  The 68K dispatcher skips CMP/TST entries and checks for repeated
  candidate addresses, except for packed rotations that can alternate PCs.
  PPC requires a direct self-branch or BDNZ to the block start. Chained
  integer loops still run shadow checks but ignore single-lap cost samples
  when the branch repeats and the address is stable or the counted store
  has enough iterations left. For other eligible blocks, if at least 12
  of 16 timed pairs fail to save approximately 12.5% in native code,
  bypass the translation for 65,536 hits and then reconsider it. This
  measures block execution, excluding translation and most lookup cost.
  Inspect adaptive_trials and adaptive_pauses. Mismatches disable the
  translator on that thread.
* MACEMU_ARM64_LEAF=1 commits native results. This mode cannot report
  semantic mismatches. Leave the switch unset for interpreter comparisons.
* MACEMU_ARM64_LEAF=transfers isolates the new SheepShaver native paths
  for double transfers, stack frame setup and restoration, pixel packing
  and table reads.
  Use verify first. It also exercises the older translator. The transfer
  verifier redirects all references to a written page to the same scratch
  copy and compares the resulting store ranges, PC, GPRs and FPR bits
  with interpreter execution. Unsupported accesses fall back before
  modifying guest state. Single precision conversion stays interpreted.
* MACEMU_ARM64_LEAF=combined adds the older native paths to transfers.
  Use only on disposable disks. Duke 3D stalled twice during early
  combined execution tests. Neither 1 nor adaptive enables the new paths.
  fp_transfers counts double loads and stores. prologue_ops, epilogue_ops and render_ops
  count instructions in matching prefixes, including supporting arithmetic.
  These counters overlap and must not be summed to calculate coverage.
* MACEMU_MERGE_SPANS=1 batches adjacent changed spans on the same row.
  It preserves the 64-pixel damage grid, clean spans and pitch padding.
* MACEMU_POLL_BACKOFF=1 increases the existing 500 microsecond maximum
  wait to 750 microseconds on closely repeated recognized polls following
  a timeout. The interruptible condition variable, existing recognition
  checks and SheepShaver deadline gate still apply. There is no FPS cap.

The code generator allocates per-thread pages, synchronizes the instruction
cache and enforces separate writable and executable phases. A failed page
falls back to the interpreter. Each of 256 slots can publish a sequence
after 32 probes. These probes can include collisions. Check all words on
reuse and retire a stale slot after 8192 consecutive conflicts. W3 through
W14 hold cached guest registers. Spill dirty values before returning.
Chains stay inside one translation and poll interrupt and invalidation
flags on every loop. There is no cross-page native linking.

Basilisk II also accepts brief indexed MOVE.B and post-increment
MOVE.B and MOVE.L. A7 increments by two for byte access. DBRA changes
only the low word and preserves flags. It requires an even displacement
and a preceding supported flag producer. Fixed-address or register-only
self-loops can repeat up to eight times, checking code and tick budget.
Other entries include TST, indexed MOVE.L, CMP.L and ROL.L by eight.
Within ten words, integer comparisons support all 14 short even nonzero
conditional branches with 68K borrow semantics. Other flag producers
support BEQ and BNE. Repeated ROL.L and MOVE.B pairs with distinct source
and destination can fall through or include a final TST.L and BEQ or BNE. A leading brief indexed access
may use an unscaled word or long index and signed byte displacement.
Reject full extensions, memory indirection and scaled indexing. A block
can contain one checked RAM read. Arithmetic includes register ADD.L,
SUB.L, AND.L, OR.L and EOR.L. Materialize X from the last addition or
subtraction. A final CMP.L exports V and C while preserving X. Other final
flag producers must clear V and C. Other operations include MOVEQ, register MOVE.B and MOVE.L, SWAP
and ROL.L by eight. Reject pending special handling, tracing, tick wrap
and out-of-RAM fetches. Count instruction words separately from ticks.

SheepShaver probes adjacent LWZ pairs, LWZ with a rotate, and leading
LBZX, LWZX, LHZX or LHAX. Longer blocks may start with ADD, MULLW,
RLWINM or RLWIMI. Arithmetic entries without stores require at least five
instructions and a guarded load. Computed LBZX and LWZU addresses are
checked in native code before each access. All register writes remain
local until every guard succeeds. Failure returns to the interpreter
at the original PC. Dynamic reads recompute the address each time.
Translate up to twelve operations plus a direct branch, subject to a
12-register limit. Supported arithmetic includes ADDI, ADDIS, ORI, ORIS,
ADD, MULLW, SUBF, AND, XOR, OR, SLW, SRW, RLWINM and RLWIMI without
overflow or record updates.
An indexed prefix must cover at least three guest operations. B and BL
support absolute and relative targets. Skip logging and non-linear blocks.
Require unchanged bases for consecutive word reads, check both ends of
the span and exclude misaligned longwords and low memory. LBZX checks
the containing word. A complete native direct branch back to the same
block may reuse its RAM pointer for up to 32 iterations only if the base
and index are invariant. Each pass reloads data and the loop checks for
pending special handling before every repeat. Verification uses single
iterations. The native fixed-work runs also check the final checksum.

PowerPC BC supports condition, counter, absolute and link fields. A
terminal STBX, STBUX, STWX or STWUX stages its offset and value before
commit. Verification writes through the interpreter once. The page set
tracks prior instruction fetches. A potential code write invalidates the
overlapping decoded range before dispatch continues. A direct BDNZ loop
can chain an invariant store to an ordinary data page after its first
guarded iteration. The emitted back-edge polls special flags, performs
each big-endian store and leaves the final count transition to dispatch.
Variable addresses remain checked individually. Watch indexed_stores,
conditional_ops, chained_ops, dbra_ops, byte_reads and post_reads.

PowerPC floating-point chains accept non-recording FMR, FNEG, FABS and
FNABS. An optional leading double FADD, FSUB or FMUL requires exact integer
operands below 2^26 in magnitude and default low FPSCR bits. Results update
FPRF. Other arithmetic stays interpreted. Register chains use a separate
64-slot cache. Watch float_ops.

#### Disk-free guest workload

Set MACEMU_BENCH_ROTATE=1 for the byte packing and rotate workload.
With that variable unset, MACEMU_BENCH_CASE selects indexed or post for
Basilisk II, and store or float for SheepShaver. Unset both variables
for the original integer workload. The post workload resets A0 each lap.
The store workload checks guest RAM and CTR at dispatch boundaries.

Create separate fresh Linux ARM64 build trees using the same options
as the experimental build. Add `-DMACEMU_FIXED_WORK` to the C++ compiler
command for each, retaining the usual Basilisk II cold reset option.
Keep these test binaries out of production. They overwrite scratch guest
RAM and exit immediately after the benchmark. From the repository root
in a graphical session, use each test binary with its own matching ROM.

```sh
bash BasiliskII/tests/bookmac/fixed_work.sh /path/to/test-binary /path/to/matching.ROM
```

The runner creates a temporary home with no guest disk, a null floppy
and dummy audio. It runs verification first and then five timed samples
per mode in alternating order. After 50,000 warm-up iterations it measures
two million iterations of indexed loads, integer math and direct branches
through the guest dispatchers. Check checksum equality, nonzero native
counts in enabled modes and zero errors. Guest services are bypassed
during timing. Compare medians within each architecture only. These
short arithmetic loops do not establish application speed or battery life.

For profiling only, add -DMACEMU_PROFILE_OPS to CXX in fresh interpreter
builds. Snapshot guest_hist and guest_pairs as 65536 unsigned 64-bit
counters each, before and after gameplay. The 68K histogram uses the
opcode word. PPC uses primary opcode shifted left ten bits with XO for
groups 19 and 31. Pair indices use the previous and current 68K high
bytes or PPC primary opcodes. Memory counts inferred from opcodes are
partial and do not measure address locality. For matched throughput runs
use -DMACEMU_COUNT_GUEST alone. Delta guest_executed over wall or process
CPU time counts 68K dispatches including translated instructions and PPC
decoded block sizes. The counter introduces overhead. Keep it out of
production comparisons and never equate it to completed frames.

Run both tests/bookmac/run.sh scripts after building. Exercise Doom II
attract mode and Duke Nukem 3D's Options → Play Recording → Duke Files →
Demo 1. Check multiple captures for motion, repeat in reverse order with
cooldowns, compare frame intervals, check HDMI samples and underruns,
and verify clean quit. Exclude stationary or throttled samples from
speed conclusions and record any failures separately.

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

For diskless fixed-work builds, MACEMU_BENCH_CASE=word selects an
indexed MOVE.W on Basilisk II or an immediate LHZ on SheepShaver. Use
scaled or displaced for the 68020 brief index and signed d16 forms.
Use unary for a PPC NEG, EXTSB and multiplication loop. The rotate case
can now be selected directly by name. The test runner uses native mode
by default. Set MACEMU_BENCH_MODE=adaptive for adaptive measurements.
For the dedicated diskless fixed-work builds, set MACEMU_BENCH_CASE=stream
on Basilisk II for a sequential postincrement scan, or use post for the
per-byte rewind control. On SheepShaver, MACEMU_BENCH_CASE=raster tests
a guarded byte lookup self-loop. The runner selects transfers for that
native case. See ARM64-RESULTS.md for the measured regressions.

The PPC fast lookup assumes an immutable decode entry for its lifetime.
Reassign its thread-local serial on every decode, including storage reuse.
Frame reference reuse requires unchanged host mapping, guest RAM extent,
stack and TOC. Recheck code-page protection before every store. A cache
hit never substitutes previously read data for a new guest memory read.

### Experimental multi-block ARM64 execution

Build only on the arm64-jit branch as described above. Leave
MACEMU_MULTI_BLOCK unset for the earlier behavior. Use disposable disks.

* Set MACEMU_ARM64_LEAF=verify and MACEMU_MULTI_BLOCK=1 to compare the
  native blocks with interpreter state at each edge. Inspect block_errors
  and linked_blocks. A zero link count means the workload did not test
  this path. The verifier checks individual blocks. The additional PPC
  cycle emitter is tested by the block suite and fixed-work checksums.
* Use MACEMU_ARM64_LEAF=1 with MACEMU_MULTI_BLOCK=single as the control
  with the same PPC candidate set. Change single to 1 for linked execution.
  Use MACEMU_ARM64_LEAF=0 with both switches otherwise unset to measure
  the interpreter in the same experimental executable.
* On Basilisk II a link requires a warm matching destination, unchanged
  instruction words, an eligible RAM operand and sufficient remaining
  ticks. On SheepShaver the decoder resolves the successor through the
  current block cache and validates the decode identity. The prefix may
  return to interpretation within the successor. Integer compare/BC tails compute
  the CR field and branch together. Verification runs the original
  handlers and checks CR, PC, LR and CTR. Pending interrupts stop linking.
* For two or three direct PPC branches forming a closed cycle, a separate ARM64
  routine can run up to eight additional laps. It uses only straight-line
  GPR code with stable checked RAM reads. It polls pending flags before
  every block and returns the exact number completed. A partial lap
  resumes at the first unfinished block. Check paired_blocks separately.
  Stores, conditional exits, changed decode identities and cross-block
  address dependencies exclude this path.

Ordinary traces stop after seven successors. Inspect trace_extensions
for edges beyond the first successor, branch_fast for specialized
branches, forwarded for skipped register loads and fast_hits for successful
68K span checks or PPC candidate hits with the integer probe. The PPC
cycle emitter retains matching register assignments across interrupt
checks. To experiment with carrying a 68K register through X0/W3, add
-DMACEMU_68K_CARRY to the Basilisk II C++ flags and rebuild newcpu.cpp.
The regression executable exercises this even in a default build.

Run the existing regression scripts and the following diskless tests once
per architecture with a MACEMU_FIXED_WORK executable and its matching ROM.

```sh
for workload in multi trace
do
    MACEMU_BENCH_CASE=$workload bash BasiliskII/tests/bookmac/fixed_work.sh /path/to/benchmark /path/to/ROM
done
```

Each test skips a trap on each forward edge and checks two million whole
loops after warmup. It requires matching checksums, zero errors, native
work in enabled modes and at least 99% successful forward links in the
linked modes. Interrupts can legitimately force an ordinary dispatch.

### Conditional rendering experiments

Use the Linux ARM64 experimental branch, disposable disks and the
multi-block settings above. Start a new process for each selection.
Set MACEMU_MULTI_BLOCK=1 and MACEMU_ARM64_LEAF=pixels to bypass
general block translation and translate only the selected rendering
loops. Use MACEMU_ARM64_LEAF=verify for interpreter comparisons or
MACEMU_ARM64_LEAF=1 to include the general block translator.
The default remains off.

| MACEMU_PIXEL_LOOPS | Selection |
| --- | --- |
| unset or 0 | No rendering kernels |
| control | Count recognized candidates without running the kernels |
| 1 | 68K indexed textures and doubled rows, PPC texture steps, palette columns, affine steps and packed display rows |
| all | Also enable 68K masked columns, PPC paired stores and the PPC word-store loop |

With `MACEMU_PIXEL_LOOPS=all`, set `MACEMU_INDEXED_SPANS=1` to add
the 68K indexed double-row and PPC signed texture sample loops.
Use `MACEMU_INDEXED_SPANS=only` to isolate those two paths. Unset it
to retain the earlier pixel selection. Each setting needs a new process.
Use `MACEMU_ARM64_LEAF=verify` with `MACEMU_MULTI_BLOCK=1` first.
Check the `span_loops` delta during Duke 3D and require zero `block_errors`
and `leaf_errors`. A zero delta is a coverage miss. Compare presentation
and power in separate runs with `MACEMU_ARM64_LEAF=pixels`.

Use all for the selective configuration measured in the latest trials.
For the interpreter baseline set MACEMU_ARM64_LEAF=0 and
MACEMU_MULTI_BLOCK=0. Keep the binary, game recording, governor,
frequency ceiling, display mode, brightness and audio device identical.

Both emulators can check the live 8-bit framebuffer for changes immediately
before the SDL2 texture upload on the video interrupt. On Linux ARM64 the
selective pixels configuration above enables this with pixel loops set to
1 or all. Other configurations retain the threaded scan by default.
Set `MACEMU_VBL_SCAN=1` in **both** processes to isolate translator
performance, or use `MACEMU_VBL_SCAN=0` to measure the older scan.
The override selects the scan independently of CPU translation. It only
applies to modes with a direct 8-bit SDL2 surface, a shadow buffer,
no VOSF and at most one tick per refresh. It is evaluated at mode setup.
SheepShaver scans before running the guest video interrupt service.

The SDL2 presentation test in `BasiliskII/tests/bookmac/run.sh` uses
a software renderer to exercise damage and late writes without a guest.
For game tests, compare changed texture content at the same stage of a
recording. Counts of SDL calls include partial changes and can give a
different ranking. See the [presentation results](ARM64-RESULTS.md#basilisk-ii-presentation).

The 68K path checks the complete opcode sequence on entry. It checks
memory on each iteration and excludes writes to the matched code.
PPC classifies decoded sequences and rejects writes to decoded pages.
Display writes use the current video mode and bounded spans. The PPC
packing loop keeps its scratch word pair separate from the output rows.
Self-loops default to eight iterations per batch. On SheepShaver only,
`MACEMU_PACK_BATCH=16` permits up to sixteen iterations of the packed
row loop. Every iteration checks the new addresses and pending
interrupts. Other loops retain their limits. The longer batch has mixed
results and remains opt-in. The verifier runs the interpreter on live
state and checks the staged outputs, modified registers and branch exit.
Track pixel_candidates, pixel_loops and block_errors. more_loops counts
masked columns on Basilisk II and packed row iterations on SheepShaver.
Unmatched code and failed guards fall back to existing paths.

### SheepShaver presentation and optional row batching

On the experimental branch, use the following settings for the selective
JIT comparison. Restart the emulator after changing any option.

```sh
export MACEMU_ARM64_LEAF=pixels MACEMU_MULTI_BLOCK=1
export MACEMU_PIXEL_LOOPS=all MACEMU_INDEXED_SPANS=1 MACEMU_VBL_SCAN=1
unset MACEMU_PACK_PRESENT MACEMU_PACK_NATIVE MACEMU_PACK_BATCH MACEMU_SPAN_BATCH
```

SheepShaver can now present a completed packed copy when a video
interrupt found no changes. The next matching seven-instruction tail must
finish the outer loop and write the last eight bytes of both final rows.
With no pending interrupt, the renderer thread checks for damage once
more. This opportunity expires on use, at the next VBL or at display
teardown. Guest interrupt timing stays the same. The feature requires
the selective pixel JIT, all pixel loops and an eligible synchronized
8-bit display. Set `MACEMU_PACK_PRESENT=0` to reproduce the old behavior.
Unset it or use `1` for recovery. Compare `packed_attempts` with
`packed_presents` to distinguish checks from actual uploads.

Two more experiments default to off. Enable them individually.

* SheepShaver's `MACEMU_PACK_NATIVE=1` translates up to eight packed
  iterations in one ARM64 loop. Add `MACEMU_PACK_BATCH=16` for sixteen.
  It validates the source, scratch space and both destination spans
  before entering, excludes decoded code from writes and checks for
  pending interrupts on each iteration. Check the `packed_native` delta.
* Basilisk II's `MACEMU_SPAN_BATCH=1` reuses an indexed-row opcode match
  for up to eight DBRA iterations. Each pass rechecks memory and excludes
  writes to the matched instructions. Branch exit, tracing, special flags
  or the tick budget end the batch. Check `span_repeats` for extra passes.

Verify each path with `MACEMU_ARM64_LEAF=verify` and inspect both error
counters before measuring in pixels mode. See the
[BookMac results](ARM64-RESULTS.md#sheepshaver-presentation-and-row-batching)
for game comparisons and the standalone fixed-work command.

### Dispatch testing and a consolidated BookMac build

These changes remain local to the experimental ARM64 branch. Rebuild
SheepShaver from a clean tree after changing the CPU header. The CPU
object now contains a per-instance bound on the decoded block length.
Compare the following revisions with identical settings and fresh
processes. Use the same ROMs and disposable guest disks.

| Revision | What to measure |
| --- | --- |
| `8c944eb7` | Starting selective JIT with packed presentation recovery |
| `5b3fe5e0` | Basilisk II opcode filter in pixels mode |
| `aa083031` | SheepShaver inline lookup of a cached block |
| `ac38c058` | SheepShaver bounded invalidation in addition to inline lookup |

In SheepShaver, compare deltas of `range_indexed` and `range_requests`
to check coverage. The PPC lookup and invalidation changes apply in
experimental ARM64 builds even with translation switched off at runtime.
For a true control use the earlier executable. Run the cache comparison
and both emulator suites before recording game results. See
[CPU execution and dispatch](ARM64-RESULTS.md#cpu-execution-and-dispatch).

### Register transfers and adaptive pacing

These are independent, default-off options in the experimental Linux
AArch64 build. Use a clean build of both emulators and the
[selective settings](#sheepshaver-presentation-and-optional-row-batching)
above. Set `MACEMU_RETRY_VIA=1` for SheepShaver. Restart after each
change and leave `MACEMU_IDLE_PACING`, `MACEMU_TICK_WAIT` and
`MACEMU_POLL_BACKOFF` unset to isolate the new controls.

| Test | `MACEMU_REGISTER_JIT` | `MACEMU_ADAPTIVE_PACING` |
| --- | --- | --- |
| Same binary control | 0 | 0 |
| Register transfers | 1 | 0 |
| Counter pacing | 0 | 1 |
| Both | 1 | 1 |

* The register translator requires `MACEMU_MULTI_BLOCK=1` and
  `MACEMU_ARM64_LEAF=pixels`. For correctness testing substitute
  `MACEMU_ARM64_LEAF=verify`. The interpreter commits the instruction
  while the native kernel works on a private destination. Check
  `register_checks`, `register_moves`, `register_words`, `block_errors`
  and `leaf_errors` in the running test process. Use native mode for
  timing. Verification runs additional work.
* The new kernels cover 68K MOVEM.L saves and restores on A7 and PPC
  LMW/STMW with at least four registers. They specialize the mask and
  direction and swap big-endian words in groups of four where possible.
  The cache holds up to 64 kernels per instance. Unsupported masks,
  misalignment, failed memory guards and cache misses that cannot be
  compiled use the original instruction handler.
* Pacing can run independently on supported Linux ARM64 interpreters
  with the glibc condition wait path. It watches the completed result
  of short 68K and PPC counter accessors. Three regular increments and
  a burst of 24 repeated reads are required. The observed value can be
  any word matching that pattern, so keep this experimental.
  Each timeout allows the next request to grow from 100 to 200 to
  400 microseconds. A signal resets this growth. The requested budget
  per counter value is 4.8 ms. The scheduler can wake the thread later.
  Waits require a fresh tick deadline 3.5 to 14.5 ms away.
  No guest instruction is skipped and no frame cap is applied.
  Inspect deltas of `pace_reads`, `pace_waits`, `pace_timeouts` and
  `pace_elapsed_us`. Zero waits can be expected in a busy renderer.

See the [BookMac measurements](ARM64-RESULTS.md#register-transfers-and-adaptive-pacing)
before selecting a default.

### Consolidation checklist

The local `bookmac-efficiency` tip `6d2f698e` carries the standalone
display and timing options on top of the `bookmac` stability changes.
For a future consolidated fork, preserve its interpreter build as a
reference. Reconcile the following differences before enabling the JIT.

* Keep the release defaults for synchronized 8-bit scans, the SheepShaver
  VIA retry and tick handling. The experimental runs explicitly selected
  synchronized scans and VIA retry. Check the release guards in
  `tick_wait.h` when combining the builds.
* Retain optional idle pacing and the guest idle hint. Test clean scans,
  palette updates, wake, input and depth changes with both CPU paths.
* Keep a selectable interpreter fallback. Rebuild monitoring profiles
  from the final binaries and verify audio, serial traffic, restarts and
  shutdown under load before deployment.
* Evaluate pacing separately from translation. For an efficiency setting,
  measure joules for fixed guest work or sustained target-rate playback.
  For a speed setting, compare completed work per second. Check input
  latency and audio in both cases, including on a thermally constrained
  enclosure. The current trials do not establish two reliable presets.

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
