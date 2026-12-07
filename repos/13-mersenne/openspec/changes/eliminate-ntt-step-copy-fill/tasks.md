# Tasks

## 1. In-Place `carry_fold_sub2` and `ScalarNttBackend`

- [x] 1.1 Update `ScalarNttBackend::carry_fold_sub2` in `src/engine/scalar_ntt_backend.hpp` and `src/engine/scalar_ntt_backend.cpp` to fold in-place within `buf_` and zero `buf_[L .. conv_len-1]` after folding; verify the project compiles.
- [x] 1.2 Remove `limbs_` from `ScalarNttBackend`, store the residue in `buf_[0 .. L-1]` (updating constructor, `set_initial_four()`, `set_limbs()`, `get_limbs()`, `is_zero()`, `residue_hash64()`, `residue_hash256()`), remove `std::copy`/`std::fill` from `ScalarNttBackend::step()`, and verify `test_scalar_ll` passes.

## 2. `AvxNttBackend` Unification and Verification

- [x] 2.1 Remove `limbs_` from `AvxNttBackend` in `src/engine/avx_ntt_backend.hpp` and `src/engine/avx_ntt_backend.cpp`, update constructor, `set_initial_four()`, `set_limbs()`, `get_limbs()`, `is_zero()`, `residue_hash64()`, and `residue_hash256()` to operate on `buf_[0 .. L-1]`, remove `std::copy`/`std::fill` from `AvxNttBackend::step()`, and call the in-place `ScalarNttBackend::carry_fold_sub2`; verify `test_avx_ll` passes across all thread counts and AVX2/fallback modes.
- [x] 2.2 Run the full CTest / test suite to confirm all unit and integration tests pass with zero regressions.
