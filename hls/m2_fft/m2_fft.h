// M2: cyclic-prefix removal and normalized 64-point radix-2 FFT.
#pragma once

#include "../common/ofdm_types.h"

// in : (1 + num_sym) * 80 samples (CP + 64 per symbol)
// out: (1 + num_sym) * 64 values, natural order, scaled by 1/8
void m2_fft(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym);
