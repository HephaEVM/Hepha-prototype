#include "../src/word_hash.cpp"
#include <iostream>
#include <random>

namespace {
uint64_t calls=0;
ethash_hash256 counted(const uint8_t* p,size_t n) noexcept {++calls;return ethash_keccak256(p,n);}
template<size_t N> int check(){
    hepha_hash::WordTable<N> table;
    std::mt19937_64 random(411+N);
    std::array<uint8_t,N+2> raw{};auto* p=raw.data()+1;
    int comparisons=0;
    auto verify=[&](bool hit){
        auto start=calls;
        auto expected=ethash_keccak256(p,N),actual=table.get(p,counted);
        if(std::memcmp(expected.bytes,actual.bytes,32) || calls-start!=uint64_t(!hit))std::abort();
        ++comparisons;
    };
    verify(false);verify(true);
    for(int i=0;i<4096;++i) {
        for(size_t j=0;j<N;j+=8){auto v=random();std::memcpy(p+j,&v,8);}
        auto& bucket=table.entries[table.index(p)];
        verify(table.matches(bucket,p));verify(true);
        auto v=raw;
        // Inject an actual index collision, including differences deep inside a key.
        auto index=table.index(p);
        do{auto a=random();std::memcpy(p+N-8,&a,8);}while(table.index(p)!=index || raw==v);
        verify(false);verify(true);raw=v;verify(false);
    }
    return comparisons;
}
}
int main(){
    setenv("HEPHA_DIRECT_WORD_HASH","1",1);
    std::mt19937_64 rng{123};std::array<uint8_t,129> input{};size_t exported=0;
    for(size_t n:{0,1,31,32,33,63,64,65,128})for(unsigned trial=0;trial<500;++trial){
        for(auto& c:input)c=uint8_t(rng());
        for(unsigned repeat=0;repeat<3;++repeat){
            const auto* data=n?input.data()+1:nullptr;
            const auto ref=ethash_keccak256(data,n),got=hepha_evm_word_hash(data,n);
            if(std::memcmp(ref.bytes,got.bytes,32))return 2;++exported;
        }
    }
    std::cout<<"validated "<<check<32>()+check<64>()<<" cache hit/miss/collision cases and "<<exported<<" exported helper calls including uncached lengths\n";
}
