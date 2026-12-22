# CFO-Correcting OFDM Receiver IP (Vitis HLS)

ECE-GY 6463 final project. Team: Richard Kymani Harrison, Lokesh Nanthakumar,
Taran Ramu.

A streaming OFDM baseband receiver written in Vitis HLS 2026.1 for the
Zynq-7020. It takes complex baseband samples over AXI4-Stream, estimates and
removes the **carrier frequency offset (CFO)** caused by oscillator mismatch
between transmitter and receiver, demodulates 64-subcarrier 16-QAM OFDM, and
returns decoded bits over AXI4-Stream. Every module is verified against an
independent Python golden model, and the full IP passes RTL co-simulation.

## Results at a glance

| | |
|---|---|
| Function | CFO estimate + correction, CP removal, 64-point FFT, LS channel estimate, ZF equalizer, 16-QAM demapper |
| Verification | All 5 test cases pass in every module testbench, full-chain C simulation and **RTL co-simulation** (`results/hls/ofdm_rx_cosim.rpt`) |
| Correctness | Full-chain bit errors equal the floating-point model's on every case (0, 13, 10, 1, 401 of 768 bits) |
| Clock | 7.268 ns estimated at a 10 ns target (Fmax 137.6 MHz) |
| Resources | 22,359 LUT (42%), 17,696 FF (16%), 20 DSP (9%), 8 BRAM_18K (2%) |
| Latency | 1,523 cycles per frame (num_sym = 3, co-simulation); 6,078 worst case (num_sym = 16) |
| Throughput | About 22.5 MS/s, about 50 Mbit/s decoded, limited by the FFT (M2) |
| CFO correction | With correction bypassed, BER stays near 0.5 at any SNR; with it on, BER matches the no-CFO reference (`results/ber_float.png`) |

## Architecture

```
           AXI4-Stream                                                      AXI4-Stream
PS/DMA ──► s_axis ─► unpack ─► M1 CFO ─► M2 FFT ─► M3 EQ ─► M4 demap ─► pack ─► m_axis ──► PS/DMA
                     32b       cplx_t    cplx_t    cplx_t    cplx_t     word_t   32b
           AXI4-Lite: num_sym, cfo_bypass (write), eps_hat (read), ap_ctrl_hs
```

All six processes run concurrently in one `#pragma HLS DATAFLOW` region
(`hls/top/ofdm_rx.cpp`), connected by `hls::stream` FIFOs. Frame: preamble
(80 samples) + training symbol (80) + num_sym data symbols (80 each).

| Module | What it computes | Key implementation points |
|---|---|---|
| **M1** `hls/m1_cfo/` | P = sum conj(y[16+m]) y[48+m]; eps_hat = angle(P)/pi; y'[n] = y[80+n] exp(-j 2 pi eps_hat n/64) | Vectoring and rotation CORDIC in turns (shift-and-add only); wrapping phase accumulator; both loops II = 1 |
| **M2** `hls/m2_fft/` | Drop 16-sample CP; Y_k = (1/8) FFT_64(y') | Radix-2 DIT, scaling 1/2 after stages 0, 2, 4; all loops II = 1 |
| **M3** `hls/m3_eq/` | H_k = Y_k conj(X_k) from training; W_k = conj(H_k)/abs(H_k)^2 once per frame; X_hat_k = Y_k W_k | One reciprocal + 2 multiplies per subcarrier; both loops II = 1 |
| **M4** `hls/m4_demap/` | Gray 16-QAM slicer, 8 subcarriers x 4 bits per 32-bit word | Comparators only; II = 1 |

Full definitions (types, bit widths, interfaces, FIFO depths, sequencing):
**`plans/modules.md`**. Pass criteria and test cases: **`plans/testbench.md`**.
Build history and issues found: **`plans/milestones.md`**.

### Resources per module (full-IP synthesis)

| Process | LUT | FF | DSP | BRAM_18K | Loops reach II |
|---|---|---|---|---|---|
| M1 CFO | 8,658 | 3,043 | 6 | 0 | 1 |
| M2 FFT | 6,249 | 3,747 | 4 | 0 | 1 |
| M3 EQ | 5,614 | 9,135 | 10 | 2 | 1 |
| M4 demap | 311 | 144 | 0 | 0 | 1 |
| unpack, pack, control | 731 | 363 | 0 | 0 | 1 |
| FIFOs | 762 | 1,262 | 0 | 6 | |

### Throughput

Cycles per 80-sample symbol in steady state: unpack and M1 80, **M2 356**,
M3 and M4 64, pack 8. M2 runs its load, butterflies and store one after
another, so it needs 4.45 cycles per input sample and sets the rate of the
whole receiver (about 22.5 MS/s at 100 MHz). For a 3-symbol frame, 1,424 of
the 1,534-cycle frame interval are M2's. The next optimization would be to
overlap M2's three phases with ping-pong buffers (about 201 cycles per
symbol, roughly 1.7x).

