# Tasks

## 1. Parameterized Proth Field & Proth832 Arithmetic

- [ ] 1.1 Create `src/engine/proth_field.hpp` defining `ProthField<uint64_t K, uint32_t N_POW, uint64_t PRIMITIVE_ROOT>` (sparse CIOS `mont_mul`, `add`, `sub`, `pow`, `inv`, `root_of_unity`, `to_mont`, `from_mont`, `alignas(64) Element`) and refactor `src/engine/proth448.hpp` to alias `ProthField<25ULL, 448U, 3ULL>`, verifying existing `test_proth448` passes.
- [ ] 1.2 Define `Proth832` (`q = 123 * 2^832 + 1`, 14 `uint64_t` words, `b <= 411`) in `src/engine/proth832.hpp` (or `proth_field.hpp`), add `tests/test_proth832.cpp` to `CMakeLists.txt` verifying Proth primality ($g^{(q-1)/2} \equiv -1 \pmod q$), primitive root order, CIOS Montgomery identities, and $2^{20}$-th roots of unity, and verify `test_proth832` passes.

## 2. Templated Proth NTT Backend

- [ ] 2.1 Refactor `src/engine/proth448_ntt_backend.hpp` / `.cpp` into a parameterized `ProthNttBackend<Field>` (in `src/engine/proth_ntt_backend.hpp` and `src/engine/proth_ntt_backend.cpp` with explicit instantiations for `Proth448` and `Proth832`, generalizing multi-word limb helpers to `LimbWords = (Field::MAX_LIMB_BITS + 63) / 64`), keeping `Proth448NttBackend` as an alias and verifying `test_proth448_ll` passes.
- [ ] 2.2 Add `Proth832NttBackend` alias/instantiation and `tests/test_proth832_ll.cpp` to `CMakeLists.txt` testing known Mersenne primes ($p = 3, 5, 7, 127, 11213, 19937$) and composites ($p = 11, 23, 29$) against `goldilocks` and `proth448` for identical `is_zero()` and residue hashes, and verify `test_proth832_ll` passes.

## 3. Preflight Sizing & CLI Support

- [ ] 3.1 Add `FieldType::Proth832` to `src/preflight/preflight.hpp` and generalize `proth448_conv_fits` in `src/preflight/preflight.cpp` to `proth_conv_fits<Words>` for `Proth448` (`b <= 216`) and `Proth832` (`b <= 411`, selecting $N = 2^{19}$ `512x1024` at $p = 100{,}000{,}007$); update `tests/test_preflight.cpp` and verify `test_preflight` passes.
- [ ] 3.2 Extend `--field <goldilocks|proth448|proth832>` parsing, help text, and backend selection in `src/cli/main.cpp`; update `tests/test_cli_integration.cpp` to cover `proth832` on `test` and `bench` and verify `test_cli_integration` passes.

## 4. End-to-End Verification & Benchmark Check

- [ ] 4.1 Build all targets and run `ctest --output-on-failure` to verify the full test suite passes with zero regressions.
- [ ] 4.2 Run `llv bench 100000007 --field proth832` alongside `--field proth448` to verify `512x1024` sizing and observe 100M throughput.
