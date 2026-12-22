# Prompt: HLS implementation of the OFDM receiver IP

| Version | Date | Change |
|---|---|---|
| v1 | 2026-12-21 | Initial prompt - Run 1 (Milestone 4: M1 CFO + shared infrastructure) |
| v2 | 2026-12-21 | Added exact C++ signatures and type-name requirements; absolute vector path in run_hls.tcl; verbatim tool reporting; Run 1 report path; no files outside hls/ | 
| v3 | 2026-12-21 | Vitis HLS 2026.1; fallback to vitis-run if vitis_hls is missing; report exact build command |
| v4 | 2026-12-21 | Run 2 (M2 FFT); vitis-run with HLS_MODULE / HLS_STEPS is the standard build form; wrapping internal types allowed with a worst-case bound; baseline FFT synthesis before any optimization |
| v5 | 2026-12-21 | Run 3 (M3 equalizer); LOOP_TRIPCOUNT on num_sym-dependent loops; report divider cost |
| v6 | 2026-12-21 | Run 4 (M4 demapper, top level, full chain incl. co-simulation); ap_fixed division pitfall; build-command note |

## 1. Role and goal

You are implementing a streaming, impairment-aware OFDM baseband receiver IP in Vitis HLS, verified module by module against a Python golden model (`python/ofdm_model.py`). This single prompt covers the full receive chain (`M1` -> `M2` -> `M3` -> `M4` + top-level `DATAFLOW` wrapper), executed one milestone at a time; only **Section 3 (Scope of this run)** changes between runs. For each run, "done" means the scoped module(s) compile, pass C simulation against all five test vector cases with output counts checked, synthesize cleanly within target constraints, and produce a concise `REPORT.md`.

## 2. Read these first (in this order of authority)

1. `plans/modules.md`: **authoritative** for interfaces, types, bit widths,
   sequencing and pragmas. If anything below conflicts with it, stop and ask.
2. `plans/testbench.md`: test cases, pass criteria, performance targets.
3. `plans/milestones.md`: build order.
4. `python/ofdm_model.py`: reference math. Each `mN_*` function is the exact
   behavior of module MN, inputs and outputs included.
5. `tests/vectors/<case>/`: test vectors (see `python/README.md` for the
   file format). Do not regenerate or edit them.
6. `hls/common/ofdm_tables.h`: generated constants (training sequence,
   FFT twiddles, CORDIC table). Do not edit by hand; it comes from
   `python/gen_hls_tables.py`.

## 3. Scope of this run

**Completed:**
- Run 1 (Milestone 4): M1 CFO, `hls/common/ofdm_types.h`, `hls/common/tb_utils.h`, `hls/run_hls.tcl`.
- Run 2 (Milestone 5): M2 CP removal + FFT (`hls/m2_fft/`).
- Run 3 (Milestone 6): M3 channel estimate + ZF equalizer (`hls/m3_eq/`), reciprocal + 2 multiplies.

Reuse all of these unchanged. If the top level needs a change in M1, M2 or M3 (for example an interface pragma that conflicts with DATAFLOW), make the smallest change, rerun that module's csim, and list it in the report.

**Current run - Run 4 (Milestones 7 and 8), the last module run:**

1. **M4** 16-QAM demapper + bit packer (`hls/m4_demap/`): `m4_demap.h`, `m4_demap.cpp`, `tb_m4_demap.cpp`. Input to the testbench is the Python `m3_out`; reference is `m4_out`. Run its csim and csynth on its own first.
2. **Top level** (`hls/top/`): `ofdm_rx.h`, `ofdm_rx.cpp` with `unpack`, M1 to M4 and `pack` in one `DATAFLOW` region, the `hls::stream` FIFOs and depths of `plans/modules.md` section 4, and the AXI4-Stream / AXI4-Lite interfaces of section 2.
3. **Full-chain testbench** `tb_ofdm_rx.cpp`: packs `rx_in.txt` into AXI4-Stream beats (format in `plans/modules.md` section 2), runs the IP, and checks, per case: output word count = num_sym x 8, TLAST only on the last beat, eps_hat within 1e-3 of `info.txt`, and bit errors against `tx_bits.txt` <= the float model's `bit_errors` + max(2, 0.5% of the bits).
4. Run the top level through **csim, csynth and cosim**. Co-simulation is the first RTL check of the whole chain; report its result and the measured latency and interval per case from the co-simulation report.

