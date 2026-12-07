# Spec Delta

## Purpose

Defines the command-line interface, subcommands, progress reporting, exit codes, and signal-handling behavior for the `llv` Lucas-Lehmer verification tool.

## ADDED Requirements

### Requirement: Subcommand execution for test, resume, bench, and info
The CLI SHALL support `llv test <p>`, `llv resume <checkpoint>`, `llv bench [p]`, and `llv info <checkpoint>` subcommands.

#### Scenario: Running test subcommand on a valid Mersenne exponent
- **WHEN** the user runs `llv test <p>` with a valid prime exponent $p > 2$
- **THEN** the tool executes the Lucas-Lehmer test for $M_p = 2^p - 1$ and reports whether $M_p$ is prime or composite

#### Scenario: Resuming from an existing checkpoint
- **WHEN** the user runs `llv resume <checkpoint>` pointing to a valid checkpoint file
- **THEN** the tool loads the saved exponent, iteration counter, and state and continues testing until completion

#### Scenario: Running benchmark subcommand
- **WHEN** the user runs `llv bench [p]`
- **THEN** the tool runs a bounded iteration benchmark and reports throughput (iterations/sec), estimated full-run duration, and selected NTT dimensions

#### Scenario: Inspecting checkpoint metadata
- **WHEN** the user runs `llv info <checkpoint>`
- **THEN** the tool displays the exponent, current iteration, completion percentage, and residue hash without modifying the checkpoint

### Requirement: Deterministic process exit codes
The CLI SHALL return exit code `0` when $M_p$ is prime, `1` when $M_p$ is composite, and `2` on invalid input, error, or interrupted execution.

#### Scenario: Prime Mersenne number exit code
- **WHEN** `llv test` or `llv resume` completes and $s_{p-2} \equiv 0 \pmod{M_p}$
- **THEN** the process exits with status code `0`

#### Scenario: Composite Mersenne number exit code
- **WHEN** `llv test` or `llv resume` completes and $s_{p-2} \not\equiv 0 \pmod{M_p}$
- **THEN** the process exits with status code `1`

#### Scenario: Error or interrupted exit code
- **WHEN** the user supplies invalid arguments, a corrupt checkpoint, or interrupts execution
- **THEN** the process exits with status code `2`

### Requirement: Structured JSON and progress reporting
The CLI SHALL report periodic progress (iteration, percentage, iterations/sec, and ETA) and SHALL emit structured JSON output when `--json` is passed.

#### Scenario: JSON output on completion
- **WHEN** `llv test <p> --json` finishes
- **THEN** stdout contains a valid JSON object with exponent, primality status, elapsed time, and final residue hash

### Requirement: Graceful signal handling
The CLI SHALL intercept `SIGINT` and `SIGTERM`, finish the active squaring step, flush a checkpoint, and exit cleanly.

#### Scenario: User interrupts a running verification
- **WHEN** `SIGINT` or `SIGTERM` is received during `llv test` or `llv resume`
- **THEN** the tool completes the current iteration, writes a valid checkpoint to disk, and exits with code `2`
