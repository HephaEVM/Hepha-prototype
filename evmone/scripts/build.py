#!/usr/bin/env python3
"""Build both controls and the Full backend from vendored source."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
from common import ROOT, VENDOR, includes, run, save, sha

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--analysis", type=Path, required=True, help="trusted exported region IR")
p.add_argument("--out", type=Path, default=ROOT / "build")
p.add_argument("--jobs", type=int, default=4)
p.add_argument("--crypto-backend", choices=("libsecp256k1", "evmone"), default="libsecp256k1",
               help="shared ECRECOVER backend for Vanilla and Hepha")
p.add_argument("--test", action="store_true", help="run differential gas/stack/branch checks")
p.add_argument("--terminal-loop-candidates", action="store_true", help="compile optional verified paths previously excluded by the loop heuristic")
p.add_argument("--historical-leaves", action="store_true", help="compile guarded branch specializations from the retained historical profile")
p.add_argument("--leaf-jumps", action="store_true", help="also compile guarded successor JUMP/JUMPI fusion")
p.add_argument("--runtime-accelerators", action="store_true", help="compile optional EVM-only short-input hash reuse; enable separately at replay time")
a = p.parse_args()
if a.leaf_jumps and not a.historical_leaves:p.error("--leaf-jumps requires --historical-leaves")
if a.jobs < 1:
    p.error("jobs must be positive")
out = a.out.resolve(); out.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / "codegen"))
from codegen import generate
generated = generate(a.analysis, out / "generated", a.terminal_loop_candidates,
                     ROOT / "assets/historical-preferred-leaves.json" if a.historical_leaves else None,a.leaf_jumps)
upstream = VENDOR / "evmone"
blst = VENDOR / "blst"
with (out / "blst.log").open("w") as log:
    subprocess.run(["sh", "build.sh"], cwd=blst, stdout=log,
                   stderr=subprocess.STDOUT, check=True)
core = ["advanced_analysis", "advanced_execution", "advanced_instructions",
        "baseline_analysis", "baseline_execution", "baseline_instruction_table",
        "create_address", "delegation", "instructions_calls", "instructions_storage",
        "tracing", "vm"]
sources = [upstream / "lib/evmone" / (n + ".cpp") for n in core]
sources += sorted((upstream / "lib/evmone_precompiles").glob("*.cpp"))
sources += [upstream / "lib/evmone_precompiles/pairing/bn254/pairing.cpp",
            upstream / "lib/evmone_precompiles/keccak.c"]
host = ["host", "state", "precompiles", "block", "transaction", "authorization",
        "bloom_filter", "system_contracts", "rlp_decode", "bal", "requests", "ethash_difficulty"]
sources += [upstream / "test/state" / (n + ".cpp") for n in host]
secp = VENDOR / "secp256k1"
if a.crypto_backend == "libsecp256k1":
    sources += [secp / "src" / n for n in
                ("secp256k1.c", "precomputed_ecmult.c", "precomputed_ecmult_gen.c")]
    sources += [upstream / "test/state/precompiles_libsecp256k1.cpp"]
sources += [ROOT / "src" / n for n in ("regional_execution.cpp", "execute.cpp", "cache.cpp", "cold_loops.cpp", "fast_analysis.cpp", "word_hash.cpp")]
sources += generated
headers = sorted(p for base in (ROOT / "src", VENDOR) for p in base.rglob("*")
                 if p.suffix in (".h", ".hpp") and p.is_file())
header_hash = hashlib.sha256(b"".join(p.read_bytes() for p in headers)).hexdigest()
compiler = subprocess.check_output(["clang++", "--version"], text=True)


def compile(source):
    c = source.suffix == ".c"
    cmd = [os.environ.get("CC", "clang") if c else os.environ.get("CXX", "clang++"),
           "-O3", "-DNDEBUG", "-fPIC", "-ffunction-sections", "-fdata-sections"]
    if not c:
        cmd += ["-std=c++20", '-DPROJECT_VERSION="0.25.0"']
    if source.name.startswith(("native_", "preferred_")):
        cmd += ["-falign-functions=16"]
    if a.runtime_accelerators and source.name in ("word_hash.cpp", "word_hash_differential.cpp"):
        cmd += ["-DHEPHA_HAVE_WORD_CACHE=1"]
    cmd += includes()
    if a.crypto_backend == "libsecp256k1":
        if source.is_relative_to(secp):
            cmd += ["-DENABLE_MODULE_RECOVERY=1"]
        if source.name in ("precompiles.cpp", "precompiles_libsecp256k1.cpp"):
            cmd += ["-DEVMONE_PRECOMPILES_LIBSECP256K1=1", "-I" + str(secp / "include")]
    key = hashlib.sha256(source.read_bytes() + header_hash.encode() +
                         compiler.encode() + json.dumps(cmd).encode()).hexdigest()
    obj = out / "objects" / (key + ".o"); obj.parent.mkdir(exist_ok=True)
    if not obj.exists():
        with obj.with_suffix(".log").open("w") as log:
            result = subprocess.run(cmd + ["-c", str(source), "-o", str(obj)],
                                    stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            obj.unlink(missing_ok=True)
            raise RuntimeError(obj.with_suffix(".log").read_text())
    return obj


with ThreadPoolExecutor(max_workers=a.jobs) as pool:
    objects = list(pool.map(compile, sources))
    mains = list(pool.map(compile, [ROOT / "src/fixed_calls.cpp", ROOT / "src/cold_stream.cpp"]))
system = platform.system()
for name, main in zip(("fixed-calls", "cold-stream"), mains):
    link = ["clang++", "-O3", "-Wl,-dead_strip" if system == "Darwin" else "-Wl,--gc-sections",
            str(main), *map(str, objects), str(blst / "libblst.a"), "-o", str(out / name)]
    run(link)
if a.test:
    sys.path.insert(0, str(ROOT / "tests"))
    from generate_memory_check import generate as memory_check
    checks = [ROOT / "tests/branch_differential.cpp", memory_check(ROOT, out),
              ROOT / "tests/cold_paths_differential.cpp", ROOT / "tests/cold_dispatch_differential.cpp",
              ROOT / "tests/witness_decode_differential.cpp", ROOT / "tests/indexed_catalog_check.cpp"]
    checks += [ROOT / "tests/fast_analysis_differential.cpp", ROOT / "tests/word_hash_differential.cpp"]
    if a.historical_leaves:
        checks.append(ROOT / "tests/preferred_leaf_differential.cpp")
    if a.leaf_jumps:
        from generate_jump_check import generate as jump_check
        checks += [jump_check(ROOT,out),ROOT / "tests/preferred_jump_differential.cpp"]
    for source in checks:
        check = compile(source)
        binary = out / source.stem
        linked = [obj for path,obj in zip(sources,objects) if not (source.stem=="word_hash_differential" and path.name=="word_hash.cpp")]
        run(["clang++", "-O3", str(check), *map(str, linked), str(blst / "libblst.a"), "-o", str(binary)])
        args = [out / "generated/preferred-leaves.json"] if source.stem=="preferred_leaf_differential" else [out / "generated/preferred-jumps.json"] if source.stem=="preferred_jump_differential" else [out / "generated/plans.json"] if source.stem=="fast_analysis_differential" else []
        run([binary,*args])
save(out / "build.json", dict(compiler=compiler, platform=platform.platform(), terminalLoopCandidates=a.terminal_loop_candidates, runtimeAccelerators=a.runtime_accelerators, fastAnalysis=True,
     historicalPreferredLeaves=a.historical_leaves, preferredJumps=a.leaf_jumps, coldDispatchVariants=True, indexedCatalog=True,
     preferredProfileSHA256=sha(ROOT / "assets/historical-preferred-leaves.json") if a.historical_leaves else None,
     codegenSHA256={str(p.relative_to(ROOT)):sha(p) for p in (ROOT / "codegen").glob("*.py")},
     cryptoBackend=a.crypto_backend, secp256k1Version="0.8.0" if a.crypto_backend == "libsecp256k1" else None,
     analysisSHA256=sha(a.analysis), plansSHA256=sha(out / "generated/plans.json"),
     sourceSHA256={str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else str(p): sha(p)
                   for p in sources + headers}, executables={n: sha(out / n) for n in ("fixed-calls", "cold-stream")}))
print("Built", out, flush=True)
