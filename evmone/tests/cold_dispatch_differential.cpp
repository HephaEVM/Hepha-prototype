#include "cold_dispatch.hpp"
#include <iostream>
#include <random>
#include <stdexcept>
using namespace evmone;
using namespace evmone::regional;
template<unsigned N> __attribute__((aligned(16),noinline))
RegionResult native(const Plan&,ExecutionState&,uint256*,uint256* end,int64_t gas) noexcept {
 return {nullptr,end,gas-N};
}
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){
 std::mt19937_64 rng{361203};size_t checked=0,compacted=0;
 const Native choices[]={nullptr,native<1>,native<2>,native<3>,native<4>};
 for(unsigned trial=0;trial<1500;++trial){
  Plan p;p.adaptive=true;p.original.assign(256+rng()%24321,0x5b);
  p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
  p.direct.resize(p.original.size());p.rejected.resize(p.original.size());p.dispatch_mode=1;
  std::vector<size_t> pcs;
  for(size_t pc=0;pc<p.original.size();++pc)if(rng()%64==0){
   pcs.push_back(pc);p.direct[pc]=choices[rng()%5];p.rejected[pc]=rng()%4;
   const_cast<uint8_t*>(p.patched->code().data())[pc]=0x0c;
  }
  const auto expected=p.direct;auto counts=p.rejected;
  const bool compact=cold_dispatch::compact(p);compacted+=compact;
  require(!cold_dispatch::compact(p)||!compact,"already compact table converted twice");
  for(auto pc:pcs){
   require(cold_dispatch::lookup(p,pc)==expected[pc],"decoded executor mismatch");
   for(unsigned i=0;i<24;++i){
    const bool success=i==5||i==15||rng()%9==0;
    counts[pc]=success?0:std::min(7u,unsigned(counts[pc])+1);
    require(cold_dispatch::observe(p,pc,success)==(!success&&counts[pc]==4),"failure counter mismatch");
    require(cold_dispatch::lookup(p,pc)==expected[pc],"failure counter changed executor");
    ++checked;
   }
  }
 }
 Plan p;p.adaptive=true;p.original.assign(64,0x5b);p.original[1]=0x0c;
 p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
 p.direct.resize(64,native<1>);p.rejected.resize(64);p.dispatch_mode=1;
 require(!cold_dispatch::compact(p),"original undefined opcode admitted");
 require(compacted>1000,"compact table coverage too low");
 std::cout<<"validated "<<checked<<" dispatch/counter transitions across "<<compacted<<" compact plans\n";
}
