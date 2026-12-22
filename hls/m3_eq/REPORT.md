# Run 3 report: M3 channel estimate + ZF equalizer

**The code now implements Variant 2 (reciprocal + 2 multiplies).** Variant 1 (two dividers) is the first version, kept below for comparison (its source is not in the tree; it was `wr = hr / m2; wi = -hi / m2;`). Sections 2 and 3 give both variants' numbers.

Build command (run from `hls/`, after `module load /home/shared/modules/xilinx`):

    export HLS_MODULE=m3_eq HLS_STEPS="csim csynth"; vitis-run --mode hls --tcl run_hls.tcl

(The `env HLS_MODULE=... vitis-run ...` form from the prompt printed nothing and created no project in my shell, so I exported the variables instead; the script and tool are the same.)
Logs: `hls/logs/m3_run.log` (Variant 1), `hls/logs/m3_run_v2.log` (Variant 2). Report: `hls/proj_m3_eq/sol1/syn/report/m3_eq_csynth.rpt` (loop reports in `m3_eq_Pipeline_*_csynth.rpt`).

## 1. Files created or changed

Created: `hls/m3_eq/m3_eq.h`, `m3_eq.cpp`, `tb_m3_eq.cpp`, `REPORT.md`, `hls/logs/m3_run.log`, `hls/logs/m3_run_v2.log`. `m3_eq.cpp` was then changed from Variant 1 to Variant 2.
Unchanged: `ofdm_types.h`, `tb_utils.h`, `run_hls.tcl`, `ofdm_tables.h`.

## 2. C simulation (DATA_W = 16)

### Variant 1 (two dividers)

```
PASS clean         rel_err=-71.6 dB  out=192/192
PASS multipath     rel_err=-68.4 dB  out=192/192
PASS cfo           rel_err=-69.7 dB  out=192/192
PASS cfo_negative  rel_err=-69.7 dB  out=192/192
PASS cfo_bypass    rel_err=-62.4 dB  out=192/192
TEST PASSED
```

### Variant 2 (reciprocal + 2 multiplies, in the code now)

```
PASS clean         rel_err=-75.3 dB  out=192/192
PASS multipath     rel_err=-68.5 dB  out=192/192
PASS cfo           rel_err=-70.4 dB  out=192/192
PASS cfo_negative  rel_err=-75.4 dB  out=192/192
PASS cfo_bypass    rel_err=-62.6 dB  out=192/192
TEST PASSED
```

Criterion: rel. error < -30 dB against `m3_out` clipped to `data_t`, 192 outputs (3 x 64), input (256 values) fully consumed. Input is the Python `m2_out`.

## 3. Synthesis (Vitis HLS 2026.1, xc7z020clg400-1, 10 ns)

Estimated clock 7.168 ns (uncertainty 2.70 ns) for both variants.

### Variant 1 (two dividers)

| Loop | Target II | Achieved II | Iteration latency | Loop latency |
|---|---|---|---|---|
| `training` (64) | 1 | 1 | 50 | 112 (module instance: 114) |
| `symbols_data` (64 to 1024) | 1 | 1 | 7 | 69 to 1029 |

Top latency 188 to 1148 cycles. Total: DSP 6, LUT 7125, FF 10681, BRAM_18K 2.

| Divider cost | Latency | DSP | LUT | FF |
|---|---|---|---|---|
| `training` instance | 114 cycles (loop 112, iteration depth 50) | 2 | 6261 | 10166 |
| of which 2 dividers `sdiv_40ns_32s_40_44_1`, `sdiv_41ns_32s_41_45_1` | 44 and 45 cycles | 0 | 2666 + 2809 = 5475 | 3491 + 3678 = 7169 |
| of which 2 multipliers (`H_re^2`, `H_im^2`) | | 2 | 12 | 0 |
| `symbols_data` instance (4 multiplies) | 71 to 1031 | 4 | 681 | 478 |

### Variant 2 (reciprocal + 2 multiplies, in the code now)

| Loop | Target II | Achieved II | Iteration latency | Loop latency |
|---|---|---|---|---|
| `training` (64) | 1 | 1 | 57 | 119 (module instance: 121) |
| `symbols_data` (64 to 1024) | 1 | 1 | 7 | 69 to 1029 |

Top latency 195 to 1155 cycles. Total: **DSP 10, LUT 5576 (10%), FF 9102 (8%), BRAM_18K 2.**

| Divider cost | Latency | DSP | LUT | FF |
|---|---|---|---|---|
| `training` instance | 121 cycles (loop 119, iteration depth 57) | 6 | 4712 | 8587 |
| of which 1 divider `udiv_45ns_32ns_42_49_1` | 49 cycles | 0 | 3382 | 4426 |
| of which 2 multipliers for `W` (`mul_42ns_16s_58_2_1`, `mul_42ns_17s_58_2_1`) | 2 cycles each | 4 | 176 | 410 |
| of which 2 multipliers (`H_re^2`, `H_im^2`) | | 2 | 12 | 0 |
| `symbols_data` instance (4 multiplies) | 71 to 1031 | 4 | 681 | 478 |

