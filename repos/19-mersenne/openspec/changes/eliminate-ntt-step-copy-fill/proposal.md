# Proposal

## Why

Every Lucas-Lehmer iteration in `ScalarNttBackend::step()` and `AvxNttBackend::step()` currently copies `L` limbs from `limbs_` into `buf_` and zero-fills `buf_[L .. N-1]` before running the forward NTT. Unifying residue storage into `buf_[0 .. L-1]` and fusing buffer zeroing into `carry_fold_sub2` removes this per-step copy/fill pass and eliminates the duplicate `limbs_` allocation.

## What Changes

- Store the canonical `L`-limb residue directly in `buf_[0 .. L-1]` in both `ScalarNttBackend` and `AvxNttBackend`, removing the separate `limbs_` vector.
- Update `ScalarNttBackend::carry_fold_sub2` to fold in-place into `buf_[0 .. L-1]` and zero `buf_[L .. conv_len-1]` as it consumes the convolution buffer (assuming `ntt_inverse` leaves `buf_[2L-1 .. N-1]` zero from exact linear convolution, or zeroing `buf_[L .. N-1]` only at initialization / `set_limbs` / `set_initial_four`).
- Remove the `std::copy` and `std::fill` calls from `ScalarNttBackend::step()` and `AvxNttBackend::step()`.
- Update `set_initial_four()`, `set_limbs()`, `get_limbs()`, `is_zero()`, `residue_hash64()`, and `residue_hash256()` in both backends to operate on `buf_[0 .. L-1]` (via `std::span`).

## Capabilities

### New Capabilities
<!-- None: internal buffer-layout and step-loop optimization with no new externally observable capability. -->

### Modified Capabilities
<!-- None: all existing ntt-squaring-engine, checkpoint-integrity, and cli-interface requirements remain unchanged. -->

## Impact

- `src/engine/scalar_ntt_backend.hpp`, `src/engine/scalar_ntt_backend.cpp`
- `src/engine/avx_ntt_backend.hpp`, `src/engine/avx_ntt_backend.cpp`
- No public `SquaringEngine` interface changes; all existing unit tests (`test_scalar_ll`, `test_avx_ll`, etc.) continue to apply unchanged.
