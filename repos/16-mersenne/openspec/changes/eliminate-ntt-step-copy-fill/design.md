# Design

## Context

See [proposal.md](proposal.md) for motivation. Currently, both `ScalarNttBackend` and `AvxNttBackend` maintain a separate `limbs_` vector of size `L` alongside the `N`-element transform scratch buffer `buf_` ($N \ge 2L$). Each `step()` copies `limbs_` into `buf_[0 .. L-1]`, zero-fills `buf_[L .. N-1]`, runs the forward/inverse NTTs, and invokes `ScalarNttBackend::carry_fold_sub2(params_, buf_, limbs_)` to write the reduced `L`-limb residue back to `limbs_`.

## Goals / Non-Goals

**Goals:**
- Eliminate the per-step `std::copy` and `std::fill` in `ScalarNttBackend::step()` and `AvxNttBackend::step()`.
- Eliminate the duplicate `limbs_` allocation in both backends by storing the canonical residue in `buf_[0 .. L-1]`.
- Preserve identical numerical results, `SquaringEngine` API, and multi-threaded/AVX2 consistency.

**Non-Goals:**
- Implicit zero-padding inside `ntt_forward` or the 2D `AvxNttBackend` transposes (kept out of scope to avoid complicating butterfly/transpose logic).
- Changing `SquaringEngine` public method signatures or checkpoint formats.

## Decisions

### 1. Unify `limbs_` into `buf_[0 .. L-1]`
- **Decision**: Remove `limbs_` from `ScalarNttBackend` and `AvxNttBackend`. Maintain the invariant that between `step()` calls, `buf_[0 .. L-1]` holds the `L`-limb residue and `buf_[L .. N-1]` is all zeros.
- **Rationale**: `hash::fnv1a_64` and `hash::sha256_limbs` already accept `std::span<const uint64_t>`, so `residue_hash64()`, `residue_hash256()`, `is_zero()`, `get_limbs()`, `set_limbs()`, and `set_initial_four()` can operate directly on `buf_[0 .. L-1]` (zeroing `buf_[L .. N-1]` only on initialization/`set_limbs`/`set_initial_four`).
- **Alternative considered**: Keeping `limbs_` and swapping pointers with `buf_`—rejected because `buf_` has size `N` while `limbs_` has size `L`, so swapping would still require resizing or tracking capacity.

### 2. In-place `carry_fold_sub2` with fused zeroing
- **Decision**: Change `ScalarNttBackend::carry_fold_sub2` to operate in-place on `buf_` (reading/writing `buf_[0 .. conv_len-1]` where `conv_len = min(buf.size(), 2 * L)`), and zero `buf_[L .. conv_len-1]` immediately after the fold step.
- **Safety of in-place fold**: In step 2 of `carry_fold_sub2`, iteration `j` (`0 <= j < L`) reads `buf[j]`, `buf[L - 1 + j]`, and `buf[L + j]`, then writes `buf[j]`. Since `L - 1 + j >= L` for all `j >= 1` (and for `j = 0`, `buf[0]` is read before being written), no later iteration reads a previously overwritten `buf[j]`.
- **Why zero only `buf_[L .. conv_len-1]`**: Because `buf_[L .. N-1]` is zero-padded entering `ntt_forward`, the exact Goldilocks NTT linear convolution of two degree-$(L-1)$ polynomials produces `0` at all indices `>= 2L - 1`. Only `buf_[L .. conv_len-1]` is dirtied by `ntt_inverse` and step 1 carry propagation, so zeroing `buf_[L .. conv_len-1]` restores the `buf_[L .. N-1] == 0` invariant without touching `buf_[2L .. N-1]`.
- **Alternative considered**: Zeroing `buf_[L .. N-1]` inside `carry_fold_sub2`—unnecessary writes for `2L .. N-1`, though trivial to fall back to if ever needed.

## Risks / Trade-offs

- **Invariant coupling on `buf_[2L .. N-1] == 0`** -> Relies on exact arithmetic in `ntt_inverse` leaving indices `>= 2L - 1` at `0`. Mitigated by existing `test_scalar_ll` and `test_avx_ll` multi-step prime/composite tests, plus `set_initial_four()` / `set_limbs()` explicitly zeroing `buf_[L .. N-1]`.
- **Signature change on `ScalarNttBackend::carry_fold_sub2`** -> Static helper is currently only called by `ScalarNttBackend::step()` and `AvxNttBackend::step()`, so updating it has no external impact.