### Comparison (Variant 2 minus Variant 1)

Divider itself: LUT 3382 vs 5475 (-38%), FF 4426 vs 7169 (-38%). `training` instance: LUT 4712 vs 6261, FF 8587 vs 10166, but DSP 6 vs 2 (the two 42 x 16 bit multiplies take 2 DSP each). Whole module: LUT -1549, FF -1579, DSP +4, latency +7 cycles. The saving is smaller than "one divider instead of two" suggests because the single divider is wider (45-bit numerator) so that the reciprocal keeps its range and precision. The divider is still the largest block of the module (about 61% of its LUT).

## 4. Assumptions the plans did not settle

- Variant 2 (in the code): `inv = 1/|H|^2` with one integer divider, then `W_re = H_re * inv`, `W_im = -H_im * inv`. The divider is written as an explicit unsigned integer division on the raw bits of `mag2_t`, `raw(inv) = round(2^(F + 24) / raw(|H|^2))`, because the `ap_fixed` `/` operator gives a quotient with only the numerator's fraction bits (a numerator of 1 would give an integer result).
- Reciprocal type `inv_t = ap_ufixed<42, 22, AP_RND, AP_SAT>` (I = 22 integer bits, F = 20 fraction bits at DATA_W = 16; general: F = DATA_W + 4, I = (DATA_W - DATA_I) + 10). Reasoning:
  - **Fraction bits.** `coef_t` = `ap_fixed<24,10>` has an LSB of 2^-14. `W = H * inv`, and the error of `inv` is at most 2^-(F+1), so the error of `W` is at most `|H| * 2^-21`. With `|H| <= 8 sqrt(2) = 11.3` that is 2^-17.5, i.e. 0.09 of an LSB of `W`, so the reciprocal adds well under the rounding of `coef_t` itself. F = 19 would be 0.18 LSB; F = 20 was chosen to stay at about a tenth of an LSB (and then the product is rounded once into `coef_t`).
  - **Integer bits.** The smallest nonzero `|H|` is 1 LSB of `data_t` = 2^-12, for which `W = 1/|H|` is above the `coef_t` limit of 512 and must saturate. That needs `inv >= 512 / |H| = 2^(9 + 12) = 2^21` to be representable, so `inv` needs 22 integer bits (unsigned, range [0, 2^22)). Fewer integer bits would clamp `inv` early and leave `W` too small and unsaturated on deeply faded subcarriers (example: with 18 integer bits and `|H|` = 2^-12, true `W` = 4096 but the hardware would give 2^-12 * 2^18 = 64). The unsigned type avoids a sign bit; `1/|H|^2` is never negative.
  - **Saturation of the quotient.** `|H|^2` as small as 2^-24 gives `inv` = 2^24, which exceeds the 22-bit range; the quotient is clamped to the maximum (all ones) before the multiply. Then `W = H * inv_max` is at least 2^-12 * 2^22 = 1024 for any nonzero `H` with one part at 1 LSB, so it still saturates `coef_t`.
  - Cost of this width: the divider is 45 / 32 bit (numerator `2^(F+24)`) and the `W` multiplies are 42 x 16 bit (2 DSP each).
  - Measured effect: `rel_err` is the same or better than Variant 1 in every case (-75.3, -68.5, -70.4, -75.4, -62.6 dB vs -71.6, -68.4, -69.7, -69.7, -62.4 dB).
- Zero guard: `|H|^2 == 0` gives `W = 0` (so the output is 0), checked on the `mag2_t` value.
- `|H|^2` is a `mag2_t` = `ap_fixed<32,8>` (24 fraction bits). Its maximum is 128 (both parts at the `data_t` limit of 8 in magnitude), which saturates to 127.99998. Only reachable at a full-scale training value, where W is about 0.1 and the error is negligible.
- Worst case on W: for the smallest nonzero `|H|` (1 LSB of `data_t`), W exceeds 512 and saturates at the `coef_t` limit by design (see `modules.md` M3 saturation note). No wrapping types were introduced in M3.
- Reference `m3_out` is clipped to `data_t` before the error (as in `modules.md`); `m3_coef` was not used.

## 5. Differences from `plans/modules.md`

None in behavior or interface. `training` and `data` match the specified sequencing; the loop that holds `data` is labeled `symbols`.

## 6. Open questions

- Variant 2 still has a divider with 3382 LUT / 4426 FF at II=1 although it is needed only 64 times per frame. As instructed, I did not try sharing it (II > 1) or a Newton-Raphson reciprocal.
- `plans/testbench.md` Section 4 sets II = 1 for `training`; it is met in both variants.
- The narrower-`inv_t` example in Section 4 is hand arithmetic only; I did not build a narrower `inv_t`.
