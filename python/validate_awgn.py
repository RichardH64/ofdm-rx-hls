"""
Sanity check on a flat channel with no CFO. Compares three things:

  estimated CFO  the real receiver (CFO estimated from the preamble)
  known CFO      same receiver with CFO correction bypassed (true CFO is 0)
  theory@-3dB    16-QAM AWGN theory shifted by 3 dB

Expected:
* "known CFO" sits on "theory@-3dB": the LS channel estimate from one noisy
  training symbol costs about 3 dB.
* "estimated CFO" is worse again: noise in the CFO estimate leaves a small
  residual offset whose phase drift grows over the frame. This is the cost
  of having no pilot tracking (see frame_len_sweep.py).

Usage:
    python validate_awgn.py [--frames 400]
"""

import argparse

import numpy as np
from scipy.special import erfc

import ofdm_model as m


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, default=400)
    args = ap.parse_args()
    print(" SNR   estimated CFO   known CFO   theory@-3dB   theory")
    for snr in [6, 9, 12, 15, 18]:
        rng = np.random.default_rng(snr)
        e_est = e_known = tot = 0
        for _ in range(args.frames):
            x, b = m.build_frame(m.NUM_SYM_DEFAULT, rng)
            y = m.apply_channel(x, np.array([1 + 0j]), 0.0, snr, rng)
            e_est += int(np.sum(m.receive(y)["bits"] != b))
            e_known += int(np.sum(m.receive(y, cfo_bypass=True)["bits"] != b))
            tot += b.size
        th = 3 / 8 * erfc(np.sqrt(10 ** (snr / 10) / 10))
        th3 = 3 / 8 * erfc(np.sqrt(10 ** ((snr - 3) / 10) / 10))
        print(f"{snr:3d}   {e_est / tot:.3e}       {e_known / tot:.3e}   "
              f"{th3:.3e}     {th:.3e}")


if __name__ == "__main__":
    main()
