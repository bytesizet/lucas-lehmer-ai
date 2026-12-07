# Design

## Context

`llv` defines an abstract `llv::engine::SquaringEngine` interface (`src/engine/squaring_engine.hpp`) used by `run_ll_loop`, `DualSlotCheckpointer`, `GerbiczLiChecker`, and `cmd_bench` in `src/cli/main.cpp`. All existing implementations (`ScalarNttBackend`, `AvxNttBackend`, `Proth448NttBackend`, `Proth832NttBackend`) operate on NTT-sized buffers and convert to/from `L` canonical base-$2^b$ `uint64_t` limbs.

On this Windows/MinGW64 environment (`g++` in MSYS2), `cmake` drives builds. See `proposal.md` for motivation and `specs/` for behavioral requirements.

## Goals / Non-Goals

**Goals:**
- Integrate GMP into the CMake build via `vcpkg` manifest mode (`vcpkg.json` declaring `gmp`), locating `gmp.h` and the `gmp` library in `CMakeLists.txt` and linking `llv_core` against it.
- Provide `scripts/build.ps1` (Windows PowerShell) and `scripts/build.sh` (bash/MSYS2/POSIX) so CMake is consistently configured with `-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake`.
- Implement `llv::engine::GmpBackend` (`src/engine/gmp_backend.hpp` / `.cpp`) conforming to `SquaringEngine`.
- Perform fast Mersenne reduction $\bmod (2^p - 1)$ using bit shifts and masking (`mpz_tdiv_q_2exp` + `mpz_tdiv_r_2exp` + `mpz_add`) rather than general division (`mpz_mod`).
- Maintain full checkpoint and Gerbicz-Li compatibility by converting between `mpz_t` and `NttParams` base-$2^b$ `uint64_t` limbs (`limb_bits <= 64`).
- Wire `--gmp` in `src/cli/main.cpp` for `test`, `resume`, and `bench`.

