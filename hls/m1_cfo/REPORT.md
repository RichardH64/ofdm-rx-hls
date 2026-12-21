# Run 1 report: M1 CFO estimate + derotation, shared infrastructure

## Build command (exact)

`vitis_hls` is not on the PATH with 2026.1 (`which vitis_hls` -> not found), so the `vitis-run` form was used.
`vitis-run` accepts no extra arguments after `--tcl` (tried: "option '--input_file' cannot be specified more than once"), and its `::argv` holds its own options, so `run_hls.tcl` reads the module and steps from the environment when `HLS_MODULE` is set:

    cd hls
    HLS_MODULE=m1_cfo HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl

The `vitis_hls -f run_hls.tcl -tclargs m1_cfo csim csynth` form is also implemented in the script but was **not run** (no `vitis_hls` binary). Cosim was not run (not in Run 1 steps requested; the tcl supports it, untested).
The Xilinx environment was already loaded in my shell (`vitis-run` resolved to `/eda/xilinx/2026.1/Vitis/bin/vitis-run`); I did not run `module load`.

## 1. Files created

- `hls/common/ofdm_types.h`: all types of modules.md section 1 (`data_t`, `cplx_t`{re,im}, `fft_t`, `twiddle_t`, `acc_t`, `cordic_t`, `phase_t`, `eps_t`, `mag2_t`, `coef_t`, `word_t`) plus `axis_t`; `DATA_W`/`DATA_I` as `#ifndef` defaults (16 / 4).
- `hls/common/tb_utils.h`: testbench helpers (vector loading, `info.txt` loading, relative error in dB, `clip_data` saturation clipping to the `data_t` range, double<->`cplx_t` conversion).
- `hls/run_hls.tcl`: build script (module table already includes m2_fft, m3_eq, m4_demap, top for later runs; those sources don't exist yet). Absolute vector path is passed to `csim_design -argv` and `cosim_design -argv`; `DATA_W`/`DATA_I` are read from the environment and passed as `-D`.
- `hls/m1_cfo/m1_cfo.h`, `m1_cfo.cpp`, `tb_m1_cfo.cpp`, `REPORT.md`.

`ofdm_tables.h` was not edited.

## 2. C simulation (verbatim output, rerun with the widened `acc_w_t`)

    PASS clean         eps_hat=-0.001918 ref=-0.001905 |err|=1.30e-05  rel_err=-71.3 dB  out=320/320
    PASS multipath     eps_hat=0.000025 ref=-0.000022 |err|=4.74e-05  rel_err=-61.3 dB  out=320/320
    PASS cfo           eps_hat=0.227252 ref=0.227222 |err|=2.97e-05  rel_err=-65.4 dB  out=320/320
    PASS cfo_negative  eps_hat=-0.416254 ref=-0.416265 |err|=1.14e-05  rel_err=-72.8 dB  out=320/320
    PASS cfo_bypass    eps_hat=0.229175 ref=0.229168 |err|=7.22e-06  rel_err=-78.7 dB  out=320/320
    TEST PASSED

The numbers are identical to the run before the `acc_w_t` change (read from `proj_m1_cfo/sol1/csim/report/m1_cfo_csim.log`).

Criteria (unchanged from testbench.md): |eps_hat err| < 1e-3, relative error < -30 dB, output count = (1+num_sym)*80, and all 400 input samples consumed.

## 3. Synthesis (xc7z020clg400-1, 10 ns, from `m1_cfo_csynth.rpt`)

| Loop | Target II | Achieved II | Depth | Latency (cycles) |
|---|---|---|---|---|
| `PREAMBLE` | 1 | 1 | 5 | 85 |
| `DEROTATE` | 1 | 1 | 16 | 175 (num_sym=1) .. 1375 (num_sym=16) |

Whole function latency 274 .. 1474 cycles (interval 275 .. 1475), from the report summary. The `PREAMBLE` row is the 85-cycle loop-instance latency in the same report. The remaining cycles are the non-pipelined `cordic_angle` between the two loops.

Timing: estimated 7.107 ns at 10 ns target (uncertainty 2.70 ns), no timing warning.

| DSP | LUT | FF | BRAM |
|---|---|---|---|
| 6 (of 220) | 8643 (of 53200) | 3005 (of 106400) | 0 (of 280) |

With the 2-bit-wider `acc_w_t` the totals moved from 8571 LUT / 2974 FF to 8643 LUT / 3005 FF (+72 LUT, +31 FF). DSP, II, depth and the 7.107 ns estimate are unchanged. `plans/modules.md` still quotes 8,571 LUT (I did not edit the plans).

DSPs: 4 in `PREAMBLE` (correlation), 2 in `DEROTATE` (gain multiply).
LUT is higher than I expected for M1 (16%): about 3.5k LUT is the unrolled vectoring CORDIC in the top function and 4.7k is the rotation CORDIC. I did not try to reduce it.

## 4. Assumptions the plans did not settle

- `vitis-run` argument passing via `HLS_MODULE` / `HLS_STEPS` env vars (see above).
- P is scaled by 1/256 (`p >> 8`) before the vectoring CORDIC (was `>> 3`). Worst-case bound: P sums 32 products, each |conj(a)*s| <= 8 x 8 x 2 = 128 (|re|,|im| <= 8), so |P| <= 32 x 8 x 8 x 2 = 4096. After `>> 8` that is 16, and x 1.65 CORDIC gain = 26.4 < 32 (range of `cordic_w_t`), so it cannot overflow. The old `>> 3` gave 512 x 1.65, which could overflow for large inputs. Cost: 5 fewer fractional bits in the CORDIC input; eps_hat errors rose slightly (worst 4.74e-05, multipath; still < 1e-3, rel. error <= -61 dB). Timing unchanged (7.107 ns), LUT 8634 -> 8571, FF 3060 -> 2974.
- **Accumulator bound (`acc_w_t`).** `acc_w_t` is `ap_fixed<DATA_W + 18, DATA_I + 10, AP_TRN, AP_WRAP>`: 34 bits, range +-8192. With |re|, |im| < 8 on both inputs, each product |conj(a) s| <= 8 x 8 x 2 = 128, so each component of P is at most 32 x 128 = 4096 < 8192, with a factor 2 margin; it cannot wrap. The previous `acc_t`-width type (range +-2048) could have wrapped for full-scale inputs. (Measured |P| on the test vectors is far below either limit, so the C-sim results do not change.) Bound chain with the CORDIC: P <= 4096 -> `>> 8` -> 16 -> x 1.65 gain = 26.4 < 32 (`cordic_w_t`). The rotation CORDIC: |sample| <= 8 x sqrt(2) = 11.3, x 1.65 = 18.7 < 32.
- CORDIC folds: vectoring folds x<0 by half a turn (+-0.5 into the angle); rotation reduces to [-0.5, 0.5) then folds at +-0.25 (convergence limit ~0.27).
- `eps_hat` is computed and written also when `bypass=1` (matches the Python model and the `info.txt` of `cfo_bypass`).
- NCO phase for the first forwarded sample is 0 (n counts from the first training sample), as in the model.
- Gain 1/1.6468 stored as `ap_fixed<18,1>` (one DSP multiplier) from `CORDIC_GAIN_INV`.
- `DEPENDENCE inter false` on the 32-entry preamble buffer: writes at samples 16..47 and reads at 48..79 are 32 iterations apart, far beyond pipeline depth (HLS reported it as a "false inter dependency" warning, as intended).
- Interface pragmas on M1 standalone are `axis` on the streams and `ap_none` on `num_sym`/`bypass`; the real AXI interfaces belong to the Run 4 top level.

## 5. Differences from `plans/modules.md`

- **Truncating/wrapping working types inside M1.** `cordic_w_t` (same width as `cordic_t`, `AP_TRN`/`AP_WRAP`) is used inside both CORDICs, and `acc_w_t` (`AP_TRN`/`AP_WRAP`, 2 integer bits wider than `acc_t`: 34 bits, range +-8192, see Section 4 for the bound) for the P accumulators, instead of the round+saturate `cordic_t`/`acc_t`. Reason: with `cordic_t`/`acc_t` the first synth missed timing (9.92 ns vs 7.3 ns effective budget, saturation logic in the loop-carried add) and used 15848 LUT; the change gave 7.1 ns and 8634 LUT with identical C-sim results (8643 LUT after widening `acc_w_t`). `cordic_t` and `acc_t` remain defined in `ofdm_types.h` but are not used by M1. Overflow of these wrapping types is therefore silent.
- The correlation term is computed first in a wide product-sum type (`term_t`) and then accumulated, so that only one add is on the loop-carried path.
- `cordic_angle` is `INLINE`d and runs once between the loops, not as a separate pipelined module. `cordic_angle(p_im, p_re)` in modules.md has the arguments in that order; mine is `cordic_angle(y, x)` (same order).
- The two CORDICs share the 16-entry `CORDIC_ATAN_TURNS` table from `ofdm_tables.h`.

## 6. Open questions

Answered:

1. `phase_t` wrapping at +-1 turn is intended; keep the explicit reduction to [-0.5, 0.5).
2. 16% LUT for M1 is acceptable for now; it will be revisited after the full design is synthesized.
3. `vitis_hls` is not part of 2026.1; `vitis-run` with `HLS_MODULE` / `HLS_STEPS` is the standard form.
