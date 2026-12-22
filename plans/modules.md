# Module Definitions

This document defines every module of the receiver IP: what it does, what
crosses each interface (types and bit widths), and how data is sequenced.
Source: `hls/`. Reference model: `python/ofdm_model.py`.

## 1. System overview

```
           AXI4-Stream                                                      AXI4-Stream
PS/DMA ──► s_axis ─► unpack ─► M1 CFO ─► M2 FFT ─► M3 EQ ─► M4 demap ─► pack ─► m_axis ──► PS/DMA
                     32b       cplx_t    cplx_t    cplx_t    cplx_t     word_t   32b
                               time      time      freq      freq       bits
           AXI4-Lite: num_sym, cfo_bypass (write), eps_hat (read), ap_ctrl
```

All six functions sit in one `#pragma HLS DATAFLOW` region in
`hls/top/ofdm_rx.cpp` and run concurrently, connected by `hls::stream` FIFOs
(task-level pipelining). While M2 transforms one symbol, M1 is already
derotating the next and M3 is equalizing the previous one.

### Frame format

| Part | Samples | Purpose |
|---|---|---|
| Preamble | 80 (16 CP + 2 x 32 identical halves) | CFO estimate in M1, then dropped |
| Training symbol | 80 (16 CP + 64) | Known BPSK on all 64 subcarriers, channel estimate in M3 |
| Data symbols | num_sym x 80 | 16-QAM on all 64 subcarriers |

Default `num_sym` = 3 (see `plans/testbench.md` and `python/frame_len_sweep.py`
for why frames are kept short). Supported range: 1 to 16.

**Frame timing is known.** The PS finds the frame and streams it starting at
the preamble's first sample. The IP does not search for the frame.

### Fixed-point types (`hls/common/ofdm_types.h`)

All types round (`AP_RND`) and saturate (`AP_SAT`) unless noted. The
wrapping exceptions are justified by worst-case bounds in the M1 section.
`DATA_W` (default 16) and `DATA_I` (default 4) set the datapath width; the
bit-width sweep rebuilds the design with different `-DDATA_W`.

| Type | Width (default) | Range / role |
|---|---|---|
| `data_t` | `ap_fixed<DATA_W, DATA_I>` = 16 bits, 12 fraction | Samples and subcarrier values, [-8, 8) |
| `cplx_t` | 2 x `data_t` = 32 bits | Complex sample `{re, im}` on every internal stream |
| `fft_t` | `ap_fixed<DATA_W+4, DATA_I+2>` = 20 bits | FFT internal values, headroom for stage growth |
| `twiddle_t` | `ap_fixed<18, 2>` | FFT twiddle ROM |
| `acc_t` | `ap_fixed<DATA_W+16, DATA_I+8>` = 32 bits | Defined; M1 uses the wrapping variant `acc_w_t` below |
| `acc_w_t` | `ap_fixed<DATA_W+18, DATA_I+10>` = 34 bits, **AP_TRN / AP_WRAP**, range +-8192 | M1 Schmidl-Cox accumulator P (sum of 32 products) |
| `cordic_t` | `ap_fixed<DATA_W+8, DATA_I+2>` = 24 bits, range +-32 | Defined; M1 uses the wrapping variant `cordic_w_t` below |
| `cordic_w_t` | same width as `cordic_t`, **AP_TRN / AP_WRAP** | M1 CORDIC working values (both CORDICs) |
| `phase_t` | `ap_fixed<28, 1>`, **AP_WRAP** | Phase in turns (1 turn = 2 pi); wraps like modulo 2 pi |
| `eps_t` | `ap_fixed<24, 2>` | Estimated CFO in subcarrier spacings, abs < 1 |
| `mag2_t` | `ap_fixed<2*DATA_W, 2*DATA_I>` | abs(H)^2 in the equalizer |
| `coef_t` | `ap_fixed<DATA_W+8, 10>` | Equalizer coefficient W, up to +-512 for faded subcarriers |
| `inv_t` | `ap_ufixed<2*DATA_W-DATA_I+14, DATA_W-DATA_I+10>` = 42 bits (22 integer, 20 fraction: F = DATA_W+4) | Reciprocal 1/abs(H)^2 in M3 (unsigned: never negative) |
| `word_t` | `ap_uint<32>` | Packed demapper output |

