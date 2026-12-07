# gmp-squaring-engine Specification

## Purpose

Defines the arbitrary-precision GMP-backed Lucas-Lehmer squaring engine, Mersenne modular reduction, and canonical limb/hash interoperability with the NTT squaring engine.

## ADDED Requirements

### Requirement: Exact GMP Lucas-Lehmer squaring step
The GMP squaring engine SHALL initialize the residue to $s_0 = 4$ and perform each iteration as $s_{k+1} = (s_k^2 - 2) \bmod (2^p - 1)$ using arbitrary-precision integer squaring and Mersenne modular reduction.

#### Scenario: Known Mersenne prime verification
- **WHEN** the GMP engine runs $p - 2$ iterations on known Mersenne prime exponents (such as $p = 3, 5, 7, 127, 11213, 19937$)
- **THEN** $s_{p-2}$ reduces to $0 \pmod{M_p}$ and `is_zero()` returns `true`

#### Scenario: Known Mersenne composite verification
- **WHEN** the GMP engine runs $p - 2$ iterations on prime exponents whose Mersenne numbers are composite (such as $p = 11, 23, 29$)
- **THEN** $s_{p-2}$ reduces to a non-zero residue $\pmod{M_p}$ and `is_zero()` returns `false`

### Requirement: Canonical limb and hash equivalence with NTT backends
The GMP squaring engine SHALL accept and emit canonical base-$2^b$ `uint64_t` limbs matching the configured `NttParams` (`L` limbs of `limb_bits` width) and SHALL produce identical 64-bit FNV-1a and 256-bit SHA-256 residue hashes to the NTT backends at every iteration.

#### Scenario: Residue hash equivalence with Goldilocks NTT backend
- **WHEN** the same prime exponent $p > 2$ (such as $p = 3, 5, 7, 11, 23, 127, 11213, 19937$) is tested using the GMP engine and the Goldilocks NTT backend
- **THEN** both backends produce identical primality results (`is_zero()`) and identical canonical 64-bit and 256-bit residue hashes

#### Scenario: Checkpoint and Gerbicz-Li limb round-trip
- **WHEN** canonical limbs are read from the GMP engine via `get_limbs()`, saved or verified, and loaded back via `set_limbs()`
- **THEN** the GMP engine reconstructs the exact residue and continues producing identical subsequent states and hashes
