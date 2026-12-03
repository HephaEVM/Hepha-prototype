// Portable form of the historical signed shift/square loop kernel. Binding
// recognizes complete bytecode and both jump destinations, never addresses.
#include "regions.hpp"
#include <algorithm>
#include <cstring>

namespace evmone::regional {
namespace {
constexpr uint8_t body[] = {
    0x90,0x80,0x02,0x60,0xff,0x81,0x90,0x1c,0x82,0x81,0x02,0x93,0x90,
    0x93,0x01,0x92,0x60,0x7f,0x01,0x1c,0x90,0x60,0x01,0x1d
};
bool destination(bytes_view code,size_t& pc,size_t& target) {
    if(pc>=code.size() || code[pc]<0x60 || code[pc]>0x63) return false;
    const auto width=size_t(code[pc++]-0x5f);
    if(width>code.size()-pc) return false;
    target=0;
    for(size_t i=0;i<width;++i) target=target*256+code[pc++];
    return true;
}
}

size_t discover_cold_loops(Plan& p) {
    if(!p.adaptive || p.observe) return 0;
    const bytes_view c=p.original;
    std::vector<Region> found;
    for(size_t pc=0;pc<c.size();) {
        const auto op=c[pc]; const auto head=pc++;
        if(op>=0x60 && op<=0x7f) { pc+=std::min<size_t>(op-0x5f,c.size()-pc);continue; }
        if(op!=0x5b || !p.plain->check_jumpdest(head)) continue;
        const auto entry=pc;auto cursor=entry;
        if(cursor>=c.size()) continue;
        uint64_t guard=25;
        if(c[cursor]==0x5f) {++cursor;--guard;}
        else if(c.size()-cursor>=2 && c[cursor]==0x60 && !c[cursor+1]) cursor+=2;
        else continue;
        constexpr uint8_t condition[]={0x81,0x13,0x15};
        if(c.size()-cursor<sizeof(condition) || std::memcmp(c.data()+cursor,condition,sizeof(condition))) continue;
        cursor+=sizeof(condition);
        size_t exit=0,back=0;
        if(!destination(c,cursor,exit) || cursor>=c.size() || c[cursor++]!=0x57) continue;
        if(c.size()-cursor<sizeof(body) || std::memcmp(c.data()+cursor,body,sizeof(body))) continue;
        cursor+=sizeof(body);
        if(!destination(c,cursor,back) || back!=head || cursor>=c.size() || c[cursor++]!=0x56) continue;
        if(exit!=cursor || cursor>=c.size() || c[cursor]!=0x5b || !p.plain->check_jumpdest(exit)) continue;
        Region r;
        r.kind=6;r.family=5;r.stage=3;r.entry=entry;r.exit=exit;r.cost=guard;r.loop_cost=guard+79;
        found.push_back(std::move(r));
        if(found.size()==8) break;
        pc=exit;
    }
    const auto count=found.size();
    if(count) {found.insert(found.end(),p.regions.begin(),p.regions.end());p.regions.swap(found);}
    return count;
}

RegionResult run_cold_loop(const Region& site,const Plan& p,ExecutionState&,
    uint256* bottom,uint256* end,int64_t gas) noexcept {
    const auto depth=end-bottom;
    // Insufficient gas/stack leaves the entire original path in charge of
    // exception precedence, including an out-of-gas error inside the loop.
    if(depth<1 || depth>1022 || gas<int64_t(site.cost)) return {};
    const auto counter=end[-1];const auto next=p.patched->code().data()+site.exit;
    if(!counter || counter[3]>>63) return {next,end,gas-int64_t(site.cost),6};
    if(depth<3 || depth>1021) return {};
    const auto iterations=256u-intx::clz(counter);
    const auto cost=int64_t(site.cost+iterations*site.loop_cost);
    if(gas<cost) return {};
    auto result=end[-3],value=end[-2],bit=counter;
    for(unsigned j=0;j<iterations;++j) {
        const auto square=value*value;
        const auto high=square[3]>>63;
        if(high) result+=bit;
        value=square>>(127u+unsigned(high));
        bit>>=1;
    }
    end[-3]=result;end[-2]=value;end[-1]={};
    return {next,end,gas-cost,6+uint64_t(iterations)*30};
}
}
