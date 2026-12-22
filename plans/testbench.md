# Testbench and Evaluation Plan

## 1. Golden model

`python/ofdm_model.py` is a floating-point model of the transmitter, the
channel and the receiver. It has one function per HLS module
(`m1_cfo`, `m2_cp_fft`, `m3_equalize`, `m4_demap`), and each function's
inputs and outputs are exactly what crosses that module's stream.

The model was checked before any HLS was written:

* **Against theory** (`python/validate_awgn.py`): on a flat channel with the
  true CFO, BER matches 16-QAM AWGN theory shifted by 3 dB. The 3 dB is the
  expected cost of estimating the channel from one noisy training symbol.
* **CFO estimate noise.** With the CFO estimated instead of known, BER is
  about 2 dB worse again at 15 to 18 dB SNR. This is the measured cost of
  having no pilot tracking.

## 2. Test vectors

`python/gen_vectors.py` writes the input and the expected output of every
module for five cases (25 dB SNR, 3 data symbols, fixed seeds, so files are
reproducible):

| Case | CFO (eps) | Channel | CFO bypass | Exercises |
|---|---|---|---|---|
| `clean` | 0 | flat | no | Basic dataflow, near-zero CFO estimate |
| `multipath` | 0 | 4 taps | no | Equalizer on faded subcarriers |
| `cfo` | +0.23 | 4 taps | no | CFO estimate and derotation |
| `cfo_negative` | -0.41 | 4 taps | no | Negative CFO, large phase accumulation |
| `cfo_bypass` | +0.23 | 4 taps | yes | Uncorrected CFO, saturation in M3 |

Files per case (`tests/vectors/<case>/`): `rx_in.txt`, `m1_out.txt`,
`m2_out.txt`, `m3_coef.txt`, `m3_out.txt`, `m4_out.txt`, `tx_bits.txt`,
`info.txt`.

## 3. Unit testbenches

Each module testbench feeds the **Python model's** output of the previous
stage, not the previous HLS module's output. A failure therefore points at
one module, not at a downstream symptom.

| Testbench | Input | Compared with | Correctness criterion |
|---|---|---|---|
| `tb_m1_cfo` | `rx_in` | `m1_out`, `eps_hat` | abs(eps_hat error) < 1e-3; output relative error < -30 dB; sample count |
| `tb_m2_fft` | `m1_out` | `m2_out` | relative error < -30 dB; value count |
| `tb_m3_eq` | `m2_out` | `m3_out` | relative error < -30 dB; value count |
| `tb_m4_demap` | `m3_out` | `m4_out` | every nibble identical, except values within one `data_t` step of a decision threshold; word count |
| `tb_ofdm_rx` (full chain) | `rx_in` as AXI4-Stream | `tx_bits` | word count = num_sym x 8; TLAST only on the last beat; eps_hat within 1e-3; bit errors <= float model's + max(2, 0.5% of bits) |

### Why these criteria

* **Tolerance, not bit-exact, for M1 to M3.** The hardware is fixed point
  and the reference is floating point, so they can never match exactly.
  Relative error is `10 log10( sum abs(hw - ref)^2 / sum abs(ref)^2 )`.
  At 16 bits the measured error is about -70 dB; -30 dB leaves room for
  narrower builds while still catching any real bug (the two bugs found so
  far showed -6 dB and -24 dB).
* **Saturation.** The hardware saturates at the edge of `data_t` by design.
  The reference is clipped to the same range before comparing (only matters
  in `cfo_bypass`, where equalized values blow up).
* **Near-threshold decisions in M4.** A value closer to a threshold than one
  quantization step can round either way. These are reported but not
  failures.
* **Output counts.** Every testbench checks how many values came out, so a
  module that stalls or drops data cannot pass on partial output.
* **Full chain against bits, not floats.** The end-to-end question is
  whether the receiver decodes as well as the model, so the full-chain test
  compares decoded bits with the transmitted bits.

## 4. Performance targets

Target device: Zynq-7020 (`xc7z020clg400-1`), 100 MHz clock.

| Measure | Target | How measured |
|---|---|---|
| Clock | 10 ns met | Vitis HLS timing estimate |
| II of `unpack`, `derotate`, `load`, `store`, `training`, `data`, M4, `pack` loops | 1 | Synthesis report, per loop |
| II of M2 `butterflies` | 1 (measured 1: HLS partitions `re` / `im` into registers automatically); a RAM-bound variant is compared in milestone 11 | Synthesis report, before/after |
| Frame throughput | Limited by M2: measured 349 cycles per symbol (M2 latency 711 to 6,036 cycles for num_sym 1 to 16) | Synthesis report; co-simulation latency / interval |
| Resources | Fits the Zynq-7020 (53,200 LUT, 220 DSP, 280 BRAM_18K) with margin. Measured so far: M1 8,643 LUT, M2 6,219, M3 5,576 (38% of LUT for M1 to M3) | Synthesis report |

## 5. Evaluation

| Experiment | Script | Output |
|---|---|---|
| Float BER vs. SNR, CFO correction on / off | `python/ber_sim.py` | `results/ber_float.png` |
| BER vs. symbol position (frame length choice) | `python/frame_len_sweep.py` | `results/frame_len_sweep.png` |
| Fixed-point bit-width sweep: BER loss vs. DSP / LUT for DATA_W = 10, 12, 14, 16 | `hls/run_hls.tcl` with `DATA_W`, plus a BER script | `results/` (to do) |
| Synthesis and co-simulation results per module | `hls/run_hls.tcl` | `results/` (to do) |

## 6. How to run

Python (from `python/`):

    uv run python gen_vectors.py
    uv run python validate_awgn.py
    uv run python ber_sim.py

HLS (Vitis HLS 2026.1, tcsh, from `hls/`, after
`module load /home/shared/modules/xilinx`). `vitis_hls` is not part of
2026.1, so the build runs through `vitis-run`; the module and steps are
passed as environment variables because `vitis-run` takes no script
arguments:

    env HLS_MODULE=m1_cfo HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
    env HLS_MODULE=top HLS_STEPS="csim csynth cosim" vitis-run --mode hls --tcl run_hls.tcl

Steps default to `csim csynth`. Projects go to `hls/proj_<module>/`
(git-ignored); synthesis reports are copied to `results/hls/`.
