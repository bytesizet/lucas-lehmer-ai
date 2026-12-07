# Spec Delta

## MODIFIED Requirements

### Requirement: Selectable NTT field backend
The CLI SHALL accept `--field <goldilocks|proth448|proth832>` on `llv test` and `llv bench` (defaulting to `goldilocks`) and SHALL reject unknown field names with exit code `2`.

#### Scenario: Benchmarking with Proth448 field
- **WHEN** the user runs `llv bench 100000007 --field proth448`
- **THEN** the tool runs the benchmark using the `1024x1024` Proth448 backend and reports the selected NTT dimensions and throughput

#### Scenario: Benchmarking with Proth832 field
- **WHEN** the user runs `llv bench 100000007 --field proth832`
- **THEN** the tool runs the benchmark using the `512x1024` Proth832 backend and reports the selected NTT dimensions and throughput

#### Scenario: Rejecting an invalid field name
- **WHEN** the user passes `--field unknown`
- **THEN** the CLI prints an error message to stderr and exits with code `2`
