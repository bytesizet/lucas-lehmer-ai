#include "llv/goldilocks.hpp"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define LLV_X86 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#include <immintrin.h>
#else
#define LLV_X86 0
#endif

namespace llv {

SimdLevel detect_simd_level() noexcept {
#if LLV_X86
    auto cpuid = [](int leaf, int subleaf, uint32_t out[4]) {
#if defined(_MSC_VER)
        int regs[4];
        __cpuidex(regs, leaf, subleaf);
        for (int i = 0; i < 4; ++i) out[i] = static_cast<uint32_t>(regs[i]);
#else
        __cpuid_count(leaf, subleaf, out[0], out[1], out[2], out[3]);
#endif
    };

    uint32_t regs[4] = {};
    cpuid(0, 0, regs);
    uint32_t max_leaf = regs[0];
    if (max_leaf < 7) return SimdLevel::Scalar;

    cpuid(1, 0, regs);
    bool osxsave = (regs[2] & (1u << 27)) != 0;
    bool avx = (regs[2] & (1u << 28)) != 0;
    if (!osxsave || !avx) return SimdLevel::Scalar;

    // Check XGETBV(0) for XMM/YMM state enabled
    uint64_t xcr0 = 0;
#if defined(_MSC_VER)
    xcr0 = _xgetbv(0);
#else
    uint32_t eax = 0, edx = 0;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    xcr0 = (static_cast<uint64_t>(edx) << 32) | eax;
#endif
    if ((xcr0 & 0x6ULL) != 0x6ULL) return SimdLevel::Scalar;

    cpuid(7, 0, regs);
    bool avx2 = (regs[1] & (1u << 5)) != 0;
    bool avx512f = (regs[1] & (1u << 16)) != 0;

    if (avx512f && (xcr0 & 0xE6ULL) == 0xE6ULL) {
        return SimdLevel::Avx512;
    }
    if (avx2) {
        return SimdLevel::Avx2;
    }
#endif
    return SimdLevel::Scalar;
}

const char* simd_level_name(SimdLevel level) noexcept {
    switch (level) {
        case SimdLevel::Avx512: return "AVX-512";
        case SimdLevel::Avx2:   return "AVX2";
        default:                return "Scalar";
    }
}

#if LLV_X86 && (defined(__GNUC__) || defined(__clang__))

__attribute__((target("avx2")))
static inline __m256i add_mod_avx2(__m256i a, __m256i b) noexcept {
    const __m256i q = _mm256_set1_epi64x(static_cast<int64_t>(GOLDILOCKS_Q));
    const __m256i sign = _mm256_set1_epi64x(static_cast<int64_t>(0x8000000000000000ULL));

    __m256i s = _mm256_add_epi64(a, b);
    // Unsigned overflow: s < a  <=>  (a ^ sign) > (s ^ sign)
    __m256i ov = _mm256_cmpgt_epi64(_mm256_xor_si256(a, sign), _mm256_xor_si256(s, sign));
    // s >= q  <=>  !(q > s)  <=>  cmpgt(s ^ sign, (q - 1) ^ sign)
    const __m256i q_m1_s = _mm256_xor_si256(_mm256_set1_epi64x(static_cast<int64_t>(GOLDILOCKS_Q - 1)), sign);
    __m256i ge_q = _mm256_cmpgt_epi64(_mm256_xor_si256(s, sign), q_m1_s);
    __m256i mask = _mm256_or_si256(ov, ge_q);
    return _mm256_sub_epi64(s, _mm256_and_si256(mask, q));
}

__attribute__((target("avx2")))
static inline __m256i mul_mod_avx2(__m256i a, __m256i b) noexcept {
    const __m256i q = _mm256_set1_epi64x(static_cast<int64_t>(GOLDILOCKS_Q));
    const __m256i eps = _mm256_set1_epi64x(static_cast<int64_t>(GOLDILOCKS_EPS));
    const __m256i sign = _mm256_set1_epi64x(static_cast<int64_t>(0x8000000000000000ULL));
    const __m256i mask32 = _mm256_set1_epi64x(0xFFFFFFFFLL);

    __m256i a_hi = _mm256_srli_epi64(a, 32);
    __m256i b_hi = _mm256_srli_epi64(b, 32);

    __m256i p00 = _mm256_mul_epu32(a, b);
    __m256i p01 = _mm256_mul_epu32(a, b_hi);
    __m256i p10 = _mm256_mul_epu32(a_hi, b);
    __m256i p11 = _mm256_mul_epu32(a_hi, b_hi);

    __m256i p00_hi = _mm256_srli_epi64(p00, 32);
    __m256i p01_lo = _mm256_and_si256(p01, mask32);
    __m256i p10_lo = _mm256_and_si256(p10, mask32);
    __m256i mid = _mm256_add_epi64(p00_hi, _mm256_add_epi64(p01_lo, p10_lo));

    __m256i x_lo = _mm256_or_si256(_mm256_and_si256(p00, mask32), _mm256_slli_epi64(mid, 32));
    __m256i hi = _mm256_add_epi64(
        _mm256_add_epi64(p11, _mm256_srli_epi64(mid, 32)),
        _mm256_add_epi64(_mm256_srli_epi64(p01, 32), _mm256_srli_epi64(p10, 32))
    );

    __m256i x_mid = _mm256_and_si256(hi, mask32);
    __m256i x_hi = _mm256_srli_epi64(hi, 32);

    __m256i t0 = _mm256_sub_epi64(x_lo, x_hi);
    __m256i borrow = _mm256_cmpgt_epi64(_mm256_xor_si256(x_hi, sign), _mm256_xor_si256(x_lo, sign));
    t0 = _mm256_sub_epi64(t0, _mm256_and_si256(borrow, eps));

    const __m256i q_m1_s = _mm256_xor_si256(_mm256_set1_epi64x(static_cast<int64_t>(GOLDILOCKS_Q - 1)), sign);
    __m256i ge_q = _mm256_cmpgt_epi64(_mm256_xor_si256(t0, sign), q_m1_s);
    t0 = _mm256_sub_epi64(t0, _mm256_and_si256(ge_q, q));

    __m256i t1 = _mm256_sub_epi64(_mm256_slli_epi64(x_mid, 32), x_mid);
    return add_mod_avx2(t0, t1);
}

__attribute__((target("avx2")))
static void pointwise_square_avx2(uint64_t* buf, size_t n) noexcept {
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(buf + i));
        __m256i r = mul_mod_avx2(v, v);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(buf + i), r);
    }
    for (; i < n; ++i) {
        buf[i] = mul_mod(buf[i], buf[i]);
    }
}