## Design decisions backed by measurements

| Decision | Evidence |
|---|---|
| **Known frame timing**: the PS aligns the frame; the IP does not search for it | Removes the sliding correlator and replay buffer; the CFO correction, the focus of the project, is unchanged |
| **3 data symbols per frame, no pilot tracking** | `python/frame_len_sweep.py`: residual-CFO drift raises BER with each symbol after training (25 dB: 1.2e-2 on symbol 1, 1.6e-2 on symbol 3, 7.3e-2 on symbol 10); an earlier model version with pilot tracking is described in `plans/modules.md` section 5 |
| **Wrapping internal types in M1** with worst-case bounds | Round-and-saturate types missed timing (9.92 ns) at 15,848 LUT; wrapping types gave 7.1 ns at about 8,600 LUT. Accumulator sized for abs(P) <= 4096 per component (cost: 72 LUT, 31 FF); CORDIC input scaled by 1/256 so 16 x 1.65 = 26.4 < 32 |
| **One reciprocal + 2 multiplies in M3** instead of two dividers | Divider 3,382 vs 5,475 LUT (-38%); module -1,549 LUT, -1,579 FF, +4 DSP; same or better accuracy (`plans/modules.md`, M3) |
| **FFT arrays in registers** | Expected II = 2 from BRAM ports; Vitis partitioned `re`/`im` into registers automatically, giving II = 1 at about 2,600 FF + 64:1 muxes |
| **Plain C++ FFT** instead of the AMD FFT core | Runs in any C simulation, scaling is explicit, same interface |

## Verification

1. **Golden model** (`python/ofdm_model.py`): one function per HLS module.
   Validated against theory: with the true CFO, BER on a flat channel matches
   16-QAM AWGN theory shifted by 3 dB (the cost of a one-symbol LS channel
   estimate) (`python/validate_awgn.py`).
2. **Test vectors** (`tests/vectors/`): 5 cases (clean, multipath, CFO +0.23,
   CFO -0.41, CFO bypass) with the input and expected output of every module.
3. **Module testbenches** feed the model's output of the previous stage, so a
   failure points at one module. Criteria: relative error < -30 dB (measured
   -61 to -79 dB), eps_hat within 1e-3 (measured <= 4.7e-5), exact nibbles in
   M4, and **output counts** in every testbench.
4. **Full chain** (`hls/top/tb_ofdm_rx.cpp`): AXI4-Stream in and out; checks
   word count, TLAST/TKEEP/TSTRB, eps_hat and bit errors against the
   transmitted bits. Passes in C simulation and **RTL co-simulation**.

| Testbench | clean | multipath | cfo | cfo_negative | cfo_bypass |
|---|---|---|---|---|---|
| M1 rel. error | -71.3 dB | -61.3 dB | -65.4 dB | -72.8 dB | -78.7 dB |
| M2 rel. error | -76.4 dB | -71.1 dB | -73.2 dB | -79.3 dB | -74.9 dB |
| M3 rel. error | -75.3 dB | -68.5 dB | -70.4 dB | -75.4 dB | -62.6 dB |
| M4 mismatched nibbles | 0 | 0 | 0 | 0 | 0 |
| Full chain bit errors (HW / float) | 0 / 0 | 13 / 13 | 10 / 10 | 1 / 1 | 401 / 401 |

