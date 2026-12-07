# Spec Delta: cli-interface

## ADDED Requirements

### Requirement: Selectable GMP squaring backend
The CLI SHALL accept `--gmp` on `llv test`, `llv resume`, and `llv bench` to select the GMP squaring backend instead of an NTT backend.

#### Scenario: Testing a Mersenne exponent with GMP
- **WHEN** the user runs `llv test <p> --gmp` with a valid prime exponent $p > 2$
- **THEN** the tool executes the Lucas-Lehmer test using the GMP backend, reports the primality result and canonical residue hashes, and exits with code `0` for prime or `1` for composite

#### Scenario: Resuming a checkpoint with GMP
- **WHEN** the user runs `llv resume <checkpoint> --gmp` pointing to a valid checkpoint file
- **THEN** the tool loads the checkpoint limbs into the GMP backend and continues verification to completion

#### Scenario: Benchmarking with GMP
- **WHEN** the user runs `llv bench [p] --gmp`
- **THEN** the tool runs a bounded iteration benchmark using the GMP backend and reports throughput (iterations/sec), estimated full-run duration, and `"field":"gmp"` (when `--json` is passed)
