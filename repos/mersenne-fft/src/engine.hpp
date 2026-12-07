#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace llv {

class SquaringEngine {
public:
    virtual ~SquaringEngine() = default;
    virtual void init_four() = 0;
    virtual void square_sub_2() = 0;
    virtual bool is_zero() const = 0;
    virtual double max_roundoff() const = 0;
    virtual void reset_max_roundoff() = 0;
    virtual uint64_t residue_64() const = 0;
    virtual uint64_t fft_len() const = 0;
    virtual std::span<const std::byte> raw_state() const = 0;
    virtual void load_state(std::span<const std::byte> bytes) = 0;
};

} // namespace llv
