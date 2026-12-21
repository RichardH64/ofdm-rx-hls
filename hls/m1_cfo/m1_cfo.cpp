#include "m1_cfo.h"
#include "../common/ofdm_tables.h"

#define NCP 16
#define NFFT 64
#define HALF 32
#define NSYM_LEN (NCP + NFFT)   // 80 samples per symbol
#define MAX_SYM 16

// Gain correction 1 / 1.6468 as an 18-bit constant (fits one DSP multiplier).
typedef ap_fixed<18, 1> gain_t;

// Same width as cordic_t but truncating and wrapping: the shift-and-add
// stages need no rounding adders or saturation logic (values stay inside the
// range, see the scaling notes below).
typedef ap_fixed<DATA_W + 8, DATA_I + 2, AP_TRN, AP_WRAP> cordic_w_t;
// Preamble accumulator, same width as acc_t, without saturation logic in the
// loop-carried add.
typedef ap_fixed<DATA_W + 18, DATA_I + 10, AP_TRN, AP_WRAP> acc_w_t;
// Product sum of one correlation step (two 16x16 products).
typedef ap_fixed<2 * DATA_W + 1, 2 * DATA_I + 1> term_t;

// Vectoring CORDIC in turns: returns angle(x + jy) in [-0.5, 0.5].
static phase_t cordic_angle(cordic_w_t y, cordic_w_t x) {
#pragma HLS INLINE
    phase_t z = 0;
    // Fold the left half-plane onto the right: rotate by half a turn.
    if (x < 0) {
        z = (y >= 0) ? phase_t(0.5) : phase_t(-0.5);
        x = -x;
        y = -y;
    }
CORDIC_ANGLE:
    for (int i = 0; i < CORDIC_ITERS; i++) {
#pragma HLS UNROLL
        cordic_w_t xs = x >> i;
        cordic_w_t ys = y >> i;
        if (y >= 0) {
            x = x + ys;
            y = y - xs;
            z = z + CORDIC_ATAN_TURNS[i];
        } else {
            x = x - ys;
            y = y + xs;
            z = z - CORDIC_ATAN_TURNS[i];
        }
    }
    return z;
}

// Rotation CORDIC in turns: returns v * exp(j 2 pi phase).
static cplx_t cordic_rotate(cplx_t v, phase_t phase) {
#pragma HLS INLINE
    // Reduce to [-0.5, 0.5) turns (phase_t itself wraps at +-1 turn).
    phase_t r = phase;
    if (r >= phase_t(0.5)) r = r - phase_t(1);
    else if (r < phase_t(-0.5)) r = r + phase_t(1);
    // Fold by half a turn into the CORDIC convergence range (about +-0.27).
    bool flip = false;
    if (r > phase_t(0.25)) { r = r - phase_t(0.5); flip = true; }
    else if (r < phase_t(-0.25)) { r = r + phase_t(0.5); flip = true; }

    cordic_w_t x = v.re;
    cordic_w_t y = v.im;
    if (flip) { x = -x; y = -y; }
    phase_t z = r;
CORDIC_ROT:
    for (int i = 0; i < CORDIC_ITERS; i++) {
#pragma HLS UNROLL
        cordic_w_t xs = x >> i;
        cordic_w_t ys = y >> i;
        if (z >= 0) {
            x = x - ys;
            y = y + xs;
            z = z - CORDIC_ATAN_TURNS[i];
        } else {
            x = x + ys;
            y = y - xs;
            z = z + CORDIC_ATAN_TURNS[i];
        }
    }
    const gain_t inv_gain = CORDIC_GAIN_INV;
    cplx_t o;
    o.re = data_t(x * inv_gain);
    o.im = data_t(y * inv_gain);
    return o;
}

void m1_cfo(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out,
            int num_sym, bool bypass, eps_t& eps_hat) {
#pragma HLS INTERFACE axis port=in
#pragma HLS INTERFACE axis port=out
#pragma HLS INTERFACE ap_none port=num_sym
#pragma HLS INTERFACE ap_none port=bypass

    // Phase 1: Schmidl-Cox correlation of the two preamble halves.
    data_t buf_re[HALF], buf_im[HALF];
    // Writes (samples 16..47) and reads (48..79) are 32 iterations apart,
    // so there is no loop-carried hazard inside the pipeline depth.
#pragma HLS DEPENDENCE variable=buf_re inter false
#pragma HLS DEPENDENCE variable=buf_im inter false
    acc_w_t p_re = 0, p_im = 0;
PREAMBLE:
    for (int i = 0; i < NSYM_LEN; i++) {
#pragma HLS PIPELINE II=1
        cplx_t s = in.read();
        if (i >= NCP && i < NCP + HALF) {
            buf_re[i - NCP] = s.re;
            buf_im[i - NCP] = s.im;
        } else if (i >= NCP + HALF) {
            data_t ar = buf_re[i - NCP - HALF];
            data_t ai = buf_im[i - NCP - HALF];
            // conj(a) * s
            term_t t_re = ar * s.re + ai * s.im;
            term_t t_im = ar * s.im - ai * s.re;
            p_re += t_re;
            p_im += t_im;
        }
    }

    // Phase 2: angle(P) in turns; eps_hat = 2 * angle; step = -angle / 32.
    // P is scaled by 1/256 so that |P| * CORDIC gain stays inside cordic_t.
    cordic_w_t cx = cordic_w_t(p_re >> 8);
    cordic_w_t cy = cordic_w_t(p_im >> 8);
    phase_t angle = cordic_angle(cy, cx);
    eps_hat = eps_t(angle) * 2;
    phase_t step = -(angle >> 5);

    // Phase 3: NCO + rotation CORDIC over training and data symbols.
    const int n_samples = (1 + num_sym) * NSYM_LEN;
    phase_t phase = 0;
DEROTATE:
    for (int n = 0; n < n_samples; n++) {
#pragma HLS PIPELINE II=1
#pragma HLS LOOP_TRIPCOUNT min=160 max=1360 avg=320
        cplx_t s = in.read();
        cplx_t o = bypass ? s : cordic_rotate(s, phase);
        out.write(o);
        phase += step;
    }
}
