"""
Golden reference model for the CFO-correcting OFDM receiver IP (lean design).

Every receiver function here matches one HLS module (M1..M4), and its inputs
and outputs are exactly what crosses that module's stream boundary. The C++
testbenches compare each HLS module against these functions.

Conventions
-----------
* N = 64 subcarriers, cyclic prefix NCP = 16, symbol length NSYM = 80 samples.
* Unit average power per time-domain sample and per subcarrier:
      x = ifft(X) * sqrt(N)        (transmitter)
      Y = fft(y)  / sqrt(N)        (receiver)
* Frame = preamble symbol + training symbol + num_sym data symbols.
* Frame timing is known: the PS finds the frame and streams it to the IP
  starting at the preamble's first sample. The IP only estimates and
  corrects CFO, then demodulates.
* 16-QAM on all 64 subcarriers, Gray coded per axis, scaled by 1/sqrt(10):
      bits (b0 b1): 00 -> +1, 01 -> +3, 10 -> -1, 11 -> -3
  b0 is the sign bit, b1 is the inner/outer bit.
* Packed output word (M4): subcarrier k sits in nibble (k % 8) of word k // 8,
  nibble = (bI0 << 3) | (bI1 << 2) | (bQ0 << 1) | bQ1.
"""

import numpy as np

# ----------------------------------------------------------------------------
# Parameters
# ----------------------------------------------------------------------------
N = 64                 # FFT size
NCP = 16               # cyclic prefix
NSYM = N + NCP         # samples per OFDM symbol
L = N // 2             # Schmidl-Cox half length
QAM_SCALE = 1.0 / np.sqrt(10.0)
QAM_THRESH = 2.0 * QAM_SCALE
NUM_SYM_DEFAULT = 3    # short frames keep residual-CFO phase drift small

_rng_fixed = np.random.default_rng(6463)

# Preamble: random QPSK on even subcarriers only -> body = two identical
# halves of length L.
PREAMBLE_X = np.zeros(N, dtype=complex)
_even = np.arange(0, N, 2)
PREAMBLE_X[_even] = (
    (2 * _rng_fixed.integers(0, 2, _even.size) - 1)
    + 1j * (2 * _rng_fixed.integers(0, 2, _even.size) - 1)
)  # |X|^2 = 2 on half the subcarriers -> unit average power

# Training symbol: known BPSK (+1/-1) on all subcarriers, |X_k| = 1.
TRAINING_X = (2 * _rng_fixed.integers(0, 2, N) - 1).astype(complex)


# ----------------------------------------------------------------------------
# Transmitter
# ----------------------------------------------------------------------------
_LEVELS = {(0, 0): 1, (0, 1): 3, (1, 0): -1, (1, 1): -3}


def qam16_map(bits):
    """bits: (num, 4) array of (bI0, bI1, bQ0, bQ1) -> complex symbols."""
    bits = np.asarray(bits).reshape(-1, 4)
    i = np.array([_LEVELS[(a, b)] for a, b in bits[:, 0:2]])
    q = np.array([_LEVELS[(a, b)] for a, b in bits[:, 2:4]])
    return (i + 1j * q) * QAM_SCALE


def ofdm_symbol(X):
    """Frequency-domain symbol -> 80 time samples with cyclic prefix."""
    x = np.fft.ifft(X) * np.sqrt(N)
    return np.concatenate([x[-NCP:], x])


def build_frame(num_sym, rng):
    """Returns (time-domain frame, tx bits of shape (num_sym, N, 4))."""
    bits = rng.integers(0, 2, (num_sym, N, 4))
    syms = [ofdm_symbol(PREAMBLE_X), ofdm_symbol(TRAINING_X)]
    for s in range(num_sym):
        syms.append(ofdm_symbol(qam16_map(bits[s])))
    return np.concatenate(syms), bits


# ----------------------------------------------------------------------------
# Channel: multipath + CFO + AWGN
# ----------------------------------------------------------------------------
def random_channel(rng, num_taps=4, decay=0.5):
    """Exponential power delay profile, unit total power, num_taps <= NCP."""
    pdp = decay ** np.arange(num_taps)
    pdp /= pdp.sum()
    return np.sqrt(pdp / 2) * (rng.standard_normal(num_taps)
                               + 1j * rng.standard_normal(num_taps))