## 2. PS to IP interfaces

### s_axis (input), AXI4-Stream, 32 bits

One beat per complex sample: I in bits [15:0], Q in bits [31:16], each
`ap_fixed<16,4>` (12 fraction bits). `(2 + num_sym) x 80` beats per frame,
TLAST on the last (not checked by the IP).

### m_axis (output), AXI4-Stream, 32 bits

`num_sym x 8` beats per frame. Beat `w` of a symbol holds subcarriers
`8w .. 8w+7`; subcarrier `k` is nibble `k % 8`:

```
nibble = (bI0 << 3) | (bI1 << 2) | (bQ0 << 1) | bQ1
```

`b0` = sign bit, `b1` = outer-level bit, per axis (see M4). TLAST on the
frame's last beat. KEEP and STRB all ones.

### AXI4-Lite registers (`s_axilite`)

| Register | Dir | Type | Meaning |
|---|---|---|---|
| `num_sym` | W | int | Data symbols in this frame (1 to 16) |
| `cfo_bypass` | W | bool | 1 = skip CFO correction (used for the on/off comparison) |
| `eps_hat` | R | `eps_t` | Estimated CFO of the last frame, in subcarrier spacings |
| control | R/W | ap_ctrl_hs | start / done / idle / interrupt |

## 3. Modules

### unpack (`hls/top/ofdm_rx.cpp`)

**Function.** Converts 32-bit AXI4-Stream beats into `cplx_t` samples.

| Port | Type | Count per frame |
|---|---|---|
| in `s_axis` | `ap_axiu<32,0,0,0>` | (2 + num_sym) x 80 |
| out | `cplx_t` | (2 + num_sym) x 80 |

**Timing.** One beat per clock (`PIPELINE II=1`). Converting the 16-bit
input to `data_t` rounds and saturates when `DATA_W` < 16, which is how the
sweep also narrows the input samples.

---

### M1: CFO estimate and correction (`hls/m1_cfo/`)

**Function.** Estimates the carrier frequency offset from the preamble and
removes it from the rest of the frame.

```
P       = sum_{m=0}^{31} conj(y[16+m]) * y[48+m]      preamble halves
eps_hat = angle(P) / pi                               subcarrier spacings
y'[n]   = y[80+n] * exp(-j 2 pi eps_hat n / 64)       training + data
```

| Port | Type | Count per frame |
|---|---|---|
| in | `cplx_t` | (2 + num_sym) x 80 |
| out | `cplx_t` | (1 + num_sym) x 80 (preamble consumed) |
| `num_sym` | int | |
| `bypass` | bool | 1 = forward without derotation |
| `eps_hat` (out) | `eps_t` | 1 |

**Sequencing.** Three phases:
1. `PREAMBLE` loop, 80 samples, `PIPELINE II=1`. Samples 16..47 go into a
   32-entry buffer (`DEPENDENCE inter false`: each entry is written 32
   iterations before it is read); samples 48..79 are multiplied by the
   conjugate of the buffered sample 32 earlier. The product is formed in a
   wide `term_t` first, so only one add is on the loop-carried path, then
   accumulated into `p_re`, `p_im` (`acc_w_t`).
2. P is scaled by 1/256 (`>> 8`), then `cordic_angle(p_im, p_re)`:
   vectoring CORDIC, 16 shift-and-add steps (`UNROLL`, `INLINE`, runs once
   between the loops), returns angle(P) in turns. `eps_hat = 2 x angle`;
   phase step per sample = `-angle / 32` turns (a shift by 5).
3. `DEROTATE` loop, (1 + num_sym) x 80 samples, `PIPELINE II=1`. A
   `phase_t` accumulator (NCO) adds the step every sample; each sample is
   rotated by `cordic_rotate` (16 unrolled steps, gain removed by a final
   multiply by 1/1.6468).

**Why CORDIC in turns.** Phase stored as a fraction of a turn in a wrapping
type needs no modulo-2-pi logic. Both CORDICs use only shifts and adds.
`cordic_rotate` first reduces the phase to [-0.5, 0.5) turns, then folds
by half a turn into CORDIC's convergence range (about +-0.27 turns).

