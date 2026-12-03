# Hepha for evmone

The C++ implementation of Hepha integrates semantic region fusion into
**evmone v0.25.0**. It shares the offline bytecode analyzer with the geth
implementation and executes fused regions directly in C++, preserving original
gas accounting and execution results.

## Requirements

- Linux or macOS
- Python 3.11+, Go 1.24.0, Clang with C++20, and Perl
- The [replay dataset](../geth/docs/DATA.md) for historical workloads

Pinned dependency sources are included in `vendor/`.

## Run

Run from this directory. A single command prepares the inputs and runtime,
executes the workload, and summarizes the results:

```sh
# Fixed calls.
python3 scripts/run.py --kind fixed \
  --data /path/to/mainnet-23400001-23401000 --out results/fixed

# Transaction stream.
python3 scripts/run.py --kind stream --blocks 1000 --repeats 3 \
  --data /path/to/mainnet-23400001-23401000 --out results/stream
```

Preparation files are reused under `work/`. Use `--work /path/to/work` to store
them elsewhere, and a new `--out` directory for each measurement run. Add
`--test` to run correctness checks during setup. Available options are listed
by `python3 scripts/run.py --help`.

Use `--targets` for a smaller fixed-call selection and `--blocks` for a shorter
stream. The target selection also supplies the inputs used during setup.

## Results

Successful measurement runs produce **`raw.jsonl`** and **`summary.json`**.
The summary reports Top20, Non-Top20, and overall latency reductions
automatically. Add `--keep-details` to retain diagnostic files in `details/`.
Failed runs retain `.work/` for diagnosis. Reusable setup files are stored
separately from measurement results.

See [measurement details](docs/EXPERIMENTS.md). The runtime is in `src/`, executor
generation is in `codegen/`, and offline analysis adapters are in `analysis/`.

Dependency licenses are retained under `vendor/`. See [NOTICE](NOTICE).
