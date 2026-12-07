# Design

## Context

`GmpBackend` (`src/engine/gmp_backend.hpp`, `src/engine/gmp_backend.cpp`) currently performs each Lucas-Lehmer step using a single `mpn_sqr(prod_.data(), s_.data(), W)` call followed by subtraction of 2 and $O(W)$ Mersenne modular reduction mod $2^p - 1$. The repository already provides a persistent `std::jthread` worker pool (`ThreadPool` in `src/engine/thread_pool.hpp`) with `parallel_for(count, fn)`.

See `proposal.md` for motivation and scope.

## Goals / Non-Goals

**Goals:**
- Add `karatsuba_levels` (default `0`) to `GmpBackend`, sizing concurrency to the Karatsuba structure ($3^d$ leaves, starting with $d = 1 \implies 3$ tasks) rather than an arbitrary `--threads` count.
- Implement 1-level 3-way Karatsuba squaring in `GmpBackend::step()` using `ThreadPool::parallel_for(3, ...)` with zero-copy placement of $P_0 = C^2$ and $P_2 = A^2$ directly into `prod_`.
- Expose `--karatsuba-levels <n>` (default `0`) in `llv` CLI (`src/cli/main.cpp`).
- Keep small-$p$ and `karatsuba_levels == 0` runs free of thread-pool overhead.

**Non-Goals:**
- Multi-level recursive Karatsuba ($d \ge 2$) — deferred to a follow-up once 1-level is benchmarked.
- Parallelizing the $O(W)$ recombination or Mersenne modular fold.
- Changing `--threads` behavior for NTT backends.

## Decisions

### 1. Zero-Copy `prod_` Layout for 1-Level Karatsuba
Split `s_` ($W$ limbs) at $m = \lfloor W / 2 \rfloor$ into $s = A \cdot B^m + C$, where $C = s[0 .. m-1]$ ($m$ limbs) and $A = s[m .. W-1]$ ($W - m$ limbs).
- Task 0 computes $P_0 = C^2$ ($2m$ limbs) directly into `prod_[0 .. 2m - 1]`.
- Task 1 computes $P_2 = A^2$ ($2(W - m)$ limbs) directly into `prod_[2m .. 2W - 1]`.
- Task 2 computes `sum_buf_ = A + C` (up to $W - m + 1$ limbs) and $P_1 = (A + C)^2$ into `p1_` ($2(W - m + 1)$ limbs).

**Why over separate `p0_`/`p2_` buffers:** $2m + 2(W - m) = 2W$, so $P_0$ and $P_2$ tile `prod_` with zero overlap. Writing them directly into `prod_` eliminates two $O(W)$-limb scratch buffers and two $O(W)$ copies before recombination.

### 2. Recombination in `p1_` and Addition into `prod_`
After `parallel_for(3, ...)` completes:
1. Subtract $P_0$ (`prod_[0 .. 2m-1]`) and $P_2$ (`prod_[2m .. 2W-1]`) from `p1_` in-place using `mpn_sub`. Since $P_1 - P_0 - P_2 = 2AC \ge 0$, no borrow can escape `p1_`.
2. Add the resulting $2AC$ limbs into `prod_[m .. 2W - 1]` via `mpn_add` (noting that $2AC \cdot B^m < s^2 < B^{2W}$, so carry out of `prod_[2W - 1]` is guaranteed to be 0).
3. Run the existing `prod_ -= 2`, fold mod $2^p - 1$, and canonicalization steps unchanged.

### 3. `ThreadPool` Sizing and Minimum Split Threshold
- `GmpBackend` owns `std::unique_ptr<ThreadPool> pool_` (null when `karatsuba_levels == 0` or `limb_words_ < threshold`, `std::make_unique<ThreadPool>(3)` when active for level 1).
- Default minimum threshold: `kDefaultKaratsubaThreshold = 128` limbs (~8192 bits), overridable via an optional constructor parameter so unit tests can force the Karatsuba path on smaller exponents ($p = 127, 11213, 19937$).
- If `karatsuba_levels > 1` is passed in this initial version, clamp/treat as level 1 (or document level 1 as the active implementation) until recursive multi-level Karatsuba is added.

**Alternatives considered:** Passing `opts.threads` to `GmpBackend` — rejected because 3-way Karatsuba naturally has $3^d$ independent tasks, so an arbitrary thread count does not align with the decomposition.

## Risks / Trade-offs

- **FFT work inflation on large $p$:** In GMP's FFT range, 3 squarings of size $W/2$ do $\approx 1.5\times$ the CPU work of 1 squaring of size $W$, capping 1-level speedup around $2\times$ on 3 cores. → Mitigation: Default `--karatsuba-levels` to `0` so existing behavior is unchanged and users can opt in and benchmark `--karatsuba-levels 1`.
- **Thread-wakeup latency on moderate $p$:** Waking 2 worker threads takes a few microseconds per step. → Mitigation: `kDefaultKaratsubaThreshold = 128` limbs avoids threading on tiny exponents; benchmarking will tune the threshold if needed.
