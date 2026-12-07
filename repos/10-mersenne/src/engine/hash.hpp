#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace llv::engine::hash {

/// FNV-1a 64-bit hash over canonical uint64_t limbs (little-endian byte order).
inline uint64_t fnv1a_64(std::span<const uint64_t> limbs) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (uint64_t v : limbs) {
        for (int b = 0; b < 8; ++b) {
            h ^= static_cast<uint8_t>((v >> (b * 8)) & 0xFFU);
            h *= 1099511628211ULL;
        }
    }
    return h;
}

/// Minimal self-contained SHA-256 implementation.
class Sha256 {
public:
    Sha256() { reset(); }

    void reset() noexcept {
        state_ = {
            0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
            0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
        };
        total_bytes_ = 0;
        buf_len_ = 0;
    }

    void update(const void* data, size_t len) noexcept {
        const auto* bytes = static_cast<const uint8_t*>(data);
        total_bytes_ += len;
        while (len > 0) {
            const size_t take = (64 - buf_len_ < len) ? (64 - buf_len_) : len;
            std::memcpy(buf_.data() + buf_len_, bytes, take);
            buf_len_ += take;
            bytes += take;
            len -= take;
            if (buf_len_ == 64) {
                compress(buf_.data());
                buf_len_ = 0;
            }
        }
    }

    void update_u64_le(uint64_t v) noexcept {
        uint8_t le[8];
        for (int i = 0; i < 8; ++i) {
            le[i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFU);
        }
        update(le, 8);
    }

    std::array<uint8_t, 32> finalize() noexcept {
        const uint64_t bit_len = total_bytes_ * 8ULL;
        const uint8_t pad_one = 0x80U;
        update(&pad_one, 1);
        const uint8_t zero = 0x00U;
        while (buf_len_ != 56) {
            update(&zero, 1);
        }
        uint8_t len_be[8];
        for (int i = 0; i < 8; ++i) {
            len_be[i] = static_cast<uint8_t>((bit_len >> ((7 - i) * 8)) & 0xFFU);
        }
        update(len_be, 8);

        std::array<uint8_t, 32> out{};
        for (size_t i = 0; i < 8; ++i) {
            out[i * 4 + 0] = static_cast<uint8_t>((state_[i] >> 24) & 0xFFU);
            out[i * 4 + 1] = static_cast<uint8_t>((state_[i] >> 16) & 0xFFU);
            out[i * 4 + 2] = static_cast<uint8_t>((state_[i] >> 8) & 0xFFU);
            out[i * 4 + 3] = static_cast<uint8_t>(state_[i] & 0xFFU);
        }
        return out;
    }

private:
    static constexpr uint32_t rotr(uint32_t x, uint32_t n) noexcept {
        return (x >> n) | (x << (32 - n));
    }

    void compress(const uint8_t block[64]) noexcept {
        static constexpr std::array<uint32_t, 64> K = {
            0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
            0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
            0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
            0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
            0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
            0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
            0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
            0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
        };

        std::array<uint32_t, 64> w{};
        for (size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (size_t i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (size_t i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;

            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }

        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }

    std::array<uint32_t, 8> state_{};
    uint64_t total_bytes_ = 0;
    std::array<uint8_t, 64> buf_{};
    size_t buf_len_ = 0;
};

inline std::array<uint8_t, 32> sha256_limbs(std::span<const uint64_t> limbs) noexcept {
    Sha256 h;
    for (uint64_t v : limbs) {
        h.update_u64_le(v);
    }
    return h.finalize();
}

} // namespace llv::engine::hash
