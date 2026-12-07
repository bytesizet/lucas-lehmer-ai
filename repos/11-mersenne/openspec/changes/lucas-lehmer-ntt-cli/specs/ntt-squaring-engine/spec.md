# Spec Delta

## Purpose

Defines the exact-arithmetic Number Theoretic Transform (NTT) squaring engine, preflight exponent validation, and Mersenne modular reduction for $p = 100\text{M}+$ verification.

## ADDED Requirements

### Requirement: Preflight exponent primality validation
The engine SHALL validate that $p > 2$ and that $p$ is prime using a deterministic 64-bit Miller-Rabin check before starting the Lucas-Lehmer loop.

#### Scenario: Rejecting a composite exponent
- **WHEN** the user passes a composite exponent such as $p = 100{,}000{,}000$
- **THEN** preflight validation rejects $p$ immediately with a descriptive error and exit code `2`

#### Scenario: Accepting a prime exponent
- **WHEN** the user passes a prime exponent $p > 2$
- **THEN** preflight validation succeeds and proceeds to NTT parameter selection

### Requirement: Automatic NTT parameter sizing without overflow
The engine SHALL select limb bit-width $b$ and zero-padded power-of-two NTT length $N$ such that $L \cdot (2^b - 1)^2 < q$ for the Goldilocks prime $q = 2^{64} - 2^{32} + 1$, where $L = \lceil p / b \rceil$.

#### Scenario: Parameter selection for 100M+ exponents
- **WHEN** $p = 100{,}000{,}007$ is configured
- **THEN** the engine selects $b$ and $N \ge 2L$ (such as $b = 18$, $N = 2^{24}$) that guarantee zero modular overflow during convolution

### Requirement: Exact Lucas-Lehmer squaring step
Each iteration SHALL compute $s_{k+1} = (s_k^2 - 2) \bmod (2^p - 1)$ using exact NTT linear convolution, base-$2^b$ carry propagation, Mersenne folding, and `-2` subtraction with borrow wrapping.

#### Scenario: Known Mersenne prime verification
- **WHEN** the engine runs $p - 2$ iterations on known Mersenne prime exponents (such as $p = 3, 5, 7, 127, 11213, 19937$)
- **THEN** $s_{p-2}$ reduces to $0 \pmod{M_p}$

#### Scenario: Known Mersenne composite verification
- **WHEN** the engine runs $p - 2$ iterations on prime exponents whose Mersenne numbers are composite (such as $p = 11, 23, 29$)
- **THEN** $s_{p-2}$ reduces to a non-zero residue $\pmod{M_p}$

### Requirement: Multi-threaded CPU execution
The engine SHALL support parallel execution across `--threads <n>` CPU worker threads and SHALL produce identical final residues regardless of thread count or SIMD instruction set.

#### Scenario: Consistency across thread counts and backends
- **WHEN** the same exponent is verified with `--threads 1` (scalar) and `--threads 8` (SIMD)
- **THEN** both runs produce the exact same final 64-bit and 256-bit residue hashes
