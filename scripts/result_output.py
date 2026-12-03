"""Two-file experiment results. Packaging runs only after timing and validation."""
import atexit
from collections import Counter
import csv
import json
from pathlib import Path
import shutil
import subprocess
import sys

GROUPS = ("Top20", "Non-Top20", "All")


def read(path):
    return json.loads(Path(path).read_text())


def groups(values):
    """Keep latency totals; normalize labels, without averaging percentages."""
    result = {}
    for name, old in values.items():
        label = {"top20": "Top20", "non-top20": "Non-Top20", "all": "All"}.get(name, name)
        v = old.get("vanillaNS", old.get("vanillaTotalNS"))
        h = old.get("hephaNS", old.get("hephaTotalNS"))
        result[label] = dict(vanillaNS=v, hephaNS=h,
                             reductionPct=100 * (1 - h / v) if v else None)
    return result


def pooled(repetitions):
    return groups({g: {key: sum(r["groups"][g][key] for r in repetitions)
                        for key in ("vanillaNS", "hephaNS")} for g in GROUPS})


class ResultOutput:
    def __init__(self, path, keep_details=False):
        self.root = Path(path).resolve()
        self.root.mkdir(parents=True, exist_ok=False)
        self.work = self.root / ".work"
        self.keep_details = keep_details
        self.finished = False
        atexit.register(self._failure_notice)

    def _failure_notice(self):
        if not self.finished:
            print(f"Run not completed; files retained at {self.root}", file=sys.stderr)

    def finish(self, summary, sources):
        """Archive selected original records, then remove this run's scratch only.

        Each source is (kind, path). The source path supplies repeat/method/
        checkpoint identity without modifying any original record's fields.
        """
        if self.work.is_symlink() or self.work.resolve().parent != self.root:
            raise ValueError("unexpected experiment work directory")
        raw_temp = self.root / ".raw.jsonl.tmp"
        counts = Counter()
        with raw_temp.open("x") as output:
            for kind, path in sources:
                path = Path(path)
                source = str(path.relative_to(self.work))
                def emit(record):
                    output.write(json.dumps(dict(kind=kind, source=source, data=record),
                                            separators=(",", ":"), allow_nan=False) + "\n")
                    counts[kind] += 1
                if path.suffix == ".jsonl":
                    with path.open() as f:
                        for line in f:
                            emit(json.loads(line))
                elif path.suffix == ".csv":
                    with path.open(newline="") as f:
                        for row in csv.DictReader(f):
                            emit(row)
                else:
                    data = read(path)
                    for record in data if isinstance(data, list) else [data]:
                        emit(record)
        summary.update(rawFile="raw.jsonl", rawRecords=dict(counts))
        temp = self.root / ".summary.json.tmp"
        temp.write_text(json.dumps(summary, indent=2, allow_nan=False) + "\n")
        raw_temp.rename(self.root / "raw.jsonl")
        temp.rename(self.root / "summary.json")
        if self.keep_details:
            self.work.rename(self.root / "details")
        else:
            shutil.rmtree(self.work)
        self.finished = True
        if summary.get("groups"):
            labels = []
            for name, values in summary["groups"].items():
                value = values["reductionPct"]
                labels.append(f"{name}: {value:.2f}%" if value is not None else f"{name}: n/a")
            print(" | ".join(labels), flush=True)
        print(f"Saved raw.jsonl + summary.json: {self.root}", flush=True)


def selected_sources(work, measurements, metadata):
    sources = []
    for kind, pattern in measurements + metadata:
        sources.extend((kind, path) for path in sorted(work.glob(pattern)))
    return sources


