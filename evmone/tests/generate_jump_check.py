from leaf_jump import fuse


def generate(root, out):
    functions = []
    for op in (0x56, 0x57):
        for stores in (False, True):
            name = f'fixture_{op}_{int(stores)}'
            body = ('RegionResult '+name+'(const Plan& p,ExecutionState& s,uint256* bottom,uint256* end,int64_t gas) noexcept {\n'
                    'uint64_t total=0;\n')
            if stores:
                body += 'if(end-bottom<2)return {};\nconst uint256 v0=end[-2],v1=end[-1];\nend[-1]=v0;\nend[-2]=v1;\n'
            body += 'return {p.patched->code().data()+3,end+0,gas-int64_t(total),1};\n}\n'
            transformed, removed = fuse(body, op)
            assert removed == (0 if not stores else 1 if op == 0x56 else 2)
            functions.append(body+transformed.replace(' '+name+'(', ' '+name+'_fused(', 1))
    path = out/'jump_boundary.cpp'
    path.write_text((root/'tests/jump_boundary.cpp.inc').read_text().replace('/* GENERATED_TEST_KERNELS */', '\n'.join(functions)))
    return path
