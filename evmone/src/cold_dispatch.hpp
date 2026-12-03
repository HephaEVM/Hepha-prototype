#pragma once
#include "regions.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

namespace evmone::regional::cold_dispatch {
struct Entry { uint64_t value; uint32_t slot; };
inline uint32_t first(uint32_t pc,unsigned shift) noexcept {return uint32_t(pc*0x9e3779b1u)>>shift;}
inline uint32_t second(uint32_t pc,unsigned shift) noexcept {return uint32_t(pc*0x85ebca77u)>>shift;}
inline uint64_t record(const Plan& p,size_t slot) noexcept {uint64_t x;std::memcpy(&x,p.rejected.data()+8*slot,8);return x;}
inline uintptr_t anchor(const Plan& p) noexcept {return reinterpret_cast<uintptr_t>(p.direct[0]);}
inline unsigned shift(const Plan& p) noexcept {return static_cast<unsigned>(reinterpret_cast<uintptr_t>(p.direct[1]));}
inline Entry find(const Plan& p,uint32_t pc) noexcept {
 const auto a=first(pc,shift(p)),b=second(pc,shift(p));const auto x=record(p,a),y=record(p,b);
 return (x>>32)==uint64_t(pc)+1?Entry{x,a}:Entry{y,b};
}
inline Native target(uint64_t word,uintptr_t base) noexcept {
 const auto offset=uint32_t(word)&~uint32_t{7};
 return offset?reinterpret_cast<Native>(base+uintptr_t(offset)*2):nullptr;
}
inline Native lookup(const Plan& p,size_t pc) noexcept {
 return p.dispatch_mode==2?target(find(p,pc).value,anchor(p)):p.direct[pc];
}
inline bool observe(const Plan& p,size_t pc,bool success) noexcept {
 if(p.dispatch_mode==2){
  const auto e=find(p,pc);auto n=unsigned(e.value&7);if(success&&!n)return false;
  n=success?0:std::min(7u,n+1);auto v=(e.value&~uint64_t{7})|n;
  std::memcpy(p.rejected.data()+e.slot*8,&v,8);return !success&&n==4;
 }
 auto& n=p.rejected[pc];if(success)n=0;else if(n<7)++n;return !success&&n==4;
}
// The retained compact scheme requires 16-byte-aligned functions within an
// 8 GiB span. Prove every placement and decoded pointer before publication;
// otherwise retain the portable direct table. No executor guard is removed.
inline bool compact(Plan& p) {
 if(p.dispatch_mode!=1||!p.patched||p.observe||p.diagnostic||p.original.empty()||p.original.size()>(uint32_t{1}<<30)||p.rejected.size()!=p.original.size()||p.direct.size()!=p.original.size())return false;
 std::vector<uint32_t> pcs;const auto code=p.patched->code();
 for(size_t pc=0;pc<p.original.size();){const auto op=p.original[pc];if(op==0x0c)return false;if(code[pc]==0x0c)pcs.push_back(pc);pc+=1+(op>=0x60&&op<=0x7f?op-0x5f:0);}
 if(pcs.empty())return false;
 uintptr_t low=std::numeric_limits<uintptr_t>::max(),high=0;
 for(auto fn:p.direct)if(fn){auto v=reinterpret_cast<uintptr_t>(fn);if(v&15)return false;low=std::min(low,v);high=std::max(high,v);}
 if(!high||low<16)return false;const auto base=low-16;
 if(high-base>uint64_t(0xfffffff8u)*2)return false;
 std::vector<uint64_t> values;values.reserve(pcs.size());
 for(auto pc:pcs){auto fn=p.direct[pc];const auto delta=fn?(reinterpret_cast<uintptr_t>(fn)-base)/2:0;
  const auto v=(uint64_t(pc+1)<<32)|delta|p.rejected[pc];if(target(v,base)!=fn)return false;values.push_back(v);}
 const auto budget=p.rejected.size()+p.direct.size()*sizeof(Native);std::vector<uint64_t> table;unsigned bits=0;bool valid=false;
 for(size_t slots=std::bit_ceil(std::max<size_t>(4,pcs.size()*2));slots*8<=budget;slots*=2){
  bits=32-std::countr_zero(slots);table.assign(slots,0);valid=true;
  for(auto value:values){const auto pc=uint32_t(value>>32)-1;auto at=first(pc,bits);const auto alt=second(pc,bits);if(table[at]&&!table[alt])at=alt;
   for(unsigned kick=0;;++kick){std::swap(value,table[at]);if(!value)break;if(kick==511){valid=false;break;}const auto victim=uint32_t(value>>32)-1;const auto a=first(victim,bits),b=second(victim,bits);at=at==a?b:a;}
   if(!valid)break;
  }
  if(valid)break;
 }
 if(!valid)return false;
 for(size_t i=0;i<pcs.size();++i)if(table[first(pcs[i],bits)]!=values[i]&&table[second(pcs[i],bits)]!=values[i])return false;
 std::vector<uint8_t> bytes(table.size()*8);std::memcpy(bytes.data(),table.data(),bytes.size());
 std::vector<Native> direct{reinterpret_cast<Native>(base),reinterpret_cast<Native>(uintptr_t(bits))};
 p.rejected.swap(bytes);p.direct.swap(direct);p.dispatch_mode=2;return true;
}
inline void setup(Plan& p,unsigned mode) {
 if(!mode||p.dispatch_mode||!p.adaptive||!p.patched||p.observe||p.diagnostic)return;
 p.direct.assign(p.original.size(),nullptr);
 for(size_t pc=0;pc<p.entries.size();++pc)if(const auto* r=p.entries[pc];r&&r->kind==5)p.direct[pc]=r->native;
 p.dispatch_mode=1;if(mode==2)compact(p);
}
}
