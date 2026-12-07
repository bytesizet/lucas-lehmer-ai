# Spec Delta

## Purpose

Defines atomic dual-slot checkpoint persistence and periodic Gerbicz-Li error detection so multi-day Lucas-Lehmer runs survive crashes and detect silent hardware faults.

## ADDED Requirements

### Requirement: Atomic dual-slot checkpoint persistence
The system SHALL persist checkpoints at the configured `--checkpoint-interval` by alternating between two slots (`<p>.ckpt.a` and `<p>.ckpt.b`) using write-to-temporary-file, flush/fsync, and atomic rename.

#### Scenario: Crash-safe checkpoint rotation
- **WHEN** a checkpoint write fails or is interrupted mid-write
- **THEN** the previous valid checkpoint slot remains intact and `llv resume` can recover from it

### Requirement: Canonical residue serialization with integrity checksum
Each checkpoint file SHALL store a versioned header (`magic`, `version`, `p`, `iteration`, `limb_bits`, `ntt_len`, `checksum`) and the $L$ canonical packed `uint64_t` limbs without the zero-padded NTT buffer.

#### Scenario: Rejecting a corrupted checkpoint
- **WHEN** `llv resume` or `llv info` reads a checkpoint whose header or payload fails checksum verification
- **THEN** the tool rejects the file with a checksum mismatch error and exits with code `2`

### Requirement: Periodic Gerbicz-Li error checking
The system SHALL perform periodic Gerbicz-Li consistency checks at configurable intervals to detect silent CPU or memory bit-flips during long runs.

#### Scenario: Detecting and recovering from a transient bit-flip
- **WHEN** a Gerbicz-Li check fails at iteration $k$
- **THEN** the tool logs the mismatch and rolls back to the last verified checkpoint state (or aborts with code `2` if no verified state exists)
