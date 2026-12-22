// M3: channel estimate from the training symbol + zero-forcing equalizer.
#pragma once

#include "../common/ofdm_types.h"

// in : (1 + num_sym) * 64 values (training symbol first)
// out: num_sym * 64 equalized values
void m3_eq(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out, int num_sym);
