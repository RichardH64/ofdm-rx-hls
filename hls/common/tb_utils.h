// Testbench-only helpers (floating point allowed). Not synthesized.
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "ofdm_types.h"

namespace tb {

struct cd { double re, im; };

// One sample per line: "re im".
inline bool load_cplx(const std::string& path, std::vector<cd>& v) {
    std::ifstream f(path.c_str());
    if (!f) return false;
    v.clear();
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        cd c;
        if (ss >> c.re >> c.im) v.push_back(c);
    }
    return true;
}

// "key value" lines (info.txt).
inline bool load_info(const std::string& path, std::map<std::string, double>& m) {
    std::ifstream f(path.c_str());
    if (!f) return false;
    std::string k;
    double val;
    while (f >> k >> val) m[k] = val;
    return true;
}

// Relative error in dB: 10 log10( sum|hw-ref|^2 / sum|ref|^2 ).
inline double rel_err_db(const std::vector<cd>& hw, const std::vector<cd>& ref) {
    double num = 0, den = 0;
    size_t n = hw.size() < ref.size() ? hw.size() : ref.size();
    for (size_t i = 0; i < n; i++) {
        double dr = hw[i].re - ref[i].re, di = hw[i].im - ref[i].im;
        num += dr * dr + di * di;
        den += ref[i].re * ref[i].re + ref[i].im * ref[i].im;
    }
    if (num == 0) return -300.0;
    if (den == 0) return 300.0;
    return 10.0 * std::log10(num / den);
}

// Clip to the data_t range [-2^(I-1), 2^(I-1) - 2^-(W-I)].
inline double clip_data(double x) {
    const double hi = std::ldexp(1.0, DATA_I - 1) - std::ldexp(1.0, -(DATA_W - DATA_I));
    const double lo = -std::ldexp(1.0, DATA_I - 1);
    return x > hi ? hi : (x < lo ? lo : x);
}
inline cd clip_data(cd c) { cd r = {clip_data(c.re), clip_data(c.im)}; return r; }

inline cplx_t to_cplx(const cd& c) {
    cplx_t s;
    s.re = data_t(c.re);
    s.im = data_t(c.im);
    return s;
}
inline cd from_cplx(const cplx_t& s) {
    cd c = {s.re.to_double(), s.im.to_double()};
    return c;
}

}  // namespace tb
