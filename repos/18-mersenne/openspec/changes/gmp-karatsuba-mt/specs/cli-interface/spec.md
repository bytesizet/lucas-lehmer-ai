# Spec Delta

## ADDED Requirements

### Requirement: Selectable Karatsuba decomposition levels for GMP
The CLI SHALL accept `--karatsuba-levels <n>` on `llv test`, `llv resume`, and `llv bench` (defaulting to `0`), passing `n` to the GMP backend when `--gmp` is active and rejecting negative or non-integer values with exit code `2`.

#### Scenario: Running GMP test with level-1 Karatsuba
- **WHEN** the user runs `llv test 11213 --gmp --karatsuba-levels 1`
- **THEN** the tool configures the GMP backend with `karatsuba_levels = 1`, completes the Lucas-Lehmer test, and exits with code `0`

#### Scenario: Rejecting an invalid Karatsuba level value
- **WHEN** the user passes `--karatsuba-levels abc` or omits its argument
- **THEN** the CLI prints an error message to stderr and exits with code `2`