__attribute__((target("avx2")))
static void scale_avx2(uint64_t* buf, size_t n, uint64_t scale) noexcept {
    __m256i s = _mm256_set1_epi64x(static_cast<int64_t>(scale));
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(buf + i));
        __m256i r = mul_mod_avx2(v, s);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(buf + i), r);
    }
    for (; i < n; ++i) {
        buf[i] = mul_mod(buf[i], scale);
    }
}

__attribute__((target("avx512f")))
static inline __m512i add_mod_avx512(__m512i a, __m512i b) noexcept {
    const __m512i q = _mm512_set1_epi64(static_cast<int64_t>(GOLDILOCKS_Q));
    __m512i s = _mm512_add_epi64(a, b);
    __mmask8 ov = _mm512_cmplt_epu64_mask(s, a);
    __mmask8 ge_q = _mm512_cmpge_epu64_mask(s, q);
    return _mm512_mask_sub_epi64(s, ov | ge_q, s, q);
}

__attribute__((target("avx512f")))
static inline __m512i mul_mod_avx512(__m512i a, __m512i b) noexcept {
    const __m512i q = _mm512_set1_epi64(static_cast<int64_t>(GOLDILOCKS_Q));
    const __m512i eps = _mm512_set1_epi64(static_cast<int64_t>(GOLDILOCKS_EPS));
    const __m512i mask32 = _mm512_set1_epi64(0xFFFFFFFFLL);

    __m512i a_hi = _mm512_srli_epi64(a, 32);
    __m512i b_hi = _mm512_srli_epi64(b, 32);

    __m512i p00 = _mm512_mul_epu32(a, b);
    __m512i p01 = _mm512_mul_epu32(a, b_hi);
    __m512i p10 = _mm512_mul_epu32(a_hi, b);
    __m512i p11 = _mm512_mul_epu32(a_hi, b_hi);

    __m512i p00_hi = _mm512_srli_epi64(p00, 32);
    __m512i p01_lo = _mm512_and_si512(p01, mask32);
    __m512i p10_lo = _mm512_and_si512(p10, mask32);
    __m512i mid = _mm512_add_epi64(p00_hi, _mm512_add_epi64(p01_lo, p10_lo));

    __m512i x_lo = _mm512_or_si512(_mm512_and_si512(p00, mask32), _mm512_slli_epi64(mid, 32));
    __m512i hi = _mm512_add_epi64(
        _mm512_add_epi64(p11, _mm512_srli_epi64(mid, 32)),
        _mm512_add_epi64(_mm512_srli_epi64(p01, 32), _mm512_srli_epi64(p10, 32))
    );

    __m512i x_mid = _mm512_and_si512(hi, mask32);
    __m512i x_hi = _mm512_srli_epi64(hi, 32);

    __m512i t0 = _mm512_sub_epi64(x_lo, x_hi);
    __mmask8 borrow = _mm512_cmplt_epu64_mask(x_lo, x_hi);
    t0 = _mm512_mask_sub_epi64(t0, borrow, t0, eps);
    __mmask8 ge_q = _mm512_cmpge_epu64_mask(t0, q);
    t0 = _mm512_mask_sub_epi64(t0, ge_q, t0, q);

    __m512i t1 = _mm512_sub_epi64(_mm512_slli_epi64(x_mid, 32), x_mid);
    return add_mod_avx512(t0, t1);
}

