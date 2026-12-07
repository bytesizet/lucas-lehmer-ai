# Tasks

## 1. 64-Byte Proth448 Field Arithmetic

- [ ] 1.1 Create `src/engine/proth448.hpp` defining `alignas(64) struct Field448 { uint64_t w[8]; }`, constants for $q = 25 \cdot 2^{448} + 1$, `add`, `sub`, CIOS Montgomery `mont_mul` ($R = 2^{512}$), `pow`, `inv`, and `root_of_unity`, and verify `sizeof(Field448) == 64` and `alignof(Field448) == 64` via `static_assert`.
- [ ] 1.2 Add `tests/test_proth448.cpp` and register it in `CMakeLists.txt` to verify $q$ primality (Proth's theorem), `add`/`sub`/`mont_mul` identities, `R` and `R^2 mod q` round-trips, and primitive $2^{20}$-th / $2^{24}$-th roots of unity; verify `ctest -R test_proth448` passes.

## 2. Preflight Sizing & Templated Transpose

- [ ] 2.1 Add `FieldType { Goldilocks, Proth448 }` to `src/preflight/preflight.hpp` and extend `validate_and_size(uint64_t p, FieldType field = FieldType::Goldilocks)` in `src/preflight/preflight.cpp` to size $b \le 216$ against $q = 25 \cdot 2^{448} + 1$ using multi-word overflow checking; verify `test_preflight` confirms $p = 100{,}000{,}007$ with `FieldType::Proth448` selects $N = 2^{20}$ ($1024 \times 1024$) and $b = 216$.
- [ ] 2.2 Generalize `transpose_blocked` in `src/engine/transpose.hpp` as `template <typename T> void transpose_blocked(...)` so both `uint64_t` and `Field448` share the same 16x16 blocked parallel transpose; verify `ctest -R test_transpose` passes.

## 3. Proth448 NTT Squaring Backend

- [ ] 3.1 Implement `Proth448NttBackend` (`src/engine/proth448_ntt_backend.hpp` and `src/engine/proth448_ntt_backend.cpp`, registered in `CMakeLists.txt`) implementing `SquaringEngine` with four-step `R x C` NTT, pre-scaled Montgomery twiddles ($R \bmod q$, $N^{-1} R^2 \bmod q$), multi-word base-$2^b$ carry propagation, Mersenne folding, `-2` borrow subtraction, and `uint64_t` limb packing at `set_limbs`/`get_limbs`/`residue_hash*`.
- [ ] 3.2 Add `tests/test_proth448_ll.cpp` (registered in `CMakeLists.txt`) verifying `Proth448NttBackend` against `ScalarNttBackend` / `AvxNttBackend` on known Mersenne primes ($p = 3, 5, 7, 127, 11213, 19937$), composites ($p = 11, 23, 29$), and multi-threaded consistency (`--threads 1` vs `4`); verify `ctest -R test_proth448_ll` passes.

## 4. CLI Integration & End-to-End Verification

- [ ] 4.1 Add `--field <goldilocks|proth448>` option parsing to `src/cli/main.cpp` for `test` and `bench`, dispatch `Proth448NttBackend` in `make_engine`, and reject invalid `--field` values with exit code `2`.
- [ ] 4.2 Extend `tests/test_cli_integration.cpp` to test `llv bench 100000007 --field proth448 --iterations 1 --json` (verifying `N = 1048576`, `R = 1024`, `C = 1024`), `llv test 127 --field proth448` (exit code `0`), and `llv bench --field invalid` (exit code `2`), then run the full `ctest` suite.
