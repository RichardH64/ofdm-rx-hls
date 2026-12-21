// M1: CFO estimate from the preamble and derotation of the rest of the frame.
#pragma once

#include "../common/ofdm_types.h"

// in : (2 + num_sym) * 80 samples (preamble, training, data)
// out: (1 + num_sym) * 80 samples (preamble consumed)
void m1_cfo(hls::stream<cplx_t>& in, hls::stream<cplx_t>& out,
            int num_sym, bool bypass, eps_t& eps_hat);
