# Design

## Context

See `proposal.md` for motivation. Currently `llv` is hardwired to 64-bit `GOLDILOCKS_Q` (`0xFFFFFFFF00000001`, `b <= 18`) across [preflight.hpp](file:///d:/Github/damcclos/mersenne/src/preflight/preflight.hpp), [goldilocks.hpp](file:///d:/Github/damcclos/mersenne/src/engine/goldilocks.hpp), [avx_ntt_backend.cpp](file:///d:/Github/damcclos/mersenne/src/engine/avx_ntt_backend.cpp), [transpose.hpp](file:///d:/Github/damcclos/mersenne/src/engine/transpose.hpp), and [main.cpp](file:///d:/Github/damcclos/mersenne/src/cli/main.cpp).

## Goals / Non-Goals

**Goals:**
- Implement exact 64-byte (`alignas(64) uint64_t[8]`) field arithmetic for $q = 25 \cdot 2^{448} + 1$ with CIOS Montgomery multiplication ($R = 2^{512}$).
- Achieve $N = 2^{20}$ ($1024 \times 1024$, $64\text{ MB}$ per buffer) for $p = 100{,}000{,}007$ using $b = 216$ ($L = 462{,}963$).
- Keep `goldilocks` as the default backend and expose `proth448` via `--field proth448` on `test` and `bench`.
- Preserve `SquaringEngine` compatibility so `is_zero()` and canonical residue hashes match `goldilocks`.

**Non-Goals:**
- Replacing `goldilocks` as the default backend or modifying the existing `GOLDILOCKS_Q` AVX2 kernels.
- Handwritten AVX-512 / AVX2 SOA vectorization for `Field448` in this first pass (scalar 64-bit `mulq` / `__int128` CIOS per worker thread is used first to establish correctness and baseline `1024x1024` cache/transpose behavior).
- Changing the on-disk checkpoint binary format (`CheckpointHeader` v1); `proth448` is scoped to `test` and `bench` with `uint64_t`-packed `set_limbs`/`get_limbs`.

## Decisions

1. **Prime choice: $q = 25 \cdot 2^{448} + 1$ ($453$ bits, `Field448` in 64 bytes)**
   - *Rationale*: Fits in `8 x uint64_t` (64 bytes, 1 x86 cache line) while giving $b = 216 \implies L = 462{,}963 \implies N = 2^{20}$ ($1024 \times 1024$) at $p = 100{,}000{,}007$. Word-aligned $2^{448}$ gives `[1, 0, 0, 0, 0, 0, 0, 25]` in 64-bit words, and $25 = 16 + 8 + 1$ is tiny.
   - *Alternatives considered*: `n = 384` (~394 bits) fails to reach `1024x1024` at `p = 100M`; `n = 512` (~520 bits) spills to 9 words (`72` bytes) without reducing `N` further.

2. **CIOS Montgomery with pre-scaled twiddles (`R = 2^512`)**
   - *Rationale*: Since $q \equiv 1 \pmod{2^{448}}$, $-q^{-1} \bmod 2^{64} = -1$ (zero `q_inv` multiply) and $u \cdot q$ only multiplies `u` by `q[7] = 25` (8 single-word multiplies total vs. 64 for general 512-bit Montgomery). Pre-scaling all forward/inverse twiddles by $R \bmod q$ and `n_inv_` by $N^{-1} R^2 \bmod q$ lets standard integers enter `step()` and exit as standard integers with zero explicit `to_mont`/`from_mont` conversion loops.
   - *Alternatives considered*: Separate 1024-bit multiply + Barrett/Solinas reduction requires materializing a 16-word intermediate with higher register pressure.

3. **Multi-word `b`-bit limbs inside `Proth448NttBackend` + `uint64_t` packing at `SquaringEngine` boundary**
   - *Rationale*: Internally, `carry_and_sub2` operates on `L` limbs of $b \le 216$ bits (each stored as `uint64_t[4]`, 256 bits) to perform base-$2^b$ carry propagation, Mersenne folding at bit $p$, and `-2` subtraction with borrow wrap. At the `SquaringEngine` boundary (`set_limbs`/`get_limbs`/`residue_hash64`/`residue_hash256`), limbs are packed/unpacked as canonical `uint64_t` words (`ceil(p / 64)` words, `64`-bit canonical representation) so `is_zero()` and residue hashes are directly comparable across backends.
   - *Alternatives considered*: Changing `SquaringEngine` and `CheckpointHeader` to `uint256_t` limbs would break existing `checkpoint-integrity` specs and tests.

4. **Templated `transpose_blocked<T>` in `transpose.hpp`**
   - *Rationale*: Generalizing `transpose_blocked` to a template on element type `T` lets `uint64_t` and `Field448` (64 bytes) share the same cache-blocked 16x16 tile parallel transpose without duplicating pool/tiling logic.

## Risks / Trade-offs

- **Arithmetic throughput vs. cache savings**: `8 x 8 = 64` `uint64_t` multiplies per field multiply is ~15–25x heavier per butterfly than 64-bit `GOLDILOCKS_Q`, which may outweigh the 12x reduction in $N \log_2 N$ and 2x smaller buffer (`64 MB` vs `128 MB`). -> Mitigation: Keeping `proth448` opt-in via `--field proth448` lets `llv bench` measure the exact wall-clock tradeoff empirically without regressing default performance.
- **Primitive root verification**: $q = 25 \cdot 2^{448} + 1$ needs a verified primitive root $g$ (e.g. smallest $g$ such that $g^{(q-1)/f} \not\equiv 1 \pmod q$ for prime factors $f \mid (q - 1) = 2^{448} \cdot 25 = 2^{448} \cdot 5^2$). Since $q - 1$ only has prime factors $2$ and $5$, verifying $g^{(q-1)/2} \not\equiv 1$ and $g^{(q-1)/5} \not\equiv 1$ is exact and trivial! -> Mitigation: Add a unit test verifying $q$ primality (Proth's theorem: $g^{(q-1)/2} \equiv -1 \pmod q$ proves $q$ is prime!) and $\omega_{2^{20}}^{2^{20}} \equiv 1 \pmod q$ with $\omega_{2^{20}}^{2^{19}} \equiv -1 \pmod q$.
