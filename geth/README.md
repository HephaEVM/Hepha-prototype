# Hepha for geth

The Go implementation of Hepha integrates semantic region fusion into
**geth v1.16.5**, preserving EVM semantics, original gas accounting, and fallback
to native execution.

## Requirements

- Linux or macOS
- Go 1.24.0, Python 3.11+, and a C compiler
- The [replay dataset](docs/DATA.md) for historical workloads

## Build

Run from this directory:

```sh
python3 scripts/build.py --test
python3 scripts/smoke.py
```

## Run

```sh
# Fixed calls, with preparation completed before measurement.
python3 scripts/fixed_calls.py \
  --data /path/to/mainnet-23400001-23401000 --out results/fixed

# Transaction stream with incremental preparation.
python3 scripts/cold_start.py --kind stream --blocks 1000 --repeats 3 \
  --data /path/to/mainnet-23400001-23401000 --out results/stream

# Fixed calls at successive preparation checkpoints.
python3 scripts/cold_start.py --kind fixed --blocks 1000 \
  --data /path/to/mainnet-23400001-23401000 --out results/cold-fixed
```

Use `--blocks 1` for a short stream check. Each run requires a new output
directory. Run a script with `--help` to see its available options.

## Results

Successful runs produce **`raw.jsonl`** and **`summary.json`**. The summary
reports Top20, Non-Top20, and overall latency reductions automatically.
Add `--keep-details` to retain logs and intermediate files in `details/`.
Failed runs retain `.work/` for diagnosis.

See [measurement details](docs/EXPERIMENTS.md) and
[correctness checks](docs/VALIDATION.md). The runtime is in `core/vm/`, and the
offline bytecode analyzer is in `template_miner/`.

Upstream license notices are retained in [COPYING](COPYING),
[COPYING.LESSER](COPYING.LESSER), and [NOTICE](NOTICE).
