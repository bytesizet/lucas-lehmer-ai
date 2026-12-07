# Spec Delta

## ADDED Requirements

### Requirement: Optional 64-byte Proth448 field sizing and squaring
When the `proth448` field is selected, the engine SHALL use the 453-bit Proth prime $q = 25 \cdot 2^{448} + 1$ in a 64-byte (`8 x uint64_t`) representation and SHALL select limb bit-width $b$ and power-of-two NTT length $N \ge 2L$ such that $L \cdot (2^b - 1)^2 < q$, where $L = \lceil p / b \rceil$.

#### Scenario: Parameter selection for 100M+ exponents with Proth448
- **WHEN** $p = 100{,}000{,}007$ is configured with the `proth448` field
- **THEN** the engine selects $b \le 216$ and $N = 2^{20}$ ($1024 \times 1024$) without modular overflow

#### Scenario: Residue equivalence with Goldilocks backend
- **WHEN** the same prime exponent $p > 2$ (such as $p = 3, 5, 7, 11, 23, 127, 11213, 19937$) is tested using `proth448` and `goldilocks`
- **THEN** both fields produce identical primality results (`is_zero()`) and identical canonical residue hashes