__attribute__((target("avx512f")))
static void pointwise_square_avx512(uint64_t* buf, size_t n) noexcept {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m512i v = _mm512_loadu_si512(reinterpret_cast<const void*>(buf + i));
        __m512i r = mul_mod_avx512(v, v);
        _mm512_storeu_si512(reinterpret_cast<void*>(buf + i), r);
    }
    for (; i < n; ++i) {
        buf[i] = mul_mod(buf[i], buf[i]);
    }
}

__attribute__((target("avx512f")))
static void scale_avx512(uint64_t* buf, size_t n, uint64_t scale) noexcept {
    __m512i s = _mm512_set1_epi64(static_cast<int64_t>(scale));
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m512i v = _mm512_loadu_si512(reinterpret_cast<const void*>(buf + i));
        __m512i r = mul_mod_avx512(v, s);
        _mm512_storeu_si512(reinterpret_cast<void*>(buf + i), r);
    }
    for (; i < n; ++i) {
        buf[i] = mul_mod(buf[i], scale);
    }
}

#endif // LLV_X86 && (__GNUC__ || __clang__)

void pointwise_square_mod(uint64_t* buf, size_t n, SimdLevel level) noexcept {
#if LLV_X86 && (defined(__GNUC__) || defined(__clang__))
    if (level == SimdLevel::Avx512) {
        pointwise_square_avx512(buf, n);
        return;
    }
    if (level == SimdLevel::Avx2) {
        pointwise_square_avx2(buf, n);
        return;
    }
#else
    (void)level;
#endif
    for (size_t i = 0; i < n; ++i) {
        buf[i] = mul_mod(buf[i], buf[i]);
    }
}

void scale_mod(uint64_t* buf, size_t n, uint64_t scale, SimdLevel level) noexcept {
#if LLV_X86 && (defined(__GNUC__) || defined(__clang__))
    if (level == SimdLevel::Avx512) {
        scale_avx512(buf, n, scale);
        return;
    }
    if (level == SimdLevel::Avx2) {
        scale_avx2(buf, n, scale);
        return;
    }
#else
    (void)level;
#endif
    for (size_t i = 0; i < n; ++i) {
        buf[i] = mul_mod(buf[i], scale);
    }
}

} // namespace llv
