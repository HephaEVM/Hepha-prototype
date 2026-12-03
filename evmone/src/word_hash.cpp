#include <string_view>

#include <evmone_precompiles/keccak.h>
#include <array>
#include <bit>
#include <cstring>

namespace hepha_hash {
using Hash = decltype(&ethash_keccak256);
inline uint64_t lane(const uint8_t* p) noexcept {
    uint64_t x;
    std::memcpy(&x, p, sizeof(x));
    return x;
}

// Choose a bucket cheaply, but prove equality with every byte before reusing the digest.
template<size_t N> struct WordTable {
    static_assert(N == 32 || N == 64);
    struct Entry {
        std::array<uint8_t,N> input{};
        ethash_hash256 output{};
        bool occupied=false;
    };
    std::array<Entry, 512> entries{};
    static uint64_t fingerprint(const uint8_t* p) noexcept {
        auto v=lane(p)^std::rotl(lane(p+8),13)^std::rotl(lane(p+16),29)^lane(p+24);
        if constexpr (N==64) {
            auto w=lane(p+32)^std::rotl(lane(p+40),11)^std::rotl(lane(p+48),27)^lane(p+56);
            v ^= std::rotl(w,17);
        }
        v ^= v>>31;
        return v*0x9e3779b97f4a7c15ULL;
    }
    static size_t index(const uint8_t* p) noexcept {return fingerprint(p)>>(64-9);}
    static bool matches(const Entry& e,const uint8_t* data) noexcept {
        return e.occupied && std::memcmp(e.input.data(),data,N)==0;
    }
    static void put(Entry& e,const uint8_t* data,ethash_hash256 digest) noexcept {
        std::memcpy(e.input.data(),data,N);e.output=digest;e.occupied=true;
    }
    ethash_hash256 get(const uint8_t* p,Hash original) noexcept {
        auto& e=entries[index(p)];
        if(matches(e,p))return e.output;
        auto digest=original(p,N);
        put(e,p,digest);return digest;
    }
};
}


#include <cstdlib>

// Distinct name: the ordinary host, precompiles and code-identity hashes always
// resolve ethash_keccak256 to evmone's original implementation.
extern "C" __attribute__((visibility("default"))) ethash_hash256 hepha_evm_word_hash(
    const uint8_t* data,size_t n) noexcept {
#if defined(HEPHA_HAVE_WORD_CACHE)
    static const bool enabled=[](){const char* p=std::getenv("HEPHA_DIRECT_WORD_HASH");return p&&std::string_view(p)=="1";}();
#else
    static constexpr bool enabled=false;
#endif
    if(enabled){
        if(n==64){static thread_local hepha_hash::WordTable<64> cache;return cache.get(data,ethash_keccak256);}
        if(n==32){static thread_local hepha_hash::WordTable<32> cache;return cache.get(data,ethash_keccak256);}
    }
    return ethash_keccak256(data,n);
}
