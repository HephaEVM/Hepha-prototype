// SPDX-License-Identifier: Apache-2.0

#include <evmone/baseline.hpp>
#include <algorithm>
#include <bit>
#include <cstring>
#if defined(__x86_64__)
#include <immintrin.h>
#endif
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include <cstdlib>
#include <string_view>

namespace hepha::jumpmap {
using evmone::BitsetSpan;
using evmone::bytes_view;
using evmone::baseline::CodeAnalysis;

inline size_t advance(const uint8_t* raw, size_t pc) noexcept
{
    const auto op = raw[pc];
    return pc + 1 + ((op & 0xe0) == 0x60 ? op - 0x5f : 0);
}

inline void scalar(bytes_view raw, BitsetSpan map) noexcept
{
    for (size_t pc = 0; pc < raw.size(); pc = advance(raw.data(), pc))
        if (raw[pc] == 0x5b) map.set(pc);
}

#if defined(__x86_64__)
// A byte at position q can only be PUSH data if some raw PUSH in [q-32,q)
// reaches it. A negative test certifies an instruction boundary. On a positive
// test, walk back to a certified boundary and decode the ambiguous span exactly.
__attribute__((target("avx2"))) inline void sparse(bytes_view raw, BitsetSpan map) noexcept
{
    const auto threshold = _mm256_setr_epi8(126,125,124,123,122,121,120,119,
        118,117,116,115,114,113,112,111,110,109,108,107,106,105,104,103,
        102,101,100,99,98,97,96,95);
    const auto dest = _mm256_set1_epi8(0x5b);
    const auto* p = raw.data();
    size_t boundary = 0;
    for (size_t block = 0; block < raw.size(); block += 32)
    {
        // Owned code has 33 zero padding bytes. No tail load reaches other storage.
        const auto bytes = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + block));
        auto positions = uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, dest)));
        while (positions != 0)
        {
            const size_t target = block + std::countr_zero(positions);
            positions &= positions - 1;
            if (target < boundary) continue;
            auto q = target;
            while (q >= 32 && q > boundary)
            {
                const auto prev = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + q - 32));
                auto covering = uint32_t(_mm256_movemask_epi8(_mm256_cmpgt_epi8(prev, threshold)));
                if (q - boundary < 32)
                    covering &= ~uint32_t{0} << (32 - (q - boundary));
                if (covering == 0) break;
                q = q - 32 + std::countr_zero(covering);
            }
            if (q < 32) q = boundary;
            while (q < target) q = advance(p, q);
            if (q == target) { map.set(target); ++q; }
            boundary = q;
        }
    }
}
#endif

#if defined(__aarch64__)
inline uint32_t mask16(uint8x16_t bytes) noexcept {
    static const uint8_t weights[16]={1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const auto bits=vandq_u8(bytes,vld1q_u8(weights));
    return uint32_t(vaddv_u8(vget_low_u8(bits))) | (uint32_t(vaddv_u8(vget_high_u8(bits)))<<8);
}
inline void sparse_arm(bytes_view raw,BitsetSpan map) noexcept {
    static const int8_t thresholds[32]={126,125,124,123,122,121,120,119,118,117,116,115,114,113,112,111,110,109,108,107,106,105,104,103,102,101,100,99,98,97,96,95};
    const auto* p=raw.data();size_t boundary=0;
    for(size_t block=0;block<raw.size();block+=32){
        auto positions=mask16(vceqq_u8(vld1q_u8(p+block),vdupq_n_u8(0x5b))) |
            (mask16(vceqq_u8(vld1q_u8(p+block+16),vdupq_n_u8(0x5b)))<<16);
        while(positions){
            const auto target=block+std::countr_zero(positions);positions&=positions-1;
            if(target<boundary)continue;auto q=target;
            while(q>=32&&q>boundary){
                auto covering=mask16(vcgtq_s8(vreinterpretq_s8_u8(vld1q_u8(p+q-32)),vld1q_s8(thresholds))) |
                    (mask16(vcgtq_s8(vreinterpretq_s8_u8(vld1q_u8(p+q-16)),vld1q_s8(thresholds+16)))<<16);
                if(q-boundary<32)covering&=~uint32_t{0}<<(32-(q-boundary));
                if(!covering)break;q=q-32+std::countr_zero(covering);
            }
            if(q<32)q=boundary;
            while(q<target)q=advance(p,q);
            if(q==target){map.set(target);++q;}boundary=q;
        }
    }
}
#endif

inline CodeAnalysis analyze(bytes_view raw)
{
    // Same layout and minimum STOP padding as upstream baseline::analyze_legacy.
    const size_t n = raw.size();
    const size_t map_offset = (n + 33 + 7) & ~size_t{7};
    const size_t words = n / 64 + 1;
    auto bytes = std::make_unique_for_overwrite<uint8_t[]>(map_offset + words * sizeof(uint64_t));
    if (n) std::memcpy(bytes.get(), raw.data(), n);
    std::fill_n(bytes.get() + n, map_offset - n, uint8_t{0});
    auto* storage = new (bytes.get() + map_offset) uint64_t[words]{};
    BitsetSpan map{storage};
    bytes_view owned{bytes.get(), n};
#if defined(__x86_64__)
    if (__builtin_cpu_supports("avx2")) sparse(owned, map);
    else
#endif
#if defined(__aarch64__)
    sparse_arm(owned,map);
#else
    scalar(owned, map);
#endif
    return {std::move(bytes), n, map};
}
}

namespace evmone::regional {
baseline::CodeAnalysis fast_analysis(bytes_view code) {return hepha::jumpmap::analyze(code);}
baseline::CodeAnalysis first_use_analysis(bytes_view code) {
    static const bool enabled=[](){const char* p=std::getenv("HEPHA_FAST_ANALYSIS");return p&&std::string_view(p)=="1";}();
    return enabled?hepha::jumpmap::analyze(code):baseline::analyze(code);
}
}
