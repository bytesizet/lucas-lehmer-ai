#include "llv/checkpoint.hpp"
#include "llv/goldilocks.hpp"
#include "llv/math_utils.hpp"
#include "llv/ntt_engine.hpp"
#include "llv/runner.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <vector>

#define LLV_CHECK(cond)                                                          \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "CHECK FAILED at line " << __LINE__ << ": " #cond "\n"; \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

using namespace llv;

namespace {

uint64_t ref_mul_mod(uint64_t a, uint64_t b) {
#if defined(__SIZEOF_INT128__)
    __extension__ unsigned __int128 prod = static_cast<unsigned __int128>(a) * b;
    return static_cast<uint64_t>(prod % GOLDILOCKS_Q);
#else
    return mul_mod_u64(a, b, GOLDILOCKS_Q);
#endif
}

void test_goldilocks_arithmetic() {
    std::vector<uint64_t> edges = {
        0ULL, 1ULL, 2ULL, 7ULL,
        0xFFFFFFFFULL, 0x100000000ULL,
        GOLDILOCKS_Q - 2, GOLDILOCKS_Q - 1,
        GOLDILOCKS_Q, GOLDILOCKS_Q + 1,
        0xFFFFFFFFFFFFFFFFULL
    };

    std::mt19937_64 rng(0x123456789ABCDEF0ULL);
    for (int i = 0; i < 2000; ++i) {
        edges.push_back(rng());
    }

    for (uint64_t a : edges) {
        for (uint64_t b : {uint64_t{0}, uint64_t{1}, GOLDILOCKS_Q - 1, uint64_t{0xFFFFFFFFFFFFFFFFULL}, rng()}) {
            uint64_t expected_mul = ref_mul_mod(a, b);
            uint64_t actual_mul = mul_mod(a, b);
            LLV_CHECK(actual_mul == expected_mul);

            uint64_t am = a % GOLDILOCKS_Q;
            uint64_t bm = b % GOLDILOCKS_Q;
            __extension__ unsigned __int128 sum = static_cast<unsigned __int128>(am) + bm;
            uint64_t expected_add = static_cast<uint64_t>(sum % GOLDILOCKS_Q);
            LLV_CHECK(add_mod(am, bm) == expected_add);

            uint64_t expected_sub = (am >= bm) ? (am - bm) : (GOLDILOCKS_Q - (bm - am));
            LLV_CHECK(sub_mod(am, bm) == expected_sub);
        }
    }

    // Test SIMD pointwise_square_mod and scale_mod against scalar
    for (SimdLevel lvl : {SimdLevel::Scalar, SimdLevel::Avx2, SimdLevel::Avx512}) {
        if (lvl == SimdLevel::Avx2 && detect_simd_level() == SimdLevel::Scalar) continue;
        if (lvl == SimdLevel::Avx512 && detect_simd_level() != SimdLevel::Avx512) continue;

        std::vector<uint64_t> v(137);
        for (size_t i = 0; i < v.size(); ++i) {
            v[i] = (i < 10) ? (edges[i] % GOLDILOCKS_Q) : (rng() % GOLDILOCKS_Q);
        }
        std::vector<uint64_t> v_sq = v;
        pointwise_square_mod(v_sq.data(), v_sq.size(), lvl);
        for (size_t i = 0; i < v.size(); ++i) {
            LLV_CHECK(v_sq[i] == ref_mul_mod(v[i], v[i]));
        }

        uint64_t s = rng() % GOLDILOCKS_Q;
        std::vector<uint64_t> v_sc = v;
        scale_mod(v_sc.data(), v_sc.size(), s, lvl);
        for (size_t i = 0; i < v.size(); ++i) {
            LLV_CHECK(v_sc[i] == ref_mul_mod(v[i], s));
        }
    }
    std::cout << "[PASS] Goldilocks arithmetic & SIMD kernels\n";
}

void test_ntt_1d_roundtrip() {
    std::mt19937_64 rng(0xCAFEBABEULL);
    for (int k = 4; k <= 14; ++k) {
        size_t n = size_t{1} << k;
        std::vector<uint64_t> roots(n, 1), inv_roots(n, 1);
        std::vector<size_t> bitrev(n, 0);
        for (size_t i = 0; i < n; ++i) {
            size_t rev = 0;
            for (int b = 0; b < k; ++b) {
                if ((i >> b) & 1) rev |= size_t{1} << (k - 1 - b);
            }
            bitrev[i] = rev;
        }
        uint64_t w_n = pow_mod(GOLDILOCKS_G, (GOLDILOCKS_Q - 1ULL) / n);
        uint64_t inv_w_n = inv_mod(w_n);
        for (size_t half = 1; half < n; half <<= 1) {
            uint64_t step = pow_mod(w_n, n / (2 * half));
            uint64_t inv_step = pow_mod(inv_w_n, n / (2 * half));
            uint64_t cur = 1, inv_cur = 1;
            for (size_t j = 0; j < half; ++j) {
                roots[half + j] = cur;
                inv_roots[half + j] = inv_cur;
                cur = mul_mod(cur, step);
                inv_cur = mul_mod(inv_cur, inv_step);
            }
        }

        std::vector<uint64_t> orig(n);
        for (size_t i = 0; i < n; ++i) orig[i] = rng() % GOLDILOCKS_Q;
        std::vector<uint64_t> work = orig;

        ntt_1d_dit(work.data(), n, roots.data(), bitrev.data());
        intt_1d_dit(work.data(), n, inv_roots.data(), bitrev.data(), inv_mod(n));
        LLV_CHECK(work == orig);
    }
    std::cout << "[PASS] 1D NTT/INTT roundtrip (2^4 .. 2^14)\n";
}

void test_fold_and_sub2_edges() {
    // Case 1: p = 13, b = 4 -> L = 4, top_bits = 1. M_13 = 8191.
    // Input conv_buf = 0 -> (0 - 2) mod 8191 = 8189.
    {
        uint64_t p = 13;
        uint32_t b = 4;
        uint64_t L = 4;
        std::vector<uint64_t> conv(2 * L, 0);
        std::vector<uint64_t> limbs(L, 0);
        FourStepNttEngine::carry_fold_sub2(conv.data(), limbs, p, b, L);
        uint64_t val = limbs[0] | (limbs[1] << 4) | (limbs[2] << 8) | (limbs[3] << 12);
        LLV_CHECK(val == 8189);
    }
    // Case 2: conv_buf = 1 -> (1 - 2) mod 8191 = 8190.
    {
        uint64_t p = 13;
        uint32_t b = 4;
        uint64_t L = 4;
        std::vector<uint64_t> conv(2 * L, 0);
        conv[0] = 1;
        std::vector<uint64_t> limbs(L, 0);
        FourStepNttEngine::carry_fold_sub2(conv.data(), limbs, p, b, L);
        uint64_t val = limbs[0] | (limbs[1] << 4) | (limbs[2] << 8) | (limbs[3] << 12);
        LLV_CHECK(val == 8190);
    }
    // Case 3: conv_buf = M_13 + 2 = 8193 -> (8193 - 2) mod 8191 = 0 (canonicalized from M_p -> 0).
    {
        uint64_t p = 13;
        uint32_t b = 4;
        uint64_t L = 4;
        std::vector<uint64_t> conv(2 * L, 0);
        conv[0] = 8193;
        std::vector<uint64_t> limbs(L, 0);
        FourStepNttEngine::carry_fold_sub2(conv.data(), limbs, p, b, L);
        for (uint64_t v : limbs) LLV_CHECK(v == 0);
    }
    // Case 4: Borrow across limb 0: conv_buf = 16 -> 16 - 2 = 14.
    {
        uint64_t p = 13;
        uint32_t b = 4;
        uint64_t L = 4;
        std::vector<uint64_t> conv(2 * L, 0);
        conv[1] = 1; // 16
        std::vector<uint64_t> limbs(L, 0);
        FourStepNttEngine::carry_fold_sub2(conv.data(), limbs, p, b, L);
        LLV_CHECK(limbs[0] == 14 && limbs[1] == 0 && limbs[2] == 0 && limbs[3] == 0);
    }
    std::cout << "[PASS] Mersenne fold & -2 edge cases\n";
}

void test_crc64() {
    const char* s = "123456789";
    uint64_t crc = crc64_xz(s, 9);
    LLV_CHECK(crc == 0x995DC9BBDF1939FAULL);
    std::cout << "[PASS] CRC-64/XZ check value\n";
}

void test_known_answers() {
    const std::vector<uint64_t> primes = {
        3, 5, 7, 13, 17, 19, 31, 61, 89, 107, 127, 521, 607, 1279,
        2203, 2281, 3217, 4253, 4423, 9689, 9941, 11213, 19937
    };
    const std::vector<uint64_t> composites = {
        4, 11, 15, 23, 29, 37, 41, 43, 47, 53, 59, 67, 71, 73, 79, 83, 97, 101
    };

    RunOptions opts;
    opts.checkpoint_every_sec = 0;
    opts.check_every_iters = 5000;

    for (uint64_t p : primes) {
        auto res = run_test(p, opts);
        LLV_CHECK(res.exit_code == 0 && res.is_prime);
    }
    for (uint64_t p : composites) {
        auto res = run_test(p, opts);
        LLV_CHECK(res.exit_code == 1 && !res.is_prime);
    }
    std::cout << "[PASS] Known-answer tests (23 Mersenne primes, 18 composites)\n";
}

void test_checkpoint_roundtrip() {
    uint64_t p = 11213;
    NttParams params = select_ntt_params(p);
    FourStepNttEngine engine(params, 2);
    std::vector<uint64_t> limbs;
    engine.init_s0(limbs);

    for (uint64_t i = 0; i < 5000; ++i) {
        engine.step(limbs);
    }

    std::filesystem::path tmp_dir = std::filesystem::temp_directory_path() / "llv_test_ckpt";
    std::filesystem::create_directories(tmp_dir);
    auto ckpt_path = checkpoint_slot_path(tmp_dir, p, 0);

    CheckpointData ckpt{p, 5000, params.b, params.L, params.N, limbs};
    write_checkpoint(ckpt_path, ckpt);

    RunOptions opts;
    opts.checkpoint_every_sec = 0;
    opts.check_every_iters = 2000;
    auto res = run_resume(ckpt_path, opts);
    LLV_CHECK(res.exit_code == 0);
    LLV_CHECK(res.is_prime);
    LLV_CHECK(res.iterations == p - 2);
    LLV_CHECK(res.residue_hex == "0000000000000000");

    std::filesystem::remove_all(tmp_dir);
    std::cout << "[PASS] Checkpoint roundtrip (p=11213, split at iter 5000)\n";
}

} // namespace

int main() {
    test_goldilocks_arithmetic();
    test_ntt_1d_roundtrip();
    test_fold_and_sub2_edges();
    test_crc64();
    test_known_answers();
    test_checkpoint_roundtrip();
    std::cout << "All unit & integration tests passed.\n";
    return 0;
}
