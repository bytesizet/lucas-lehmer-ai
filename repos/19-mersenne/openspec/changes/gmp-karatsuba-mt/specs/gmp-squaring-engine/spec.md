# Spec Delta

## ADDED Requirements

### Requirement: Configurable Karatsuba parallel squaring levels
The GMP squaring engine SHALL accept a `karatsuba_levels` configuration parameter (defaulting to `0`) and, when `karatsuba_levels >= 1` and the limb count meets the split threshold, SHALL decompose the top-level squaring into parallel Karatsuba sub-squarings using `ThreadPool` while producing identical residues to `karatsuba_levels = 0`.

#### Scenario: Level-1 Karatsuba produces identical residues to level-0
- **WHEN** the GMP engine runs $p - 2$ iterations on known Mersenne exponents (such as $p = 127, 11213, 19937$) with `karatsuba_levels = 1` (and a split threshold permitting Karatsuba)
- **THEN** every iteration produces the exact same canonical limbs, `is_zero()`, and 64-bit/256-bit residue hashes as `karatsuba_levels = 0`

#### Scenario: Small limb counts fall back cleanly to single-threaded squaring
- **WHEN** `karatsuba_levels >= 1` is configured for an exponent whose GMP limb count is below the split threshold (such as $p = 3, 5, 7$)
- **THEN** the GMP engine falls back to direct `mpn_sqr` and produces exact Lucas-Lehmer results
