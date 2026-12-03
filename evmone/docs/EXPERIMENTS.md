# Measurement details

## Fixed calls

The default selection contains the same 556 calls as
`geth/workloads/fixed-calls.json`. The unified `scripts/run.py` entry prepares
the historical inputs, validates candidate regions, and runs paired measurements.
Observed instruction locations limit preparation work, while semantic checks
establish region safety. The full policy enables value passing, computation
reuse, and implied-check elimination.

Vanilla and Hepha use the same compiler and optimization flags. Inputs are
restored between measurements, and method order alternates across rounds.
Return values, remaining gas, refunds, accounts, storage, and logs are validated.
The summary compares summed per-call median latencies.

## Cold binding stream

The compact database supplies an untimed reference capture of original mainnet
transactions in canonical order. Every block is validated against its recorded
state root, receipt root and gas. The native driver subsequently runs each root
against that transaction's own pre-state witness and validates observable effects.
It does not carry a native trie forward or measure disk I/O.

Setup builds the runtime and its executor library. Each replay starts a new
process with empty analysis and binding caches, and both methods reuse their VM
across transactions. Hepha progressively binds observed code, while uncovered
regions use native execution. Repetitions alternate method order and retain
every completed replay.

Reported latency covers root EVM execution, including nested calls and first-use
analysis. Setup, witness decoding, state restoration, and binding are outside
that timer. Binding time is recorded separately. These scope rules apply to
both the unified entry and the individual measurement scripts.

### Runtime options

The following options are disabled by default:

- Build with `--historical-leaves`, then run cold replay with `--preferred-leaves`
  to enable guarded branch specializations from the supplied profile.
  A different branch falls back to the generic executor before any effect is
  committed. The profile uses blocks 23400151–23400180, which are included in
  the replay dataset.
- Add `--leaf-jumps` at build time and `--preferred-jumps` at replay time to
  consume a verified successor JUMP/JUMPI directly from a preferred region's
  outputs. Binding checks the original opcode and instruction boundary and
  rejects a successor that is another region entry. The original jump gas is
  charged. An invalid destination, insufficient gas or insufficient stack
  restores the prefix result and leaves the original opcode to raise its
  exception. This option implies `--preferred-leaves`.
- `--cold-dispatch direct` removes an intermediate descriptor lookup on the
  native fast path. `--cold-dispatch compact` additionally attempts the retained
  compact entry table. Binding checks function alignment, pointer decoding and
  every table placement; unsupported plans keep the direct table. Guards and
  the four-failure retirement rule are unchanged.
- `--indexed-catalog` reads recipe descriptions only for previously observed
  code during incremental binding. Full bytecode equality is required
  after fingerprint lookup. The generated index and record checksums must match
  the plans used by the build. Binding costs remain separately reported.

Use the same binary with these switches off as the control for each experiment.
Completion records in `raw.jsonl` report actual direct/compact plan counts,
retired entries and regions with fused successors. With `--keep-details`,
indexed runs also retain `catalog-report.json`. The shared fixture decoder avoids
per-byte string parsing to shorten test turnaround; it is not an EVM optimizer
and its speedup must not be counted as Hepha execution savings.

### Independent runtime accelerators

`--fast-analysis hepha` enables the certified-boundary sparse JUMPDEST scanner
for Hepha's first-use analysis; `--fast-analysis both` gives Vanilla the same
scanner. Ambiguous PUSH spans are decoded exactly. The implementation uses
AVX2 when available on x86 and NEON on AArch64, with a scalar fallback.

Build with `--runtime-accelerators` to test `--word-hash-cache hepha` or
`--word-hash-cache both`. These options memoize only 32/64-byte EVM opcode and
generated-region hashes, with a 512-entry table per length and thread. Each hit
compares every input byte; collisions replace entries. Each replay process
starts empty. Host code identity hashes and precompiles keep ordinary Keccak,
and original EVM gas/memory checks remain in place.

Both options default to `off`. They are independent of semantic region fusion:
report the Hepha-only configuration as the combined runtime package, and use
the `both` configuration to measure fusion against an equally accelerated
Vanilla. Do not describe the additional accelerator gain as fusion alone.

## Outputs and checks

- Both experiments produce only `raw.jsonl` and `summary.json` on success.
- Each raw line contains `kind`, `source` and `data`: the record type, original
  path (including repeat/method), and unchanged original fields and values.
  Measurements, protocol/checksums and completion records are included.
- `summary.json` reports Top20, Non-Top20 and overall latency totals in nanoseconds
  and reductions in percent. Stream results include each repetition and an
  aggregate computed from pooled latency totals, not averaged percentages.
- Raw completion records report root latency and binding time separately.
- `--keep-details` retains the original layout, logs and catalog diagnostics in
  `details/`. Failed runs always retain `.work/` for diagnosis. Packaging runs
  after timing and validation; it does not modify the measurements.
- Zero-instruction transactions remain in stream output with zero root latency.

Run the focused correctness tests with:

```sh
PYTHONPATH=codegen python3 -m unittest discover -s tests -v
```

The tests check exact stack restoration after effects and low gas, including
poisoned new stack slots, and conservative admission of loop-exit summaries.
