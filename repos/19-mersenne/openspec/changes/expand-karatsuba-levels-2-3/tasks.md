# Tasks

## 1. Multi-Level Karatsuba Tree & Buffer Layout in GmpBackend

- [x] 1.1 Update `src/engine/gmp_backend.hpp` and `src/engine/gmp_backend.cpp` to compute effective decomposition depth `d_eff` (0–3, clamping `karatsuba_levels_ > 3` to 3 and capping depth by `min_threshold = std::max<size_t>(2, karatsuba_threshold_)`), build the pre-allocated internal node and leaf task descriptors for depths 1–3, and size `ThreadPool` to `std::min<size_t>(num_leaves, std::max<size_t>(1, std::thread::hardware_concurrency()))`; verify the project compiles cleanly.
- [x] 1.2 Implement the three-phase multi-level Karatsuba squaring in `GmpBackend::step()` (top-down `sum_buf = A + C`, parallel `mpn_sqr` across all $3^{d_{\text{eff}}}$ leaves via `ThreadPool::parallel_for`, and bottom-up recombination into `prod_`); verify `test_gmp_ll` builds and passes existing level-0 and level-1 tests.

## 2. Unit & CLI Integration Verification

- [x] 2.1 Expand `tests/test_gmp_ll.cpp` to test `karatsuba_levels = 2`, `3`, and `4` (clamping) against `karatsuba_levels = 0` across $p \in \{3, 5, 7, 127, 11213, 19937\}$ at both `GmpBackend::kDefaultKaratsubaThreshold` and forced threshold `2ULL`, verifying exact limbs, `is_zero()`, and 64-bit/256-bit hashes; run `test_gmp_ll` and verify all checks pass.
- [x] 2.2 Expand `tests/test_cli_integration.cpp` with `llv test 11213 --gmp --karatsuba-levels 2` and `--karatsuba-levels 3` checks (exit code 0) and run the full `ctest` test suite to verify all unit and integration tests pass.