def apply_channel(x, h, eps, snr_db, rng):
    """y[n] = exp(j 2 pi eps n / N) (h * x)[n] + w[n], same length as x.
    eps is the CFO normalized to the subcarrier spacing."""
    y = np.convolve(x, h)[: x.size]
    n = np.arange(y.size)
    y = y * np.exp(1j * 2 * np.pi * eps * n / N)
    nvar = 10 ** (-snr_db / 10)
    w = np.sqrt(nvar / 2) * (rng.standard_normal(y.size)
                             + 1j * rng.standard_normal(y.size))
    return y + w


# ----------------------------------------------------------------------------
# Receiver, one function per HLS module
# ----------------------------------------------------------------------------
def m1_cfo(frame, bypass=False):
    """M1: CFO estimate and correction.

    The preamble body (samples NCP .. NCP+N-1) is two identical halves of
    length L. A CFO eps rotates the second half by 2*pi*eps*L/N = pi*eps:
        P       = sum_{m=0}^{L-1} conj(y[NCP+m]) * y[NCP+m+L]
        eps_hat = angle(P) / pi                 (valid for |eps| < 1)
    The preamble is consumed; the rest of the frame is derotated:
        y'[n] = y[NSYM+n] * exp(-j 2 pi eps_hat n / N)
    n counts from the first forwarded sample; the constant phase this leaves
    is absorbed by the channel estimate.

    Returns (P, eps_hat, forwarded samples).
    """
    a = frame[NCP:NCP + L]
    b = frame[NCP + L:NCP + 2 * L]
    P = np.sum(np.conj(a) * b)
    eps_hat = np.angle(P) / np.pi
    rest = frame[NSYM:]
    if bypass:
        return P, eps_hat, rest.copy()
    n = np.arange(rest.size)
    return P, eps_hat, rest * np.exp(-1j * 2 * np.pi * eps_hat * n / N)


def m2_cp_fft(samples):
    """M2: drop the first NCP of every NSYM samples, then
    Y_k = fft(y)/sqrt(N) in natural order. Returns (nsym, N)."""
    td = samples.reshape(-1, NSYM)[:, NCP:]
    return np.fft.fft(td, axis=1) / np.sqrt(N)


def m3_equalize(Y):
    """M3: first symbol is training.
        H_k = Y_k conj(X_k)                 (|X_k| = 1)
        W_k = conj(H_k) / |H_k|^2           (once per frame)
        X_hat_k = Y_k W_k                   (every data symbol)
    Returns (W, X_hat for the data symbols)."""
    H = Y[0] * np.conj(TRAINING_X)
    W = np.conj(H) / np.abs(H) ** 2
    return W, Y[1:] * W[None, :]


def _slice_axis(v):
    b0 = (v < 0).astype(np.uint32)
    b1 = (np.abs(v) > QAM_THRESH).astype(np.uint32)
    return b0, b1


def m4_demap(Xhat):
    """M4: hard 16-QAM slicer + packing.
    Returns (bits (nsym, N, 4), packed uint32 words (nsym, N // 8))."""
    bI0, bI1 = _slice_axis(Xhat.real)
    bQ0, bQ1 = _slice_axis(Xhat.imag)
    bits = np.stack([bI0, bI1, bQ0, bQ1], axis=-1)
    nib = (bI0 << 3) | (bI1 << 2) | (bQ0 << 1) | bQ1
    nib = nib.reshape(nib.shape[0], N // 8, 8)
    words = np.zeros(nib.shape[:2], dtype=np.uint32)
    for j in range(8):
        words |= nib[:, :, j].astype(np.uint32) << np.uint32(4 * j)
    return bits, words


def receive(frame, cfo_bypass=False):
    """Full float receiver. frame starts at the preamble's first sample and
    has length (2 + num_sym) * NSYM. Returns every intermediate signal."""
    P, eps_hat, s1 = m1_cfo(frame, cfo_bypass)
    Y = m2_cp_fft(s1)
    W, Xh = m3_equalize(Y)
    bits, words = m4_demap(Xh)
    return dict(P=P, eps_hat=eps_hat, m1_out=s1, m2_out=Y,
                m3_coef=W, m3_out=Xh, bits=bits, words=words)