**Non-Goals:**
- Multi-threaded GMP execution (GMP's `mpz` arithmetic is single-threaded; `--threads` is accepted by the CLI for uniform interface compatibility but does not parallelize `mpz_mul`).
- Removing or altering existing NTT backends or checkpoint binary formats.

## Decisions

### 1. CMake GMP Acquisition via `vcpkg` & Build Scripts
- **Decision**: Add a `vcpkg.json` manifest at the repository root declaring `"dependencies": ["gmp"]`. In `CMakeLists.txt`, locate GMP using `find_path(GMP_INCLUDE_DIR NAMES gmp.h REQUIRED)` and `find_library(GMP_LIBRARY NAMES gmp libgmp REQUIRED)`, expose an `IMPORTED` library target `gmp::gmp` with `GMP_INCLUDE_DIR`, and link `llv_core` against `gmp::gmp`. Add `scripts/build.ps1` and `scripts/build.sh` that resolve `VCPKG_ROOT` (from `$env:VCPKG_ROOT` / `$VCPKG_ROOT`, or by locating `vcpkg` on `PATH` / common install paths such as `C:\vcpkg`), fail fast with an actionable message if `vcpkg.cmake` is not found, and invoke `cmake -B <build-dir> -DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake` followed by `cmake --build`.
- **Rationale**: `vcpkg` manifest mode automatically downloads, builds, and caches `gmp` for the active triplet when CMake is configured with `-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake`, while `find_path` + `find_library` works reliably across platforms and triplets (since vcpkg's `gmp` port does not ship a `gmp-config.cmake` file).
- **Alternatives considered**:
  - `ExternalProject_Add` with Autotools `./configure && make`: Rejected because `vcpkg` handles Windows/MinGW/MSVC triplet configuration, caching, and patches cleanly without requiring manual Autotools orchestration in `CMakeLists.txt`.
  - `find_package(GMP)` without `vcpkg.json`: Rejected because CMake has no built-in `FindGMP.cmake` module and vcpkg's `gmp` port does not provide a CMake config package.

### 2. Mersenne Modular Reduction in `GmpBackend`
- **Decision**: Maintain the residue $s \in [0, 2^p - 1)$ in an `mpz_t` (`s_`) alongside preallocated scratch `mpz_t` (`hi_`, `lo_`). On each `step()`:
  1. `mpz_mul(s_, s_, s_)` (GMP automatically uses `mpn_sqr` when operands alias).
  2. Subtract 2: `mpz_sub_ui(s_, s_, 2)` (if negative, add $M_p = 2^p - 1$).
  3. Fold $\bmod (2^p - 1)$ in a loop while `mpz_sizeinbase(s_, 2) > p`: split `hi_ = s_ >> p` (`mpz_tdiv_q_2exp`), `lo_ = s_ & (2^p - 1)` (`mpz_tdiv_r_2exp`), and `s_ = hi_ + lo_`.
  4. Final canonicalization: if `s_ == 2^p - 1` (all `p` bits set, i.e., `mpz_cmp(s_, mp_) >= 0`), subtract `mp_` so $0 \equiv 2^p - 1 \pmod{2^p - 1}$ is canonically represented as `0`.
- **Rationale**: Shift-and-add folding is $O(p)$ bit operations instead of $O(p \log p)$ division, and canonicalizing $2^p - 1 \to 0$ guarantees `is_zero()`, `get_limbs()`, and hashes match the NTT backends.
- **Alternatives considered**:
  - `mpz_mod(s_, s_, mp_)`: Much slower than shift-and-add for Mersenne moduli.

### 3. Canonical Limb Conversion (`set_limbs` / `get_limbs`)
- **Decision**: Convert between `mpz_t` and `std::vector<uint64_t>` of length `params_.L` where each limb holds `params_.limb_bits` bits (`1 <= limb_bits <= 64`, though Goldilocks uses `<= 18` and Proth uses `<= 411`). Note: `preflight::validate_and_size` with `Goldilocks` always produces `limb_bits <= 18`, which fits in `uint64_t`. To support any `NttParams` with `limb_bits <= 64` cleanly, `set_limbs` shifts/adds each `uint64_t` limb at bit offset `i * limb_bits`, and `get_limbs` extracts `limb_bits` bits per limb using `mpz_tdiv_r_2exp` + `mpz_tdiv_q_2exp` on a temporary `mpz_t`.
- **Rationale**: Reusing `NttParams` from `preflight::validate_and_size(p)` keeps `DualSlotCheckpointer`, `GerbiczLiChecker`, and `residue_hash64`/`residue_hash256` working without any format changes.

### 4. CLI Integration (`--gmp`)
- **Decision**: Add `bool gmp = false;` to `CliOptions` in `src/cli/main.cpp`. When `--gmp` is passed:
  - `make_engine(params, opts)` returns `std::make_unique<llv::engine::GmpBackend>(params)`.
  - `cmd_bench` reports `"field":"gmp"` in JSON and `" (gmp)"` in text mode, with `field_muls = 0`, `field_adds = 0`, `u64_muls = 0` (since GMP does not perform NTT field operations).
  - `print_usage()` documents `--gmp`.

## Risks / Trade-offs

- **[Risk] `vcpkg` toolchain not passed to CMake** → If CMake is invoked without `-DCMAKE_TOOLCHAIN_FILE=.../vcpkg.cmake` and GMP is not otherwise on system search paths, `find_path`/`find_library` will fail at configure time. Mitigation: Document the `CMAKE_TOOLCHAIN_FILE` configure command and emit a clear `REQUIRED` / `message(FATAL_ERROR ...)` hint in `CMakeLists.txt`.
- **[Risk] First-time `vcpkg` build of `gmp`** → `vcpkg` downloads and builds GMP on initial configure. Mitigation: `vcpkg` caches the built package in its binary/installed cache so subsequent configures and builds are fast.
