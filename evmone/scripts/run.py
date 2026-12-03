#!/usr/bin/env python3
"""Run Hepha on evmone with automatic input and runtime preparation."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import uuid

from common import ROOT, GETH, sha


def fingerprint(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


def source_fingerprint(exclude=()):
    """Include both backends and dependencies, excluding generated artifacts."""
    rows = []
    for base in (GETH, ROOT, ROOT.parent / "scripts"):
        for directory, folders, files in os.walk(base):
            path = Path(directory)
            folders[:] = [name for name in folders if name not in (".git", "__pycache__")
                          and not any((path / name).is_relative_to(skip) for skip in exclude)
                          and not (path == base and
                                   (name in ("bin", "build", "work", "results", "cache", "data", "datasets")
                                    or name.startswith("build-")))]
            for name in sorted(files):
                file = path / name
                if file.suffix in (".go", ".mod", ".sum", ".py", ".c", ".cpp", ".h", ".hpp",
                                   ".inc", ".S", ".s", ".asm", ".json", ".sh", ".pl"):
                    rows.append((str(file.relative_to(ROOT.parent)), sha(file)))
    return fingerprint(sorted(rows))


def dataset_identity(data):
    # Capture validates the canonical chain. File identities invalidate cached
    # captures when the external dataset is replaced or modified in place.
    rows = []
    for name in ("chaindata", "state"):
        for file in sorted((data / name).rglob("*")):
            if file.is_file() and file.name != "LOCK" and not file.name.startswith("LOG"):
                stat = file.stat()
                rows.append((str(file.relative_to(data)), stat.st_size, stat.st_mtime_ns))
    return dict(path=str(data), files=rows)


class Preparation:
    def __init__(self, directory):
        self.directory = directory

    def stage(self, name, script, arguments, products):
        """Reuse only completed stages with intact products and the same command."""
        target = self.directory / name
        manifest = target / "ready.json"
        signature = list(map(str, [script, *arguments]))
        if manifest.is_file():
            try:
                record = json.loads(manifest.read_text())
                if record["command"] == signature and record["products"] and all(
                        (target / file).is_file() and sha(target / file) == digest
                        for file, digest in record["products"].items()):
                    return target
            except (OSError, ValueError, KeyError, TypeError):
                pass
        if target.exists():
            target.rename(self.directory / (name + ".previous-" + uuid.uuid4().hex[:8]))
        # The original scripts require a new output directory. Keep their
        # failure artifacts intact and publish the readiness marker last.
        log = self.directory / (name + ".log")
        command = [sys.executable, str(script), *map(str, arguments), "--out", str(target)]
        with log.open("w") as stream:
            result = subprocess.run(command, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(f"Preparation failed; see {log}")
        files = []
        for product in products:
            path = target / product
            if not path.exists():
                raise RuntimeError(f"Preparation incomplete: {path}; see {log}")
            files.extend(sorted(p for p in path.rglob("*") if p.is_file()) if path.is_dir() else [path])
        if not files:
            raise RuntimeError(f"Preparation produced no usable inputs; see {log}")
        record = dict(command=signature,
                      products={str(p.relative_to(target)): sha(p) for p in files})
        manifest.write_text(json.dumps(record, indent=2) + "\n")
        return target


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True, help="new measurement result directory")
    p.add_argument("--kind", choices=("fixed", "stream"), default="fixed")
    p.add_argument("--work", type=Path, default=ROOT / "work", help="reusable preparation files")
    p.add_argument("--targets", type=Path, default=GETH / "workloads/fixed-calls.json",
                   help="fixed-call selection used for preparation and fixed-call measurement")
    p.add_argument("--blocks", type=int, default=1000, help="stream length")
    p.add_argument("--rounds", type=int, default=8)
    p.add_argument("--iterations", type=int, default=32)
    p.add_argument("--repeats", type=int, default=3)
    p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--test", action="store_true", help="check the runtime during preparation")
    p.add_argument("--keep-details", action="store_true")
    p.add_argument("--crypto-backend", choices=("libsecp256k1", "evmone"), default="libsecp256k1")
    p.add_argument("--vm-lifecycle", choices=("reuse", "fresh"), default="reuse")
    p.add_argument("--terminal-loop-candidates", action="store_true")
    p.add_argument("--preferred-leaves", action="store_true")
    p.add_argument("--preferred-jumps", action="store_true")
    p.add_argument("--cold-dispatch", choices=("legacy", "direct", "compact"), default="legacy")
    p.add_argument("--indexed-catalog", action="store_true")
    p.add_argument("--fast-analysis", choices=("off", "hepha", "both"), default="off")
    p.add_argument("--word-hash-cache", choices=("off", "hepha", "both"), default="off")
    return p


def commands(a):
    build = ["--jobs", a.jobs, "--crypto-backend", a.crypto_backend]
    if a.test:
        build.append("--test")
    if a.preferred_leaves or a.preferred_jumps:
        build.append("--historical-leaves")
    if a.preferred_jumps:
        build.append("--leaf-jumps")
    if a.terminal_loop_candidates:
        build.append("--terminal-loop-candidates")
    if a.word_hash_cache != "off":
        build.append("--runtime-accelerators")
    if a.kind == "fixed":
        measure = ["--targets", a.targets, "--rounds", a.rounds, "--iterations", a.iterations]
    else:
        measure = ["--repeats", a.repeats, "--vm-lifecycle", a.vm_lifecycle,
                   "--cold-dispatch", a.cold_dispatch, "--fast-analysis", a.fast_analysis,
                   "--word-hash-cache", a.word_hash_cache]
        for option in ("terminal_loop_candidates", "preferred_leaves", "preferred_jumps", "indexed_catalog"):
            if getattr(a, option):
                measure.append("--" + option.replace("_", "-"))
    if a.keep_details:
        measure.append("--keep-details")
    return list(map(str, build)), list(map(str, measure))


def main():
    p = parser()
    a = p.parse_args()
    a.data, a.out, a.work, a.targets = (path.resolve() for path in (a.data, a.out, a.work, a.targets))
    if a.out.exists():
        p.error("--out must be a new directory")
    if a.work == a.out or a.work.is_relative_to(a.out):
        p.error("--work must be outside the measurement output directory")
    if not all((a.data / name).is_dir() for name in ("chaindata", "state")):
        p.error("--data must contain chaindata/ and state/")
    if not a.targets.is_file():
        p.error("targets file not found")
    if not 1 <= a.blocks <= 1000 or min(a.rounds, a.iterations, a.repeats, a.jobs) < 1:
        p.error("blocks must be in [1,1000]; rounds, iterations, repeats and jobs must be positive")
    if a.kind == "fixed" and (a.preferred_leaves or a.preferred_jumps or a.terminal_loop_candidates
                             or a.indexed_catalog or a.cold_dispatch != "legacy"
                             or a.fast_analysis != "off" or a.word_hash_cache != "off"
                             or a.vm_lifecycle != "reuse"):
        p.error("stream options require --kind stream")
    build_args, measurement_args = commands(a)
    identity = dict(source=source_fingerprint((a.work, a.out)), dataset=dataset_identity(a.data),
                    targets=sha(a.targets), build=build_args, sourceRoot=str(ROOT),
                    machine=platform.machine(), platform=platform.system(),
                    compiler={key: subprocess.check_output([os.environ.get(key, default), "--version"], text=True)
                              for key, default in (("CC", "clang"), ("CXX", "clang++"))},
                    buildEnvironment={key: os.environ.get(key) for key in
                                      ("CC", "CXX", "CFLAGS", "CPPFLAGS", "LDFLAGS", "SDKROOT",
                                       "MACOSX_DEPLOYMENT_TARGET", "CGO_CFLAGS", "CGO_LDFLAGS")},
                    go=subprocess.check_output(["go", "version"], cwd=GETH, text=True))
    work = a.work / fingerprint(identity)[:24]
    work.mkdir(parents=True, exist_ok=True)
    with (work / "run.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError(f"This preparation cache is in use: {work}") from None
        (work / "inputs.json").write_text(json.dumps(identity, indent=2) + "\n")
        prep = Preparation(work)
        print("Preparing evmone inputs...", flush=True)
        fixed = prep.stage("fixed", ROOT / "scripts/capture.py",
                           ["--kind", "fixed", "--data", a.data, "--targets", a.targets],
                           ["fixtures", "complete.json"])
        analysis = prep.stage("analysis", ROOT / "scripts/export.py",
                              ["--fixtures", fixed / "fixtures"], ["analysis.json"])
        print("Preparing evmone runtime...", flush=True)
        build = prep.stage("build", ROOT / "scripts/build.py",
                           ["--analysis", analysis / "analysis.json", *build_args],
                           ["fixed-calls", "cold-stream", "build.json", "generated"])
        if a.kind == "fixed":
            script, inputs = "fixed_calls.py", ["--fixtures", fixed / "fixtures"]
        else:
            print("Preparing transaction stream...", flush=True)
            stream = prep.stage(f"stream-{a.blocks}", ROOT / "scripts/capture.py",
                                ["--kind", "stream", "--data", a.data, "--blocks", a.blocks],
                                ["stream.jsonl.gz", "complete.json"])
            script, inputs = "cold_start.py", ["--witnesses", stream / "stream.jsonl.gz"]
        command = [sys.executable, str(ROOT / "scripts" / script), *map(str, inputs),
                   "--build", str(build), "--out", str(a.out), *measurement_args]
        if subprocess.run(command, cwd=ROOT).returncode:
            raise RuntimeError(f"Measurement failed; diagnostic files are retained at {a.out}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None
