#!/usr/bin/env python3
"""Measure chronological witness replay from empty code and binding caches."""
import argparse
import gzip
import json
from pathlib import Path
import subprocess
import time
from common import ROOT, GETH, environment, save, sha, ResultOutput, finish_evmone

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--witnesses", type=Path, required=True)
p.add_argument("--build", type=Path, default=ROOT / "build")
p.add_argument("--out", type=Path, required=True)
p.add_argument("--repeats", type=int, default=3)
p.add_argument("--vm-lifecycle", choices=("reuse","fresh"), default="reuse",
               help="diagnostic VM lifetime control; the historical final protocol used reuse")
p.add_argument("--terminal-loop-candidates", action="store_true")
p.add_argument("--preferred-leaves", action="store_true", help="enable guarded specializations from the retained historical profile")
p.add_argument("--preferred-jumps", action="store_true", help="also fuse verified successor jumps; implies --preferred-leaves")
p.add_argument("--cold-dispatch", choices=("legacy", "direct", "compact"), default="legacy")
p.add_argument("--indexed-catalog", action="store_true", help="load exact-code recipes on demand inside binding windows")
p.add_argument("--fast-analysis", choices=("off", "hepha", "both"), default="off", help="independent first-use JUMPDEST scanner; both enables the same scanner in Vanilla")
p.add_argument("--word-hash-cache", choices=("off", "hepha", "both"), default="off", help="independent 32/64-byte EVM hash reuse; both gives Vanilla the same cache")
p.add_argument("--keep-details", action="store_true", help="retain diagnostic files under details/")
a = p.parse_args()
if a.preferred_jumps:a.preferred_leaves=True
if a.repeats < 1: p.error("repeats must be positive")
output = ResultOutput(a.out, a.keep_details)
out = output.work; out.mkdir()
binary = a.build.resolve() / "cold-stream"; plans = a.build.resolve() / "generated/plans.json"
env = environment(); env["ICDE_REGIONS"] = str(plans)
env["HEPHA_FRESH_VM"] = "1" if a.vm_lifecycle=="fresh" else "0"
if a.preferred_leaves or a.cold_dispatch!="legacy" or a.indexed_catalog or a.fast_analysis!="off" or a.word_hash_cache!="off":
    capabilities=json.loads((a.build.resolve()/"build.json").read_text())
    if a.preferred_leaves and not capabilities.get("historicalPreferredLeaves"):
        p.error("this build does not include preferred leaves")
    if a.preferred_jumps and not capabilities.get("preferredJumps"):
        p.error("this build does not include fused successor jumps")
    if a.cold_dispatch!="legacy" and not capabilities.get("coldDispatchVariants"):
        p.error("this build does not include dispatch variants")
    if a.fast_analysis!="off" and not capabilities.get("fastAnalysis"):
        p.error("this build does not include the fast analyzer")
    if a.word_hash_cache!="off" and not capabilities.get("runtimeAccelerators"):
        p.error("build with --runtime-accelerators to enable EVM word-hash reuse")
catalog_manifest=None
if a.indexed_catalog:
    if not capabilities.get("indexedCatalog"):p.error("this build does not include the indexed catalog")
    catalog=a.build.resolve()/"generated/catalog"
    catalog_manifest=json.loads(catalog.with_suffix('.json').read_text())
    if catalog_manifest['sourceSHA256']!=sha(plans):p.error("catalog does not match plans")
    for suffix in ('.idx','.records'):
        if catalog_manifest[suffix[1:]+'SHA256']!=sha(catalog.with_suffix(suffix)):
            p.error("catalog file checksum mismatch")
    env['HEPHA_REGION_INDEX']=str(catalog)
env["HEPHA_PREFERRED_LEAVES"] = "1" if a.preferred_leaves else "0"
env["HEPHA_PREFERRED_JUMPS"] = "1" if a.preferred_jumps else "0"
env["HEPHA_COLD_DISPATCH"] = a.cold_dispatch
if a.terminal_loop_candidates:
    if not json.loads((a.build.resolve()/"build.json").read_text()).get("terminalLoopCandidates"):
        p.error("this build does not include terminal-loop candidates")
    env["HEPHA_TERMINAL_CANDIDATES"] = "1"
