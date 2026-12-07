# lucas-lehmer-ai

This repository archives the full AI conversation transcripts and resulting code snapshots used to build a C++ CPU Lucas-Lehmer Mersenne prime verifier (`llv`, targeting exponents `p = 100M+`) across three approaches:

1. **One-shot FFT** — a single-shot specification and implementation using the Fast Fourier Transform.
2. **One-shot NTT** — a rewound branch from the same initial design conversation, switching to the Number Theoretic Transform.
3. **Guided NTT with OpenSpec** — a structured, iterative workflow using [OpenSpec](https://github.com/Fission-AI/OpenSpec) (`/openspec-explore`, `/openspec-propose`, `/openspec-apply-change`) combined with human domain guidance, profiling, and architectural pivots.

## Repository Structure

### `conversations/`
Contains **17** exported Antigravity conversations (`transcript.md` and `transcript_full.jsonl`) along with `TIMELINE.md`, `README.md`, and `index.json`.

Because `01-mersenne-cli-design` was rewound and branched twice, the conversations form **19 chronological segments** (detailed in [`conversations/TIMELINE.md`](./conversations/TIMELINE.md)):

- **One-Shot FFT:**
  - `01-mersenne-cli-design` (**Branch 1A**, steps `0–7`) — Initial `llv` CLI design and FFT one-shot spec.
  - `02-mersenne-fft` — Implements the FFT one-shot spec.
- **One-Shot NTT:**
  - `01-mersenne-cli-design` (**Branch 1B**, rewound to step `4`) — Switches to Number Theoretic Transform and generates the NTT one-shot spec.
  - `03-mersenne-ntt` — Implements the NTT one-shot spec.
- **Guided NTT with OpenSpec:**
  - `01-mersenne-cli-design` (**Branch 1C**, rewound to step `6`) — Runs `/openspec-propose` to create the `lucas-lehmer-ntt-cli` OpenSpec change.
  - `04`–`17` — Iterative OpenSpec exploration, proposals, implementation, and human-guided optimization:
    - **`04`–`05`**: Implementing `lucas-lehmer-ntt-cli`, inspecting `scalar_ntt_backend.cpp`, and removing copy-and-fill overhead via fused zeroing.
    - **`06`–`11`**: Exploring smaller matrix sizes, 3D matrices, Goldilocks and Proth primes (`proth448`, `proth832`), AVX usage, and correcting benchmark methodology (from square sweeps to 1D apples-to-apples sweeps).
    - **`12`–`17`**: Adding a GMP backend via `vcpkg` + CMake, catching suspicious benchmark output (`llv.exe bench 100000007 --gmp`), and designing a multithreaded Karatsuba GMP backend (level 1, then levels 2 and 3).

### `repos/`
Contains the C++ repository snapshots corresponding to each stage:

- `repos/mersenne-fft` — Result of the one-shot FFT conversation (`02-mersenne-fft`).
- `repos/mersenne-ntt` — Result of the one-shot NTT conversation (`03-mersenne-ntt`).
- `repos/beat-2-mersenne-initial` — Initial OpenSpec-enabled workspace snapshot.
- `repos/5-mersenne` through `repos/19-mersenne` — Progressive snapshots of the guided OpenSpec `mersenne` repository aligned with segments `5` through `19` in [`conversations/TIMELINE.md`](./conversations/TIMELINE.md).
