# BookMac ARM64 review · 15 December 2026

See the [24 December register and pacing tests](#register-transfers-and-adaptive-pacing),
the [23 December CPU and dispatch results](#cpu-execution-and-dispatch),
the [22 December SheepShaver fix](#sheepshaver-presentation-and-row-batching),
the [19 December presentation tests](#basilisk-ii-presentation)
and the [earlier normal-frequency trials](#normal-frequency-tests)
for follow-up results on the experimental branch.

**Keep the production emulators.** The experimental path passed the
selected correctness checks. It did not deliver a repeatable throughput
or energy advantage. The results below apply to source f37594e7 on
arm64-jit. See [build and test controls](BOOKMAC-HISTORY.md#experimental-linux-aarch64-blocks).

## 1. Gameplay profiles

Captured moving Doom II attract mode and Duke Nukem 3D Demo 1 on
temporary System 7.5.5 copies. Inspected first, middle and late frames.
Doom's 68K MOVE.B D4,D2 accounted for 5.5% and ROL.L #8,D2 for 4.1%.
TST followed by BEQ or BNE was a common candidate for a whole block.
Duke included frequent indexed moves and DBRA. Memory-source MOVE
accounted for 16.6% and 23.3% respectively. PPC LWZ was 21.7% and 7.1%,
with LBZX at 4.8% and 9.0%. These are opcode-derived lower bounds on
data traffic. The instrumented SheepShaver Doom sample reached the heat
cutoff in two seconds. Use these profiles for targeting only.

## 2. Basilisk II translation

Bounded TST-led blocks include their short conditional exit. The first
experiment also used individual native leaves. Duke's presentation rate
fell to 31.33/s. Isolation runs showed 52.32/s with experiments off,
50.93/s with pacing and graphics, and 33.14/s with translation alone.
Removing leaf dispatch and narrowing entry recovered most of the loss.
The limited decoder cannot translate general 68K code.

## 3. RAM and registers

Dirty guest registers stay in ARM64 registers until exit. Only checked
ordinary RAM reads reach native code. Tests cover low memory, alignment,
the last valid word, big-endian order, stale code and register dependencies.
Final Basilisk II verification through the interpreter checked 2,164,792
guest operations in Doom and 662,162 in Duke. These included 13,768 and
38 guarded loads. No mismatches were reported. Coverage in Duke remains
particularly small. Indexed addressing, general stores and MMIO remain
on the interpreter.

## 4. SheepShaver

Short native calls often accomplished just one load. Grouping consecutive
LWZ instructions reduced overhead. The final verification runs checked
436,317 operations including 431,470 loads in Doom, and 75,614 operations
including 74,711 loads in Duke. No mismatches were reported. Tests include
a dependent base, an invalid second word, branch and link updates, and
100,000 randomized arithmetic cases. The limited subset leaves most
execution in the interpreter.

## 5. Pacing and graphics

Glider PRO used the earlier experimental build with translation off. In
one 10-second pair per emulator, timed waits fell from 16,741 to 11,847
on Basilisk II and 10,388 to 7,597 on SheepShaver. Presentation rates
stayed within 0.2/s of 30. Process CPU fell from 10.59% to 10.39% and
43.15% to 41.76% respectively. Power fell about 0.08 W in each pair.
These small changes need longer independent tests. Doom and Duke did
not trigger the recognized poll wait in the comparison runs.

Three 1,500-iteration trials at 640×480 with one byte per pixel showed
median dense scan and copy time dropping from 74.24 to 55.88 µs when
batching adjacent spans. A single changed tile per row rose from 30.82
to 33.81 µs. The microbenchmark uses a copy callback, which excludes
GPU presentation and palette conversion. Both switches remain opt-in.

## 6. Production comparison

Each cell gives production → candidate. Two successful cooled runs per
cell, about 7 seconds for Doom and 5 for Duke. Timing enabled in both,
candidate includes translation, batching and backoff. AC power, unchanged
PWM, disconnected VNC client and isolated guest disks. CPU uses one core
as 100%. Watts measure board output power as reported by Battery Monitor.
Temperature is the average SoC reading. SDL presentations include redraws
and cannot establish game FPS. The full-upload sampling probe missed
partial updates and was discarded.

| Guest and game | SDL presents/s | Process CPU % | W | °C | Mean p95 gap ms |
|---|---:|---:|---:|---:|---:|
| Basilisk II Doom II | 37.82 → 38.16 | 89.69 → 87.96 | 9.71 → 9.78 | 79.34 → 78.95 | 50.09 → 50.06 |
| Basilisk II Duke 3D | 52.10 → 50.08 | 100.21 → 100.65 | 10.53 → 10.01 | 78.42 → 79.19 | 33.27 → 33.31 |
| SheepShaver Doom II | 34.11 → 33.67 | 89.34 → 87.90 | 9.97 → 9.62 | 79.50 → 79.22 | 66.01 → 66.46 |
| SheepShaver Duke 3D | 55.02 → 56.05 | 100.76 → 100.75 | 9.92 → 10.39 | 78.91 → 79.13 | 33.22 → 26.52 |

Separate counter builds measured millions of guest instructions per
process CPU second with translation off → on. One pair each, graphics
and pacing experiments off. Basilisk II measured 92.80 → 92.13 in Doom
and 90.23 → 90.11 in Duke on the focused 68K implementation before
the PPC grouping change. SheepShaver measured 124.97 → 122.24 and
132.14 → 132.29 with grouping. Counters add overhead and include busy
loops. A fixed-work guest timedemo would be a stronger speed test.
Production comparisons preceded the last revision, so thermal variation
and ordering remain possible confounders. No sustained power claim follows.

### Audio and stability

All 16 selected throughput samples and four final shadow checks recorded
nonzero HDMI samples and zero underruns. Both regression suites passed
audio reset, shutdown, reopen, blocked serial I/O and timing checks.
No physical listening test or extended stability qualification was done.

Two failed SheepShaver runs are important independent of averages.

* The installed binary stalled visually in Doom. Ticks went from 5,715
  to 6,508 and callbacks advanced while the screen stayed fixed and
  quit failed. The monitor reported no issue. One stack sampled the
  guest CPU executing arithmetic. This does not establish a deadlock.
* A counter build with translation off stalled in Duke. A three-second
  follow-up showed zero guest ticks, zero presentations and 24 underruns
  while guest instruction counts advanced. The sampled CPU was in a guest
  load. No causal link to audio or to the first freeze is established.

Both required stopping the isolated process. Excluded stalled and
thermally limited samples were retained separately. Repeat runs completed.
Before a merge, prioritize tracing guest PC, interrupt state, render
progress and audio together on a stall. For speed, target longer decoded
blocks with one cheap dispatch and keep the present guards. Require a
fixed-work improvement, repeated cool runs and longer audio, serial,
restart and self-modifying-code checks before enabling native execution.

### BookMac follow-up, 2026-12-16

The Duke stall reproduced with translation disabled. The native interrupt
returned to restored PPC registers with the guest still in 68K mode and
the context at kernel data +0x660 changed from 6 to 0xff800007. A mixed
mode trap then reached the ROM loop at +0x310eac, LR +0x312a74. The guest
clock stopped and audio underruns accumulated. The reason for the early
return is still unknown. The earlier Doom display stall had advancing
ticks and remains open.

The guard in native_return.h requires the observed Old World instruction,
mode, context transition and zero nesting. It restores the saved context
and native mode, leaving queued IRQs intact. Injecting the stale state at
native return 850 reproduced the freeze with the guard disabled. With
the guard enabled, three Duke runs repaired 44, 45 and 45 injected returns.
Eight Duke and two Doom runs without injection plus six counter-enabled
Duke runs exited cleanly with zero measured underruns and no observed
natural repair. These tests used the timing-enabled experimental branch
with translation off, temporary System 7.5.5 copies and read-only games.
They do not qualify a production build.

The 68K translator now handles CMP.L Dm,Dn followed by all 14 short
conditional branches, preserving X and converting ARM carry to borrow.
PPC adds aligned LHZX and LHAX in guarded RAM. No guest stores were added.
Both bookmac test suites passed on AArch64, including 700,000 comparison
cases and all 65,536 halfword values for each load.

| Demo | Verified guest instructions | Native guest instructions |
| --- | ---: | ---: |
| Basilisk II Duke 3D | 3,493,540 | 4,680,348 |
| Basilisk II Doom II | 7,623,082 | 20,569,688 |
| SheepShaver Duke 3D | 33,395 | 91,817 |
| SheepShaver Doom II | 85,254 | 85,374 |

Counts are deltas across all translated blocks in 14 s Duke and 7 s Doom
samples. They do not isolate the new opcodes. Verification reported zero
divergences. All eight runs showed moving gameplay, zero measured audio
underruns and clean exits. All except native Basilisk II Doom showed the
thermal soft limit during sampling. Do not infer speed or energy savings
from these counts. Keep translation opt-in and separate from production.
### ARM64 development branch, 16 December 2026

Median thread CPU ms for two million fixed iterations, five runs per mode
after warm-up. Every checksum matched. The rotate workloads repeatedly pack
the same byte. These are favorable synthetic loops. The first 68K version
took 123.31 ms against 101.65 ms interpreted. Fusing the test and branch
made the difference. PowerPC benchmarks preceded the final guarded reads.

| Loop | Interpreter | Native | Ratio |
| --- | ---: | ---: | ---: |
| 68K integer | 128.80 | 76.53 | 1.68× |
| 68K byte packing with fused branch | 101.71 | 68.73 | 1.48× |
| PPC integer | 50.89 | 15.88 | 3.20× |
| PPC rotate and insert | 61.74 | 27.21 | 2.27× |

Native guest instruction coverage equals the delta of block_ops divided
by the delta of guest_executed. Counted gameplay samples lasted 3–7 s
because of heat. Every final game comparison hit the thermal soft limit.
The results do not establish game acceleration or energy savings.

| Demo | Native coverage | Verified coverage |
| --- | ---: | ---: |
| Basilisk II Doom II | 11.89% | 12.07% |
| Basilisk II Duke 3D | 0.73% | 0.75% |
| SheepShaver Doom II | 0.084% | 0.094% |
| SheepShaver Duke 3D | 5.36% | 5.86% |

All four final checks recorded zero translator mismatches and no underruns.
SheepShaver Duke reached 0.142% before adding guarded loads after arithmetic.
The sampled Doom PPC blocks include floating-point transfers, stores and
function prologues. Duke uses multiply, shifts, indexed reads and stores.
Further work should measure per-block dispatch cost before enabling more
short blocks. Indexed stores need precise side exits and invalidation.

One early SheepShaver Duke verifier run at the rotate stage reported an
illegal instruction at 0x5046d35c (0x0f030000) followed by SIGSEGV even
though the wrapper returned status 0.
Two retries and the later guarded verifier and native runs completed.
Causation remains open. Keep the experimental builds out of production.
A Basilisk II Duke run needed a second quit command. Its Finder capture
also showed Gateway not running. Serial regression tests passed but live
Gateway continuity was not qualified in these disposable guests.

### ARM64 six-stage trial on BookMac, 16 December 2026

The earlier Duke verifier fault began at 0x5046d35c with 0x0f030000.
The same word is present in the running production ROM and its alias.
It is a conditional PowerPC immediate trap on r3 != 0. The captured
register dump comes after control transferred to low addresses. The
value of r3 at the first trap is unknown. With ignoreillegal enabled,
the old handler already advanced past it. Handling an untaken trap
directly corrects decoding but cannot establish why execution went
astray. Taken traps still use the configured policy. First-fault logging
now records PC, opcode, LR, CTR, CR and selected registers. Two Duke
replays on the diagnostic build and all follow-up sessions exited cleanly.
The original failure remains unresolved.

Each stage passed its own AArch64 block tests before the next change.
The additional guest programs exercised paths absent in the demos.
Both final regression suites passed. The tests include cache range,
interrupt predicates, memory guards, blocked audio and serial I/O.

| Stage | Checks |
| --- | --- |
| Indexed stores | Four store forms, alignment, RAM limits, base update and byte order |
| PowerPC branches | 6,912 combinations of condition, counter, target and link behavior |
| 68K loops | All 65,536 counter values across four addressing forms including A7 |
| Floating point | 30,000 exact arithmetic cases with sign operations and rejected inputs |
| Loop chaining | Pending interrupt, 10,000 read-loop trials, 20,000 store-loop trials and address alias rejection |
| Adaptive mode | Sampling, temporary bypass and retry. 18,516 timed pairs across measured game windows and two bypass decisions |

Median thread CPU milliseconds for two million iterations after warm-up,
five interpreter and five native samples per row. All checksums matched.
The final two PowerPC changes were remeasured on the store and float
workloads. Measurements include dispatch and benchmark accounting.
Chaining amortizes that overhead, so these ratios cannot predict game FPS.

| Guest loop | Interpreter | Native | Ratio |
| --- | ---: | ---: | ---: |
| 68K arithmetic | 137.65 | 90.62 | 1.52× |
| 68K rotate | 112.14 | 82.94 | 1.35× |
| 68K indexed byte and DBRA | 90.99 | 83.92 | 1.08× |
| 68K post-increment and DBRA | 81.26 | 79.23 | 1.03× |
| PPC arithmetic | 46.56 | 6.99 | 6.66× |
| PPC rotates | 59.79 | 9.18 | 6.51× |
| PPC counted stores | 63.28 | 7.59 | 8.33× |
| PPC exact floating point | 61.72 | 59.24 | 1.04× |

The initial store and float versions took 87.79 and 69.40 ms respectively.
Only stable data addresses qualify for the fast counted-store path. General
indexed stores still repeat the RAM checks.

Thirteen demo sessions across revisions recorded zero audio underruns,
zero reported mismatches and no repeat fault. Actual gameplay was checked
in captured frames. The thermal soft limit affected all 3–7 second windows.
Latest adaptive block_ops / guest_executed, including sampled shadow work,
was 11.41% and 0.73% for Basilisk II Doom II and Duke 3D, and 0.057% and
5.95% for SheepShaver. The final Duke adaptive sample included 22,000
translated stores. There were no counted branches, chained instructions
or floating-point chains in those final game windows. There is no evidence
yet of a sustained game throughput or energy improvement. Keep JIT opt-in.

### SheepShaver transfer and rendering experiments, 2026-12-16

Each step ran on BookMac with a disposable guest, the Doom II demo and
a Duke 3D recording. Frame captures confirmed gameplay. Use the counting
build and compute coverage from deltas of block_ops / guest_executed.
The verifier includes older blocks and commits interpreter results.
The isolated transfers mode commits only the new native paths.

* Double transfers ran in both games. The isolated samples included 101
  transfers in Doom and 12,880 and 24,296 in two Duke runs.
* Adding stack setup and register saves brought isolated coverage to
  16.23% in Doom and 0.42% in Duke in short samples.
* Shifted lookups and pixel packing reached Duke. Doom needed ADDC with
  staged XER carry. Two Doom verifier samples missed the rendering prefix
  until it had separate cache slots from the older blocks.

| Final sample | Seconds | Coverage | Rendering prefix instructions | Double transfers |
|---|---:|---:|---:|---:|
| Doom II verify | 3.01 | 12.63% | 5,536,590 | 0 |
| Doom II transfers | 5.01 | 17.33% | 9,053,970 | 0 |
| Duke 3D verify | 7.01 | 8.55% | 48,474,128 | 26,314 |
| Duke 3D transfers | 7.01 | 8.17% | 55,335,338 | 36,636 |

Both final verifier runs had zero mismatches. All four runs had zero
audio underruns and clean exits. The thermal soft limit was active.
These samples establish coverage only. They cannot establish a speedup,
energy savings or prolonged stability.

Duke stopped progressing twice in three early combined native attempts,
then once with isolated rendering before the carry change. Guest ticks
and audio callbacks continued. The interpreter control and isolated retry
both finished. No root cause was established. Retain opt-in status and
test repeated matched replays with independent guest progress checks.

### Duke 3D interrupt recovery and matched replays, 16 December 2026

Tested through ae8e0037 on BookMac. Keep translation opt-in. Use disposable
guests for all experiments. The two interrupt fixes and the shared timer
change can be evaluated separately from the translator.

#### Freeze evidence

* A combined replay took the ROM trap at 0x5046d35c with r3 = 1. The
  interrupt trace showed the native register pointer changing from
  0x68fff400 to 0x68fff100 after a stale return. Injecting a stale pointer,
  mode and context caused a low-address fault with the prior repair.
  Restoring the pointer under the existing Old World guard survived three
  injected replays.
* The interpreter then froze naturally on Duke. At 41 seconds a repair
  coincided with the guest clock stopping at 5014. Pending IRQs accumulated
  and the 68K save frame held 0x821 in r25. Reproducing that level in the
  stale frame stopped both ticks and presentation. Correcting just the
  level bit in the running test guest restored 59.88 ticks and 46.15
  presents per second. Audio recovered after 355 underruns. The final
  repair requires the known stale pointer and an exact 0x820 to 0x821
  transition. All three injected controls (off, transfers, combined)
  recorded one repair each, moving video, zero measured underruns and
  clean shutdowns. The source of the original interrupted return is open.
* A separate Doom stall had a moving Mac clock, a static framebuffer and
  active Time Manager deadlines over 130 seconds overdue. The shared
  POSIX implementation now publishes and waits for deadlines under the
  same mutex. This removes unsynchronized deadline access and dependence
  on suspend/resume signals. Both emulator regression suites exercised
  5,000 deadline advances and 20 shutdowns apiece. The original signal
  interleaving was not captured. Earlier silent Duke stalls could share
  this mechanism. A separate intermediate Duke run exited unexpectedly
  around nine seconds without a PPC fault. Its cause remains unknown.

#### Final gameplay measurements

Same counting binary, timing and VIA retry enabled, disposable 7.5.5
copies, read-only games, no VNC clients. An SDL input harness selected the
demos. Frame captures verified gameplay. The temporary CPU ceiling was
1.8 GHz with an 85°C sampling cutoff and cooldowns. Some windows still
reached thermal limits. The normal 2.4 GHz ceiling was restored.
Two pairs per game in opposite order, averaged over the first 30 seconds
of each Doom replay and 27 seconds of each Duke replay. Whole-device output
power includes the display. Presents count SDL updates. Guest instruction
rate includes polling and varies with game state.

| Game | Mode | Presents/s | Guest M instructions/s | W | °C |
|---|---|---:|---:|---:|---:|
| Doom II | off | 34.94 | 73.94 | 9.50 | 82.06 |
| Doom II | transfers | 35.58 | 71.38 | 9.42 | 82.11 |
| Duke 3D | off | 47.80 | 83.85 | 9.73 | 82.54 |
| Duke 3D | transfers | 48.07 | 75.95 | 9.61 | 82.31 |

Ten final gameplay windows (two verifier and eight comparison runs)
totaled about 395 seconds. They recorded zero measured underruns, zero
verifier mismatches and no natural repairs. One Duke interpreter log
reported eight recovered underruns outside its measured window. All
ten returned to Finder and exited cleanly. These runs cannot establish
long-session reliability. Basilisk II had regression testing only.

The isolated translator reached 14.41–15.42% coverage in Doom and
8.26–9.67% in Duke across the full native windows. It recycles clean
register inputs, packs four STMW/LMW words per NEON transfer, and
recognizes stack restoration with ADDI or ADDIC and MTLR. The verifier
checked the link register and carry. Screen update rates were close,
power differences were small and CPU use stayed similar. There is no
demonstrated application speedup. Profile dispatch, opcode matching and
address preflight with fixed guest work before widening the decoder.

### BookMac fixed-work comparison, 17 December 2026

Compared with 0500b8bc. Five timed runs per mode and one verifier run per
case. Each run uses 50,000 warmup iterations followed by 2,000,000 guest
iterations. Median thread CPU milliseconds at a 1.8 GHz maximum. Every
checksum matched and all verifier error counts were zero. No active
throttle flags at the case boundaries in the final series.

| Guest workload | Previous native | Revised interpreter | Revised native |
| --- | ---: | ---: | ---: |
| 68K loop | 123.61 | 190.40 | 84.33 |
| 68K rotate | 111.30 | 146.71 | 68.59 |
| 68K indexed byte | 113.81 | 125.88 | 78.60 |
| 68K postincrement with rewind | 107.34 | 113.46 | 131.07 |
| 68K sequential bytes | — | 115.58 | 80.68 |
| PPC loop | 9.14 | 62.60 | 8.56 |
| PPC rotate | 12.57 | 76.85 | 11.96 |
| PPC store | 10.52 | 71.25 | 9.93 |
| PPC floating point | 93.04 | 78.27 | 85.78 |
| PPC raster lookup | — | 43.50 | 93.48 |

The old 68K fixed-work harness disabled chaining even for cases where it
could run in a normal build. The new harness observes warmup and exit
boundaries during chaining. Changes in that column include the harness
difference. The post case deliberately resets A0 after every byte. The
stream case checks a changing byte pattern and the pointer at each
dispatch boundary. Neither the frame-address cache nor opcode matching
was timed in isolation. No game throughput or power gain is established.
Keep the raster, float and short postincrement cases experimental.

The separate stability-755 candidate had a guest illegal instruction on
quit in one Duke run following a naturally repaired stale return. The
causal link is unknown. Five instrumented repeats and a test injecting
44 stale returns exited cleanly. Keep both branches out of production.

### BookMac adaptive selection and long prefixes, 17 December 2026

Through c1242d57. Experimental branch only. Adaptive now requires a timing
margin, bypasses a repeated postincrement address and short TST/DBRA tails,
and skips floating-point blocks of six guest instructions or fewer. The
raster path remains isolated in transfers mode. For fixed-work builds use
MACEMU_BENCH_CASE=longfp or longraster with fixed_work.sh. The first case
checks arithmetic plus unary propagation and FPRF. The second performs
five guarded lookups per iteration.

Median thread CPU milliseconds for two million rounds on BookMac, five
measurements per mode following verification, rounded to 0.1 ms.

| Work | Interpreter | Native |
| --- | ---: | ---: |
| Long FP before forwarding | 97.6 | 119.5 |
| Long FP with D0 forwarding | 97.6 | 67.5 |
| Long raster | 124.3 | 97.8 |

Adaptive 68K medians over three runs were 79.4 ms indexed and 81.5 ms
streaming versus 126.4 and 115.6 ms interpreted. The rewound byte case
still took 171.2 versus 114.7 ms despite zero native operations. Dispatch
itself costs time. Further work should avoid probing rejected sites so
often. These results do not measure application speedups or energy savings.

In Duke, the 180 s SheepShaver verifier recorded 583,721,109 block
instructions without a mismatch. Separate 170 s runs completed for
SheepShaver transfers in Doom II and both adaptive emulators in Duke.
Adaptive paused 65 times on SheepShaver and three on Basilisk II. These
were isolated guest copies with a 1 GHz ceiling and thermal limits.
The JIT runs predate the separate stability-755 timer retry and must not
be treated as qualification for a combined build.

### Adaptive lookup comparison on BookMac, December 17, 2026

Compared 58ce8ae4 and b45c8d6a on the same Pi. A 1.8 GHz maximum applied
only during this fixed-work comparison. At the sampled boundaries there
were no active throttle flags. Each case passed verification with matching
checksums over two million timed iterations per run. Median CPU ms from
five timed runs in each mode, rounded to two decimals.

| Basilisk II | Old adaptive | Revised adaptive | Revised interpreter |
| --- | ---: | ---: | ---: |
| Rewound byte | 169.52 | 124.29 | 116.97 |
| Sequential byte | 84.75 | 81.98 | 120.30 |
| Indexed | 78.15 | 78.90 | 129.12 |
| Rotate | 69.09 | 69.13 | 151.98 |
| Loop | 85.94 | 86.42 | 196.70 |

The rejected byte workload used zero native operations and took about
27% less CPU time with the new filter. It still cost about 6% more than
interpretation. The other measurements show no comparable improvement.
These numbers only measure the targeted 68K change. The independent
SheepShaver interrupt fix lives on stability-755.

### BookMac ARM64 coverage and loop selection, 18 December 2026

All JIT tests used the experimental branch. The timing and interrupt
fixes were brought into it independently. Production remains on the
interpreter. Measurements used a 1 GHz ceiling and cooldowns. The
application controls used the same experimental executable with
translation disabled, so they do not measure the cost of compiling
translation support into the executable.

New 68K paths include MOVE.W postincrement, byte/word/long signed d16
loads and brief scaled indexes for 68020 and later. PPC adds immediate
LBZ/LHZ/LHA and non-recording NEG/EXTSB/EXTSH. The verifier compared
register and memory effects with the interpreter. Across the four
32-second game windows for the expanded instruction set it checked
313,973,263 translated instructions without reporting a mismatch.
The verifier runs more paths than adaptive mode. The final policy
restricts PPC to direct self-loops, skips 68K CMP/TST entries and
avoids repeated probes except for likely loops and packed rotations.

Each diskless case used 50,000 warmup rounds followed by two million
timed iterations. Median thread CPU ms over five runs per mode, alternating
order. Every checksum matched and each adaptive case used native code.

| Emulator and case | Interpreter | Adaptive |
| --- | ---: | ---: |
| Basilisk II indexed byte | 222.62 | 152.77 |
| Basilisk II indexed word | 224.46 | 153.68 |
| Basilisk II scaled word | 224.63 | 153.88 |
| Basilisk II displaced word | 208.11 | 148.80 |
| Basilisk II streaming byte | 210.90 | 154.40 |
| Basilisk II integer loop | 327.17 | 164.43 |
| Basilisk II rotate | 260.36 | 129.67 |
| SheepShaver immediate word | 124.28 | 20.76 |
| SheepShaver integer loop | 116.93 | 22.07 |
| SheepShaver unary | 118.26 | 13.86 |
| SheepShaver counted store | 134.86 | 55.75 |
| SheepShaver long FP | 248.56 | 224.64 |

The first narrow policy rejected alternating rotate addresses, taking
274.31 ms with zero native instructions. Allowing packed rotations
restored the gain. PPC single-lap samples repeatedly suspended chains
that amortize dispatch across 32 laps. Retaining shadow comparisons
but excluding these samples from cost decisions cut the median immediate
word case from 60.77 to 20.76 ms.

The following paired 32-second intervals include the Doom II attract
sequence and Duke 3D Demo 1. Captured frames confirmed motion. The
numbers are SDL presentations per second and mean whole-device watts.
They include capture overhead and different starting phases. Presentation
rate alone cannot establish application throughput.

| Workload | Off / adaptive presentations/s | Off / adaptive W |
| --- | ---: | ---: |
| Basilisk II Doom II | 29.95 / 31.26 | invalid / 8.72 |
| Basilisk II Duke 3D | 24.83 / 22.58 | 8.77 / 8.80 |
| SheepShaver Doom II | 32.39 / 31.61 | 8.77 / 8.75 |
| SheepShaver Duke 3D | 35.23 / 34.11 | 8.85 / 8.88 |

The Basilisk II Doom control rerun gave 30.64/s and 8.46 W. The Duke
adaptive run had two recovered stalls, with pending interrupts, no
presentations, and callbacks continuing. Guest ticks averaged 57.88/s
and the timer retried 23 times. A repeat gave 24.05 presentations/s,
60.09 ticks/s and no retries. Inspect the entire underrun trace and
the recovery log because the counter resets on recovery.

Finder and Home Control were tested in the foreground for 20 seconds
each. Basilisk II process CPU changed from 7.59 to 7.44% and 9.34 to
9.49%. SheepShaver changed from 16.13 to 15.09% and 13.59 to 14.04%.
These are mostly idle windows. No repeatable application energy saving
was established. No chained instructions were observed in the final
game windows. Adaptive SheepShaver executed no translated operations
there, so any differences in those samples cannot be attributed to
native guest instructions. Earlier broader modes did translate code
but also failed to show a consistent game benefit.

Keep translation opt-in. The next useful experiment would measure guest
work in larger multi-block loops with precise interrupt exits and code
invalidation. The data do not support enabling more short prefixes by
default or deploying this branch.

A further 55-second Duke pair on Basilisk II produced 24.96/s and
8.63 W with translation off versus 24.16/s and 8.73 W with adaptive
translation. Both maintained 60.1 ticks/s. All 275 trace samples per
run showed zero underruns, with no timer retry or audio recovery message.
The two earlier interruptions remain unexplained. Short recovered audio
underruns also occurred elsewhere during the longer test sequence.

### Two-block execution on BookMac, 18 December 2026

The experimental branch now links a second translated block and can
emit a bounded two-block PPC cycle. The production binaries were left
unchanged. All comparisons used the same Pi with a 1 GHz ceiling.
Controls used the experimental executable with translation disabled or
with the same candidates and linking disabled.

Diskless median thread CPU milliseconds across five interleaved samples
of two million loops each, after 50,000 warmup rounds. All checksums
matched. Each linked timing sample completed at least 1,999,993 forward
links. Each benchmark exercises different guest instructions, so compare
columns within a row.

| Emulator | Interpreter | Single block | Linked |
| --- | ---: | ---: | ---: |
| Basilisk II | 479.69 | 520.83 | 407.78 |
| SheepShaver | 245.86 | 416.60 | 74.35 |

The first PPC implementation spent 371 ms following individual edges.
Emitting a bounded cycle removed most of that dispatch cost. The new
cycle test checks 10,000 randomized inputs, pending interrupts at entry,
address dependencies, link-register changes and decode replacement.
The test harness consumes synthetic PPC interrupt notifications at lap
boundaries because the diskless workload has no guest OS interrupt handler.

The first three-way comparison used 35-second windows on disposable
7.5.5 images. Captures showed moving Doom II gameplay and the Duke 3D
recording. Duke windows can include the end of loading. SDL presentations
per second measure updates to the host display, not game simulation speed.
Power is mean whole-device output in watts.

| Game | Off | Single | Linked | W off / single / linked | Links |
| --- | ---: | ---: | ---: | --- | ---: |
| Basilisk II Doom II | 27.02 | 25.87 | 26.79 | 8.76 / 8.70 / 8.72 | 2,260,988 |
| Basilisk II Duke 3D | 24.13 | 23.08 | 23.07 | 8.63 / 8.67 / 8.89 | 68,151 |
| SheepShaver Doom II | 29.50 | 27.79 | 27.16 | 8.53 / 8.66 / 8.81 | 85,866 |
| SheepShaver Duke 3D | 33.10 | 28.04 | 28.99 | 8.71 / 8.90 / 8.64 | 432,300 |

The fast PPC cycle counter stayed at zero in both games. Both use
control flow outside the stable direct-cycle subset. The verifier
reported no register mismatches. Finder and Home Control foreground
sessions lasted 20 seconds each. Basilisk II linked about 59,000 edges
per window. SheepShaver linked none in the native desktop samples.
There was no consistent power saving. The first linked Basilisk II Home
Control sample saw a recovered audio underrun. The repeat was clean.

Reverse-order 45-second runs also showed lower presentation rates with
linking enabled. Exclude the two SheepShaver interpreter repeats from
performance conclusions because their final soft-temperature flags were
active. In Basilisk II Duke the traces showed transient tick and frame
stalls with audio IRQs pending under both modes. The timer retried 18
times with translation disabled and 56 times with linking. Each episode
recovered. Inspect traces and logs because the underrun counter returns
to zero after recovery.

A further 60-second Basilisk II Duke pair disabled scheduled mid-window
screenshots but kept the initial motion checks. Both modes sustained
60.11 ticks/s with zero timer retries and no audio underruns. The
interpreter sample ended with a soft-temperature flag. These repeats
do not identify the cause of the earlier stalls. Keep multi-block
execution disabled in production. The fixed-work win depends on tightly
repeated edges that the game traces seldom exercise.

## BookMac multi-block trials on 18 December 2026

The control was the previous two-block JIT (68d4ca93). Each stage adds
to the preceding row. The test ceiling was 1 GHz with the ondemand
governor. Use these figures for comparisons at that ceiling only.
The fixed workloads measure median CPU milliseconds for two million
loops after warmup. Lower is faster. Each enabled run also checked
the final value and link count. A dash indicates no confirmed result.

| Stage | 68K two | 68K three | PPC two | PPC three |
| --- | ---: | ---: | ---: | ---: |
| Control | 403.1 | — | 74.5 | — |
| 1b72d59e longer traces | 431.2 | 577.1 | 75.1 | 558.7 |
| d8f3a5b6 branches | 430.9 | 571.5 | 74.8 | 566.9 |
| cd5b8793 register retention | 455.9 | 647.7 | 67.8 | 561.2 |
| b9b35bdb lookup | 441.0 | 592.7 | 68.4 | 558.0 |
| 2eb41356 three-block cycles and 68K fall-through | 439.5 | 601.6 | 71.2 | 97.5 |
| fd8fff37 optional 68K handoff | 419.1 | 566.4 | 70.9 | 97.3 |
| Interpreter in final build | 490.9 | 685.8 | 277.3 | 381.9 |

The PPC three-block case originally paid a separate dispatch cost at
each transition. Emitting a closed three-block cycle removed most of
that cost. The 68K register handoff saved loads but added a dependency
and selection work across each native call. Removing the entry jump
alone did not recover the loss. The final build disables this by default.
The 68K two-block median remains 4% above the original control. The
interpreter control also varied between runs.

### Guest workloads

Display presentations per second across 32-second demo samples,
followed by average system watts in parentheses. These are short samples
of moving scenes, not guest frame rates. Finder and Home Control each
had separate 20-second windows on the disposable desktop disk. The last
two columns show Home Control presentations per second. Finder stayed at
0 to 0.05 updates per second across these runs.

| Stage | 68K Doom II | 68K Duke 3D | PPC Doom II | PPC Duke 3D | 68K Home | PPC Home |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Control | 28.86 (8.73) | 22.61 (8.78) | 30.33 (8.82) | 28.64 (8.81) | 3.25 | 2.50 |
| Longer traces | 28.83 (8.62) | 23.08 (8.88) | 29.49 (8.88) | 28.20 (8.82) | 3.25 | 1.85 |
| Branches | 29.08 (8.56) | 22.86 (8.92) | 30.01 (8.98) | 28.14 (9.00) | 3.30 | 2.65 |
| Retention | 29.24 (8.68) | 23.05 (8.77) | 29.80 (8.80) | 28.95 (8.61) | 3.60 | 2.50 |
| Lookup | 29.02 (8.45) | 23.02 (8.91) | 30.05 (8.75) | 28.70 (8.97) | 3.00 | 2.35 |
| Three-block cycles | 28.67 (8.73) | 22.80 (8.80) | 30.33 (8.97) | 27.92 (invalid power) | 2.90 | 2.20 |
| Optional 68K handoff | 28.83 (8.74) | 22.86 (8.74) | 29.02 (8.49) | 28.42 (8.91) | 3.05 | 2.00 |

During the lookup stage Basilisk II followed 1,075,885 extra edges in
Doom II and 15,749 in Duke. SheepShaver followed no extra edges in
either demo. Its specialized compare/branch path ran 230,890 and
1,306,639 times respectively. The large PPC fixed-work gain applies
to invariant cycles. The game samples show no consistent improvement
in power or presentation rate. Keep this branch experimental.

The first branch-stage PPC desktop run failed a foreground-window
check and was repeated. A DNS dialog interrupted a later 68K launch
before gameplay. A fresh launch succeeded. The PPC recording chooser
also occasionally advanced before the screenshot check. Exclude failed
launches. Brief audio underruns occurred in both control and experimental
sessions. Native execution alone cannot establish interpreter parity.

The final verification pass covered both demos, Finder and Home Control
on each emulator. All 67 measured windows including retries reported
zero block and leaf error deltas. The verifier checks individual edges.
The fused PPC routines use separate regression and checksum tests.
No final native or verification window recorded a timer IRQ retry.
SheepShaver VIA retries persisted at levels similar to the control.
All 14 logged underruns recovered, including two during final native
PPC Doom II and one during verified PPC Duke. HDMI monitor samples
contained audio in both games. An invalid final PPC Duke power reading
was repeated after Wi-Fi recovered. The table uses the valid repeat.
No window ended with an active throttle flag. These short runs do
not establish endurance or behavior at the normal 2.4 GHz ceiling.

### Conditional rendering on BookMac, 18 December 2026

A sampling build identified short backward branches. The timed builds
omitted the sampler. All runs used an ondemand governor capped at 1 GHz,
no connected VNC viewer, disposable System 7.5.5 startup images and
a read-only game disk. Checkpoints during each demo confirmed gameplay.
Exclude runs that showed a startup warning, desktop, or incorrect game.
The first profiling launch lacked a helper and was discarded. Several
disposable sessions required forced cleanup after UI automation failed.
The 32-second second-stage Basilisk II Duke run reached gameplay but
failed the Finder check after measurement.

Each column below is a 32-second sample of host presentations per
second. These include partial screen updates and can differ from guest
frame rates.

| Demo | Previous JIT | Add 68K | Add PPC | Texture selection |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II Doom II | 29.48 | 23.30 | 22.90 | 28.05 |
| Basilisk II Duke 3D | 22.71 | 22.24 | 22.61 | 23.14 |
| SheepShaver Doom II | 29.45 | 29.98 | 29.70 | 30.99 |
| SheepShaver Duke 3D | 29.26 | 27.02 | 28.64 | 28.70 |

The initial 68K RAM-only guard missed Doom's direct display writes.
Checking the live display span enabled the loop. In the verification
builds, 6,448,419 68K doubled rows, 11,468,069 68K texture iterations,
4,455,144 PPC word-store iterations and 19,660,699 PPC texture
iterations matched interpreter state. The PPC word loop appeared
during Doom II. Its precise role in the guest remains unconfirmed.

The next pass compared identical binaries counting the same recognized
entries over 40 seconds. Each pair shows control then all loops enabled.
The final mode names are control and all. Each value is a single run.

| Demo | Matched entries, millions | Presents/s | System watts |
| --- | ---: | ---: | ---: |
| Basilisk II Doom II | 5.86 / 8.63 | 26.26 / 21.24 | 8.656 / 8.558 |
| Basilisk II Duke 3D | 14.29 / 15.68 | 20.24 / 21.94 | 8.469 / 8.745 |
| SheepShaver Doom II | 6.22 / 6.21 | 26.19 / 26.49 | 8.662 / 8.687 |
| SheepShaver Duke 3D | 33.43 / 36.44 | 27.39 / 28.86 | 8.531 / 8.669 |

The 68K row path increased updated pixels from 3.75 to 4.25 million/s
but reduced presentation frequency by 19%. Keep that path behind all.
The PPC word loop had little effect on throughput. The texture selection
retains the Duke paths and bypasses both Doom paths. In its four runs,
HDMI audio samples were nonzero and one Basilisk II Doom underrun
recovered. The paired Duke samples saw more matched iterations per
second at slightly higher power. Demo progress and scene complexity
vary. These counts cannot establish fixed-work speedups, sustained
smoothness or a power saving. Keep rendering translation opt-in.

A final all-path verification pass on the selection build compared
42,592,951 iterations across four 32-second demo windows. All four
reported zero block and leaf mismatches and zero timer IRQ retries.
The Basilisk II Duke verifier session logged two recovered audio
episodes (10 and 1 underruns). No sampled second showed an active
underrun. The native texture run of Duke logged none. The cause of
the intermittent audio events remains unresolved.

### Guest display cadence and selective ARM64 execution, 18 December 2026

The 68K doubling loop finishes rows sooner, leaving fewer partial
updates for the periodic SDL scan. In a 35-second Doom II comparison,
SDL presentations fell from 26.07 to 21.25 per second, yet the median
rate of changes in the display copy rose from 10.71 to 15.59 per second.
The guest buffer itself changed at 10.68 and 15.56 respectively. The
95th percentile SDL interval was 81.87 and 79.17 ms. Counting SDL calls
alone misclassified this as a game slowdown. NEON ZIP1 and bounded
DBRA re-entry achieved 15.99 visible updates/s in the next trial.

BookMac used a 1 GHz ceiling, ondemand governor, fixed brightness,
disposable 7.5.5 guest disks, HDMI audio and no VNC client. During
active gameplay a sampler read seven 320-byte horizontal strips at
x=160 and y=90,140,175,210,245,285,325 in the 640x480 indexed buffer
and the SDL damage tracker's copy, sleeping 4 ms between scans. Count
changes at least 12 ms apart on each strip and take the median across
strips. The first observation counts once. This estimates visible
motion. A static strip can miss a frame, a partially updated strip can
count twice, and the copy is sampled before physical scanout. No
engine-internal frame counter was available.

#### Paired game results

Two 32-second runs per configuration, repeated in reverse order.
Screenshots were taken before and after each window. The control
disables translation in the same experimental executable. The selective
JIT uses pixels with all kernels. Values are arithmetic means of the two
window results, rounded from the logged readings. Power is system
output power on AC with valid telemetry and no battery charging.

| Game | Interpreter updates/s | Selective updates/s | Interpreter W | Selective W |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II Doom II | 16.04 | 20.10 | 8.53 | 8.55 |
| Basilisk II Duke 3D | 15.95 | 17.96 | 8.60 | 8.58 |
| SheepShaver Doom II | 23.69 | 24.74 | 8.52 | 8.55 |
| SheepShaver Duke 3D | 25.83 | 28.17 | 8.57 | 8.73 |

A 1.93 s presentation gap, 36 timer retries and an audio recovery affected
the first Basilisk II Doom interpreter run. The matching JIT run had
two retries and a recovered underrun. Both are included above.
In the second pair neither retried. The display-copy rates were 16.43
and 20.14 updates/s, a 22.6% gain. The JIT still issued fewer SDL calls
(26.05 vs 27.86/s), with 95th percentile intervals of 66.59 vs 66.93 ms.
All 16 windows reported zero block mismatches and no active throttle at
the end. The repeated SheepShaver Duke tests avoided the earlier 766 ms
gap, with maximum JIT presentation intervals of 206 and 221 ms. The
cause of the original pause remains uncertain. Small differences in
watts varied between runs. These trials show higher visible throughput
without consistent absolute power savings.

#### Development measurements

Each entry below is a single sample. Durations, screen capture overhead
and demo phases varied. Compare within a stage.

* Full block translation was costly. In 40-second Duke trials both
  Basilisk II and SheepShaver trailed their interpreters (13.79 vs
  15.92 and 22.66 vs 25.59 display changes/s). Selective translation
  with the extra texture loops reached 17.59 and 26.21 respectively.
* Adding masked 68K columns initially reduced Duke to 14.02 changes/s
  at 8.61 W with general translation. Bounded re-entry recovered 14.71
  at 8.64 W. The latter verification run exercised 6,556,678 masked
  iterations without a mismatch.
* Paired PPC stores checked 7,046,033 iterations. The affine loop
  executed during Duke startup but had zero hits during the sampled
  demo. The PPC eight-pixel column verified 2,938,442 iterations.
  SheepShaver Doom improved from 20.11 to 21.01 changes/s in adjacent
  selective trials at 8.76 and 8.49 W.
* PPC packing initially rejected all display addresses outside RAM.
  After validating live display spans, Duke exercised 20,104,884
  packed iterations in 40 seconds. Bounded re-entry raised the sampled
  update rate from 25.99 to 27.36 at 8.79 and 8.95 W. A separate
  verifier run checked 9,771,474 packed iterations.

The JIT remains experimental. These results do not establish performance
at the normal CPU ceiling, reliability over long sessions, or compatibility
with arbitrary applications.

## Normal-frequency tests

**18–19 December 2026 · Keep the JIT experimental.** Duke 3D benefited
from selective translation. Basilisk II lost display updates in Doom II
and used more power. The data do not support enabling the JIT by default.

The source under test was `f2d18e1a` on `arm64-jit`. Each emulator ran
on its own disposable System 7.5.5 copy. The games disk was read-only.
The normal `ondemand` policy allowed 600 MHz to 2.4 GHz. The governor
varied the actual clock. Tests used the same 640 × 480 guest mode,
display brightness and 10% HDMI volume, with no VNC viewer connected.
Production binaries were unchanged.

### Gameplay

Each row averages two pairs of 25-second windows with the order reversed.
Both sides used the same experimental binary. The interpreter disabled
the JIT and multi-block execution. The selective runs enabled
`MACEMU_ARM64_LEAF=pixels`, `MACEMU_MULTI_BLOCK=1` and
`MACEMU_PIXEL_LOOPS=all`. Screenshots confirmed Doom II attract mode
and Duke 3D Demo 1 were playing. These windows precede the credits.

| Emulator and demo | Interpreter updates/s | JIT updates/s | Change | Interpreter W | JIT W |
| --- | ---: | ---: | ---: | ---: | ---: |
| Basilisk II · Doom II | 33.28 | 32.10 | −3.5% | 9.19 | 9.45 |
| Basilisk II · Duke 3D | 39.88 | 43.92 | +10.1% | 9.68 | 9.55 |
| SheepShaver · Doom II | 30.36 | 30.10 | −0.9% | 9.44 | 9.23 |
| SheepShaver · Duke 3D | 48.44 | 51.12 | +5.5% | 9.89 | 9.58 |

Updates/s estimates how often the display copy changed. Sample the
central 320 bytes on each of seven scanlines approximately every 4 ms.
Group changes within 12 ms on each line and take the median rate.
This proxy can count partial draws and miss changes outside the strips.
Engine FPS and input latency were not measured. Power is whole-system
output reported by Battery Monitor on AC with charging inactive. All
400 one-second samples had valid power data. The soft temperature flag
was active in 139 samples. No sample in these two sets showed a frequency
cap, hard throttling or low voltage. The peak was 84.25°C.

The Basilisk II Doom II result repeated in both orders. Its 95th
percentile presentation interval rose from about 50 to 66 ms. In separate
56-second checks both runs reached the first long scene break about
30 seconds into capture, within 0.13 seconds of one another. This points
to a presentation issue. The data do not show a proportionate slowdown
in guest progress. Check completed draws against the redraw thread
before changing the guest tick or interrupt cadence.

SheepShaver Duke varied across pairs. The two 25-second comparisons
gained 4.92 and 0.44 updates/s. A separate 30-second pair with hard
throttling on both sides fell from 52.50 to 49.27 updates/s and the
JIT run reached the heat cutoff. Treat small power differences with
caution. CPU use remained near one core for Duke and 89% of one
core for Doom in both modes.

### Fixed work and verification

The test compared rendering routines from `182f0a5c` and `f2d18e1a`.
Each round ran four million iterations of each routine per build and
checked the memory and register checksums. The 20-minute test alternated
the order over 257 pairs with four-second cooling intervals. All
checksums matched. Median thread CPU time per iteration was as follows.

| Routine | Earlier JIT | Revised JIT | CPU time saved |
| --- | ---: | ---: | ---: |
| 68K doubled row | 15.435 ns | 12.273 ns | 20.5% |
| PPC eight-pixel column | 47.704 ns | 34.710 ns | 27.2% |
| PPC packed rows | 27.493 ns | 20.108 ns | 26.9% |

The first packing change alone saved less than 1%. Reusing the checked
destination selection during the same iteration accounted for most of
the gain. The test includes dispatch and memory work inside the routines
but excludes most emulator activity.

The ARM64 regression suites passed on BookMac. During development,
six interpreter verification windows exercised 139,198,205 rendering
loop iterations with zero mismatches. The last two PPC windows included
the revised row validation. Checks cover altered 68K instruction bytes,
unaligned host destinations, byte order, mixed RAM and display rows,
scratch overlap, page permissions, low memory and address wraparound.

### Stability and limits

* The final builds completed 28 guest sessions with clean exits.
  Each sustained a 20-minute Home Control and Finder session with
  periodic input, continuous callbacks and about 60 guest ticks/s.
  Those workloads did not enter the rendering kernels. Three invalid
  SheepShaver power readings and a brightness change preclude a clean
  desktop power comparison.
* Each final session logged one `RmvTime` descriptor warning. The same
  warning appeared at the same emulator-specific address in the earlier
  interpreter and JIT baselines. Its cause remains open.
* Three final-build session logs reported brief audio underruns followed
  by automatic recovery. No sustained audio stall or guest freeze was
  observed. Sampling the emulator stream and HDMI monitor over the
  56-second Basilisk II runs showed silence at launch and between
  demos, with sound returning on both paths.
* Longer Doom II runs on the preceding candidate reached 133 seconds
  on Basilisk II and 72 seconds on SheepShaver before the 85°C test
  cutoff. Some Duke runs reached it sooner. Cooldowns and the stock
  thermal policy were retained. Extended uninterrupted gameplay under
  load remains unverified.

## Basilisk II presentation

On 19 December 2026, a change on top of `91532e2d` synchronized the
damage scan with the video interrupt on eligible 8-bit SDL2 surfaces.
Previously a redraw thread marked changed areas while the CPU was
drawing. An update to a different tile after that scan could miss the
next upload, even though the texture upload reads the live pixels.
The new path scans while guest execution is paused for the interrupt.
The redraw thread keeps handling input and palette changes. Exposures
request full damage without writing the shadow buffer.

### Checks and measurement

* The SDL software renderer test injected 240 late writes to a tile
  separate from the initial damage. All 240 missed the first upload
  with the old ordering. All appeared on that upload with the new one.
  Checks include clean scans, palette updates and mode eligibility.
  Both BookMac regression suites passed on the Pi.
* 36 isolated guest sessions ran 25 seconds of moving Doom II attract
  mode or Duke 3D recording playback each. Screenshots confirmed motion.
  Both emulators used disposable System 7.5.5 copies and read-only game
  media. BookMac used its normal ondemand policy at 600–2400 MHz,
  49% brightness, 10% sink volume and no connected VNC client.
* For every successful SDL texture update, a test probe compared the
  uploaded RGB data covering seven 320-pixel horizontal strips in the
  640×480 view. Strips started at x = 160 on lines 90, 140, 175, 210,
  245, 285 and 325. Partial updates changed only the covered bytes.
  Each present counted at most one change per strip. The metric below
  is the median of the seven rates over each window, averaged across
  two runs. It estimates delivered motion. It cannot measure actual
  panel FPS or time to finish a fixed amount of guest work.
* Watts are mean PiPower 5 output readings at roughly one-second
  intervals, including the rest of BookMac. CPU is the emulator process
  as a percentage of one core. The test probe adds some overhead.

### Isolating the display change

Basilisk II ran two pairs of Doom II sessions, keeping
the same experimental binary and rendering kernels and reversing scan
order between pairs. Changed strips rose from **29.11 to 33.75/s**
(+15.9%). The median number of strip gaps longer than 58 ms fell from
33.5 to 20 per window. The mean number of presents with no change on
any sampled line fell from 123.5 to 18. Average SDL calls barely moved
(35.41 to 35.71/s). Mean emulator CPU was 89.4% versus 87.9% and
mean output power was 9.64 versus 9.52 W. Two pairs are too few to
establish an energy saving.

### Isolating the selective JIT

These pairs used the same scan on both sides. Basilisk II used the
synchronized scan even in the interpreter control. SheepShaver kept
its original scan. The JIT used pixels, multi-block and all rendering
loops. Run order was reversed within each comparison.

| Emulator and recording | Changes/s off → on | Power W off → on | Process CPU % off → on |
| --- | ---: | ---: | ---: |
| Basilisk II Doom II | 34.41 → 33.85 | 9.69 → 9.46 | 88.3 → 87.9 |
| Basilisk II Duke 3D | 40.46 → 44.66 | 9.79 → 9.94 | 100.3 → 100.4 |
| SheepShaver Doom II | 27.99 → 27.77 | 9.41 → 9.57 | 88.9 → 89.0 |
| SheepShaver Duke 3D | 46.80 → 47.22 | 10.06 → 9.80 | 101.4 → 101.1 |

Basilisk II Duke improved in both pairs (+10.4% on average). With
Doom II the interpreter retained a small lead in strip changes.
More JIT presents changed every sampled line (26.95 versus 22.93/s).
SheepShaver Duke changed direction between runs, from 45.14 to 42.06
and from 48.46 to 52.38. Neither emulator demonstrated consistent
CPU or wattage savings across games. Keep the translator experimental.

All sessions exited cleanly. No measured window reported a translation
error or an audio underrun. Seven recovered underruns occurred elsewhere
in six session logs. Each session retained the previously observed
RmvTime descriptor warning. All 14 later probes at ten seconds saw
nonzero audio in the emulator stream and the HDMI monitor. Three Duke
windows in the second series sampled hard thermal limiting, with a
peak of 84.8°C. The comparisons above use complete pairs without that
flag, including repeats after longer cooldowns. Soft temperature flags
still occurred. Long continuous gameplay remains unverified.

### ARM64 rendering and display follow-up, December 19–20, 2026

This series used a Raspberry Pi 5 on its normal ondemand policy
(600 MHz to 2.4 GHz), a fixed HDMI brightness for gameplay, 10% volume
and disposable Mac OS 7.5.5 disks. Guest screen saver activation was
disabled in every comparison. The earlier JIT control was 5e816151.
Use the selective pixels configuration in BOOKMAC-HISTORY.md. Match the video
scan setting on both sides when comparing CPU work.

#### Fixed work

On Linux AArch64, compile from the repository root and run the same
source against each checkout's headers. Keep assertions enabled.

```sh
g++ -std=c++11 -O3 -DNEW_ROWS -I BasiliskII/src/include \
  BasiliskII/tests/bookmac/fixed_pixels.cpp -o /tmp/fixed-pixels
taskset -c 2 /tmp/fixed-pixels 8000000
```

Twelve interleaved pairs gave these median thread CPU times per
iteration. All 24 executions agreed on the checksum for each kernel.

| Kernel | Previous ns | Revised ns | Checksum |
| --- | ---: | ---: | --- |
| 68K doubled row | 11.860 | 10.875 | 50baf932 |
| PPC eight-pixel column | 28.525 | 23.028 | 16f9cd8c |
| PPC packed row | 10.478 | 9.983 | fa7d8cf4 |

The 68K emitter now receives the already loaded word in W2 and writes
the two results with a vector store. The PPC column uses one verified
base and a constant stride. The prior attempt to reschedule the eight
palette loads took 28.665 ns versus 28.527 ns and was discarded.
The packed test calls one iteration at a time. It does not measure the
optional dispatch limit.

#### Guest recordings

Changes/s below refer to the median changed content rate on seven sampled
strips of the SDL texture. The measure is sensitive to upload timing.
It is neither physical panel FPS nor a count of completed simulation steps.

* In paired Basilisk II trials with the synchronized scan held constant,
  Doom II changed 30.43 to 30.27 times/s and Duke 3D changed 44.99 to
  45.43 times/s. Neither establishes a material speedup.
* With the older SheepShaver threaded scan, Duke fell from 51.22 to
  43.15 changes/s even as translated operation counts increased. The
  synchronized scan reduced empty uploads. In two reversed pairs on the
  same binary, Doom II improved from 24.09 to 28.29 changes/s. In the
  final 40-second comparison of old and new builds, Doom II rose from
  20.81 to 23.67 changes/s.
* Two later 30-second SheepShaver Duke windows averaged 52.05 changes/s
  on the default eight-iteration batch. Sixteen iterations averaged
  53.58, with one pair slower and average power rising from 9.71 to
  9.92 W. Keep eight. Hard thermal limits affected the longer Duke
  comparisons. A sustained speedup or complete resolution under heat
  remains unproven.
* Neither Finder nor Home Control used these rendering kernels in the
  sampled workloads. No material power saving was evident there.

The interpreter verifier exercised both games on both emulators and an
additional 16-iteration Duke run. It reported no mismatches. Both guests
also responded after over 43 minutes of continuous HDMI standby and
ran the recordings again. Keep this branch experimental. Hard limiting
and between-run variation remain significant on the passively cooled Pi.

### Selective dispatch and thermal trials, December 20–21, 2026

These are BookMac development results. The deployed Basilisk II uses a
separate interpreter build with synchronized indexed scans. SheepShaver
production still uses a threaded scan. Only disposable disks ran the JIT.

The first revision after d8e8e98d uses narrow loads for the DBRA counter
and direct PPC vector lane stores for packed rows. In 12 interleaved
pairs of eight million iterations, median 68K row time fell from 10.911
to 10.784 ns and PPC packed time from 9.961 to 9.715 ns. Checksums
matched. Small changes at this scale need confirmation in applications.

The next revision skips general block classification on 68K when the
mode does not use it. PPC bypasses the general cache for decoded blocks
without a rendering match in selective mode. Pending interrupts, tick
accounting, verification and the ordinary interpreter still run.

#### Cost of dispatch

Build both revisions with `MACEMU_FIXED_WORK` on a separate checkout,
set `MACEMU_BENCH_EMPTY=1`, `MACEMU_MULTI_BLOCK=1`,
`MACEMU_PIXEL_LOOPS=all` and `MACEMU_ARM64_LEAF=pixels`. Use a
temporary HOME, matching ROM, dummy audio, no disks, no CD and only
/dev/null as the floppy. Select `word` or `loop` with
`MACEMU_BENCH_CASE`. Never install these benchmark binaries.
Alternate the order of the old and new binaries.

Median CPU milliseconds for two million iterations over six runs per
cell are below. All 48 checksums matched. These non-rendering loops
recorded zero native iterations by design. They isolate the cost paid
when selected kernels do not apply. The control is 5e94c6d3.

| Guest | Case | Before | After | CPU time saved |
| --- | --- | ---: | ---: | ---: |
| 68K | word | 108.77 | 94.47 | 13.1% |
| 68K | loop | 164.33 | 139.02 | 15.4% |
| PPC | word | 63.63 | 50.06 | 21.3% |
| PPC | loop | 60.70 | 47.94 | 21.0% |

#### Display and game behavior

Keep `MACEMU_VBL_SCAN=1` in both arms. Compare JIT disabled with the
selective pixels configuration above in the **same** executable. Mean
of two opposite-order 30-second pairs of actual demo playback, using the
median of seven changed texture strips per second in each window.

| Guest and recording | Off | Pixels | Device W off / pixels |
| --- | ---: | ---: | ---: |
| Basilisk II Doom II | 32.42 | 31.62 | 9.43 / 9.38 |
| Basilisk II Duke 3D | 46.90 | 50.03 | 9.78 / 9.91 |
| SheepShaver Doom II | 30.22 | 30.61 | 9.40 / 9.44 |
| SheepShaver Duke 3D | 47.13 | 46.85 | 10.04 / 9.91 |

The two SheepShaver Duke pairs changed direction. The dispatch change
alone improved Basilisk II Duke from 45.03 to 49.67 updates/s in the
earlier comparison. SheepShaver Duke went from 49.48 to 46.90 in those
pairs, with higher translated operation counts and variable presentation.
Do not conflate additional guest operations with visible progress.
Comparisons against production include different code paths. In
particular, most of SheepShaver's 16–20% improvement over production
was reproducible with synchronized scanning and translation disabled.

The six verifier windows across the two changes covered 235,644,671
pixel-loop iterations, with zero reported block or leaf errors. No
production promotion follows from these results.

#### Sustained rendering

At normal ondemand settings the display-off kernel workload averaged
5.01 W and completed 22.55 million sets/s before reaching the 84.8°C
test limit after 183 seconds. A set is one iteration each of doubled
rows, packed rows and eight-pixel columns. At a temporary 2.0 GHz ceiling
it averaged 4.66 W and 18.96 million sets/s for the full 720 seconds.
Starting temperatures and durations varied. This lower ceiling cut power
but reduced work per joule. Both guests still encountered active limiting
in 95-second Duke runs with HDMI on at 2.0 GHz. The 1.8 GHz run also
limited in SheepShaver. Keep normal CPU settings and test game-specific
efficiency with matched recording intervals.

### Indexed rendering on BookMac, 22 December 2026

Keep both JIT paths experimental. The strongest result was Basilisk II in
Duke 3D. SheepShaver processed more paired stores, but its display updates
varied widely. Doom II did not enter either new kernel.

Used disposable System 7.5.5 copies, read-only games, the normal 600–2400
MHz ondemand policy, 10% volume and cooldowns. Each comparison used
the same executable with synchronized scanning forced on in both arms.
Off disables translation. Earlier uses selective pixel translation with
all previous kernels. Expanded adds the indexed spans. The 68K path
matches a four-way indexed double-row transfer ending in DBRA. The PPC
path checks both signed lookup paths and the shared multiply, shift,
palette and store loop, with an interrupt check after each iteration.
It replaces a partial PPC translation that lost visible updates.

#### Visible output in running demos

Pooled two opposite-order windows per condition. Each window counted
the median number of changes across seven texture strips at presentation.
This measures visible change, not the game's internal frame counter.
Power is mean whole-device output reported by Battery Monitor on AC.
Energy equals time times mean watts per window. Duke 3D Demo 1 used
16-second windows and Doom II attract mode used 22 seconds.

| Guest and game | Updates/s off | Expanded | W off | Expanded | Updates/J off | Expanded |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Basilisk II Duke | 46.78 | 51.19 | 9.92 | 9.86 | 4.72 | 5.19 |
| SheepShaver Duke | 49.28 | 47.78 | 9.87 | 9.89 | 5.00 | 4.83 |
| Basilisk II Doom | 32.62 | 31.69 | 9.14 | 9.18 | 3.57 | 3.45 |
| SheepShaver Doom | 31.49 | 31.80 | 9.42 | 9.44 | 3.34 | 3.37 |

Earlier Duke results in the same binaries were 50.38 updates/s and
5.05 updates/J for Basilisk II, 47.50 and 4.82 for SheepShaver. The new
paths alone produced 48.60 and 4.89, then 46.10 and 4.87 respectively.
SheepShaver's two off runs ranged from 45.78 to 52.78 updates/s. Its
expanded runs ranged from 47.53 to 48.03. The direction changed with
run order. No final visible-output window flagged limiting or an audio
underrun. Short runs do not establish sustained thermal stability.

#### Guest rendering work

Separate instrumented runs counted the same guest work with translation
off and on. Count each full matched 68K indexed group on entry, including
interpreter fallbacks. For PPC count each 13-instruction packed row group
on dispatch and add every additional completed packed lap in the batch.
This measures rendering volume for a moving scene. It cannot distinguish
overdraw or establish how many distinct game frames reached the display.
Compare only within a row. The extra probes can change timing.

| Duke 3D work unit | Off /s | Earlier /s | Expanded /s | Off /J | Earlier /J | Expanded /J |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 68K paired 16-byte rows | 439525 | 493192 | 541936 | 45944 | 51468 | 56744 |
| PPC paired 8-byte rows | 1409331 | 1546492 | 1779043 | 143729 | 160758 | 175639 |

One earlier PPC window flagged the soft thermal limit. Neither off nor
expanded did. Expanded PPC consumed 10.13 W versus 9.81 W off in this
instrumented series. More rendering work per joule did not imply lower
instantaneous power. The next PPC test should correlate completion of
whole guest frames with the synchronized scan.

#### Fixed Finder work and verification

Timed Finder Duplicate in a RAM-backed guest disk, from Command-D to
a process write delta of 448,566,825 bytes. Two copies per boot, two
boots per condition in opposite order. All 16 data forks matched the
source SHA-256 after clean shutdown. Integrated timestamped whole-device
power over each copy using nearest samples. These short copies, especially
the roughly 1.3-second 68K runs, give coarse energy estimates.

| Guest | MiB/s off | Expanded | MiB/J off | Expanded |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II | 329.38 | 331.64 | 35.44 | 36.10 |
| SheepShaver | 89.65 | 91.82 | 9.67 | 10.20 |

The new kernels ran zero times in Finder. An earlier series moved in
the opposite direction. Treat this as a correctness and overhead check.
The final isolated and combined Duke verifier runs compared 11,265,680
68K and 17,976,562 PPC iterations with their interpreters. No block
or leaf mismatches were reported. No production change is recommended.

## SheepShaver presentation and row batching

22 December 2026, BookMac, experimental `arm64-jit` branch. The
selective JIT now recovers an unused presentation opportunity on a
completed packed copy. Both CPU batching experiments remain opt-in.
See [test settings](BOOKMAC-HISTORY.md#sheepshaver-presentation-and-optional-row-batching).

### Why Duke 3D lost visible updates

In a separate 16-second trace of Demo 1, the packed loop reached the
end of 1,625 screen sweeps. The sampled content changed 1,190 times.
Of 961 video interrupt scans, 137 sampled the same content as the
previous scan. In 129 of those intervals the guest had made exactly
one copy that still matched the previous scan. The guest was rendering
quickly, but a fixed scan could miss the next changed image.

Commit `0508ad33` lets an otherwise unused scan check once more after
the final stores of a recognized full-screen copy. SDL still checks for
damage. The fix adds no guest interrupt and uses no game addresses.

### Gameplay on BookMac

Used disposable System 7.5.5 copies, read-only games, AC power, normal
600–2400 MHz ondemand policy, 10% volume and cooldowns. The display was
on, with the same brightness and synchronized 8-bit scan in every arm.
No VNC client was connected. The final SheepShaver series used the same
binary for all eight runs, in table order and then reverse order, with
15 seconds of moving Duke 3D Demo 1 gameplay per run.

For each window count changes at SDL texture upload in seven strips and
take the median count. Divide total counts by total seconds or total
joules, using Battery Monitor's mean output watts times each duration.
The last column averages gaps longer than 30 ms between changes per
strip per window. These metrics describe presented content. They cannot
measure game engine FPS or physical panel refresh.

| SheepShaver | Updates/s | W | Updates/J | Gaps over 30 ms |
| --- | ---: | ---: | ---: | ---: |
| Interpreter | 49.17 | 9.869 | 4.98 | 117.6 |
| Selective JIT, recovery disabled | 47.90 | 9.992 | 4.79 | 142.7 |
| Selective JIT, recovery enabled | 55.26 | 9.983 | 5.54 | 43.6 |
| Recovery plus native batches of 16 | 53.30 | 9.550 | 5.58 | 55.0 |

Recovery improved updates/s by 15.4% and updates/J by 15.5% over the
same JIT with recovery disabled. Long gaps fell by 69.4%. Both recovery
runs (54.96 and 55.56 updates/s) exceeded both controls (50.50 and
45.30). Power was effectively unchanged. Native batching gave fewer
updates/s than recovery alone. Short runs cannot establish a sustained
thermal or power advantage.

In two 16-second windows per setting on Basilisk II, indexed batching
gave 48.34 versus 48.28 updates/s, 9.63 versus 9.99 W and 5.02 versus
4.83 updates/J. Treat the change in presentation rate as negligible.
In 18-second Doom II attract-mode checks, SheepShaver reached 31.37
and Basilisk II 31.98 updates/s. Neither new batch path ran in Doom II,
so these are compatibility checks only.

No current thermal or voltage warnings, audio underruns or translation
errors appeared in the final eight SheepShaver runs. Earlier exploratory
runs reached the soft thermal limit. The separate Duke verifier checked
13,721,635 packed iterations at an eight-iteration limit, 13,646,777
at sixteen and 4,264,200 additional indexed DBRA iterations, with zero
block or leaf errors. The eight-iteration verifier saw a soft limit.

### Fixed rendering work

Run on Linux ARM64 from the repository root with assertions enabled.
Each pair covers two 640-pixel rows. Keep the display in standby for
every run when comparing power. Cool down between runs.

```sh
g++ -std=c++11 -O2 -I BasiliskII/src/include \
  BasiliskII/tests/bookmac/row_throughput.cpp -o /tmp/rows
for batch in 1 8 16 16 8 1; do /tmp/rows packed "$batch" 32000000; done
for batch in 1 8 8 1; do /tmp/rows indexed "$batch" 12000000; done
```

The harness checks the warm-up against the single-iteration result,
then prints the checksum, thread CPU ns per pair and monotonic start
and end times. Integrate nearest timestamped whole-device power samples
over each interval. All packed checksums matched `34fcaf21` and all
indexed checksums matched `9393b811`. No run flagged limiting.

| Kernel | Batch | CPU ns/pair | W | Pairs/J |
| --- | ---: | ---: | ---: | ---: |
| PPC packed | 1 | 1178.14 | 4.912 | 172683 |
| PPC packed | 8 | 280.63 | 4.848 | 734368 |
| PPC packed | 16 | 196.05 | 5.135 | 992777 |
| 68K indexed | 1 | 1309.18 | 4.690 | 162715 |
| 68K indexed | 8 | 1171.45 | 4.736 | 180165 |

The isolated PPC loop processed about six times as many row pairs per
CPU second and the 68K loop improved by 11.8%. The harness excludes
guest dispatch, other guest work and SDL. The gameplay measurements
above are the relevant comparison when choosing runtime defaults.

## CPU execution and dispatch

23 December 2026 on BookMac. Baseline `8c944eb7` already included
selective translation, synchronized scanning, indexed spans and the
SheepShaver packed presentation fix. Each comparison used experimental
Linux AArch64 builds. Production remained on the interpreter.

### Direct comparisons with the starting build

| Emulator and demo | Updates/s before → after | Device W before → after | Updates/J before → after | Process CPU % before → after |
| --- | ---: | ---: | ---: | ---: |
| Basilisk II, Duke 3D | 47.80 → 52.93 | 9.70 → 9.88 | 4.93 → 5.36 | 100.3 → 100.4 |
| Basilisk II, Doom II | 31.54 → 31.75 | 9.39 → 9.60 | 3.36 → 3.31 | 88.3 → 88.0 |
| SheepShaver, Duke 3D | 51.20 → 52.36 | 9.77 → 9.85 | 5.24 → 5.31 | 100.6 → 101.3 |
| SheepShaver, Doom II | 31.51 → 31.34 | 9.47 → 9.53 | 3.33 → 3.29 | 88.4 → 88.9 |

In Duke, Basilisk II gained 10.7% in visible updates and 8.7% in
updates/J. Its gaps over 30 ms fell from 10.37 to 5.19 per strip per
second. SheepShaver gained 2.3% and 1.5%, respectively. Its long gaps
rose slightly from 4.40 to 4.58 per strip per second in the direct
comparison. Both final builds drew slightly more power in Duke.
In Doom the rates changed by less than 1% and updates/J decreased
1.6% on Basilisk II and 1.1% on SheepShaver. The extra cooler Doom
pair for Basilisk II changed direction with run order. These differences
are small compared with run-to-run variation.

One fully occupied CPU core corresponds to 100% process CPU. The final
Duke builds used about one core each, with whole-system utilization of
28.8% for Basilisk II and 30.7% for SheepShaver during their separate
windows. Accelerating dispatch lets a busy guest run more code until it
waits. It does not schedule a wait. Host cycles per changed update in
Duke fell 9.7% and 1.2%, respectively. These numbers give no evidence
that either change substantially reduces CPU utilization under load.

### Isolating the changes

* `5b3fe5e0` maps the 68K rendering entry mask into fetch byte order
  once per execution loop. It can reject 64,512 of 65,536 possible
  opcode words before matching. This is a count of possible words,
  independent of their frequency. Full guards still run on possible
  matches. Main-thread cycle samples attributed to `m68k_do_execute`
  fell from 58.2% to 52.6% in Duke and 63.4% to 57.9% in Doom.
* `aa083031` checks the head of the PPC block cache directly and uses
  the existing full lookup on a miss. It never retains a successor
  across guest execution. In isolation this had little effect on Duke.
* `ac38c058` bounds the PPC invalidation search by the longest decoded
  block observed since the last full reset. It covers preceding starts
  and hash collisions, checks exact byte overlap, and falls back to
  the active list for unknown geometry, dormant blocks or more than
  256 buckets. The interrupt and cache-exit signal stays in place.

| SheepShaver incremental comparison | Updates/s | Device W | Updates/J |
| --- | ---: | ---: | ---: |
| Duke, starting build → inline lookup | 52.33 → 52.27 | 9.83 → 9.78 | 5.32 → 5.34 |
| Doom, starting build → inline lookup | 31.68 → 31.40 | 9.57 → 9.68 | 3.31 → 3.25 |
| Duke, inline lookup → bounded invalidation | 50.47 → 53.36 | 9.88 → 9.74 | 5.11 → 5.48 |
| Doom, inline lookup → bounded invalidation | 31.12 → 31.18 | 9.43 → 9.43 | 3.30 → 3.31 |

These are independent comparisons with different control windows. Use
the direct table for the combined effect. The two Duke windows testing
invalidation in isolation took the bounded path on all 38,397 requests.
The two final Duke windows took it on all 33,692 requests. Doom issued
zero requests during these windows. The 42% reduction in long gaps in
the isolated invalidation trial did not carry over to the net comparison.

### Fixed work and checks

Median thread CPU milliseconds over six alternating trials per build
and case. Each ran two million guest loops in a diskless fixed-work
binary. All 72 checksums matched. Selective rendering matched no native
loops, which isolates the CPU dispatch outside those loops.

| Case | Basilisk II before → after | SheepShaver before → after |
| --- | ---: | ---: |
| Word | 96.61 → 90.12 | 50.91 → 50.05 |
| Loop | 145.68 → 130.26 | 50.87 → 48.18 |
| Three-block trace | 282.44 → 247.81 | 127.98 → 125.33 |

The PPC trace exercises the new lookup. The single-block PPC cases
skip it and show the noise floor. No case here tests invalidation.
Both emulator regression suites passed on BookMac. The final cache
test also passed 232,944 checks under AddressSanitizer and UBSan on
BookMac, including comparisons against a full scan.

### Trial protocol

Used the [selective settings](BOOKMAC-HISTORY.md#sheepshaver-presentation-and-optional-row-batching)
with optional batching off and the SheepShaver VIA retry enabled.
Normal 600–2400 MHz ondemand, AC with no charging, display on with
fixed brightness, 10% volume, no connected VNC viewer, disposable
7.5.5 disks and read-only games. Sampled whole-device output power
once per second. Sampled cycles and hardware counters on the main
emulator thread in user space. Each trial restarted the emulator.

For each 15-second Duke Demo 1 or 18-second Doom attract-mode window,
take the median change count across seven texture strips at presentation.
Pool changes over total time and over total estimated joules. This
measures visible content changes. Engine FPS was unavailable. Inspected
gameplay captures and checked HDMI signal, audio underruns, translator
errors and exit status. All 41 sessions exited cleanly with active audio,
zero underruns and zero reported translator errors. Five Duke sessions
flagged soft thermal limiting. Excluded them and repeated after cooling.
The 36 retained windows include two per build and comparison, four per
build for Basilisk II Doom. The total test duration includes cooldowns
and cannot establish sustained performance on a passively cooled unit.

## Register transfers and adaptive pacing

BookMac, 23–24 December 2026. Tested `92d87f44` on `arm64-jit`.
Keep the [two options](BOOKMAC-HISTORY.md#register-transfers-and-adaptive-pacing)
independent. Adaptive pacing showed a reliable reduction in CPU use
in Doom II. The evidence for a general speedup from register translation
is mixed. Both options remain off by default.

* **Basilisk II, Doom II.** Pacing alone reduced process CPU by 13.8
  percentage points and power by 0.37 W. The four paced windows each
  used less CPU and power than every control window. Visible changes
  per joule rose 6.3%. Enabling both options saved 0.14 W.
* **SheepShaver, Doom II.** Pacing alone reduced CPU by 12.5 points.
  The 0.05 W mean reduction falls within trial variation. With both
  options enabled, native transfers fell from 3.23 million per second
  with registers alone to 1.64 million while presentation stayed near
  31.4 updates/s. The transfer count includes work in polling loops.
* **Duke 3D.** Neither emulator submitted an eligible counter read.
  Both stayed around a full core. Register translation alone gave
  SheepShaver its best mean result, up 2.5% in visible updates/s and
  4.3% in updates/J over the control. The ranges overlap (52.8–55.1
  against 50.3–55.0 updates/s). The first two paired trials suggested
  a slowdown with both options. Two further pairs reversed it.
  Basilisk II with both options trailed its control by 0.9% and the
  earlier executable by 1.7%. Avoid attributing small power differences
  in Duke to pacing since it never waited.

### Matched gameplay results

Earlier is the prior experimental executable from `0ad52ba4` with two
clean windows per workload. Control is the new executable with both
options disabled. Registers, Pacing and Both use that same executable.
All four settings have four clean windows each. All builds used the
selective pixel JIT. The installed production emulators were untouched.

CPU is emulator process time as a percentage of one core, including
helper threads. System is busy time across all cores. Watts are measured
at the PiPower output for the device. Temperature is the mean SoC value.
Transfers/s counts native multiple-register instructions. Wait ms/s
measures time spent in adaptive waits, including scheduling overhead.

| Emulator | Game | Setting | Updates/s | CPU % | System % | W | Updates/J | °C | Transfers/s | Wait ms/s |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Basilisk II | Doom II | Earlier | 31.01 | 88.2 | 25.2 | 9.62 | 3.22 | 75.7 | 0 | 0 |
| Basilisk II | Doom II | Control | 31.36 | 87.7 | 25.1 | 9.40 | 3.34 | 76.6 | 0 | 0 |
| Basilisk II | Doom II | Registers | 31.80 | 87.7 | 25.4 | 9.41 | 3.38 | 76.6 | 42552 | 0 |
| Basilisk II | Doom II | Pacing | 32.01 | 73.9 | 21.6 | 9.03 | 3.54 | 75.1 | 0 | 145 |
| Basilisk II | Doom II | Both | 31.84 | 74.3 | 22.7 | 9.26 | 3.44 | 75.3 | 42535 | 140 |
| Basilisk II | Duke 3D | Earlier | 53.16 | 100.1 | 29.6 | 9.74 | 5.46 | 77.4 | 0 | 0 |
| Basilisk II | Duke 3D | Control | 52.71 | 100.7 | 28.9 | 10.06 | 5.24 | 77.5 | 0 | 0 |
| Basilisk II | Duke 3D | Registers | 52.48 | 100.3 | 28.9 | 10.08 | 5.21 | 77.6 | 75564 | 0 |
| Basilisk II | Duke 3D | Pacing | 52.81 | 100.4 | 29.0 | 9.88 | 5.35 | 77.7 | 0 | 0 |
| Basilisk II | Duke 3D | Both | 52.25 | 100.3 | 29.2 | 9.85 | 5.30 | 78.3 | 75325 | 0 |
| SheepShaver | Doom II | Earlier | 31.23 | 88.0 | 25.9 | 9.38 | 3.33 | 76.3 | 0 | 0 |
| SheepShaver | Doom II | Control | 31.26 | 88.1 | 25.7 | 9.26 | 3.38 | 76.9 | 0 | 0 |
| SheepShaver | Doom II | Registers | 31.44 | 88.6 | 25.7 | 9.38 | 3.35 | 76.9 | 3233957 | 0 |
| SheepShaver | Doom II | Pacing | 31.22 | 75.6 | 22.8 | 9.21 | 3.39 | 75.5 | 0 | 129 |
| SheepShaver | Doom II | Both | 31.44 | 75.6 | 22.5 | 9.26 | 3.40 | 75.9 | 1638800 | 132 |
| SheepShaver | Duke 3D | Earlier | 52.17 | 100.6 | 29.7 | 9.61 | 5.43 | 78.3 | 0 | 0 |
| SheepShaver | Duke 3D | Control | 52.66 | 100.2 | 29.2 | 9.87 | 5.33 | 79.0 | 0 | 0 |
| SheepShaver | Duke 3D | Registers | 53.98 | 100.4 | 29.6 | 9.70 | 5.56 | 78.5 | 218559 | 0 |
| SheepShaver | Duke 3D | Pacing | 52.83 | 100.6 | 29.4 | 9.92 | 5.33 | 78.4 | 0 | 0 |
| SheepShaver | Duke 3D | Both | 52.96 | 100.1 | 29.5 | 9.78 | 5.42 | 78.6 | 231843 | 0 |

### Checks and limits

Ran both BookMac regression suites and checked the generated ARM64
kernels on hardware. Four additional gameplay windows compared native
register results and stores with the real interpreters. They recorded
18,584,207 checks in total with zero reported mismatches. Cumulative
check and operation counts agreed at the end of each window. Verification
timings are excluded.

Of 79 launches, 72 supplied performance data and four supplied verification
data. Replaced two thermal soft-limit runs and one with invalid power
telemetry. All 79 showed changing gameplay captures, 59.08–60.14 guest
ticks/s, active HDMI audio samples, zero reported audio underruns, zero
reported translator errors and a clean exit.

Used disposable System 7.5.5 copies with a read-only games disk. Each
launch used the ondemand governor at 600–2400 MHz, AC, 10% volume,
fixed display brightness and no VNC viewer. Used cooldowns, reversed
the run order and repeated the settings in groups by workload.
Measured 18 seconds of Doom II attract mode or 15 seconds of Duke 3D
Demo 1 after play began. Counted changes in the middle of seven SDL
texture rows and used the median row count for each launch. Divided
pooled counts by elapsed seconds and by estimated joules from one-second
power observations. This measures presentation. Engine FPS and fixed
amounts of completed game work were unavailable. Short cooled windows
cannot predict uninterrupted play, input latency or battery life.
