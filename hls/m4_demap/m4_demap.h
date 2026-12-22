// M4: hard 16-QAM demapper + bit packer.
#pragma once

#include "../common/ofdm_types.h"

// in : num_sym * 64 equalized values
// out: num_sym * 8 words, subcarrier k in nibble (k % 8) of word k / 8
void m4_demap(hls::stream<cplx_t>& in, hls::stream<word_t>& out, int num_sym);
