#include "regions.hpp"
#include <evmone/instructions.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <random>
#include <cstring>
#include <algorithm>
using namespace evmone;
using namespace evmone::regional;
namespace evmone::regional {
Native find_preferred(std::string_view);
Native find_preferred_jump(Native,const uint8_t*,size_t,const std::vector<bool>&);
}
int main(int argc,char** argv){
 if(argc!=2)return 1;nlohmann::json profile;std::ifstream(argv[1])>>profile;
 std::mt19937_64 rng{361203};size_t cases=0,advanced=0,deferred=0,guards=0;
 std::array<uint8_t,4096> data{};evmc_message msg{};msg.input_data=data.data();msg.input_size=data.size();
 for(auto item=profile["keys"].begin();item!=profile["keys"].end();++item){
  const auto key=item.key();const auto pc=item.value()["pc"].get<size_t>();const auto op=item.value()["opcode"].get<unsigned>();
  const auto delta=item.value()["delta"].get<ptrdiff_t>();const auto steps=item.value()["instructions"].get<uint64_t>();
  Plan p;p.original.assign(std::max<size_t>(65536,pc+64),0x5b);p.original[pc]=op;
  p.plain=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
  p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
  std::vector<bool> available(p.original.size(),true);
  const auto plain=find_native(key),preferred=find_preferred(key);
  const auto fused=find_preferred_jump(plain,p.original.data(),p.original.size(),available);
  if(!plain||!preferred||!fused||find_preferred_jump(preferred,p.original.data(),p.original.size(),available)!=fused)return 2;
  available[pc]=false;if(find_preferred_jump(plain,p.original.data(),p.original.size(),available))return 3;available[pc]=true;++guards;
  if(find_preferred_jump(plain,p.original.data(),pc,available))return 4;++guards;
  p.original[pc]=op==0x56?0x57:0x56;if(find_preferred_jump(plain,p.original.data(),p.original.size(),available))return 5;p.original[pc]=op;++guards;
  if(find_preferred_jump(nullptr,p.original.data(),p.original.size(),available))return 6;++guards;
  for(unsigned trial=0;trial<320;++trial){
   ExecutionState a,b;a.msg=b.msg=&msg;a.analysis.baseline=b.analysis.baseline=p.patched.get();
   const size_t size=32*(trial%129);if(size){a.memory.grow(size);b.memory.grow(size);}
   for(size_t i=0;i<size;++i)a.memory[i]=b.memory[i]=trial%3?0:uint8_t(rng());
   for(auto& c:data)c=trial%3?0:uint8_t(rng());
   std::array<uint256,1024> x,y;
   for(auto& v:x)switch(trial%8){
    case 0:v=0;break;case 1:v=1;break;case 2:v=rng()%8;break;case 3:v=32*(rng()%128);break;
    case 4:v=~uint256{};break;case 5:v=uint256{1}<<(rng()%256);break;
    default:v=uint256{rng(),rng(),rng(),rng()};break;
   }
   y=x;const size_t depth=trial%7==0?trial%32:trial%7==1?1024-trial%32:32;
   const int64_t gas=trial%4==0?int64_t(trial%120)-2:1000000;
   auto ar=plain(p,a,x.data(),x.data()+depth,gas);const auto br=fused(p,b,y.data(),y.data()+depth,gas);
   const int pops=op==0x56?1:2,charge=op==0x56?8:10;
   if(ar.pc==p.patched->code().data()+pc && ar.end && ar.end-(x.data()+depth)==delta && ar.instructions==steps && ar.gas>=charge && ar.end-x.data()>=pops){
    const auto next=op==0x56?instr::core::jump(ar.end,a,ar.pc):instr::core::jumpi(ar.end,a,ar.pc);
    if(next){ar.pc=next;ar.end-=pops;ar.gas-=charge;++ar.instructions;++advanced;}
    else{++deferred;a.status=EVMC_SUCCESS;}
   }
   const bool same_end=(!ar.end&&!br.end)||(ar.end&&br.end&&ar.end-x.data()==br.end-y.data());
   if(ar.pc!=br.pc||!same_end||ar.gas!=br.gas||ar.instructions!=br.instructions||ar.original!=br.original||
      a.status!=b.status||(ar.end?!std::equal(x.data(),ar.end,y.data()):x!=y)||a.memory.size()!=b.memory.size()||
      (a.memory.size()&&std::memcmp(&a.memory[0],&b.memory[0],a.memory.size()))){
    std::cerr<<"successor mismatch "<<key<<" trial "<<trial<<'\n';return 7;
   }
   ++cases;
  }
 }
 if(!cases||!advanced||!deferred)return 8;
 std::cout<<"validated "<<cases<<" real successor-fusion cases, "<<advanced<<" completed jumps, "<<deferred<<" deferred invalid jumps and "<<guards<<" binding guards\n";
}
