# Proposal

## Why

Comparing `goldilocks`, `proth448`, and `proth832` using the default 2D four-step NTT mixes field arithmetic cost with matrix-transpose memory bandwidth, and benchmarking across matrix sizes `N` compares different exponents `p`. Adding a parallel 1D (`1 x N`) NTT mode and exact operation-count reporting to `llv bench` enables an apples-to-apples performance and arithmetic-cost comparison at identical exponents `p` across all three fields.

## What Changes

- Add a `--matrix-mode <2d|1d>` CLI option (defaulting to `2d`) on `llv test` and `llv bench` to select between the existing four-step 2D NTT and a flat 1D (`1 x N`) NTT.
- Add a 1D NTT execution path in `AvxNttBackend` (Goldilocks) and `ProthNttBackend` (Proth448, Proth832) that skips the four matrix transposes and 2D twiddle multiplies, parallelizing 1D butterfly stages across `--threads <n>`.
- Add exact per-step operation-count calculation and reporting (`field_muls`, `field_adds`, `u64_muls`) to `llv bench` text and `--json` output.

## Capabilities

### New Capabilities

### Modified Capabilities
- `cli-interface`: Add `--matrix-mode <2d|1d>` option to `llv test` and `llv bench`, and include per-step operation counts in `llv bench` text and JSON output.
- `ntt-squaring-engine`: Support `1 x N` 1D NTT sizing and parallel execution across Goldilocks, Proth448, and Proth832 while producing identical canonical residues to 2D mode.

## Impact

- `src/preflight/preflight.hpp`, `src/preflight/preflight.cpp`: Support `1 x N` (`R = 1, C = N`) parameter sizing alongside default 2D sizing.
- `src/engine/avx_ntt_backend.hpp`, `src/engine/avx_ntt_backend.cpp`: Add parallel 1D NTT fast path when `R == 1`.
- `src/engine/proth_ntt_backend.hpp`, `src/engine/proth_ntt_backend.cpp`: Add parallel 1D NTT fast path when `R == 1`.
- `src/cli/main.cpp`: Parse `--matrix-mode <2d|1d>`, pass it to preflight, and compute/emit per-step operation counts in `cmd_bench`.
- `tests/`: Add unit and CLI integration tests verifying 1D/2D residue equivalence and operation-count output.
