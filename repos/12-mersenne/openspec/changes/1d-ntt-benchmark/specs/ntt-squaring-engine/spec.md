# Spec Delta

## ADDED Requirements

### Requirement: Parallel 1D (1 x N) NTT execution mode
When 1D matrix mode is selected, the engine SHALL set `R = 1` and `C = N`, execute forward NTT, pointwise squaring, and inverse NTT directly on the flat length-`N` buffer without matrix transposes or 2D twiddle multiplications, and parallelize across `--threads <n>` worker threads while producing identical canonical residues to 2D mode.

#### Scenario: Residue equivalence between 1D and 2D modes
- **WHEN** the same prime exponent $p > 2$ (such as $p = 127, 11213, 19937$) is tested in `1d` mode and `2d` mode across `goldilocks`, `proth448`, and `proth832`
- **THEN** both modes produce identical primality results (`is_zero()`) and identical canonical 64-bit and 256-bit residue hashes

#### Scenario: Multi-threaded 1D consistency
- **WHEN** the same exponent is tested in `1d` mode with `--threads 1` and `--threads 8`
- **THEN** both runs produce identical final residue hashes
