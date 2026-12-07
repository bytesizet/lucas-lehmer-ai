# Spec Delta

## MODIFIED Requirements

### Requirement: Configurable Karatsuba parallel squaring levels
The GMP squaring engine SHALL accept a `karatsuba_levels` configuration parameter (defaulting to `0`, clamped to at most `3`) and, when `karatsuba_levels >= 1` and the limb count permits splitting at the configured threshold, SHALL decompose the squaring recursively up to the effective depth (`1`, `2`, or `3`, yielding $3^1 = 3$, $3^2 = 9$, or $3^3 = 27$ parallel leaf squarings via `ThreadPool`) while producing identical residues to `karatsuba_levels = 0`.

#### Scenario: Level-1 Karatsuba produces identical residues to level-0
- **WHEN** the GMP engine runs $p - 2$ iterations on known Mersenne exponents (such as $p = 127, 11213, 19937$) with `karatsuba_levels = 1` (and a split threshold permitting Karatsuba)
- **THEN** every iteration produces the exact same canonical limbs, `is_zero()`, and 64-bit/256-bit residue hashes as `karatsuba_levels = 0`

#### Scenario: Small limb counts fall back cleanly to single-threaded squaring
- **WHEN** `karatsuba_levels >= 1` is configured for an exponent whose GMP limb count is below the split threshold (such as $p = 3, 5, 7$)
- **THEN** the GMP engine falls back to direct `mpn_sqr` and produces exact Lucas-Lehmer results

#### Scenario: Levels 2 and 3 Karatsuba produce identical residues to level-0
- **WHEN** the GMP engine runs $p - 2$ iterations on known Mersenne exponents (such as $p = 127, 11213, 19937$) with `karatsuba_levels` set to `2` or `3` (and a split threshold permitting multi-level Karatsuba)
- **THEN** every iteration produces the exact same canonical limbs, `is_zero()`, and 64-bit/256-bit residue hashes as `karatsuba_levels = 0`

#### Scenario: Intermediate limb counts fall back to highest supported depth
- **WHEN** `karatsuba_levels` is `2` or `3` for an exponent whose GMP limb count supports at least one split but cannot sustain all requested splits at the configured threshold (such as $p = 127$ with threshold `2`)
- **THEN** the GMP engine reduces the effective decomposition depth to the highest level whose sub-blocks meet the split threshold and produces exact Lucas-Lehmer results

#### Scenario: Levels above 3 are clamped to 3
- **WHEN** `karatsuba_levels > 3` is configured
- **THEN** the GMP engine clamps the requested depth to `3` and produces exact Lucas-Lehmer results identical to `karatsuba_levels = 0`
