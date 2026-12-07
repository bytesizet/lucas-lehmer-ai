# Proposal

## Why

At $p = 100{,}000{,}007$, the 453-bit `proth448` field ($q = 25 \cdot 2^{448} + 1$, $b = 214$) requires a $1024 \times 1024$ ($N = 2^{20}$) NTT, whereas a larger Proth prime $q = 123 \cdot 2^{832} + 1$ (`proth832`, 839 bits) raises the limb width to $b \approx 410$ bits and shrinks the NTT to $512 \times 1024$ ($N = 2^{19}$)—halving transposes and carry limbs. Templating the Proth finite-field arithmetic and NTT backend by $(k, n)$ lets us add `proth832` cleanly without duplicating the 448-bit implementation and makes future Proth primes (such as $165 \cdot 2^{1013} + 1$) trivial to benchmark.

## What Changes

- Refactor the concrete `Proth448` field arithmetic and `Proth448NttBackend` into a parameterized C++20 Proth template (`ProthField<K, N>` / `ProthNttBackend<Field>`) supporting arbitrary sparse Proth primes $q = k \cdot 2^n + 1$ where $k \cdot 2^{n \bmod 64} < 2^{64}$ (preserving `Proth448` as an alias/instantiation).
- Add `proth832` ($q = 123 \cdot 2^{832} + 1$, 14 `uint64_t` words) field definition, primality/primitive-root verification, and `Proth832NttBackend` instantiation.
- Extend `llv::preflight::FieldType` and `validate_and_size()` to support `FieldType::Proth832` with generalized multi-word convolution overflow checking ($L \cdot (2^b - 1)^2 < q$, selecting $b = 410$, $N = 2^{19}$ for $p = 100{,}000{,}007$).
- Extend the CLI `--field` option on `llv test` and `llv bench` to accept `proth832` alongside `goldilocks` and `proth448`.
- Add unit tests for `Proth832` arithmetic/primality and Lucas-Lehmer residue equivalence tests against `goldilocks` and `proth448`.

## Capabilities

### New Capabilities

<!-- None: extends existing ntt-squaring-engine and cli-interface capabilities -->

### Modified Capabilities

- `ntt-squaring-engine`: Support `proth832` ($q = 123 \cdot 2^{832} + 1$) parameter sizing ($N = 2^{19}$ at $p = 100{,}000{,}007$) and exact Lucas-Lehmer squaring via a parameterized Proth backend, producing identical residues to `goldilocks` and `proth448`.
- `cli-interface`: Accept `proth832` in `--field <goldilocks|proth448|proth832>` on `llv test` and `llv bench`.

## Impact

- `src/engine/`: Templated `proth_field.hpp` (or refactored `proth448.hpp`) and `proth_ntt_backend.hpp` / `.cpp` (or header-only/explicitly instantiated backend), with `Proth448NttBackend` and `Proth832NttBackend`.
- `src/preflight/preflight.hpp`, `src/preflight/preflight.cpp`: `FieldType::Proth832` and generalized `proth_conv_fits<Words>()` helper.
- `src/cli/main.cpp`: `--field proth832` parsing, help text, and backend instantiation.
- `CMakeLists.txt`, `tests/`: New `test_proth832` / `test_proth832_ll` and updated `test_preflight` / `test_cli_integration`.
