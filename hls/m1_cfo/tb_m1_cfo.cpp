// Testbench for M1: feeds rx_in, compares with the Python model's m1_out and eps_hat.
#include <cmath>
#include <cstdio>
#include <string>

#include "m1_cfo.h"
#include "../common/tb_utils.h"

static const char* CASES[5] = {"clean", "multipath", "cfo", "cfo_negative", "cfo_bypass"};
static const double EPS_TOL = 1e-3;
static const double ERR_DB_MAX = -30.0;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <vector dir>\n", argv[0]);
        return 1;
    }
    std::string root = argv[1];
    int failures = 0;

    for (int c = 0; c < 5; c++) {
        std::string dir = root + "/" + CASES[c];
        std::vector<tb::cd> rx, ref;
        std::map<std::string, double> info;
        if (!tb::load_cplx(dir + "/rx_in.txt", rx) ||
            !tb::load_cplx(dir + "/m1_out.txt", ref) ||
            !tb::load_info(dir + "/info.txt", info)) {
            std::printf("FAIL %-13s cannot read vectors in %s\n", CASES[c], dir.c_str());
            failures++;
            continue;
        }
        int num_sym = (int)info["num_sym"];
        bool bypass = info["cfo_bypass"] != 0;
        size_t n_in = (size_t)(2 + num_sym) * 80, n_out = (size_t)(1 + num_sym) * 80;

        hls::stream<cplx_t> in, out;
        for (size_t i = 0; i < rx.size(); i++) in.write(tb::to_cplx(rx[i]));
        eps_t eps_hat = 0;
        m1_cfo(in, out, num_sym, bypass, eps_hat);

        std::vector<tb::cd> hw;
        while (!out.empty()) hw.push_back(tb::from_cplx(out.read()));
        bool leftover = !in.empty();

        double eps_err = std::fabs(eps_hat.to_double() - info["eps_hat"]);
        bool counts_ok = rx.size() == n_in && ref.size() == n_out && hw.size() == n_out && !leftover;
        double err_db = hw.size() == ref.size() ? tb::rel_err_db(hw, ref) : 0.0;
        bool ok = counts_ok && eps_err < EPS_TOL && err_db < ERR_DB_MAX;
        std::printf("%s %-13s eps_hat=%.6f ref=%.6f |err|=%.2e  rel_err=%.1f dB  out=%zu/%zu%s\n",
                    ok ? "PASS" : "FAIL", CASES[c], eps_hat.to_double(), info["eps_hat"],
                    eps_err, err_db, hw.size(), n_out, leftover ? "  (input not consumed)" : "");
        if (!ok) failures++;
    }
    std::printf(failures ? "TEST FAILED\n" : "TEST PASSED\n");
    return failures ? 1 : 0;
}
