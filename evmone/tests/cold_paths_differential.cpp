#include "regions.hpp"
#include "cold_dispatch.hpp"
#include <algorithm>
#include <cstring>
#include <evmone/evmone.h>
#include <iostream>
#include <stdexcept>
using namespace evmone;
using namespace evmone::regional;

namespace evmone::regional { size_t discover_cold_loops(Plan&); }
constexpr uint8_t loop_body[]={0x90,0x80,0x02,0x60,0xff,0x81,0x90,0x1c,0x82,0x81,0x02,0x93,0x90,0x93,0x01,0x92,0x60,0x7f,0x01,0x1c,0x90,0x60,0x01,0x1d};
size_t bind(Plan& p) {
 auto count=discover_cold_loops(p);
 if(!count)return 0;
 p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
 p.entries.resize(p.original.size());p.rejected.resize(p.original.size());
 for(auto& r:p.regions){p.entries[r.entry]=&r;const_cast<uint8_t*>(p.patched->code().data())[r.entry]=0x0c;}
 return count;
}
bool recognizes(Plan p){return discover_cold_loops(p)!=0;}
unsigned guard_calls=0;
__attribute__((aligned(16))) RegionResult decline(const Plan&,ExecutionState&,uint256*,uint256* end,int64_t gas) noexcept {
 ++guard_calls;return {nullptr,end,gas};
}
void adaptive_lifecycle() {
 for(unsigned mode:{0u,1u,2u}) for(bool use_goto:{false,true}) {
  evmc::VM owner{evmc_create_evmone()};auto& vm=*static_cast<VM*>(owner.get_raw_pointer());vm.cgoto=use_goto;
  Plan p;p.original={0x60,7,0};p.original.resize(64,0);p.adaptive=true;
  p.plain=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
  p.patched=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));
  p.regions.resize(1);p.regions[0].kind=5;p.regions[0].native=decline;
  p.entries.resize(p.original.size());p.entries[0]=&p.regions[0];p.rejected.resize(p.original.size());
  const_cast<uint8_t*>(p.patched->code().data())[0]=0x0c;
  cold_dispatch::setup(p,mode);
  if(p.dispatch_mode!=mode)throw std::runtime_error("requested dispatch mode not tested");
  evmc_host_interface host{};evmc_message m{};m.gas=100;guard_calls=0;
  for(unsigned i=0;i<8;++i){
   evmc::Result r{regional::execute(vm,host,nullptr,EVMC_PRAGUE,m,*p.patched,p)};
   if(r.status_code!=EVMC_SUCCESS || r.gas_left!=97) throw std::runtime_error("adaptive fallback changed semantics");
  }
  if(guard_calls!=4 || p.patched->code()[0]!=p.original[0]) throw std::runtime_error("failed entry not retired across calls");
 }
}
struct Program { bytes raw; size_t head,exit,exit_arg,back_arg; };
Program make(int depth, bool push0, unsigned width, bool output) {
    bytes c;
    for (int i=3; i<depth; ++i) c.push_back(0x5f);
    for (int i=std::min(depth,3);i>0;--i) {
        c.push_back(0x60);c.push_back(uint8_t((i-1)*32));c.push_back(0x35);
    }
    const size_t head=c.size();c.push_back(0x5b);
    if (push0) c.push_back(0x5f); else c.insert(c.end(),{0x60,0});
    c.insert(c.end(),{0x81,0x13,0x15});c.push_back(uint8_t(0x5f+width));
    const size_t ea=c.size();c.resize(c.size()+width);c.push_back(0x57);
    c.insert(c.end(),std::begin(loop_body),std::end(loop_body));
    c.push_back(uint8_t(0x5f+width));const size_t ba=c.size();c.resize(c.size()+width);c.push_back(0x56);
    const size_t exit=c.size();c.push_back(0x5b);
    for (unsigned j=0;j<width;++j) {
        c[ea+width-1-j]=uint8_t(exit>>(8*j));c[ba+width-1-j]=uint8_t(head>>(8*j));
    }
    if (output && depth>=3) c.insert(c.end(),{0x60,0,0x52,0x60,32,0x52,0x60,64,0x52,0x60,96,0x60,0,0xf3});
    else c.push_back(0);
    return {std::move(c),head,exit,ea,ba};
}
Plan plan(bytes raw) {
    Plan p;p.original=std::move(raw);p.adaptive=true;
    p.plain=std::make_unique<CodeAnalysis>(baseline::analyze(p.original));return p;
}
int main() {
    evmc::VM a{evmc_create_evmone()}, b{evmc_create_evmone()};
    auto& vanilla=*static_cast<evmone::VM*>(a.get_raw_pointer());
    auto& hepha=*static_cast<evmone::VM*>(b.get_raw_pointer());
    evmc_host_interface host{};std::array<uint8_t,96> data{};
    evmc_message msg{};msg.input_data=data.data();msg.input_size=data.size();
    size_t cases=0,matcher_checks=0;
    for (bool push0:{false,true}) for (unsigned w:{1u,2u,3u}) {
        auto sample=make(3,push0,w,true);
        for (size_t i=sample.head;i<=sample.exit;++i) {
            auto raw=sample.raw;raw[i]^=0x80;
            if (recognizes(plan(std::move(raw)))) return 2;
            ++matcher_checks;
        }
        for(size_t i=sample.head;i<=sample.exit;++i) {
            auto raw=sample.raw;raw.resize(i);
            if (recognizes(plan(std::move(raw)))) return 3;
            ++matcher_checks;
        }
        auto hidden=sample.raw;hidden[sample.head-1]=0x60; // its immediate consumes JUMPDEST
        if (recognizes(plan(std::move(hidden)))) return 4;
        ++matcher_checks;
        for (bool cgoto:{false,true}) for (int depth:{0,1,2,3,4,1021,1022,1023,1024})
        for (bool output:{false,true}) {
            auto program=make(depth,push0,w,output);
            if (w==1 && program.exit>=256) continue;
            auto p=plan(std::move(program.raw));if (bind(p)!=1) return 5;
            vanilla.cgoto=hepha.cgoto=cgoto;
            const auto& r=p.regions.front();
            for (const auto& bit:std::array<uint256,8>{0,1,3,9,uint256{1}<<63,uint256{1}<<254,uint256{1}<<255,~uint256{}})
            for (unsigned seed:{0u,1u,2u,3u}) {
                const uint256 value=seed==0?uint256{}:seed==1?~uint256{}:seed==2?uint256{1}<<127:
                    uint256{0x123456789abcdefULL,0xdeadbeef12345678ULL,0xabcddcba08976543ULL,0xa8975643210fedcbULL};
                const auto accumulator=seed%2?~uint256{}:uint256{0,2,7,9};
                auto input=std::span{data};
                intx::be::store(input.subspan<0,32>(),bit);
                intx::be::store(input.subspan<32,32>(),value);
                intx::be::store(input.subspan<64,32>(),accumulator);
                const int64_t n=(bit[3]>>63)?0:256-intx::clz(bit);
                const int64_t edge=int64_t(std::max(depth-3,0)*2+std::min(depth,3)*6+1+r.cost+n*r.loop_cost+1);
                for (int64_t gas:{int64_t{0},int64_t{19},edge-1,edge,edge+1,edge+100}) {
                    // Make each boundary exercise this entry, even after repeated intentional bailouts.
                    p.rejected[r.entry]=0;
                    const_cast<uint8_t*>(p.patched->code().data())[r.entry]=0x0c;
                    msg.gas=gas;
                    evmc::Result x{baseline::execute(vanilla,host,nullptr,EVMC_PRAGUE,msg,*p.plain)};
                    evmc::Result y{regional::execute(hepha,host,nullptr,EVMC_PRAGUE,msg,*p.patched,p)};
                    if(x.status_code!=y.status_code || x.gas_left!=y.gas_left || x.gas_refund!=y.gas_refund ||
                       x.output_size!=y.output_size || (x.output_size && std::memcmp(x.output_data,y.output_data,x.output_size))) {
                        std::cerr<<depth<<" counter "<<intx::hex(bit)<<" gas "<<gas<<" status "<<x.status_code<<'/'<<y.status_code
                                 <<" left "<<x.gas_left<<'/'<<y.gas_left<<'\n';return 6;
                    }
                    ++cases;
                }
            }
        }
    }
    adaptive_lifecycle();
    std::cout<<"validated "<<cases<<" loop executions, "<<matcher_checks<<" matcher failures, and adaptive entry retirement\n";
}
