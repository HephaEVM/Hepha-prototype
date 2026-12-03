
int main(){std::mt19937_64 rng{90132};Plan p;p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(bytes(32,0)));
uint64_t cases=0;
for(unsigned i=0;i<12000;++i){
ExecutionState a,b;size_t size=32*(i%5);if(size){a.memory.grow(size);b.memory.grow(size);}
for(size_t j=0;j<size;++j)a.memory[j]=b.memory[j]=uint8_t(rng());
std::array<uint256,8>x,y;for(auto&v:x)v=uint256{rng(),rng(),rng(),rng()};y=x;
int64_t gas=int64_t(i%130)-5;auto ar=native_demo(p,a,x.data(),x.data()+2,gas);auto br=candidate_demo(p,b,y.data(),y.data()+2,gas);
if(ar.pc!=br.pc||ar.end-x.data()!=br.end-y.data()||ar.gas!=br.gas||ar.instructions!=br.instructions||ar.original!=br.original||a.status!=b.status||x!=y||a.memory.size()!=b.memory.size())return 1;
if(a.memory.size()&&std::memcmp(&a.memory[0],&b.memory[0],a.memory.size()))return 2;
++cases;
}
std::printf("validated %llu fixed-memory regions with low gas, expansion, stack outputs and hashes\n",(unsigned long long)cases);
}
