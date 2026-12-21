# Python golden model

Floating-point reference for every module of the receiver IP. Each `mN_*`
function in `ofdm_model.py` matches one HLS module, and its inputs and outputs
are exactly what crosses that module's stream.

| Function | HLS module | Stream in | Stream out |
|---|---|---|---|
| `m1_cfo` | M1 CFO estimate and correction | whole frame, (2 + num_sym) x 80 samples | training + data, derotated, (1 + num_sym) x 80 |
| `m2_cp_fft` | M2 CP removal + FFT (AMD FFT core) | (1 + num_sym) x 80 samples | (1 + num_sym) x 64 subcarriers |
| `m3_equalize` | M3 LS channel estimate + ZF equalizer | (1 + num_sym) x 64 | num_sym x 64 equalized |
| `m4_demap` | M4 16-QAM demapper + bit packer | num_sym x 64 | num_sym x 8 packed 32-bit words |

## Setup

    pip install -r requirements.txt

## Scripts (run from this folder)

| Script | What it does | Output |
|---|---|---|
| `gen_vectors.py` | Test vectors at every module boundary for 5 cases | `tests/vectors/<case>/` |
| `ber_sim.py` | Float BER vs. SNR, CFO correction on and off | `results/ber_float.csv/.png` |
| `frame_len_sweep.py` | BER vs. data-symbol position, to choose frame length | `results/frame_len_sweep.csv/.png` |
| `validate_awgn.py` | Flat-channel check against 16-QAM theory | printed table |
| `gen_hls_tables.py` | Training sequence, FFT twiddles and CORDIC constants for the HLS code | `hls/common/ofdm_tables.h` |

If you change the model's training sequence or constants, rerun
`gen_vectors.py` and `gen_hls_tables.py` together so the HLS code and the
test vectors stay in sync.

## Design decisions

**Known frame timing.** The PS finds the frame and streams it to the IP from
the preamble's first sample. The IP does not search for the frame; it only
uses the preamble to estimate CFO. This removes the sliding correlator and
replay buffer a full Schmidl-Cox detector needs.

**CFO estimate.** The preamble body is two identical 32-sample halves. CFO
rotates the second half by pi * eps, so eps_hat = angle(P) / pi with
P = sum conj(y[16+m]) y[48+m], m = 0..31. Using all 40 periodic pairs in the
preamble (CP included) only cut the estimate's error by about 10%, so the IP
keeps the simpler 32-pair sum.

**Short frames, no pilot tracking.** The CFO estimate is noisy, and the
residual offset rotates the constellation more with every symbol.
`frame_len_sweep.py` shows BER at 25 dB rising from 1.2e-2 on the first data
symbol to 1.6e-2 on the third and 7.3e-2 on the tenth. The IP uses 3 data
symbols per frame. An earlier version used 10 data symbols with 4 pilot
subcarriers per symbol to track the phase; that worked but needed an extra
module with a full-symbol buffer, so it moved to future work.

**Expected loss vs. theory** (`validate_awgn.py`):
* About 3 dB from estimating the channel with one noisy training symbol.
  With the true CFO, the receiver matches theory shifted by 3 dB.
* About 2 dB more at 15 to 18 dB SNR from CFO-estimate noise (no pilots).

## Vector file format

* Complex streams: one sample per line, `re im`.
* `m4_out.txt`: packed 32-bit words in hex. Subcarrier k is nibble (k % 8)
  of word k // 8, nibble = (bI0 << 3) | (bI1 << 2) | (bQ0 << 1) | bQ1.
* `tx_bits.txt`: one subcarrier per line, `bI0 bI1 bQ0 bQ1`.
* `info.json`: parameters, P, eps_hat, float-model bit errors.
* `info.txt`: the same values as plain `key value` lines, read by the C++
  testbenches.
