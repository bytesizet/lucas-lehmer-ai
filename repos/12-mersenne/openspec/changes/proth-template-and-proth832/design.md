# Design

## Context

See `proposal.md` for motivation. Currently, `src/engine/proth448.hpp` and `src/engine/proth448_ntt_backend.{hpp,cpp}` hardcode $q = 25 \cdot 2^{448} + 1$ (`8` `uint64_t` words, `Limb256` 4-word carry limbs, `b <= 216`). Adding `proth832` ($q = 123 \cdot 2^{832} + 1$, 839 bits, `14` `uint64_t` words, `b <= 411`) by copy-pasting would duplicate ~800 lines of Montgomery arithmetic, 4-step NTT, and multi-word carry/fold/sub2 logic.

## Goals / Non-Goals

**Goals:**
- Parameterize sparse Proth finite-field arithmetic and the 4-step NTT backend as C++20 templates over `(K, N_POW, PRIMITIVE_ROOT)`.
- Keep `proth448` behavior, ABI/layout (`64` bytes, `alignas(64)`), and performance identical to the existing implementation.
- Add `proth832` ($q = 123 \cdot 2^{832} + 1$) with verified primality/primitive root, preflight sizing ($N = 2^{19}$ at $p = 100{,}000{,}007$), and `--field proth832` CLI support.

**Non-Goals:**
- AVX-512 / SIMD vectorization of multi-word CIOS Montgomery multiplication (scalar `uint128_t` CIOS per element, parallelized across threads via `ThreadPool`).
- Adding `proth1013` ($165 \cdot 2^{1013} + 1$) to CLI/preflight in this change (the template will support it, but only `proth448` and `proth832` are exposed).

## Decisions

### 1. Parameterized `ProthField<uint64_t K, uint32_t N_POW, uint64_t PRIMITIVE_ROOT>`
- **Choice**: Define `ProthField<K, N_POW, PRIMITIVE_ROOT>` in `src/engine/proth_field.hpp` with:
  - `TOP_WORD_IDX = N_POW / 64`, `TOP_BIT_SHIFT = N_POW % 64`, `WORDS = TOP_WORD_IDX + 1`, `TOP_K = K << TOP_BIT_SHIFT`.
  - `static_assert(K <= (UINT64_MAX >> TOP_BIT_SHIFT))` so `Q` always has `w[0] = 1`, `w[1..WORDS-2] = 0`, `w[WORDS-1] = TOP_K`, and CIOS reduction remains a single multiply by `TOP_K` per outer iteration.
  - Keep `src/engine/proth448.hpp` as a thin alias/re-export of `ProthField<25ULL, 448U, 3ULL>` (with `using Field448 = Proth448::Element`) so existing tests and callers remain compatible.
- **Alternative**: Separate `proth832.hpp` + `proth832_ntt_backend.cpp` files. Rejected because all arithmetic, NTT, and carry/fold logic is identical modulo `WORDS` and `TOP_K`.

### 2. Element Alignment (`alignas(64)`)
- **Choice**: Keep `struct alignas(64) Element { uint64_t w[WORDS]; }` on `ProthField::Element`.
  - For `Proth448` (`WORDS = 8`): `sizeof = 64` bytes (1 cache line, 0 padding).
  - For `Proth832` (`WORDS = 14`): `sizeof = 128` bytes (2 cache lines, 16 bytes padding).
- **Alternative**: Packed `112` bytes (`alignas(8)`). Rejected because `112`-byte elements straddle 64-byte cache-line boundaries on 6 out of 7 array accesses during NTT butterflies and transposes, whereas `128` bytes aligns every element to cache-line boundaries and keeps `N = 2^19` buffer size at `64 MB` (matching `proth448` at `N = 2^20`).

### 3. Templated `ProthNttBackend<Field>` with Explicit Instantiations
- **Choice**: Implement `ProthNttBackend<Field>` in `src/engine/proth_ntt_backend.hpp` (and `src/engine/proth_ntt_backend.tpp` or `.cpp` with explicit template instantiations for `Proth448` and `Proth832`), generalizing `Limb256` (`4` words) to `LimbWords = (Field::MAX_LIMB_BITS + 63) / 64` (`4` words for `Proth448`, `7` words for `Proth832`).
- **Alternative**: Header-only backend included in `main.cpp` and every test. Explicit instantiation in `llv_core` keeps compile times fast and `proth448_ntt_backend.hpp` clean as an alias `using Proth448NttBackend = ProthNttBackend<proth448::Field>;`.

### 4. Generalized Preflight Convolution Bound
- **Choice**: Replace `proth448_conv_fits` in `src/preflight/preflight.cpp` with a templated `proth_conv_fits<size_t Words>(L, b, q_words)` computing $L \cdot (2^b - 1)^2 < q$ in `Words`-word arithmetic, shared by both `FieldType::Proth448` (`Words = 8`, `max_b = 216`) and `FieldType::Proth832` (`Words = 14`, `max_b = 411`).

## Risks / Trade-offs

- **Primality & primitive root of $q = 123 \cdot 2^{832} + 1$** → Mitigation: Verify $g^{(q-1)/2} \equiv -1 \pmod q$ (Proth's theorem) and $g^{(q-1)/3} \not\equiv 1$, $g^{(q-1)/41} \not\equiv 1 \pmod q$ (since $123 = 3 \times 41$) in a `constexpr` or unit test in `test_proth832` before relying on NTT roots.
- **Compile-time `constexpr` `R2_MOD_Q` step count** → Mitigation: `compute_r2_mod_q()` doubles `WORDS * 64` times (`896` iterations for `Proth832`); if any compiler hits `constexpr` step limits, `compute_r2_mod_q` can use squaring or standard `constexpr` loop (896 additions is well under GCC/Clang/MSVC default limits).