save(out / "protocol.json", dict(repeats=a.repeats, vmLifecycle=a.vm_lifecycle, terminalLoopCandidates=a.terminal_loop_candidates, preferredLeaves=a.preferred_leaves, preferredJumps=a.preferred_jumps, coldDispatch=a.cold_dispatch, fastAnalysis=a.fast_analysis, wordHashCache=a.word_hash_cache, indexedCatalog=catalog_manifest, binarySHA256=sha(binary),
     plansSHA256=sha(plans), witnessesSHA256=sha(a.witnesses),
     preferredProfileSHA256=capabilities.get("preferredProfileSHA256") if a.preferred_leaves else None,
     scope="Native C++ witness host; original order; empty online code/binding caches; identical selected VM lifecycle in both arms; precompiled executors, observed-code binding between blocks with 10 ms credit. VM replacement, witness restoration, and binding are outside root latency. No online C++ compilation."))
for repeat in range(a.repeats):
    methods = [("vanilla", 0), ("hepha", 12)]
    if repeat % 2: methods.reverse()
    for name, mode in methods:
        print(f"evmone cold stream: repeat {repeat + 1}/{a.repeats}, {name}", flush=True)
        env["HEPHA_FAST_ANALYSIS"] = "1" if a.fast_analysis in (name,"both") else "0"
        env["HEPHA_DIRECT_WORD_HASH"] = "1" if a.word_hash_cache in (name,"both") else "0"
        directory = out / f"repeat-{repeat}" / name; directory.mkdir(parents=True)
        if a.indexed_catalog:env['HEPHA_CATALOG_REPORT']=str(directory/'catalog-report.json')
        start = time.monotonic()
        with (directory / "observations.jsonl").open("w") as dest, (directory / "run.log").open("w") as log:
            child = subprocess.Popen([str(binary), str(mode)], stdin=subprocess.PIPE,
                                     stdout=dest, stderr=log, env=env)
            try:
                opener = gzip.open if a.witnesses.suffix == ".gz" else open
                with opener(a.witnesses, "rb") as source:
                    for block in iter(lambda: source.read(1 << 20), b""):
                        child.stdin.write(block)
                child.stdin.close()
                code = child.wait()
            except BaseException:
                child.kill(); child.wait(); raise
        if code: raise SystemExit(f"Replay failed: {directory / 'run.log'}")
        record = json.loads((directory / "run.log").read_text().splitlines()[-1])
        if not record.get("complete"): raise SystemExit(f"Replay incomplete: {directory / 'run.log'}")
        record["wallSeconds"] = time.monotonic() - start
        save(directory / "complete.json", record)

top = {k.lower() for k in json.loads((GETH / "workloads/top20.json").read_text())}
summaries = []
for repeat in range(a.repeats):
    folder = out / f"repeat-{repeat}"
    totals = {n: [0, 0, 0] for n in ("Top20", "Non-Top20", "All")}
    with (folder / "vanilla/observations.jsonl").open() as va, (folder / "hepha/observations.jsonl").open() as he:
        for left, right in zip(va, he, strict=True):
            v, h = json.loads(left), json.loads(right)
            if any(v[k] != h[k] for k in ("hash", "block", "index", "to")):
                raise RuntimeError("replay input identity/order mismatch")
            for group in ("Top20" if v["to"].lower() in top else "Non-Top20", "All"):
                totals[group][0] += v["ns"]; totals[group][1] += h["ns"]; totals[group][2] += 1
    summaries.append(dict(repeat=repeat, groups={k: dict(vanillaNS=v[0], hephaNS=v[1],
        transactions=v[2], reductionPct=100*(1-v[1]/v[0]) if v[0] else None)
        for k, v in totals.items()}))
save(out / "summary.json", summaries)
finish_evmone(output, "cold-stream")
