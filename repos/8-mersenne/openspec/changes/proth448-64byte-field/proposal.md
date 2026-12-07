# Proposal

## Why

At $p = 100{,}000{,}007$, the current 64-bit Goldilocks NTT backend ($q = 2^{64} - 2^{32} + 1$) caps limb width at $b = 18$ bits, forcing a $4096 \times 4096$ ($N = 2^{24}$, $128\text{ MB}$ per buffer) matrix. Supporting an alternative 64-byte ($512$-bit aligned) field using the Proth prime $q = 25 \cdot 2^{448} + 1$ raises $b$ up to $216$ bits, shrinking the matrix to $1024 \times 1024$ ($N = 2^{20}$, $64\text{ MB}$ per buffer) so we can benchmark and verify smaller-matrix execution.

## What Changes

- Add an opt-in 64-byte (`alignas(64) uint64_t[8]`) finite-field arithmetic module for the Proth prime $q = 25 \cdot 2^{448} + 1$ using CIOS Montgomery multiplication ($R = 2^{512}$).
- Extend preflight parameter sizing (`validate_and_size`) to support selecting the `proth448` field ($b \le 216$, $N = 2^{20} = 1024 \times 1024$ for $p = 100{,}000{,}007$) while keeping 64-bit `goldilocks` as the default.
- Add a multi-threaded `Proth448NttBackend` implementing `SquaringEngine` with four-step `1024 x 1024` NTT, zero-conversion Montgomery twiddle scaling, multi-word carry propagation, Mersenne folding, and `-2` subtraction.
- Add `--field <goldilocks|proth448>` CLI option to `llv test` and `llv bench` (default: `goldilocks`).

## Capabilities

### New Capabilities

<!-- None; this extends the existing NTT engine and CLI with an alternative field mode. -->

### Modified Capabilities

- `ntt-squaring-engine`: Support optional 64-byte Proth448 field parameter sizing ($q = 25 \cdot 2^{448} + 1$, $b \le 216$) and exact Lucas-Lehmer squaring producing identical residues to the 64-bit Goldilocks backend.
- `cli-interface`: Add `--field <goldilocks|proth448>` option to select the NTT field backend in `test` and `bench`.

## Impact

- `src/preflight/preflight.hpp`, `src/preflight/preflight.cpp`: Field enum/parameter sizing for `proth448` (`b <= 216`, 453-bit overflow bound).
- `src/engine/`: New `proth448.hpp`, `proth448_ntt_backend.hpp/.cpp`, and templated/64-byte `transpose_blocked` overload in `transpose.hpp`.
- `src/cli/main.cpp`: `--field` flag parsing, `make_engine` dispatch, and benchmark/test output.
- `CMakeLists.txt`, `tests/`: Unit and consistency tests comparing `proth448` against `goldilocks` on known Mersenne primes and composites.
