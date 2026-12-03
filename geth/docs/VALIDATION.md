# Correctness checks

Run the package tests and database-free differential checks from `geth/`:

```sh
python3 scripts/build.py --test
python3 scripts/smoke.py
```

The tests cover semantic templates, arithmetic boundaries, region execution,
preparation, and native fallback. The smoke checks compare normal addition and
overflow with native execution, including outputs, remaining gas, and state.

Historical replay additionally checks each block's state root, receipt root,
and gas usage against its recorded header. Fixed-call measurements compare
outputs, gas, state changes, and logs under identical transaction inputs and
initial state. A mismatch or incomplete run prevents successful summarization.

Successful runs preserve validation records in `raw.jsonl` and report validation
status in `summary.json`. Failed runs retain their diagnostic files in `.work/`.
