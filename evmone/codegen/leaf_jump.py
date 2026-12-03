"""Consume a verified successor jump directly from a branch leaf's SSA outputs."""
from preferred_leaf import LEAF
import re

STORE=re.compile(r'end\[(-?\d+)\]=(v\d+);')


def fuse(leaf,opcode):
    assert opcode in (0x56,0x57)
    lines=leaf.splitlines()
    if len(lines)<3 or lines[-1]!='}':return None
    m=LEAF.fullmatch(lines[-2])
    if not m:return None
    exit_pc,delta,steps=map(int,m.groups())
    first=len(lines)-2;written={}
    while first>0 and (store:=STORE.fullmatch(lines[first-1])):
        slot=int(store[1])
        if slot in written or slot>=delta:return None
        written[slot]=store[2];first-=1
    pops,charge=(1,8) if opcode==0x56 else (2,10)
    original=lines[first:-2]
    use=lambda offset:written.get(offset,f'end[{offset}]')
    # All preceding VM-visible work has committed. If the jump cannot complete,
    # return exactly the original stack and PC so evmone applies the exception.
    cut=delta-pops
    kept=[s for s in original if int(STORE.fullmatch(s)[1])<cut]
    removed=[s for s in original if int(STORE.fullmatch(s)[1])>=cut]
    out=lines[:first]+kept+['const int64_t leaf_gas=gas-int64_t(total);',
        f'if(leaf_gas>={charge} && end-bottom+({delta})>={pops}){{',
        f'const auto jump_target={use(delta-1)};']
    if opcode==0x57:
        out+=[f'const bool taken=bool({use(delta-2)});',
              f'if(!taken || jump(p,jump_target)) return {{p.patched->code().data()+(taken?jump_target[0]:{exit_pc+1}),end+({cut}),leaf_gas-{charge},{steps+1}}};']
    else:out+=[f'if(jump(p,jump_target)) return {{p.patched->code().data()+jump_target[0],end+({cut}),leaf_gas-{charge},{steps+1}}};']
    out+=['}']+removed+lines[-2:]
    return '\n'.join(out)+'\n',len(removed)
