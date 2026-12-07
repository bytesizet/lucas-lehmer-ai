# Design

## Context

This is a greenfield C++20 CPU CLI project (`llv`) targeting Lucas-Lehmer primality verification of Mersenne numbers $M_p = 2^p - 1$ for $p \ge 10^8$. See [proposal.md](proposal.md) for motivation and [specs/](specs/) for behavioral contracts.

At $p = 100\text{M}+$, each operand is $\ge 12.5\text{ MB}$ and the test requires $p - 2 \approx 10^8$ sequential squarings, spanning hours to days on CPU.

## Goals / Non-Goals

**Goals:**
- Exact integer squaring modulo $M_p$ with zero floating-point roundoff risk.
- High CPU cache efficiency and multi-core SIMD scaling for 128 MB+ working sets.
- Crash-safe checkpointing and silent hardware-fault detection for multi-day runs.
- Clean separation between CLI, preflight, squaring engine, checkpointing, and integrity verification.

**Non-Goals:**
- GPU backends (CUDA/Vulkan/OpenCL) in the initial scope (though the `SquaringEngine` interface allows adding them later).
- Floating-point IBDWT FFTs.
- Distributed network coordination or GIMPS PrimeNet client integration.

## Decisions

### 1. Single 64-bit Goldilocks Prime NTT vs. Floating-Point IBDWT or Multi-Prime CRT
- **Decision:** Use a single 64-bit Goldilocks prime $q = 2^{64} - 2^{32} + 1$ with zero-padded linear convolution.
- **Rationale:**
  - $q - 1 = 2^{32}(2^{32} - 1)$ supports power-of-two NTTs up to $2^{32}$.
  - Fast division-free modular reduction via $2^{64} \equiv 2^{32} - 1 \pmod q$ and $2^{96} \equiv -1 \pmod q$.
  - With limb width $b = 18$ bits and $p = 100\text{M}$, $L = 5{,}555{,}556$ limbs and $N = 2^{24}$ (`128 MB` `uint64_t` buffer). Max convolution sum is $L \cdot (2^{18} - 1)^2 \approx 2^{58.4} < q$, avoiding CRT reconstruction overhead.
- **Alternatives Considered:**
  - *Floating-point IBDWT:* Half the transform length ($N = 2^{23}$), but introduces roundoff error risk requiring runtime error bounds and precision-step retries.
  - *2-prime 64-bit CRT:* Doubles transform and reconstruction work; unnecessary until $p \gg 200\text{M}$ where $b$ would otherwise shrink too far.

### 2. Four-Step (Bailey) Cache-Blocked NTT vs. Standard Cooley-Tukey
- **Decision:** Factor $N = R \times C$ (e.g., $4096 \times 4096$ for $N = 2^{24}$) using a Four-Step NTT.
- **Rationale:** A 128 MB buffer exceeds L2/L3 caches. Decomposing into $4096$-point sub-NTTs ($32\text{ KB}$ each) keeps every sub-transform inside L1/L2 cache per core, with parallel row/column batches and a cache-blocked ($16 \times 16$ tile) matrix transpose between steps. Pointwise squaring is fused into the innermost row pass.
- **Alternatives Considered:** Standard iterative Cooley-Tukey; rejected due to severe L3/TLB thrashing on outer butterfly stages.

### 3. Engine Abstraction & SIMD Strategy
- **Decision:** Define a `SquaringEngine` interface with `ScalarNttBackend` (portable C++20 reference) and `AvxNttBackend` (AVX2 / AVX-512 intrinsics + `std::jthread` pool).
- **Rationale:** Allows validating the SIMD Four-Step backend bit-for-bit against the simple scalar backend on small known Mersenne primes ($p = 3 \dots 19937$).

### 4. Canonical Residue Checkpointing & Gerbicz-Li Integrity
- **Decision:** Serialize only the $L$ canonical base-$2^b$ limbs ($\sim 12.5\text{ MB}$) rather than the 128 MB NTT buffer, rotating atomically between `<p>.ckpt.a` and `<p>.ckpt.b`. Pair with periodic Gerbicz-Li checks every 20k–50k iterations.
- **Rationale:** Cuts disk I/O by $10\times$ and guarantees crash-safe recovery and silent bit-flip detection.

## Risks / Trade-offs

- **2x memory footprint from zero-padding** → Mitigated by Four-Step cache blocking so working sets stay in L1/L2 during sub-NTTs and by checkpointing only canonical limbs.
- **Limb width reduction for $p > 200\text{M}$** → Preflight dynamically lowers $b$ (e.g., to 16–17 bits) or rejects unsupported $p$ cleanly if $N$ would exceed available RAM.
- **Multi-day hardware bit-flips** → Mitigated by periodic Gerbicz-Li verification and rollback to the last verified checkpoint.