**Wrapping working types, and why they cannot overflow.** The first
synthesis with the round-and-saturate `acc_t` / `cordic_t` missed timing
(9.92 ns against a 7.3 ns effective budget) because saturation logic sat on
the loop-carried add, and used 15,848 LUT. Switching M1's internal types to
truncate-and-wrap (`acc_w_t`, `cordic_w_t`) gave 7.1 ns and about 8,600 LUT
with the same C-sim results. (`acc_w_t` was later widened by 2 integer bits
to cover the worst case below; final numbers are in the measured paragraph.) Wrapping overflow is silent, so each use is
bounded:

* **Accumulator.** With abs(re), abs(im) < 8, each product
  abs(conj(a) s) <= 8 x 8 x 2 = 128, so each component of P is at most
  32 x 128 = 4096. `acc_w_t` has two more integer bits than `acc_t`
  (range +-8192) for exactly this reason. Measured abs(P) <= 60 on the
  test vectors.
* **Vectoring CORDIC.** Its input is P / 256, so at most 16; times the
  CORDIC gain 1.65 that is 26.4 < 32, the range of `cordic_w_t`.
  (An earlier `>> 3` scaling allowed 512 x 1.65 and could overflow for
  full-scale inputs.) Cost: 5 fewer fraction bits; eps_hat error at most
  4.7e-5, still far inside the 1e-3 criterion.
* **Rotation CORDIC.** Input magnitude <= 8 x sqrt(2) = 11.3; times 1.65
  that is 18.7 < 32.

**Efficiency (measured, Vitis HLS 2026.1, Zynq-7020, 10 ns).** Both loops
reach II = 1 (one sample per clock): `PREAMBLE` depth 5, `DEROTATE` depth 16.
Latency 275 cycles for num_sym = 1 up to 1,475 for num_sym = 16. Estimated
clock 7.107 ns (Fmax 140.7 MHz). Resources: 6 DSP (4 for the
correlation, 2 for the CORDIC gain), 8,643 LUT (16%: about 3.5k vectoring
CORDIC, 4.7k rotation CORDIC), 3,005 FF, 0 BRAM. Widening `acc_w_t` to
cover the worst case cost 72 LUT and 31 FF. Report: `results/hls/m1_cfo_csynth.rpt`. A cheaper
rotation (sin/cos table + complex multiply: fewer LUT, more DSP) is a
possible trade once the full design's totals are known.

**Backpressure.** M1 blocks on `in.read()` and `out.write()`; if M2 is busy
(during its FFT), M1 stalls once the M1-to-M2 FIFO (depth 80) fills.

---

### M2: CP removal + 64-point FFT (`hls/m2_fft/`)

**Function.** For each of the (1 + num_sym) symbols: drop the 16-sample
cyclic prefix and compute

```
Y_k = (1/8) * sum_{n=0}^{63} y'[n] exp(-j 2 pi k n / 64),   k = 0..63
```

The 1/8 = 1/sqrt(64) matches the Python model's normalization.

| Port | Type | Count per frame |
|---|---|---|
| in | `cplx_t` | (1 + num_sym) x 80 |
| out | `cplx_t` | (1 + num_sym) x 64, natural order |

**Sequencing per symbol.**
1. `load` (80 samples, `PIPELINE II=1`): skip 16, store 64 at bit-reversed
   addresses in `re[64]`, `im[64]` (`fft_t`).
2. `stages` x `butterflies`: 6 stages of 32 butterflies (`PIPELINE II=1`
   on `butterflies`, `DEPENDENCE inter false` on `re` and `im`, since
   butterflies in one stage touch disjoint indices; HLS flattens the two
   loops into one 192-iteration pipeline, reported as `stages_butterflies`).
   Radix-2 decimation in time:
   `t = W^k x[j]; x[j] = x[i] - t; x[i] = x[i] + t`, with
   `k = b mod 2^s`, `i = ((b >> s) << (s+1)) + k`, `j = i + 2^s`, twiddle
   index `k << (5 - s)`, twiddles from a 32-entry ROM (`twiddle_t`,
   generated by `python/gen_hls_tables.py`). Results of stages 0, 2 and 4
   are halved (arithmetic shift): 1/8 total.
