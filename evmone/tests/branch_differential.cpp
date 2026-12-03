#include <evmone/baseline.hpp>
#include <evmone/vm.hpp>
#include <evmone/evmone.h>
#include "regions.hpp"
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
using namespace evmone;
int main() {
    evmc::VM x{evmc_create_evmone()}, y{evmc_create_evmone()};
    auto& vx = *static_cast<VM*>(x.get_raw_pointer());
    auto& vy = *static_cast<VM*>(y.get_raw_pointer());
    evmc_host_interface host{}; evmc_message msg{}; size_t tested = 0;
    std::mt19937_64 random{8546201};
    for (unsigned trial = 0; trial < 30000; ++trial) {
        constexpr unsigned heights[] = {0, 1, 2, 3, 1023, 1024};
        const unsigned height = heights[trial % 6], width = 1 + (trial / 6) % 2;
        const unsigned op = 0x10 + (trial / 12) % 6;
        const bool invert = (trial / 72) % 2;
        std::vector<uint8_t> code;
        for (unsigned i = 0; i < height; ++i) {
            code.push_back(0x7f);
            for (unsigned k = 0; k < 32; ++k)
                code.push_back(trial % 5 == 0 ? 0 : trial % 5 == 1 ? 0xff : uint8_t(random()));
        }
        code.push_back(uint8_t(op)); if (invert) code.push_back(0x15);
        code.push_back(uint8_t(0x5f + width)); const auto operand = code.size();
        code.resize(code.size() + width); code.push_back(0x57);
        code.insert(code.end(), {0x60, 0x11, 0x60, 0, 0x52, 0x60, 32, 0x60, 0, 0xf3});
        const auto valid = code.size();
        code.insert(code.end(), {0x5b, 0x60, 0x22, 0x60, 0, 0x52, 0x60, 32, 0x60, 0, 0xf3});
        const auto target = trial % 3 == 0 ? valid : trial % 3 == 1 ? valid + 1 : 65535;
        for (unsigned i = 0; i < width; ++i) code[operand + i] = uint8_t(target >> (8 * (width - i - 1)));
        if (trial % 17 == 0) code.resize(operand + (trial % width));
        auto analysis = baseline::analyze({code.data(), code.size()});
        const auto revision = trial % 2 ? EVMC_FRONTIER : EVMC_PRAGUE;
        const int64_t extras[] = {0, 2, 3, 6, 10, 12, 13, 15, 16, 17, 18, 19, 20, 100};
        msg.gas = int64_t(height) * 3 + extras[(trial / 144) % 14];
        evmc::Result r{baseline::execute(vx, host, nullptr, revision, msg, analysis)};
        regional::Plan plan;
        plan.original.assign(code.begin(),code.end());
        evmc::Result s{regional::execute(vy, host, nullptr, revision, msg, analysis, plan)};
        if (r.status_code != s.status_code || r.gas_left != s.gas_left || r.gas_refund != s.gas_refund ||
            r.output_size != s.output_size || (r.output_size && std::memcmp(r.output_data, s.output_data, r.output_size))) {
            std::fprintf(stderr, "mismatch trial=%u opcode=%u height=%u gas=%ld\n", trial, op, height, long(msg.gas));
            return 3;
        }
        ++tested;
    }
    std::printf("validated %zu condition-branch executions\n", tested);
}
