"""Lower a unique observed leaf of an emitted shared branch tree with exact fallback."""
import re

TEST=re.compile(r'^if\((v\d+)(==|!=)0\)\{$')
LEAF=re.compile(r'^return \{p\.patched->code\(\)\.data\(\)\+(\d+),end\+(-?\d+),gas-int64_t\(total\),(\d+)\};$')
MATH_CALLS={'uint256','intx::mulmod','intx::addmod','intx::udivrem','intx::sdivrem','sext','sar','signed_less','load','staged_load'}


def reversible(line):
    # The only permitted writes here affect automatic scratch variables.
    if re.fullmatch(r'const auto n=end-bottom;if\(n<\d+\|\|n>\d+\|\|gas<\d+\)return \{\};',line):return True
    if re.fullmatch(r'StagedWrite writes\[\d+\];size_t nw=0;uint64_t hi=0;',line):return True
    if re.fullmatch(r'if\(!u64\(v\d+\)\|\|v\d+\[0\]>max_memory-32\)return \{\};',line):return True
    if re.fullmatch(r'if\(v\d+(?:==|!=)0\)return \{\};',line):return True
    if re.fullmatch(r'const auto o\d+=v\d+\[0\];hi=std::max<uint64_t>\(hi,o\d+\+32\);',line):return True
    if re.fullmatch(r'writes\[nw\+\+\]=\{o\d+,v\d+\};',line):return True
    if re.fullmatch(r'const auto q(\d+)=check_[a-f0-9]{64}\(v\d+,v\d+\);if\(!q\1\.ok\|\|q\1\.cost!=\d+\)return \{\};',line):return True
    m=re.fullmatch(r'const uint256 v\d+\s*=\s*([^;]+);',line)
    if not m:return False
    rhs=m[1]
    if re.search(r'(?<![<>=!])=(?!=)|\+\+|--|[;]',rhs):return False
    return set(re.findall(r'([a-zA-Z_][a-zA-Z_0-9:]*)\s*\(',rhs))<=MATH_CALLS


def specialize(name,body,wanted):
    sig='RegionResult '+name+'('
    lines=body.splitlines()
    if not lines or not lines[0].startswith(sig) or 'StagedWrite writes[' not in body or lines[-1]!='}':return None
    nesting=[];choices=[];positions={}
    for i,line in enumerate(lines[1:-1],1):
        if TEST.fullmatch(line):nesting.append((i,True))
        elif line=='}else{':
            if not nesting or not nesting[-1][1]:return None
            nesting[-1]=(nesting[-1][0],False)
        elif line=='}':
            if not nesting:return None
            nesting.pop()
        elif line.count('{')!=line.count('}'):return None
        else:
            leaf=LEAF.fullmatch(line)
            if leaf and tuple(map(int,leaf.groups()))==wanted:
                choices.append(i);positions[i]=dict(nesting)
    if nesting or len(choices)!=1:return None
    last=choices[0];path=positions[last]
    if not path:return None
    head=lines[0].replace(sig,'RegionResult '+name.replace('native_','likely_',1)+'(',1)
    output=[head];nesting=[];committed=False
    for i,line in enumerate(lines[1:last+1],1):
        t=TEST.fullmatch(line)
        if t:
            if i in path:
                if committed:return None
                inverse=({'==':'!=','!=':'=='}[t[2]] if path[i] else t[2])
                output.append(f'if({t[1]}{inverse}0) [[unlikely]] return {name}(p,s,bottom,end,gas);')
            nesting.append((i,True));continue
        if line=='}else{':
            nesting[-1]=(nesting[-1][0],False);continue
        if line=='}':
            nesting.pop();continue
        if any(path.get(k)!=side for k,side in nesting):continue
        if not reversible(line):committed=True
        output.append(line)
    return '\n'.join(output+['}'])+'\n'