3. `store` (64 values, `PIPELINE II=1`), converting `fft_t` to `data_t`
   with round and saturate.

All three are labelled loops inside one `SYMBOLS` loop (not pipelined,
`LOOP_TRIPCOUNT min=2 max=17` so the report gives a latency range).

**Efficiency (measured, Vitis HLS 2026.1, Zynq-7020, 10 ns).** All three
loops reach II = 1: `load` 82 cycles, `stages_butterflies` 201 (depth 9),
`store` 66, so about 349 cycles per 80-sample symbol (355 per `SYMBOLS`
iteration). Module latency 711 cycles (num_sym = 1) to 6,036 (num_sym = 16).
Estimated clock 7.231 ns. Resources: 4 DSP, 6,219 LUT (11%), 3,779 FF,
0 BRAM. Report: `results/hls/m2_fft_csynth.rpt`.

**Expected II = 2, measured II = 1.** Each butterfly reads and writes two
entries of `re` and of `im`, which a dual-port BRAM cannot do in one cycle,
so the plan expected II = 2. Instead Vitis HLS inferred
`array_partition type=complete` for both arrays because of the pipeline
pragma (message HLS 214-270) and built them as registers: 2 x 64 x 20 bits,
with unlimited ports. The cost moved from cycles to area: about 2,600 FF
of registers and 64:1 read multiplexers (most of the 3,958 LUT in the
butterfly pipeline).

**M2 is the throughput bottleneck.** M1 accepts one sample per clock; M2
needs about 349 cycles per 80 samples (4.4 cycles per sample), so it sets
the rate of the whole receiver. Milestone 11 compares this register-based
design with a RAM-bound variant (smaller, II = 2) and with overlapping
`load`, butterflies and `store` (ping-pong buffers, about 201 cycles per
symbol).

**Alternative considered.** The AMD FFT LogiCORE (`hls_fft.h`) was the
original plan. A plain C++ radix-2 FFT was chosen instead because it runs in
any C simulation (including g++), its fixed-point scaling is explicit, and
its interface is identical, so the core can still be swapped in.

---

### M3: Channel estimate + zero-forcing equalizer (`hls/m3_eq/`)

**Function.**

```
Training symbol (X_k = +1 or -1, known):
    H_k = Y_k * conj(X_k)          (= Y_k or -Y_k: a sign flip, no multiplier)
    W_k = conj(H_k) / abs(H_k)^2   (64 divisions, once per frame)
Each data symbol:
    X_hat_k = Y_k * W_k            (one complex multiply per subcarrier)
```

| Port | Type | Count per frame |
|---|---|---|
| in | `cplx_t` | (1 + num_sym) x 64 (training first) |
| out | `cplx_t` | num_sym x 64 |

**Sequencing.** `training` loop (64, `PIPELINE II=1`) fills the coefficient
arrays `w_re[64]`, `w_im[64]` (`coef_t`, 2 BRAM_18K), then the `symbols` x
`data` loop (num_sym x 64, `PIPELINE II=1`, reported as `symbols_data`)
equalizes. The training sign pattern is a 64-entry ROM (`TRAIN_NEG`,
generated from the Python model). If abs(H)^2 is exactly zero (no signal
at all), W is set to 0.

**One reciprocal, two multiplies.** Per subcarrier the training loop
computes `inv = 1 / abs(H)^2` with a single divider, then
`W_re = H_re * inv`, `W_im = -H_im * inv`. The divider is written as an
unsigned integer division on the raw bits,
`raw(inv) = round(2^(F+24) / raw(abs(H)^2))`, because the `ap_fixed` `/`
operator returns a quotient with only the numerator's fraction bits: with
a numerator of exactly 1 the result would be an integer.

**Why `inv_t` is 42 bits.**
* *Fraction bits (20).* The error of `inv` is at most 2^-21, so the error
  of `W = H * inv` is at most abs(H) x 2^-21 <= 11.3 x 2^-21 = 2^-17.5:
  about 0.09 of `coef_t`'s LSB (2^-14). The reciprocal adds far less error
  than the final rounding into `coef_t`.
