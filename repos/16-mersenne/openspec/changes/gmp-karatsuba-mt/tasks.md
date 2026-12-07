# Tasks

## 1. GmpBackend 1-Level Parallel Karatsuba Squaring

- [ ] 1.1 Update `GmpBackend` in `src/engine/gmp_backend.hpp` and `src/engine/gmp_backend.cpp` to accept `size_t karatsuba_levels = 0` and an optional split threshold (`kDefaultKaratsubaThreshold = 128` limbs), allocating `ThreadPool(3)` and Karatsuba scratch buffers (`sum_buf_`, `p1_`) only when `karatsuba_levels >= 1` and `limb_words_ >= threshold`; verify existing build and `test_gmp_ll` pass with default `karatsuba_levels = 0`.
- [ ] 1.2 Implement 1-level 3-way Karatsuba squaring in `GmpBackend::step()` using `pool_->parallel_for(3, ...)` (writing $C^2$ and $A^2$ directly into `prod_`, computing $(A + C)^2$ in `p1_`, subtracting $P_0 + P_2$ in-place, and adding into `prod_ + m`), and add unit tests in `tests/test_gmp_ll.cpp` verifying exact residue/hash equivalence between `karatsuba_levels = 0` and `karatsuba_levels = 1` across `p = 3, 5, 7, 127, 11213, 19937` (with forced low threshold for small exponents); verify `ctest` passes `test_gmp_ll`.

## 2. CLI Integration (`--karatsuba-levels`)

- [ ] 2.1 Add `size_t karatsuba_levels = 0` to `CliOptions`, parse `--karatsuba-levels <n>` (rejecting invalid/missing values with exit code `2`), update `print_usage()`, and pass `opts.karatsuba_levels` to `GmpBackend` in `make_engine()` in `src/cli/main.cpp`; verify `llv --help` and `llv test 11213 --gmp --karatsuba-levels 1` succeed.
- [ ] 2.2 Add CLI integration tests in `tests/test_cli_integration.cpp` covering `llv test 11213 --gmp --karatsuba-levels 1` (exit code `0`) and invalid `--karatsuba-levels` input (exit code `2`), and verify the full `ctest` suite passes.