Report in `hls/top/REPORT.md` (and a short `hls/m4_demap/REPORT.md` for M4 alone). In the top-level report, add a table of total resources of the full IP against the Zynq-7020 (LUT, FF, DSP, BRAM_18K) and say which module limits throughput, with numbers.

**Do not touch:**

- `python/`, `tests/vectors/`, `plans/` (if you think a plan is wrong, say so in your report instead of editing it)

## 4. What to build

The full receiver chains four streaming modules inside one `#pragma HLS DATAFLOW` region (`unpack` -> `M1` -> `M2` -> `M3` -> `M4` -> `pack`), using fixed-point `hls::stream` FIFOs sized so each stage can overlap without deadlocking (see `plans/modules.md` Section 3 for exact equations and sequencing):

- **M1 - CFO estimate and derotation (`hls/m1_cfo/`):** Correlate the two 32-sample preamble halves ($P = \sum_{m=0}^{31} y^*[16+m] y[48+m]$), estimate $\hat{\varepsilon} = \angle P / \pi$ via vectoring CORDIC, drop the preamble, and derotate the training and data symbols ($y'[n] = y[80+n] e^{-j 2\pi \hat{\varepsilon} n / 64}$) using an NCO phase accumulator and rotation CORDIC (bypassed when `cfo_bypass = 1`).
- **M2 - CP removal + 64-point FFT (`hls/m2_fft/`):** Discard the 16-sample cyclic prefix of each symbol and compute the normalized 64-point forward FFT ($Y_k = \frac{1}{8} \sum_{n=0}^{63} y'[n] e^{-j 2\pi k n / 64}$) using a plain C++ radix-2 decimation-in-time butterfly with twiddles from `ofdm_tables.h`.
- **M3 - Channel estimate + ZF equalizer (`hls/m3_eq/`):** From the known BPSK training symbol, compute $H_k = Y_k X_k^*$ (sign flip only) and $W_k = H_k^* / \vert{}H_k\vert{}^2$ once per frame (64 divisions, zero-guarded), then equalize each data symbol via $\hat{X}_k = Y_k W_k$.
- **M4 - 16-QAM demapper + bit packer (`hls/m4_demap/`):** Perform Gray-coded hard decisions per axis using threshold comparators ($0$ and $2/\sqrt{10}$), pack 8 subcarriers (4 bits each) into each 32-bit `word_t`, and assert `TLAST` on the frame's last beat in `pack`.
- **Top level (`hls/top/ofdm_rx.cpp`):** Wrap `unpack`, `M1`-`M4`, and `pack` in `#pragma HLS DATAFLOW` with AXI4-Stream (`s_axis`, `m_axis`) and AXI4-Lite (`num_sym`, `cfo_bypass`, `eps_hat`, `ap_ctrl_hs`).

Required:

- Use these exact C++ top function signatures:

```
void m1_cfo(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out,
            int num_sym, bool bypass, eps_t& eps_hat);
void m2_fft(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym);
void m3_eq(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym);
void m4_demap(hls::stream<cplx_t>& in, hls::stream<word_t>& out, int num_sym);
void ofdm_rx(hls::stream<axis_t>& s_axis, hls::stream<axis_t>& m_axis,
             int num_sym, bool cfo_bypass, eps_t& eps_hat);
// axis_t = ap_axiu<32,0,0,0>; cplx_t = struct { data_t re; data_t im; }

```

- `ofdm_types.h` must define every type in `plans/modules.md` section 1 with exactly those names: `data_t`, `cplx_t` (fields `re`, `im`), `fft_t`, `twiddle_t`, `acc_t`, `cordic_t`, `phase_t`, `eps_t`, `mag2_t`, `coef_t`, `word_t`. `hls/common/ofdm_tables.h` already includes it and uses `twiddle_t` and `phase_t`.
- Include `DATA_W` and `DATA_I` as `#ifndef` defaults (`16` and `4`) in `hls/common/ofdm_types.h` so the bit-width sweep can override them with `-D`.

- Module-specific requirements:
  - **M1:** CORDIC in turns with a wrapping `phase_t` (`AP_WRAP`); both preamble and derotate loops target `II=1`.
  - **M2:** Explicit radix-2 scaling of $1/2$ after stages 0, 2, and 4 ($1/8$ total); `DEPENDENCE inter false` on `re`/`im` arrays in the butterfly loop.
  - **M3:** `W_k` computed once per frame outside the per-symbol data loop; divide-by-zero guard on $\vert{}H_k\vert{}^2$.
  - **M4:** Comparators only (no multipliers); `II=1` over `num_sym * 64` subcarriers.

## 5. Constraints

- Vitis HLS 2026.1 on the NYU server, `-flow_target vivado`
- Part `xc7z020clg400-1` (Zynq-7020), clock `10 ns` (`100 MHz`)
- Every loop labeled, so it shows by name in the synthesis report
- Every loop whose trip count depends on `num_sym` gets `#pragma HLS LOOP_TRIPCOUNT` (num_sym 1 to 16), so the report gives a latency range instead of `?`
- Streaming loops target `PIPELINE II=1` (targets per loop in `plans/testbench.md` Section 4). If a loop can't reach `II=1`, don't hide it: report the achieved II and what limits it.
- No dynamic memory, recursion, `std::complex`, or floating point in synthesized code (floating point is fine in testbenches)
- **FFT:** Not allowed to use the AMD FFT LogiCORE (`hls_fft.h`); implement the plain C++ radix-2 FFT as specified in `plans/modules.md`.
- Truncating or wrapping internal types (as in M1's `acc_w_t`, `cordic_w_t`) are allowed when they save timing or area, but only with a worst-case bound in the report showing they cannot overflow.
- `ap_fixed` division keeps only the numerator's fraction bits (found in Run 3); avoid it, or scale explicitly as M3 does.

## 6. Verification

Write a C++ testbench `tb_<module>.cpp` next to each module (and `tb_ofdm_rx.cpp` for the top level) that:

- reads the vector folder from `argv[1]` and loops over all 5 cases: `clean`, `multipath`, `cfo`, `cfo_negative`, `cfo_bypass`
- feeds the **Python model's output of the previous stage** as input (not the previous HLS module's output)
- applies the pass criteria from `plans/testbench.md` Section 3, including **output counts**
- prints one PASS/FAIL line per case and a final `TEST PASSED` / `TEST FAILED` line, and returns nonzero on failure

Known pitfalls to handle (found during model/C-sim development):

- **Phase accumulation (M1):** An accumulated phase can pass outside CORDIC's convergence range (e.g., past $-0.75$ turns); reduce phase to $[-0.5, 0.5)$ turns before applying the half-turn fold.
- **Saturation (M3):** On deeply faded subcarriers or in `cfo_bypass`, equalized values saturate at the edge of `data_t` ($[-8, 8)$ by design). Clip the float reference to the `data_t` range before computing relative error.
- **Near-threshold decisions (M4):** A value closer to a decision threshold than one quantization step can round either way, especially when sweeping `DATA_W` down to 12 bits; scale tolerance with `DATA_W` and report near-threshold flips without failing.

## 7. Build flow

`hls/run_hls.tcl` exists from Run 1. `vitis_hls` is not part of 2026.1; build through `vitis-run`, passing the module and steps as environment variables, from `hls/`:

```
env HLS_MODULE=<module> HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
```

(Verified from tcsh by the user. If `env ...` prints nothing in your shell, `export HLS_MODULE=... HLS_STEPS=...; vitis-run ...` is equivalent.) For Run 4: `HLS_MODULE=m4_demap`, then `HLS_MODULE=top HLS_STEPS="csim csynth cosim"`.

- default steps: `csim csynth`
- `DATA_W` read from the environment if set
- projects created as `hls/proj_<module>/` (git-ignored)
- `run_hls.tcl` passes the absolute vector path (`[file normalize <repo>/tests/vectors]`) to both `csim_design -argv` and `cosim_design -argv`.

The NYU server uses tcsh. Vitis needs `module load /home/shared/modules/xilinx` first.

## 8. Report back

Run every command yourself. Report only numbers copied from actual tool output, and paste the final `TEST PASSED` / `TEST FAILED` line verbatim. If a step can't run, say so. State the exact build command you ran.

When done, write `hls/<module>/REPORT.md` (for Run 4, `hls/top/REPORT.md` and `hls/m4_demap/REPORT.md`) with:

1. Files created or changed
2. C sim result: the PASS/FAIL line for each case, and the error numbers
3. Synthesis: II and latency per loop, and DSP / LUT / FF / BRAM
4. Every assumption you made that the plans didn't settle
5. Every place the code differs from `plans/modules.md`, and why
6. Open questions for me

## 9. Do not

- commit or push
- edit test vectors, the Python model, or the plans
- weaken a pass criterion to make a test pass; report the failure instead
- create files outside `hls/`