* *Integer bits (22).* For the smallest nonzero abs(H) (one `data_t` LSB,
  2^-12), `W` must still reach `coef_t`'s limit of 512 and saturate. That
  needs `inv >= 512 / 2^-12 = 2^21`, so 22 integer bits. With fewer,
  `inv` would clamp early and `W` on a deeply faded subcarrier would come
  out too small instead of saturating (with 18 bits: 64 instead of 4096).
  Larger quotients are clamped to the maximum before the multiply, which
  still saturates `W`.

**Efficiency (measured, Vitis HLS 2026.1, Zynq-7020, 10 ns).** Both loops
reach II = 1. `training`: 121 cycles (iteration depth 57); `symbols_data`:
69 to 1,029 cycles. Module latency 195 to 1,155 cycles for num_sym 1 to 16.
Estimated clock 7.168 ns. Resources: 10 DSP, 5,576 LUT (10%), 9,102 FF (8%),
2 BRAM_18K. Report: `results/hls/m3_eq_csynth.rpt`.

**Divider variants (both measured):**

| | Variant 1: two dividers (`H_re / abs(H)^2`, `H_im / abs(H)^2`) | Variant 2: one reciprocal + 2 multiplies (in the code) |
|---|---|---|
| Divider LUT / FF | 5,475 / 7,169 | 3,382 / 4,426 (-38%) |
| Module DSP / LUT / FF | 6 / 7,125 / 10,681 | 10 / 5,576 / 9,102 |
| Module latency | 188 to 1,148 cycles | 195 to 1,155 cycles |
| C sim error (5 cases) | -62.4 to -71.6 dB | -62.6 to -75.4 dB |

Variant 2 saves 1,549 LUT and 1,579 FF for 4 DSP and 7 cycles, with the same
or better accuracy. The saving is less than half because the single divider
is wider (45-bit numerator) to keep the reciprocal's range and precision.
The divider is still about 61% of M3's LUT even though it runs only 64
times per frame: II = 1 is not needed on `training`, so sharing one divider
across several cycles (II > 1) is a candidate for milestone 11.

**Saturation.** On a deeply faded subcarrier, W is large; `coef_t` holds up
to +-512 and `data_t` outputs saturate at +-8. Saturated values still slice
to the correct outer constellation point in M4.

---

### M4: 16-QAM demapper + bit packer (`hls/m4_demap/`)

**Function.** Hard decision per axis, then pack 8 subcarriers per word.

```
per axis v (real part -> bI, imaginary part -> bQ):
    b0 = (v < 0)                       sign
    b1 = (abs(v) > 2/sqrt(10))          outer level (Gray: 00 +1, 01 +3, 10 -1, 11 -3)
nibble_k = (bI0 << 3) | (bI1 << 2) | (bQ0 << 1) | bQ1
word     = nibbles k..k+7, nibble (k % 8) at bits [4(k%8)+3 : 4(k%8)]
```

| Port | Type | Count per frame |
|---|---|---|
| in | `cplx_t` | num_sym x 64 |
| out | `word_t` (`ap_uint<32>`) | num_sym x 8 |

**Sequencing.** One loop over num_sym x 64 values at II = 1; a word is
written after every 8th value. Comparators only, no multipliers.

---

### pack (`hls/top/ofdm_rx.cpp`)

**Function.** Wraps `word_t` values into AXI4-Stream beats, TLAST on the
last of `num_sym x 8`. `PIPELINE II=1`.

## 3b. Full IP: measured (Vitis HLS 2026.1, Zynq-7020, 10 ns)

C simulation and RTL co-simulation (Verilog, XSIM) both pass on all five
cases; bit errors equal the float model's exactly (0, 13, 10, 1, 401).
Estimated clock 7.268 ns (Fmax 137.6 MHz, slack 0.03 ns at the HLS
estimate; Vivado place-and-route was not run). Reports:
`results/hls/ofdm_rx_csynth.rpt`, `results/hls/ofdm_rx_cosim.rpt`.

| Resource | Full IP | Zynq-7020 | Used |
|---|---|---|---|
| LUT | 22,359 | 53,200 | 42% |
| FF | 17,696 | 106,400 | 16% |
| DSP | 20 | 220 | 9% |
| BRAM_18K | 8 | 280 | 2% |

