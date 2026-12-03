# Hepha: Semantic Region Execution for Geth

Hepha shortens EVM execution paths by replacing verified bytecode regions with
host-side computations. It preserves the region's observable behavior and
original gas accounting, and falls back to the interpreter when a region is
unavailable or its safety conditions do not hold.

This repository contains the **geth implementation** and two reproduction paths:
fully prepared fixed calls, and chronological replay starting with empty online
plan caches. It is a research execution artifact based on **go-ethereum v1.16.5**,
not a complete networked Ethereum client.

## Design

1. **Semantic summaries.** Offline mining tracks stack-value origins and control
   flow, verifies candidate regions, and normalizes their structure into reusable
   summaries. The checked summary libraries are included in `assets/`.
2. **Region execution.** Binding resolves a summary against actual runtime
   bytecode. Value passing avoids intermediate stack traffic; computation reuse
   removes repeated work; check elimination uses proven conditions to avoid
   redundant checks. The Full policy enables all three mechanisms.
3. **Progressive preparation.** Shared executors serve supported regions directly.
   Selective background preparation specializes other useful regions. Ready plans
   are published incrementally; execution uses the ordinary interpreter otherwise.
   Preparation is bounded and coordinated with foreground execution.

The baseline uses the independent native interpreter in
`core/vm/interpreter_native.go`, with the same latency instrumentation.

## Requirements

- Linux or macOS; **Go 1.24.0**, a C toolchain, and `CGO_ENABLED=1`.
- **Python 3.11+**; the experiment scripts use only the standard library.
- Internet access for the first Go dependency download.
- Historical replay additionally needs the external dataset described in
  [DATA.md](DATA.md).

The reference configuration uses four Go execution threads, a **32 GiB Go soft
memory limit**, and `GOGC=300`. The soft limit is not a hard process-memory cap.
Allow additional memory and disk space for state caches and selective compilation.
Dynamic plugins must be built by the same Go toolchain as the executable. Do not
reuse compiled caches across builds or machines.

## Build and verify

From the `geth/` directory:

```sh
python3 scripts/build.py --test
python3 scripts/smoke.py
```

This builds `bin/hepha-replay`, `bin/hepha-smoke`, and `bin/template-miner`.
The tests cover template mining, arithmetic boundaries, region execution and
preparation management. The database-free smoke checks compare normal addition
and overflow against the native interpreter, including output, remaining gas,
and state root. They are correctness checks, not steady-state performance results.

Generated executor sources are included; no historical build overlays or private
experiment directories are required. The original Go module path is retained so
that dynamically generated plugins import the same runtime ABI.

## Fully prepared fixed calls

The frozen selection contains **556 historical root calls**, classified using
`workloads/top20.json`. Each input includes the original transaction context and
pre-state captured during replay. Preparation converges before paired timing.

```sh
python3 scripts/fixed_calls.py \
  --data /path/to/mainnet-23400001-23401000 \
  --out results/fixed --rounds 8 --iterations 32
```

Both methods execute the original deployed bytecode and restore identical inputs
between calls. Method order rotates across rounds. The harness rejects output,
gas, state, or log mismatches and detects plan preparation during timed batches.
This experiment repeatedly executes fixed inputs; it is not continuous transaction
stream throughput. Its paired root-call harness reuses an EVM within each batch.

To use another frozen subset, supply `--targets calls.json`. Each record must have
`hash`, `block`, `index`, and `to`; do not select calls by observed speedup.

## Cold-start experiments

Both experiments preload state through native replay **before creating preparation
workers**. Online code-plan caches then start empty. This isolates execution and
preparation from disk-fetch variation; it does not represent cold storage.

### Continuous transaction stream

```sh
python3 scripts/cold_start.py --kind stream --blocks 1000 --repeats 3 \
  --data /path/to/mainnet-23400001-23401000 --out results/cold-stream
```

Each method runs in a separate process, preserves the original transaction order,
and creates a new EVM for each transaction. Shared plan caches persist across
transactions. Complete replay order alternates between repetitions. Hepha
publishes ready plans incrementally during replay. Runtime settings and
preparation measurements are retained in the raw output.

### Fixed calls during cold-to-warm preparation