def finish_geth(output, root, kind, targets, dry_run=False, diagnostic=False):
    work = output.work
    plans = sorted(work.glob("**/plan.json"))
    status = "dry-run" if dry_run else "diagnostic" if diagnostic else "complete"
    summary = dict(engine="geth", experiment=kind, status=status)
    if status == "complete":
        subprocess.run([sys.executable, root / "scripts/summarize.py", work,
                        "--targets", targets, "--output", work / "summary.json"], check=True)
        old = read(work / "summary.json")
        summary["scope"] = {
            "fixed": "Fully prepared fixed EVM calls; per-call medians, then cohort latency totals.",
            "cold-stream": "EVM instruction-loop latency including nested execution; preparation and whole-block costs are separate.",
            "cold-fixed": "Fixed EVM calls on immutable preparation checkpoints; groups report the final checkpoint.",
        }[kind]
        if kind == "fixed":
            summary["groups"] = groups(old["groups"])
            check = read(work / "warm-validation.json")
            summary.update(calls=check["calls"], rounds=check["rounds"], iterations=check["iterations"])
        elif kind == "cold-stream":
            repetitions = [dict(repeat=int(r["repeat"].split("-")[-1]), groups=groups(r["groups"]))
                           for r in old["repetitions"]]
            summary.update(groups=pooled(repetitions), repetitions=repetitions)
        else:
            points = []
            for point in old["points"]:
                path = Path(point["file"])
                repeat = next(int(s.split("-")[1]) for s in path.parts if s.startswith("repeat-"))
                points.append(dict(repeat=repeat, processedBlocks=point["processedBlocks"],
                                   groups=groups(point["groups"])))
            points.sort(key=lambda point: (point["repeat"], point["processedBlocks"]))
            last = max(point["processedBlocks"] for point in points)
            summary.update(groups=pooled([r for r in points if r["processedBlocks"] == last]),
                           groupsAtProcessedBlocks=last, checkpoints=points)
        summary["validation"] = "passed"
    elif status == "diagnostic":
        if read(work / "warm-validation.json")["status"] != "complete" or read(work / "exit.json")["exitCode"]:
            raise ValueError("Diagnostic run did not complete validation")
        summary.update(scope="Diagnostic profiling; timings are not performance results.",
                       validation="passed; profiling excluded from latency summary")
    else:
        summary["scope"] = "Commands recorded; no execution or validation performed."
    # Keep the user-facing settings short; exact commands, checksums and full
    # validation records remain recoverable from the raw file.
    if plans:
        plan = next((read(p) for p in plans if p.parent.name == "hepha"), read(plans[0]))
        summary["settings"] = {k: plan[k] for k in
                               ("blocks", "preloadBlocks", "windowMS", "compilerMinBatch")
                               if k in plan and plan[k] is not None}
        env = plan.get("environment", {})
        summary["settings"].update({k: env[v] for k, v in
                                    (("threads", "GOMAXPROCS"), ("memoryLimit", "GOMEMLIMIT")) if v in env})
        if "BENCHMARK_DISCARD_PRELOAD_WRITES" in env:
            summary["settings"]["discardPreloadWrites"] = env["BENCHMARK_DISCARD_PRELOAD_WRITES"] == "1"
    sources = selected_sources(work,
        [("observation", "**/observations.jsonl"), ("transaction", "**/transaction-runs.csv"),
         ("block", "**/block-runs.csv"), ("checkpoint", "**/same-call-readiness.jsonl")],
        [("protocol", "**/plan.json"), ("completion", "**/exit.json"),
         ("validation", "**/warm-validation.json"), ("validation", "**/block-validation.json"),
         ("protocol", "**/readiness-protocol.json"), ("preparation", "**/preblock-windows.json")])
    output.finish(summary, sources)


def finish_evmone(output, kind):
    work = output.work
    protocol = read(work / "protocol.json")
    old = read(work / "summary.json")
    summary = dict(engine="evmone", experiment=kind, status="complete", scope=protocol["scope"])
    if kind == "fixed":
        summary.update(groups=groups(old), calls=read(work / "complete.json")["calls"],
                       rounds=protocol["rounds"], iterations=protocol["iterations"])
    else:
        repetitions = [dict(repeat=r["repeat"], groups=groups(r["groups"])) for r in old]
        summary.update(groups=pooled(repetitions), repetitions=repetitions,
                       transactionsPerReplay=old[0]["groups"]["All"]["transactions"])
    summary["validation"] = "passed"
    summary["settings"] = {k: protocol[k] for k in
                           ("repeats", "vmLifecycle", "preferredLeaves", "preferredJumps",
                            "coldDispatch", "fastAnalysis", "wordHashCache", "terminalLoopCandidates")
                           if k in protocol}
    if "indexedCatalog" in protocol:
        summary["settings"]["indexedCatalog"] = protocol["indexedCatalog"] is not None
    if not summary["settings"]:
        del summary["settings"]
    sources = selected_sources(work, [("observation", "**/observations.jsonl")],
                               [("protocol", "protocol.json"), ("completion", "**/complete.json")])
    output.finish(summary, sources)
