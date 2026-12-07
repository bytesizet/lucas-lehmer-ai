# Proposal

## Why

`GmpBackend` currently only implements 1-level 3-way Karatsuba decomposition (`karatsuba_levels = 1`, 3 leaf squarings), which limits parallel scaling on CPUs with more than 3 cores when testing large Mersenne exponents. Expanding support to levels 2 (9 leaf squarings) and 3 (27 leaf squarings) enables `GmpBackend` to utilize higher core counts while keeping the exact same residue results and small-$p$ fallback behavior.

## What Changes

- Expand `GmpBackend` (`src/engine/gmp_backend.hpp`, `src/engine/gmp_backend.cpp`) to support recursive 2-level ($3^2 = 9$ leaves) and 3-level ($3^3 = 27$ leaves) Karatsuba squaring in addition to levels 0 and 1.
- Compute an effective decomposition depth $d_{\text{eff}} \in \{0, 1, 2, 3\}$ from `karatsuba_levels_` (clamped to 3) and `limb_words_` vs `karatsuba_threshold_` so that each recursive split only occurs when the block size meets the split threshold.
- Size `ThreadPool` to `std::min<size_t>(3^d_eff, hardware_concurrency)` (at least 1) and execute all $3^{d_{\text{eff}}}$ leaf squarings via `ThreadPool::parallel_for`, followed by bottom-up Karatsuba recombination into `prod_`.
- Pre-allocate scratch buffers in `GmpBackend` constructor for the active depth so `step()` performs zero heap allocations.
- Expand unit and CLI integration tests (`tests/test_gmp_ll.cpp`, `tests/test_cli_integration.cpp`) to verify exact residue and hash equivalence for `karatsuba_levels = 2` and `3` (both fallback on small $p$ and forced low threshold).

## Capabilities

### New Capabilities
<!-- None -->

### Modified Capabilities
- `gmp-squaring-engine`: Expand `Configurable Karatsuba parallel squaring levels` to support `karatsuba_levels` 2 (9-way) and 3 (27-way), effective-depth fallback based on limb threshold, and clamping of levels above 3.

## Impact

- `src/engine/gmp_backend.hpp`, `src/engine/gmp_backend.cpp`: Multi-level Karatsuba state, pre-allocated per-node scratch buffers, recursive split/leaf-dispatch/recombination in `step()`.
- `tests/test_gmp_ll.cpp`, `tests/test_cli_integration.cpp`: Equivalence tests for levels 2 and 3 and CLI `--karatsuba-levels 2` / `3` smoke tests.
- No breaking changes to `SquaringEngine`, CLI flags, or checkpoint format.
