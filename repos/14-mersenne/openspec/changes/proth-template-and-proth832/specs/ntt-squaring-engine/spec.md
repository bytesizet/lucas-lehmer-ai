# Spec Delta

## ADDED Requirements

### Requirement: Optional Proth832 field sizing and squaring
When the `proth832` field is selected, the engine SHALL use the 839-bit Proth prime $q = 123 \cdot 2^{832} + 1$ and SHALL select limb bit-width $b$ and power-of-two NTT length $N \ge 2L$ such that $L \cdot (2^b - 1)^2 < q$, where $L = \lceil p / b \rceil$.

#### Scenario: Parameter selection for 100M+ exponents with Proth832
- **WHEN** $p = 100{,}000{,}007$ is configured with the `proth832` field
- **THEN** the engine selects $b \le 411$ and $N = 2^{19}$ ($512 \times 1024$) without modular overflow

#### Scenario: Residue equivalence across Goldilocks, Proth448, and Proth832
- **WHEN** the same prime exponent $p > 2$ (such as $p = 3, 5, 7, 11, 23, 127, 11213, 19937$) is tested using `proth832`, `proth448`, and `goldilocks`
- **THEN** all three fields produce identical primality results (`is_zero()`) and identical canonical residue hashes
