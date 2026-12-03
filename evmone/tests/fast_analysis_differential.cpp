#include <evmone/baseline.hpp>
#include <cstring>
namespace evmone::regional {baseline::CodeAnalysis fast_analysis(bytes_view);}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>
#include <fstream>
#include <nlohmann/json.hpp>

using Code = std::vector<uint8_t>;
using namespace evmone;

static size_t validated = 0;
void check(const Code& code)
{
    bytes_view raw{code.data(), code.size()};
    auto ref = baseline::analyze(raw);
    auto fast = regional::fast_analysis(raw);
    if (ref.code() != fast.code()) std::abort();
    for (size_t i = 0; i <= code.size() + 33; ++i)
        if (ref.check_jumpdest(i) != fast.check_jumpdest(i)) std::abort();
    if (std::memcmp(ref.code().data() + code.size(), fast.code().data() + code.size(), 33))
        std::abort();
    ++validated;
}

int main(int argc,char** argv)
{
    check({});
    std::mt19937 rng{444};
    for (size_t width = 0; width <= 32; ++width)
        for (size_t cut = 0; cut <= 35; ++cut)
            for (size_t offset : {0,1,30,31,32,63,64}) {
                Code c(offset, 0x5b);
                c.push_back(uint8_t(0x5f + width));
                for (size_t j = 0; j < cut; ++j) c.push_back(j % 3 ? 0x5b : 0x7f);
                check(c);
            }
    for (size_t k = 0; k < 1800; ++k) {
        Code c(rng() % 2000);
        for (auto& x : c) {
            x = rng();
            if (k % 3 && x % 3 == 0) x = 0x5b;
            else if (k % 2 && x % 3) x = 0x60 + (x % 32);
        }
        check(c);
    }
    if(argc!=2)return 2;
    nlohmann::json plans;std::ifstream(argv[1])>>plans;
    size_t real=0;
    for(const auto& item:plans["codes"]){
        std::string hex=item["code"];if(hex.starts_with("0x"))hex.erase(0,2);
        Code code;code.reserve(hex.size()/2);
        for(size_t i=0;i<hex.size();i+=2)code.push_back(std::stoul(hex.substr(i,2),nullptr,16));
        check(code);++real;
    }
    if(!real)return 3;
    std::printf("validated %zu jump-map cases including %zu real bytecodes, PUSH payloads, truncated immediates and padding\n",validated,real);
    return 0;
}
