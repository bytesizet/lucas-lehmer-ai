# Design

## Context

See `proposal.md` for motivation. Currently `preflight::validate_and_size` hardcodes balanced 2D dimensions (`R = 1 << (log2_n / 2)`, `C = N / R`), and both `AvxNttBackend::step()` and `ProthNttBackend<Field>::step()` unconditionally run a 7-stage four-step pipeline (4 `transpose_blocked` calls, column NTTs, row twiddle multiplies, row NTTs). Setting `R = 1` without a dedicated 1D path would still copy `buf_` through `tmp_` 4 times and execute the entire length-`N` NTT on 1 thread via `pool_.parallel_for(R, ...)`.

## Goals / Non-Goals

**Goals:**
- Support `MatrixMode::TwoD` (default) and `MatrixMode::OneD` (`R = 1, C = N`) in `preflight::validate_and_size`.
- Execute a zero-transpose, multi-threaded 1D NTT path in `AvxNttBackend` and `ProthNttBackend` when `params_.R == 1`.
- Report exact per-step operation counts (`field_muls`, `field_adds`, `u64_muls`) in `llv bench` text and `--json` output for both 1D and 2D modes.

**Non-Goals:**
- Changing checkpoint file format or adding arbitrary `R x C` aspect ratios (e.g., `4 x N/4`).
- Multi-threading `ScalarNttBackend` (`--scalar` remains single-threaded Goldilocks).

## Decisions

### 1. Represent 1D mode via `R = 1, C = N` in `NttParams`
- **Choice**: Add `enum class MatrixMode { TwoD, OneD };` as an optional parameter (default `TwoD`) to `validate_and_size(uint64_t p, FieldType field, MatrixMode mode = MatrixMode::TwoD)`. When `OneD`, set `R = 1` and `C = N`.
- **Rationale**: Keeps `NttParams` layout and existing callers unchanged; backends simply dispatch on `params_.R == 1`.
- **Alternative considered**: Adding a separate `is_1d` boolean to `NttParams`. Rejected because `R = 1, C = N` already uniquely encodes 1D dimensions and prints naturally as `1xN`.

### 2. Parallelize 1D NTT stages across `ThreadPool` in `AvxNttBackend` and `ProthNttBackend`
- **Choice**: When `params_.R == 1`, skip `plan_r_` / `row_step_*` allocation and dispatch `step()` to a `step_1d()` helper:
  1. Bit-reversal permutation on `buf_` (parallelized or single pass).
  2. Forward Cooley-Tukey stages (`half = 1, 2, ..., N/2`): when `N / len >= pool_.num_threads()`, partition butterfly blocks `[0, N/len)` across threads via `pool_.parallel_for`; for the final large-block stages where `N / len < pool_.num_threads()`, partition inner `j` indices `[0, half)` across threads.
  3. Pointwise squaring `buf_[i] = mul(buf_[i], buf_[i])` partitioned across `pool_.parallel_for(N, ...)`.
  4. Inverse Cooley-Tukey stages using the same two-regime `parallel_for` partitioning, followed by `1/N` scaling (and `carry_fold_sub2()`).
- **Rationale**: Avoids `R = 1` single-thread bottleneck and eliminates all 4 transposes and 2D twiddle multiplies, giving a clean measurement of pure 1D NTT arithmetic + memory traffic across all 3 fields.
- **Alternative considered**: Only parallelizing outer `i` blocks. Rejected because the last `log2(threads)` stages (which touch the whole array) would drop to 1–4 threads.

### 3. Exact operation-count formulas in `llv bench`
- **Choice**: Compute deterministic per-step counts from `(N, field, R)`:
  - `field_muls`: `N * (log2(N) + 2)` for 1D (`R == 1`), or `N * (log2(N) + 6)` for 2D four-step (`R > 1`, including 2D twiddle and step updates).
  - `field_adds`: `2 * N * log2(N)` (1 add + 1 sub per butterfly across forward and inverse NTTs).
  - `u64_muls`: `field_muls * w_mul`, where `w_mul` is `1` for Goldilocks, `8 * 9 = 72` for Proth448 (`WORDS = 8` in `ProthField::mont_mul`), and `14 * 15 = 210` for Proth832 (`WORDS = 14`).
- **Rationale**: Grounded directly in `AvxNttBackend`, `ProthNttBackend`, and `ProthField::mont_mul` with zero runtime overhead.

## Risks / Trade-offs

- **ThreadPool barrier overhead on small `N` in 1D mode**: Each of the `2 * log2(N)` stages issues a `parallel_for` barrier, which will be slower than 2D on small `N` where 2D only barriers 4 times per step. → Mitigation: Expected and informative for the benchmark; for `N <= 4096` (or `num_threads == 1`), 1D can run single-threaded to avoid barrier overhead if desired, or keep uniform `parallel_for` and let the benchmark expose the crossover.
- **Large `plan_c_` memory in 1D mode**: `build_plan(N)` allocates `bitrev` (`N * 8` bytes) and `roots_fwd`/`roots_inv` (`N * sizeof(Elem)`). For `N = 2^24` on Goldilocks this is ~384 MB (within modern RAM). → Mitigation: Skip allocating `tmp_`, `plan_r_`, and `row_step_*` when `R == 1`, saving `N * sizeof(Elem)` of buffer memory.
