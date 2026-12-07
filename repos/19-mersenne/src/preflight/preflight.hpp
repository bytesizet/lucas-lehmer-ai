#pragma once

#include <cstdint>
#include <string>

namespace llv::preflight {

inline constexpr uint64_t GOLDILOCKS_Q = 0xFFFFFFFF00000001ULL; // 2^64 - 2^32 + 1

enum class FieldType {
    Goldilocks,
    Proth448,
    Proth832
};

enum class MatrixMode {
    TwoD,
    OneD
};

struct NttParams {
    uint64_t p = 0;
    uint32_t limb_bits = 0;
    uint64_t L = 0;
    uint64_t N = 0;
    uint64_t R = 0;
    uint64_t C = 0;
    FieldType field = FieldType::Goldilocks;
};

struct PreflightResult {
    bool ok = false;
    std::string error;
    NttParams params;
};

/// Deterministic 64-bit Miller-Rabin primality test.
bool is_prime_u64(uint64_t n);

/// Validate p > 2, primality of p, and compute overflow-safe NTT parameters.
PreflightResult validate_and_size(
    uint64_t p,
    FieldType field = FieldType::Goldilocks,
    MatrixMode mode = MatrixMode::TwoD);

} // namespace llv::preflight
