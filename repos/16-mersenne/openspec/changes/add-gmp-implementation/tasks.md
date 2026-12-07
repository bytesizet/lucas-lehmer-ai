# Tasks

## 1. CMake GMP Build Integration

- [x] 1.1 Add `vcpkg.json` at the repository root declaring `gmp` as a dependency, and update `CMakeLists.txt` to locate `gmp.h` and `gmp` (`find_path` / `find_library`), expose an imported `gmp::gmp` target, and link `llv_core` against `gmp::gmp`; verify CMake configure succeeds when passed the vcpkg toolchain file.
- [x] 1.2 Add `scripts/build.ps1` and `scripts/build.sh` to resolve `VCPKG_ROOT` (or `vcpkg` on `PATH` / standard locations), configure CMake with `-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake`, and build the project; verify running `scripts/build.ps1` configures and builds `llv` cleanly with GMP linked.

## 2. GMP Squaring Engine Backend

- [x] 2.1 Implement `llv::engine::GmpBackend` in `src/engine/gmp_backend.hpp` and `src/engine/gmp_backend.cpp` conforming to `llv::engine::SquaringEngine` (`set_initial_four`, `set_limbs`, `get_limbs`, `step` with Mersenne shift-and-add folding mod $2^p - 1$ and canonical $2^p - 1 \to 0$ reduction, `is_zero`, `residue_hash64`, `residue_hash256`), and add `src/engine/gmp_backend.cpp` to `llv_core` in `CMakeLists.txt`.
- [x] 2.2 Add `tests/test_gmp_ll.cpp` (registered in `CMakeLists.txt`) testing known Mersenne primes ($p = 3, 5, 7, 127, 11213, 19937$), composites ($p = 11, 23, 29$), `set_limbs`/`get_limbs` round-trip, and exact 64-bit and 256-bit residue hash equivalence against `ScalarNttBackend`; verify `ctest --test-dir build -R test_gmp_ll --output-on-failure` passes.

## 3. CLI `--gmp` Support

- [x] 3.1 Update `src/cli/main.cpp` to parse `--gmp` in `CliOptions`, update `print_usage()`, return `GmpBackend` from `make_engine()` when `--gmp` is set, and report `"field":"gmp"` (JSON) / `" (gmp)"` (text) with zero NTT op counts in `cmd_bench()`; verify `llv --help` and `llv test 127 --gmp --json` succeed with exit code `0`.
- [x] 3.2 Extend `tests/test_cli_integration.cpp` with tests for `llv test 127 --gmp`, `llv test 11 --gmp` (exit code `1`), `llv bench 127 --gmp --json`, and `llv resume` with `--gmp`; verify `ctest --test-dir build -R test_cli_integration --output-on-failure` passes.

## 4. Full Verification

- [x] 4.1 Run the full test suite (`ctest --test-dir build --output-on-failure`) and `llv test 19937 --gmp --json` vs `llv test 19937 --json`, confirming all tests pass and both produce identical `residue_hash64` and `residue_hash256`.
