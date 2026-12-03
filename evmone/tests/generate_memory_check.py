from pathlib import Path
import sys

def generate(root, out):
    sys.path.insert(0, str(root / "codegen"))
    from fixed_memory_effects import transform
    tests = root / "tests"
    body = (tests / "memory_reference.cpp.inc").read_text()
    fast = transform("native_demo", body)
    assert "s.memory.size()<96" in fast
    fast = fast.replace("RegionResult native_demo(", "RegionResult candidate_demo(").replace("ORIGINAL_EXECUTOR", "native_demo")
    source = '#include "native.hpp"\n#include <evmone/instructions.hpp>\n#include <random>\n#include <cstdio>\nusing namespace evmone;\nusing namespace evmone::regional;\n'
    source += body + fast + (tests / "memory_check_main.cpp.inc").read_text()
    path = out / "memory_differential.cpp"
    path.write_text(source)
    return path
