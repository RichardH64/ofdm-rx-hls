# Development Milestones

Each milestone is the smallest piece that builds and is proven by a test.
Integration order: golden model first, then each module against the model,
then the full chain.

| # | Milestone | Proven by | Status |
|---|---|---|---|
| 1 | Python golden model: TX, channel (multipath, CFO, AWGN), float receiver | `validate_awgn.py` matches 16-QAM theory (-3 dB) | Done |
| 2 | Design choice: frame length without pilot tracking | `frame_len_sweep.py` | Done (3 data symbols) |
| 3 | Test vectors at every module boundary, 5 cases | `gen_vectors.py`, regenerates byte-identical | Done |
| 4 | M1 CFO estimate + derotation (CORDIC), shared types, build script | `tb_m1_cfo`: all 5 cases pass, eps within 4.7e-5, -61 to -79 dB; both loops II = 1 at 7.1 ns | Done (Vitis HLS 2026.1 C sim + synthesis) |
| 5 | M2 CP removal + FFT | `tb_m2_fft`: all 5 cases pass, -71 to -79 dB; all loops II = 1 at 7.2 ns | Done (Vitis HLS 2026.1 C sim + synthesis) |
| 6 | M3 channel estimate + ZF equalizer | `tb_m3_eq`: all 5 cases pass, -62.6 to -75.4 dB; both loops II = 1 at 7.2 ns | Done (Vitis HLS 2026.1 C sim + synthesis; two divider variants measured) |
| 7 | M4 demapper + bit packer | `tb_m4_demap`: all nibbles match, no near-threshold flips; II = 1, 257 LUT | Done (Run 4) |
| 8 | Top level: DATAFLOW, AXI4-Stream, AXI4-Lite | `tb_ofdm_rx`: word count, TLAST/KEEP/STRB, eps_hat, bit errors equal the float model's on all 5 cases | Done (Run 4) |
| 9 | All modules in Vitis HLS: C sim + synthesis | `run_hls.tcl` per module | Done |
| 10 | Full IP co-simulation | `cosim` on the top level: PASS, 1,523 cycles latency per frame (num_sym = 3) | Done (Run 4) |
| 10b | Frame lengths num_sym = 1 and 16 | Module and full-chain C sim plus top-level co-simulation on `tests/vectors_ns1`, `tests/vectors_ns16` | Vectors generated; HLS runs not done (time). Prompt v7 is written for it. |
| 11 | Optimization variants: M2 register-based (current) vs RAM-bound arrays, overlap load / butterflies / store; M3 shared divider (II > 1) | Synthesis reports for each variant | Not done (time); listed as future work in README |
| 12 | Bit-width sweep: BER loss vs. resources | Sweep script, results table and plot | Not done (time); `DATA_W` is parameterized |
| 13 | README with results, interpretation, reproduction steps | `README.md` | Done |

## Integration checks at each junction

* **Model to M1.** M1 reads `rx_in.txt`, the same samples the model used.
* **M1 to M2, M2 to M3, M3 to M4.** Each unit test uses the model's output
  of the previous stage, so each junction's data format is tested before
  the stages are connected.
* **Full chain.** Counts and TLAST are checked as well as values, so a
  deadlock or a dropped symbol cannot pass on partial output.

## Issues found during development

| Found in | Symptom | Cause | Fix |
|---|---|---|---|
| Model v1 (10 data symbols, no pilots) | Hundreds of bit errors at 25 dB | Residual CFO keeps rotating the constellation every symbol | Added pilot tracking; later replaced by short frames (milestone 2) |
| M1 C sim | `cfo` cases failed (-6.6 dB) after about 200 samples | Accumulated phase passed -0.75 turns, outside the half-turn fold | Reduce phase to [-0.5, 0.5) turns before folding |
| M1 synthesis (Run 1) | Timing 9.92 ns (budget 7.3 ns), 15,848 LUT | Saturation logic on the loop-carried accumulator add | Truncate-and-wrap internal types with worst-case overflow bounds (7.1 ns, about 8,600 LUT) |
| M1 review (Run 1) | Vectoring CORDIC input could reach 512 x 1.65, beyond +-32 | P scaled by only 1/8 | Scale by 1/256: worst case 16 x 1.65 = 26.4 |
| M1 review (Run 1) | Accumulator could wrap for full-scale input (P up to 4096 per component, range +-2048) | `acc_w_t` copied `acc_t`'s width | Widen `acc_w_t` by 2 integer bits (+-8192) |
| M3 C sim | `cfo_bypass` failed (-23.8 dB) | One equalized value (9.8) saturated at +8 by design | Testbench clips the reference to the `data_t` range |
| M4 testbench at DATA_W = 12 | One mismatch near a threshold | Quantization step (0.004) larger than the 1e-3 tolerance | Tolerance scales with `DATA_W` |
| M2 synthesis (Run 2) | Butterfly loop reached II = 1, not the expected 2, at 6,219 LUT | Vitis HLS partitioned `re` / `im` into registers automatically | Documented; the RAM-bound variant is measured in milestone 11 |
| M2 synthesis (Run 2) | Total latency reported as `?` | `SYMBOLS` trip count depends on `num_sym` | `LOOP_TRIPCOUNT min=2 max=17` (report only, no hardware change) |
| M3 synthesis (Run 3) | Two dividers were 77% of M3's LUT for a loop that runs 64 times per frame | Each W component divided separately | One reciprocal + 2 multiplies: divider LUT -38%, module LUT -1,549, +4 DSP |
| M3 Variant 2 (Run 3) | `1 / abs(H)^2` in `ap_fixed` gives an integer result | The `ap_fixed` quotient keeps only the numerator's fraction bits | Integer division on raw bits with explicit scaling, `round(2^(F+24) / raw(abs(H)^2))` |
