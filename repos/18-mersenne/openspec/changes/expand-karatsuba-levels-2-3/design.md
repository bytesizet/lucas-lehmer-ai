# Design

## Context

`GmpBackend` (`src/engine/gmp_backend.hpp`, `src/engine/gmp_backend.cpp`) currently implements 1-level 3-way Karatsuba squaring using `ThreadPool(3)` when `karatsuba_levels_ >= 1` and `limb_words_ >= min_threshold`. See `proposal.md` for motivation and scope.

## Goals / Non-Goals

**Goals:**
- Support recursive Karatsuba squaring at effective depths $d_{\text{eff}} \in \{0, 1, 2, 3\}$ ($1, 3, 9, 27$ leaf squarings) in `GmpBackend`.
- Pre-compute the Karatsuba node tree and pre-allocate all `sum_buf` / `p1` scratch buffers in `GmpBackend::GmpBackend(...)` so `step()` performs zero heap allocations.
- Size `ThreadPool` to `std::min<size_t>(num_leaves, hw_concurrency)` so 9-leaf and 27-leaf decompositions saturate available cores without oversubscribing threads.
- Fall back gracefully to the highest depth $d_{\text{eff}} \le \min(\text{karatsuba\_levels\_}, 3)$ whose smallest sub-block meets `min_threshold = std::max<size_t>(2, karatsuba_threshold_)`.

**Non-Goals:**
- Supporting `karatsuba_levels > 3` (clamped to `3`).
- Parallelizing the $O(W)$ top-down sum preparation, bottom-up recombination, or Mersenne modular fold.
- Changing `ThreadPool` API or NTT backends.

## Decisions

### 1. Static Pre-Built Karatsuba Tree in `GmpBackend`
Instead of dynamically recursing with heap allocations per `step()`, `GmpBackend` pre-builds a flat tree of internal nodes in its constructor for the computed effective depth $d_{\text{eff}} \in \{1, 2, 3\}$:
- Level 0 (root): 1 internal node (index 0), operating on `s_` ($W$ limbs) -> `prod_` ($2W$ limbs).
- Level 1: 3 nodes (for $d_{\text{eff}} \ge 2$).
- Level 2: 9 nodes (for $d_{\text{eff}} = 3$).
Total internal nodes: $1$ ($d=1$), $4$ ($d=2$), or $13$ ($d=3$).
Total leaf tasks: $3^{d_{\text{eff}}}$ ($3$, $9$, or $27$).

Each internal node stores:
- `in_ptr` / `in_len` ($n$ limbs), `out_ptr` ($2n$ limbs)
- `m = n / 2`, `h = n - m`
- Pre-allocated `sum_buf` ($h + 1$ limbs) and `p1` ($2(h + 1)$ limbs)
- Child 0 (`in_ptr`, $m$, `out_ptr`) and Child 1 (`in_ptr + m`, $h$, `out_ptr + 2m`) write directly into `out_ptr` (zero-copy).
- Child 2 (`sum_buf.data()`, $h + 1$, `p1.data()`) writes into the parent's `p1` buffer.

**Why over dynamic recursion with per-call buffers:** Pre-building the tree in the constructor guarantees zero heap allocations in the hot `step()` loop and makes `parallel_for(num_leaves, ...)` a single flat dispatch over all $3^{d_{\text{eff}}}$ leaves.

### 2. Three-Phase `step()` Execution
When `d_eff >= 1`:
1. **Top-down sum preparation (sequential, $O(W)$):** In level order ($0 \to d_{\text{eff}} - 1$), each internal node computes `sum_buf = A + C` via `mpn_add`.
2. **Parallel leaf squaring (`ThreadPool::parallel_for`):** Dispatch all $3^{d_{\text{eff}}}$ leaf tasks, each executing `mpn_sqr(leaf.out_ptr, leaf.in_ptr, leaf.in_len)` into disjoint output buffers.
3. **Bottom-up recombination (sequential, $O(W)$):** In reverse level order ($d_{\text{eff}} - 1 \to 0$), each internal node subtracts $P_0$ (`out_ptr[0..2m-1]`) and $P_2$ (`out_ptr[2m..2n-1]`) from `p1` in-place, then adds `p1` into `out_ptr[m..2n-1]`.

### 3. Effective Depth Selection and `ThreadPool` Sizing
- Clamp requested depth: `const size_t max_depth = std::min<size_t>(karatsuba_levels_, 3);`
- Starting from `d_eff = 0`, increment `d_eff` up to `max_depth` while the smallest block size at the next split level (specifically `min_block_len >= min_threshold`, where `min_block_len` halves via `min_block_len / 2` at each level) satisfies `min_block_len >= min_threshold` (with `min_threshold = std::max<size_t>(2, karatsuba_threshold_)`).
  - Equivalently, at `d = 1`: `W >= min_threshold`; at `d = 2`: `W / 2 >= min_threshold`; at `d = 3`: `(W / 2) / 2 >= min_threshold`.
- Size `ThreadPool`: `hw = std::max<size_t>(1, std::thread::hardware_concurrency())`, `pool_threads = std::min(num_leaves, hw)`.

**Alternatives considered:** Spawning `num_leaves` threads unconditionally (27 threads for level 3) — rejected because on typical 4–16 core CPUs, 27 threads causes unnecessary context switching and memory overhead; `parallel_for` already partitions 27 tasks evenly across `pool_threads` workers.

## Risks / Trade-offs

- **Superlinear work growth at higher levels:** 2-level Karatsuba performs $9$ squarings of size $W/4$ ($\approx 2.25\times$ work in GMP's FFT range), and 3-level performs $27$ squarings of size $W/8$ ($\approx 3.375\times$ work), plus $O(W)$ sequential sum/recombination overhead. → Mitigation: Levels 2 and 3 are opt-in via `--karatsuba-levels 2|3` (default remains `0`), and `kDefaultKaratsubaThreshold = 128` prevents multi-level splitting on small exponents.
