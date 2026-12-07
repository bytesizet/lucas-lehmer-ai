#pragma once

#include "preflight/preflight.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace llv::engine {

class SquaringEngine {
public:
    virtual ~SquaringEngine() = default;

    virtual const preflight::NttParams& params() const = 0;

    /// Initialize residue to s_0 = 4.
    virtual void set_initial_four() = 0;

    /// Load L canonical base-2^b limbs.
    virtual void set_limbs(const std::vector<uint64_t>& limbs) = 0;

    /// Read L canonical base-2^b limbs.
    virtual std::vector<uint64_t> get_limbs() const = 0;

    /// Perform one Lucas-Lehmer squaring step: s <- (s^2 - 2) mod (2^p - 1).
    virtual void step() = 0;

    /// Return true if current state is congruent to 0 mod (2^p - 1).
    virtual bool is_zero() const = 0;

    /// 64-bit FNV-1a hash of canonical limbs.
    virtual uint64_t residue_hash64() const = 0;

    /// 256-bit SHA-256 hash of canonical limbs.
    virtual std::array<uint8_t, 32> residue_hash256() const = 0;
};

} // namespace llv::engine
