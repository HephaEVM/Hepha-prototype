RegionResult native_demo(const Plan& p,ExecutionState& s,uint256* bottom,uint256* end,int64_t gas) noexcept {
const auto n=end-bottom;if(n<2||n+2>1024)return {};
alignas(32) uint256 args[6];
const uint256 v30=end[-2];
const uint256 v31=end[-1];
const uint256 v32=uint256{0x0ULL,0x0ULL,0x0ULL,0x0ULL};
const uint256 v33=uint256{0x20ULL,0x0ULL,0x0ULL,0x0ULL};
const uint256 v34=uint256{0x40ULL,0x0ULL,0x0ULL,0x0ULL};
if(gas<3){return {p.patched->code().data()+1,end+0,gas-0,0,true};}
gas-=3;
args[0]=v30;
args[1]=v32;
const auto r0=instr::core::mstore(args+2,gas,s);gas=r0.gas_left;if(r0.status!=EVMC_SUCCESS){s.status=r0.status;return {nullptr,end,gas};}
if(gas<3){return {p.patched->code().data()+2,end+0,gas-0,1,true};}
gas-=3;
args[0]=v31;
args[1]=v33;
const auto r1=instr::core::mstore(args+2,gas,s);gas=r1.gas_left;if(r1.status!=EVMC_SUCCESS){s.status=r1.status;return {nullptr,end,gas};}
if(gas<3){return {p.patched->code().data()+3,end+0,gas-0,2,true};}
gas-=3;
args[0]=v34;
const auto r2=instr::core::mload(args+1,gas,s);gas=r2.gas_left;if(r2.status!=EVMC_SUCCESS){s.status=r2.status;return {nullptr,end,gas};}
end[-1]=args[0];
if(gas<30){return {p.patched->code().data()+4,end+0,gas-0,3,true};}
gas-=30;
args[0]=v34;
args[1]=v32;
const auto r3=instr::core::keccak256(args+2,gas,s);gas=r3.gas_left;if(r3.status!=EVMC_SUCCESS){s.status=r3.status;return {nullptr,end,gas};}
end[-2]=args[0];
return {p.patched->code().data()+9,end+0,gas,4};
}
