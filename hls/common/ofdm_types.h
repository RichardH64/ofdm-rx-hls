// Fixed-point types shared by all modules (plans/modules.md section 1).
// DATA_W / DATA_I can be overridden with -DDATA_W=.. for the bit-width sweep.
#pragma once

#include <ap_fixed.h>
#include <ap_int.h>
#include <ap_axi_sdata.h>
#include <hls_stream.h>

#ifndef DATA_W
#define DATA_W 16
#endif
#ifndef DATA_I
#define DATA_I 4
#endif

// Samples and subcarrier values, [-8, 8) at the defaults.
typedef ap_fixed<DATA_W, DATA_I, AP_RND, AP_SAT> data_t;
// FFT internal values (headroom for stage growth).
typedef ap_fixed<DATA_W + 4, DATA_I + 2, AP_RND, AP_SAT> fft_t;
// FFT twiddle ROM.
typedef ap_fixed<18, 2, AP_RND, AP_SAT> twiddle_t;
// Schmidl-Cox accumulator P.
typedef ap_fixed<DATA_W + 16, DATA_I + 8, AP_RND, AP_SAT> acc_t;
// CORDIC working values.
typedef ap_fixed<DATA_W + 8, DATA_I + 2, AP_RND, AP_SAT> cordic_t;
// Phase in turns (1 turn = 2 pi), wraps like modulo 2 pi.
typedef ap_fixed<28, 1, AP_RND, AP_WRAP> phase_t;
// Estimated CFO in subcarrier spacings, abs < 1.
typedef ap_fixed<24, 2, AP_RND, AP_SAT> eps_t;
// abs(H)^2 in the equalizer.
typedef ap_fixed<2 * DATA_W, 2 * DATA_I, AP_RND, AP_SAT> mag2_t;
// Equalizer coefficient W, up to +-512.
typedef ap_fixed<DATA_W + 8, 10, AP_RND, AP_SAT> coef_t;
// Packed demapper output.
typedef ap_uint<32> word_t;

// Complex sample on every internal stream.
struct cplx_t {
    data_t re;
    data_t im;
};

// AXI4-Stream beat of the top level.
typedef ap_axiu<32, 0, 0, 0> axis_t;