| Process | LUT | FF | DSP | BRAM_18K |
|---|---|---|---|---|
| unpack | 250 | 71 | 0 | 0 |
| M1 CFO | 8,658 | 3,043 | 6 | 0 |
| M2 FFT | 6,249 | 3,747 | 4 | 0 |
| M3 EQ | 5,614 | 9,135 | 10 | 2 |
| M4 demap | 311 | 144 | 0 | 0 |
| pack | 298 | 178 | 0 | 0 |
| AXI4-Lite + control | 183 | 114 | 0 | 0 |
| FIFOs | 762 | 1,262 | 0 | 6 |

**Latency.** Co-simulation, num_sym = 3: 1,523 cycles per frame, next frame
starts after 1,534. Synthesis worst case (num_sym = 16): latency 6,078,
interval 6,054.

**Throughput limit: M2.** Steady-state cycles per 80-sample symbol: unpack
and M1 80, M2 356, M3 and M4 64, pack 8. M2 needs 4.45 cycles per input
sample, so the IP sustains about 22.5 MS/s at 100 MHz, about 50 Mbit/s of
decoded data for back-to-back frames. For a num_sym = 3 frame, 1,424 of the
1,534-cycle interval are M2's. M1 stalls whenever `s_cfo` is full.

**Limitations.**
* One frame at a time: the PS waits for `ap_done` before starting the next
  frame (no `ap_ctrl_chain` / auto-restart). HLS warns (200-1450) that M1
  writing both a stream and `eps_hat` could limit throughput if frames
  were overlapped.
* `num_sym` outside 1 to 16 is not checked in hardware.
* TLAST on `s_axis` is ignored; frame length comes from `num_sym`.

## 4. Inter-module FIFOs

| FIFO | From to | Element | Depth | Why this depth |
|---|---|---|---|---|
| `s_in` | unpack to M1 | `cplx_t` | 2 | Both run at one sample per clock |
| `s_cfo` | M1 to M2 | `cplx_t` | 80 | M1 can deliver the next full symbol while M2 runs its FFT |
| `s_fft` | M2 to M3 | `cplx_t` | 64 | One symbol of slack |
| `s_eq` | M3 to M4 | `cplx_t` | 64 | One symbol of slack |
| `s_bits` | M4 to pack | `word_t` | 8 | One symbol of words |

HLS also adds an `entry_proc` process and one-element FIFOs that pass
`num_sym` and `cfo_bypass` to each process. `s_cfo`, `s_fft` and `s_eq` are
mapped to BRAM (2 BRAM_18K each).

Every stage consumes in order and holds at most one symbol of state, so the
chain cannot deadlock: each FIFO only ever waits on the stage after it.

## 5. Design decisions and rejected alternatives

| Decision | Alternatives | Why |
|---|---|---|
| Known frame timing (PS aligns the frame) | Full Schmidl-Cox search in M1 (sliding correlator, threshold tracking, replay buffer) | The search is the most complex part of a receiver and is not needed to show CFO correction. Moved to future work. |
| Short frames (3 data symbols), no pilot tracking | 10 data symbols + 4 pilot subcarriers + a phase-tracking module (built and tested in an earlier model version) | The residual CFO drift is small over 3 symbols (`python/frame_len_sweep.py`); pilot tracking needs an extra module with a full-symbol buffer. |
| Plain C++ radix-2 FFT | AMD FFT LogiCORE via `hls_fft.h` | Testable in any C simulation, explicit scaling, same interface. |
| CORDIC for angle and rotation | `hls::atan2`, `hls::sincos` | Shift-and-add only, no multipliers or lookup tables; phase in turns wraps for free. |
| Streaming dataflow with FIFOs | Shared-memory design where the PS writes a frame to DDR and modules exchange buffers | OFDM processing is sequential; streaming avoids DDR traffic and lets all stages overlap. |
| W computed once per frame | Divide in every data symbol | Takes the divider out of the per-symbol path. |
| One reciprocal + 2 multiplies for W | Two dividers (measured as Variant 1) | 38% less divider area for 4 DSP, same accuracy. |
