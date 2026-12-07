# Tasks

## 1. Project Setup & Preflight

- [ ] 1.1 Initialize CMake C++20 project structure (`CMakeLists.txt`, `src/cli`, `src/preflight`, `src/engine`, `src/checkpoint`, `src/integrity`, `tests/`) and verify `cmake -B build` configures cleanly
- [ ] 1.2 Implement deterministic 64-bit Miller-Rabin primality check and $p > 2$ validation in `src/preflight`, verified by unit tests covering primes, composites, and Carmichael numbers
- [ ] 1.3 Implement NTT parameter sizing (`limb_bits`, `L`, `N`, `R`, `C`) enforcing $L \cdot (2^b - 1)^2 < q$ for Goldilocks prime $q = 2^{64} - 2^{32} + 1$, verified by unit tests for small exponents and $p = 100{,}000{,}007$

## 2. Goldilocks NTT & Scalar Squaring Engine

- [ ] 2.1 Implement Goldilocks modular arithmetic (`add`, `sub`, `mul` via 128-bit product reduction, `pow`, `inv`) and verify against naive `__uint128_t` modular arithmetic in unit tests
- [ ] 2.2 Implement `SquaringEngine` interface and `ScalarNttBackend` (radix-2 DIT/DIF NTT, linear convolution, base-$2^b$ carry propagation, $\bmod (2^p - 1)$ fold, and `-2` borrow wrap)
- [ ] 2.3 Verify `ScalarNttBackend` by running full Lucas-Lehmer tests on known Mersenne primes ($p = 3, 5, 7, 13, 127, 11213, 19937$) and composites ($p = 11, 23, 29$)

## 3. Four-Step Cache-Blocked & Multi-Threaded SIMD Engine

- [ ] 3.1 Implement persistent `std::jthread` worker pool and cache-blocked ($16 \times 16$ tile) matrix transpose, verified by transpose round-trip tests on $4096 \times 4096$ buffers
- [ ] 3.2 Implement `AvxNttBackend` using Four-Step ($R \times C$) decomposition with fused pointwise squaring and AVX2/AVX-512 butterfly vectorization (with scalar fallback when AVX2 is unavailable)
- [ ] 3.3 Verify `AvxNttBackend` produces bit-for-bit identical intermediate states and final residue hashes to `ScalarNttBackend` across `--threads 1` and `--threads 8`

## 4. Checkpoint & Gerbicz-Li Integrity

- [ ] 4.1 Implement canonical residue serialization and atomic dual-slot checkpointing (`<p>.ckpt.a` / `<p>.ckpt.b` via temp file, flush/fsync, atomic rename, header + checksum), verified by crash-simulation and corrupt-header rejection tests
- [ ] 4.2 Implement periodic Gerbicz-Li error checking and rollback to last verified checkpoint, verified by an injected bit-flip test that triggers detection and recovery

## 5. CLI Interface & End-to-End Integration

- [ ] 5.1 Implement `llv` CLI subcommands (`test`, `resume`, `bench`, `info`), flags (`--threads`, `--checkpoint-dir`, `--checkpoint-interval`, `--json`), progress/ETA reporting, and deterministic exit codes (`0`, `1`, `2`)
- [ ] 5.2 Implement `SIGINT`/`SIGTERM` handler to complete the active iteration, flush a checkpoint, and exit with code `2`, verified by an integration test interrupting and resuming a run
- [ ] 5.3 Run end-to-end CLI verification (`llv test`, `llv bench 100000007`, `llv info`, `llv test --json`) and confirm all unit and integration tests pass via `ctest --test-dir build --output-on-failure`
