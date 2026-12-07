# Spec Delta

## ADDED Requirements

### Requirement: Selectable NTT matrix layout mode
The CLI SHALL accept `--matrix-mode <2d|1d>` on `llv test` and `llv bench` (defaulting to `2d`) and SHALL reject unknown matrix modes with exit code `2`.

#### Scenario: Benchmarking with 1D matrix mode
- **WHEN** the user runs `llv bench 100000007 --field proth448 --matrix-mode 1d`
- **THEN** the tool configures `R = 1` and `C = N` and reports `1xN` dimensions and throughput

#### Scenario: Rejecting an invalid matrix mode
- **WHEN** the user passes `--matrix-mode 3d`
- **THEN** the CLI prints an error message to stderr and exits with code `2`

### Requirement: Per-step operation count reporting in bench
The CLI SHALL compute and report per-step arithmetic operation counts (`field_muls`, `field_adds`, and `u64_muls`) in `llv bench` text output and `--json` output.

#### Scenario: JSON operation counts on bench
- **WHEN** the user runs `llv bench 100000007 --field proth448 --matrix-mode 1d --json`
- **THEN** stdout contains a valid JSON object including integer `field_muls`, `field_adds`, and `u64_muls` fields alongside throughput metrics
