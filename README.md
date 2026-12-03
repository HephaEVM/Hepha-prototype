# Hepha

Hepha is an EVM runtime optimizer that accelerates smart contract execution
through semantics-preserving path pruning. Its core mechanism, **semantic region
fusion**, connects adjacent bytecode regions to enable direct value passing,
computation reuse, and implied-check elimination. Runtime guards and precise
fallback preserve EVM semantics and original gas accounting.

This repository provides implementations for **geth** and **evmone**. Start with
the README for the implementation you want to use. The evmone entry handles
setup and measurement with a single command:

| Directory | Implementation | Workloads |
| --- | --- | --- |
| [geth/](geth/README.md) | Go, based on geth v1.16.5 | Fixed calls and cold-start transaction streams |
| [evmone/](evmone/README.md) | C++, based on evmone v0.25.0 | Fixed calls and cold-start transaction streams |

## Dataset

Download the dataset and its SHA-256 checksum from
[Release v0.1.1](https://github.com/HephaEVM/Hepha-prototype/releases/tag/v0.1.1).
It contains **1,000 Ethereum mainnet blocks (23,400,001–23,401,000)** with
**226,031 transactions** and the state required for replay. Extract it outside
the repository and pass its directory with `--data`.
See [dataset instructions](geth/docs/DATA.md).

## Results

Each successful measurement run produces two files:

- **`raw.jsonl`**: original measurements and validation records.
- **`summary.json`**: Top20, Non-Top20, and overall latency reductions.

Summaries are generated automatically. Use a new output directory for each run.
Add `--keep-details` to retain diagnostic files. Failed runs retain their logs.

## License

See [LICENSE](LICENSE) and the license notices in each implementation directory.
