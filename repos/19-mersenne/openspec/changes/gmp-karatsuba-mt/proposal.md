# Proposal

## Why

The GMP squaring backend (`GmpBackend`) currently executes `mpn_sqr` on a single thread, leaving multi-core CPUs underutilized during large Lucas-Lehmer tests. Splitting the top-level squaring with Karatsuba produces independent sub-squarings ($3^d$ leaves for $d$ levels) that can execute concurrently on a thread pool, starting with 1-level (3-way) Karatsuba.

## What Changes

- Add a `karatsuba_levels` configuration parameter (default `0`) to `GmpBackend` instead of an arbitrary thread count, matching the $3^d$ parallelism of Karatsuba decomposition.
- Implement 1-level 3-way Karatsuba squaring in `GmpBackend::step()` when `karatsuba_levels >= 1` (and `limb_words_` meets a minimum split threshold), executing $C^2$, $A^2$, and $(A + C)^2$ in parallel via `ThreadPool` and recombining before the Mersenne modular reduction.
- Add `--karatsuba-levels <n>` to the `llv` CLI (defaulting to `0`) for `--gmp` runs (`test`, `resume`, and `bench`).

## Capabilities

### New Capabilities

### Modified Capabilities
- `gmp-squaring-engine`: Support configurable Karatsuba decomposition levels (`karatsuba_levels`, starting with level 1) with parallel sub-squaring execution while preserving exact Lucas-Lehmer residues and canonical limb/hash outputs.
- `cli-interface`: Add `--karatsuba-levels <n>` option (default `0`) for `--gmp` execution.

## Impact

- `src/engine/gmp_backend.hpp` / `src/engine/gmp_backend.cpp`: `GmpBackend` constructor, `ThreadPool` member, scratch buffers for Karatsuba sum/middle term, and parallel 1-level Karatsuba path in `step()`.
- `src/cli/main.cpp`: CLI option parsing and help text for `--karatsuba-levels`, passed to `GmpBackend` in `make_engine()`.
- Tests: Unit tests verifying exact equivalence between `karatsuba_levels = 0` and `karatsuba_levels = 1` across known Mersenne exponents and arbitrary residues.
