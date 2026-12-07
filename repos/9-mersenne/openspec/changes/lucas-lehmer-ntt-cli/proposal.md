# Proposal

## Why

Verifying Mersenne numbers $M_p = 2^p - 1$ for exponents $p \ge 10^8$ requires roughly $10^8$ sequential squarings of $\ge 12.5\text{ MB}$ integers, which takes hours to days on a CPU. A dedicated, exact-arithmetic C++20 CLI tool using a 64-bit Number Theoretic Transform (NTT) eliminates floating-point roundoff risks while providing atomic checkpointing and hardware bit-flip detection for reliable multi-day runs.

## What Changes

- Introduce the `llv` C++20 CPU command-line tool for Lucas-Lehmer primality verification of Mersenne exponents $p \ge 10^8$ (as well as smaller exponents for testing).
- Implement an exact 64-bit Goldilocks-prime ($q = 2^{64} - 2^{32} + 1$) NTT squaring engine with Four-Step cache-blocked decomposition, multithreading, and CPU SIMD acceleration (AVX2/AVX-512), plus a portable scalar fallback.
- Add preflight exponent primality checking (deterministic 64-bit Miller-Rabin) and automatic selection of limb width $b$ and NTT dimensions $(N, R, C)$.
- Add atomic dual-slot checkpointing (`ckpt.a` / `ckpt.b`) with cryptographic/CRC integrity verification, graceful signal-triggered flushing, and periodic Gerbicz-Li error checking.

## Capabilities

### New Capabilities
- `cli-interface`: Command-line interface (`test`, `resume`, `bench`, `info`), progress/ETA reporting, `--json` output, deterministic exit codes, and `SIGINT`/`SIGTERM` graceful shutdown.
- `ntt-squaring-engine`: Exact C++20 CPU Lucas-Lehmer squaring engine using a 64-bit Goldilocks-prime Four-Step NTT, preflight exponent validation, carry propagation, and $\bmod (2^p - 1)$ folding.
- `checkpoint-integrity`: Atomic dual-slot checkpoint persistence, state serialization/deserialization, and periodic Gerbicz-Li error checking for multi-day run reliability.

### Modified Capabilities
<!-- None: greenfield repository -->

## Impact

- New C++20 codebase (CMake build, `src/` modules for `cli`, `preflight`, `engine`, `checkpoint`, and `integrity`, plus unit/integration test suite).
- External dependencies limited to standard C++20/OS primitives and minimal CLI/hashing utilities (no GPU drivers or floating-point FFT libraries required).
