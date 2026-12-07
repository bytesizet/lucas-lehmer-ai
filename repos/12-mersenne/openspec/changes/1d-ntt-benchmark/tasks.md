# Tasks

## 1. Preflight 1D Matrix Sizing

- [ ] 1.1 Add `MatrixMode` (`TwoD`, `OneD`) to `src/preflight/preflight.hpp` and `validate_and_size(..., MatrixMode mode = MatrixMode::TwoD)` in `src/preflight/preflight.cpp` so `OneD` sets `R = 1` and `C = N`; verify existing `test_preflight` passes and add unit assertions for `MatrixMode::OneD` returning `R == 1 && C == N`.

## 2. Parallel 1D NTT Backends

- [ ] 2.1 Update `AvxNttBackend` (`src/engine/avx_ntt_backend.hpp`, `src/engine/avx_ntt_backend.cpp`) to skip `tmp_`/`plan_r_`/`row_step_*` allocation and run a parallel 1D NTT `step_1d()` when `params_.R == 1`; verify `test_avx_ll` passes and add 1D vs 2D residue-equivalence and multi-thread (`1` vs `8` threads) assertions.
- [ ] 2.2 Update `ProthNttBackend<Field>` (`src/engine/proth_ntt_backend.hpp`, `src/engine/proth_ntt_backend.cpp`) to skip `tmp_`/`plan_r_`/`row_step_*` allocation and run a parallel 1D NTT `step_1d()` when `params_.R == 1`; verify `test_proth448_ll` and `test_proth832_ll` pass and add 1D vs 2D residue-equivalence and multi-thread (`1` vs `8` threads) assertions.

## 3. CLI `--matrix-mode` & Operation-Count Reporting

- [ ] 3.1 Add `--matrix-mode <2d|1d>` parsing (default `2d`, exit code `2` on invalid value) to `src/cli/main.cpp` for `llv test` and `llv bench`, and compute/emit `field_muls`, `field_adds`, and `u64_muls` in `cmd_bench` text and `--json` output; update `tests/test_cli_integration.cpp` to verify `--matrix-mode 1d`, invalid `--matrix-mode`, and JSON operation-count fields.

## 4. End-to-End Verification

- [ ] 4.1 Build all targets and run `ctest --output-on-failure` across the full test suite, then run `llv bench` in `--matrix-mode 1d --json` at matched `p` across `goldilocks`, `proth448`, and `proth832` to verify end-to-end execution.