Bugs the tests caught, with causes and fixes, are listed in
`plans/milestones.md` (issues table).

## Repository layout

```
README.md            this file
plans/               initial plan (historical), module definitions, testbench plan,
                     milestones, and the AI build prompt (prompt.md)
python/              golden model, vector generator, BER and frame-length scripts
tests/vectors/       test vectors (5 cases, num_sym = 3)
hls/common/          shared types, generated tables, testbench helpers
hls/m1_cfo/ ...      one folder per module: source, testbench, REPORT.md
hls/top/             top level, full-chain testbench, REPORT.md
hls/run_hls.tcl      build script for every module and the top level
results/             float BER and frame-length plots; results/hls/ synthesis
                     and co-simulation reports
```

## How to reproduce

On the NYU server (tcsh), from the repo root:

```
# Python (golden model, vectors, plots)
uv venv
uv pip install -r python/requirements.txt
cd python
uv run python gen_vectors.py        # tests/vectors/
uv run python gen_hls_tables.py     # hls/common/ofdm_tables.h
uv run python validate_awgn.py      # theory check
uv run python ber_sim.py            # results/ber_float.png
uv run python frame_len_sweep.py    # results/frame_len_sweep.png
cd ..

# HLS (Vitis HLS 2026.1; vitis_hls is not part of 2026.1, so vitis-run is used)
module load /home/shared/modules/xilinx
cd hls
env HLS_MODULE=m1_cfo HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
env HLS_MODULE=m2_fft HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
env HLS_MODULE=m3_eq HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
env HLS_MODULE=m4_demap HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
env HLS_MODULE=top HLS_STEPS="csim csynth cosim" vitis-run --mode hls --tcl run_hls.tcl
```

Each run creates `hls/proj_<module>/` (git-ignored); reports are in
`proj_<module>/sol1/syn/report/` and `sol1/sim/report/`, and copies of the
final ones are in `results/hls/`. `DATA_W` (default 16) can be set in the
environment to rebuild the datapath at another width.

## Limitations and future work

* One frame at a time: the PS waits for `ap_done` before the next frame.
* Frame timing is supplied by the PS; a full Schmidl-Cox frame search is
  future work.
* No pilot tracking, so frames are kept short (3 data symbols).
* M2 limits throughput; overlapping its phases is the first optimization.
* The divider in M3 runs at II = 1 although it is used only 64 times per
  frame; sharing it over several cycles would save area.
* The datapath width is a parameter (`DATA_W`), but the planned fixed-point
  bit-width sweep (BER loss against resources) was not run.
* Timing is the HLS estimate (slack 0.03 ns); Vivado place-and-route was not
  run.

## How AI was used

* **Planning (Claude chat).** Brainstorming project options, choosing the
  OFDM receiver, writing and reviewing the initial plan, and simplifying the
  scope to known frame timing and four modules.
* **Golden model and vectors (Claude chat).** The Python model, test vector
  generator and BER scripts. The first model version exposed a real problem
  (residual CFO drift over long frames), which led to the frame-length sweep
  and the 3-symbol frame decision.
* **Plans as the specification.** `plans/modules.md` and
  `plans/testbench.md` were written first and treated as authoritative.
* **HLS implementation (Claude Code agent).** The HLS code was generated by a
  Claude Code agent from `plans/prompt.md`, one milestone per run (M1, M2,
  M3, then M4 and the top level). The prompt's version table records every
  change between runs. Each run produced a `REPORT.md` with test output,
  synthesis numbers, assumptions and deviations.
* **How AI output was checked.**
  - Every module is tested against the independent Python model, which was
    itself checked against BER theory.
  - Each run's report was reviewed before committing, and every change
    request is recorded in the report and prompt history.
  - Review found problems the agent's tests did not: a CORDIC input that
    could overflow for full-scale inputs, and an accumulator two integer bits
    too narrow for the worst case. Both were fixed with explicit bounds.
  - The agent was told never to loosen a pass criterion, and to report
    instead of guessing.
  - Design decisions were made from the measured numbers: the frame length,
    the divider variant, keeping the FFT's register-based arrays.
