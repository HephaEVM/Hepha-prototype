#include "regions.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <random>
#include <cstring>
using namespace evmone;
using namespace evmone::regional;
namespace evmone::regional { Native find_preferred(std::string_view); }
int main(int argc,char** argv){
 if(argc!=2)return 1;
 nlohmann::json profile;std::ifstream(argv[1])>>profile;
 std::mt19937_64 rng{20261203};size_t cases=0,commits=0;
 Plan p;p.original.assign(65536,0x5b);
 p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
 std::array<uint8_t,4096> data{};evmc_message msg{};msg.input_data=data.data();msg.input_size=data.size();
 for(const std::string key:profile["keys"]){
  const auto plain=find_native(key),preferred=find_preferred(key);if(!plain||!preferred)return 2;
  for(unsigned trial=0;trial<320;++trial){
   ExecutionState a,b;a.msg=b.msg=&msg;
   const size_t size=32*(trial%129);if(size){a.memory.grow(size);b.memory.grow(size);}
   for(size_t i=0;i<size;++i)a.memory[i]=b.memory[i]=trial%3?0:uint8_t(rng());
   for(auto& c:data)c=trial%3?0:uint8_t(rng());
   std::array<uint256,1024> x,y;
   for(auto& v:x)switch(trial%8){
    case 0:v=0;break;case 1:v=1;break;case 2:v=rng()%8;break;
    case 3:v=32*(rng()%128);break;case 4:v=~uint256{};break;
    case 5:v=uint256{1}<<(rng()%256);break;
    default:v=uint256{rng(),rng(),rng(),rng()};break;
   }
   y=x;const size_t depth=trial%7==0?trial%32:trial%7==1?1024-trial%32:32;
   const int64_t gas=trial%4==0?int64_t(trial%120)-2:1000000;
   const auto ar=plain(p,a,x.data(),x.data()+depth,gas);
   const auto br=preferred(p,b,y.data(),y.data()+depth,gas);
   const bool same_end=(!ar.end&&!br.end)||(ar.end&&br.end&&ar.end-x.data()==br.end-y.data());
   if(ar.pc!=br.pc||!same_end||ar.gas!=br.gas||ar.instructions!=br.instructions||ar.original!=br.original||
      a.status!=b.status||x!=y||a.memory.size()!=b.memory.size()||
      (a.memory.size()&&std::memcmp(&a.memory[0],&b.memory[0],a.memory.size()))){
    std::cerr<<"preferred leaf mismatch "<<key<<" trial "<<trial<<'\n';return 3;
   }
   ++cases;commits+=ar.pc!=nullptr;
  }
 }
 if(!cases||!commits)return 4;
 std::cout<<"validated "<<cases<<" preferred/generic comparisons, including "<<commits<<" successful regions\n";
}
