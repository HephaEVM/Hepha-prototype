#include "native.hpp"
#include <evmone/instructions.hpp>
#include <iostream>
using namespace evmone;
using namespace evmone::regional;
/* GENERATED_TEST_KERNELS */
int main(){
    uint64_t cases=0,advanced=0,resumed=0;
    for(auto op:{0x56,0x57})for(bool stores:{false,true}){
        Plan p;p.original={0x60,0x5b,0x00,uint8_t(op),0x00,0x5b,0x00};
        p.plain=std::make_unique<baseline::CodeAnalysis>(baseline::analyze(p.original));
        p.patched=std::make_unique<baseline::CodeAnalysis>(baseline::analyze(p.original));
        auto* code=p.patched->code().data();Native old,fused;
        if(op==0x56){old=stores?fixture_86_1:fixture_86_0;fused=stores?fixture_86_1_fused:fixture_86_0_fused;}
        else {old=stores?fixture_87_1:fixture_87_0;fused=stores?fixture_87_1_fused:fixture_87_0_fused;}
        for(unsigned n:{0u,1u,2u,3u,16u,1024u})for(int64_t g:{0,7,8,9,10,11,9999})
        for(auto dst:{uint256{},uint256{1},uint256{3},uint256{5},uint256{7},uint256{1,0,1,0},~uint256{}})
        for(auto cond:{uint256{},uint256{1},uint256{0,1,0,0}}){
            alignas(32) std::array<uint256,1025> a{},b{};
            if(n>=1)a[n-1]=stores?cond:dst;
            if(n>=2)a[n-2]=stores?dst:cond;
            b=a;ExecutionState left,right;left.analysis.baseline=p.patched.get();right.analysis.baseline=p.patched.get();
            auto x=old(p,left,a.data(),a.data()+n,g),y=fused(p,right,b.data(),b.data()+n,g);
            auto charge=op==0x56?8:10;auto pops=op==0x56?1:2;
            if(x.pc && x.gas>=charge && x.end-a.data()>=pops){
                auto pc=op==0x56?instr::core::jump(x.end,left,x.pc):instr::core::jumpi(x.end,left,x.pc);
                if(pc){x.pc=pc;x.end-=pops;x.gas-=charge;++x.instructions;++advanced;}
                else {++resumed;left.status=EVMC_SUCCESS;} // suffix defers failure to the original opcode
            }
            if(x.pc!=y.pc||x.gas!=y.gas||x.instructions!=y.instructions||x.original!=y.original||
               bool(x.end)!=bool(y.end)||left.status!=right.status||
               (x.end && (x.end-a.data()!=y.end-b.data()||!std::equal(a.data(),x.end,b.data()))))return 8;
            ++cases;
        }
    }
    if(!resumed||!advanced)return 9;std::cout<<"validated "<<cases<<" successor-jump gas, stack, taken/fallthrough and invalid-target boundaries\n";
}
