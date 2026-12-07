# Proposal

## Why

All current `SquaringEngine` backends in `llv` (`ScalarNttBackend`, `AvxNttBackend`, `Proth448NttBackend`, `Proth832NttBackend`) use custom Number Theoretic Transform (NTT) arithmetic. Adding an independent, battle-tested GNU Multiple Precision Arithmetic Library (GMP) backend provides an authoritative reference implementation for cross-checking residues, benchmarking against GMP's FFT/Toom-Cook squaring, and running Lucas-Lehmer tests without custom NTT constraints.

## What Changes

- **CMake & vcpkg GMP Integration**: Add a `vcpkg.json` manifest declaring `gmp`, configure `CMakeLists.txt` to locate `gmp.h` and the `gmp` library and link `llv_core` against it, and add build scripts (`scripts/build.ps1`, `scripts/build.sh`) that automatically pass the `vcpkg` CMake toolchain file (`VCPKG_ROOT`).
- **GMP Squaring Backend (`GmpBackend`)**: Implement `llv::engine::GmpBackend` conforming to `llv::engine::SquaringEngine`, performing exact Lucas-Lehmer iterations $s \leftarrow (s^2 - 2) \bmod (2^p - 1)$ using GMP (`mpz_t` squaring + Mersenne shift-and-add reduction) and converting between canonical `NttParams` base-$2^b$ limbs and GMP integers so `get_limbs()`, `set_limbs()`, `residue_hash64()`, `residue_hash256()`, checkpoints, and Gerbicz-Li checks remain 100% compatible with the NTT backends.
- **CLI `--gmp` Flag**: Add `--gmp` to `llv` (`test`, `resume`, `bench`) to select `GmpBackend` instead of the NTT backends, and update `llv bench` text/JSON reporting for GMP runs.
- **Unit & Integration Tests**: Add `test_gmp_ll` verifying GMP primality/composite results and exact canonical residue hash equivalence against the NTT backends, plus CLI integration coverage for `--gmp`.

## Capabilities

### New Capabilities
- `gmp-squaring-engine`: Arbitrary-precision GMP-backed `SquaringEngine` implementation for exact Lucas-Lehmer squaring, Mersenne modular reduction, and canonical limb/hash interoperability.

### Modified Capabilities
- `cli-interface`: Add `--gmp` flag to select the GMP squaring backend in `llv test`, `llv resume`, and `llv bench`, including bench output formatting.

## Impact

- **Build System**: New `vcpkg.json` manifest at the repository root, `scripts/build.ps1` / `scripts/build.sh` helper scripts for configuring and building with `vcpkg`, and `CMakeLists.txt` updates to find and link `gmp`.
- **Engine**: New files `src/engine/gmp_backend.hpp` and `src/engine/gmp_backend.cpp`.
- **CLI**: `src/cli/main.cpp` updated for `--gmp` option parsing, `make_engine()`, and `cmd_bench()` output.
- **Tests**: New `tests/test_gmp_ll.cpp` and updates to `tests/test_cli_integration.cpp` / `CMakeLists.txt`.