```sh
python3 scripts/cold_start.py --kind fixed --blocks 1000 \
  --data /path/to/mainnet-23400001-23401000 --out results/cold-fixed
```

This replays the chronological stream to train the preparer, saves immutable
ready-plan views, then measures the same fixed inputs against Vanilla at each
checkpoint. The probes cannot train the online preparer. Checkpoints are at
0–100 processed blocks in steps of 10, then in steps of 50 through 1,000, including
the final block. Both methods use fresh EVM instances for these probes.

For a quick replay check, use `--kind stream --blocks 1`. A short fixed-probe run
still preloads all blocks needed to capture its selected calls. Use a smaller
`--targets` file to avoid that cost. `--dry-run` records commands and settings
without starting replay. Existing output directories are never overwritten.

## Measurements and outputs

Each successful experiment produces two files:

| File | Contents |
| --- | --- |
| `raw.jsonl` | Original measurement records, commands, settings, checksums, validation and preparation records |
| `summary.json` | Top20, Non-Top20 and overall latency totals and reductions; per-repeat results or fixed-call checkpoints |

Each raw line has `kind`, `source` and `data`. `source` identifies the original
file, including repeat, method and checkpoint where applicable. `data` preserves
its original fields and values; CSV fields remain strings. This keeps transaction
and block measurements available for further analysis without many separate files.
Summary latency totals are in nanoseconds; reductions are percentages.

Summaries are generated automatically after execution and validation. Add
`--keep-details` to retain the original directory layout, logs, manifests and
compiled plugins under `details/`. Otherwise these temporary files are removed
after packaging. Failed runs retain `.work/` and report the error. Existing
result directories and external datasets/builds are never cleaned up.

Reported latency covers the EVM instruction loop, including nested execution
once, dynamic gas calculation, and memory/state access. Data loading, transaction
and frame setup, and preparation work recorded outside that timer are excluded.
Preparation and total process time are reported separately from EVM latency.

The summary computes `100 × (1 − Hepha latency / Vanilla latency)` from latency
sums, using per-input medians for repeated fixed calls. It preserves each complete
stream repetition and pools latency totals across repetitions for the overall
result. Cold fixed-call summaries include every checkpoint; their top-level
groups report the final checkpoint. Measurements are not adjusted, the fastest
repetition is not selected, and missing samples are not synthesized. Zero baseline
time has no defined reduction percentage. Hardware and run configuration can
materially change the measured improvement.

`scripts/summarize.py` still supports the original layout. Run it on a retained
`details/` directory to obtain disjoint stream-window summaries or reclassify
cohorts. On a compact result directory, it displays the existing automatic summary.

## Repository layout

```text
core/vm/           Binding, summaries, region execution, native fallback
regionexec/        Shared executor ABI and selective plugin preparation
template_miner/    Discovery, normalization, verification, compiler fixtures
assets/            Frozen summary libraries and preparation priors
workloads/         Fixed-call identities, Top20 cohort, dataset metadata
cmd/               Replay, mining and differential-check commands
scripts/           Build, fixed-call, cold-start and summarization entry points
core/, trie*, ...  Local geth dependencies needed by execution and state replay
```

The priority profiles and supplied catalogs are fixed development inputs,
not evidence of performance on unseen contracts. Reproducing this configuration
uses those supplied priors. Claiming held-out generalization requires independent
training inputs and an independently selected evaluation workload.

To mine a small compiler fixture without a database:

```sh
bin/template-miner -artifact template_miner/testdata/arithmetic-0824.json \
  -scenarios template_miner/testdata/scenarios.json -out /tmp/templates.json
```

Large chain/state databases, compiled plugins, run outputs, comparison clients,
and figure-generation pipelines are not distributed in this source directory.
Successful runs remove their temporary compiled plugins by default. With
`--keep-details`, those plugins remain under `details/` and can be deleted after
the run exits to reclaim space.

## License and provenance

See [NOTICE](../NOTICE), [COPYING](../COPYING), and
[COPYING.LESSER](../COPYING.LESSER). Upstream copyright and license notices remain in
the source. The extracted geth dependencies come from go-ethereum v1.16.5.
`docs/source-provenance.json` records hashes of the verified Full source inputs
before packaging edits; `MANIFEST.sha256` identifies the released source files.
