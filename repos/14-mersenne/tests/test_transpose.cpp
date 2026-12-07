#include "engine/proth448.hpp"
#include "engine/thread_pool.hpp"
#include "engine/transpose.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::engine;

int main() {
    // Test 4096 x 4096 round-trip transpose with 1 and 8 threads
    constexpr size_t R = 4096;
    constexpr size_t C = 4096;
    std::vector<uint64_t> src(R * C);
    std::vector<uint64_t> tmp(R * C);
    std::vector<uint64_t> dst(R * C);

    for (size_t i = 0; i < R * C; ++i) {
        src[i] = i * 6364136223846793005ULL + 1442695040888963407ULL;
    }

    for (size_t threads : {size_t{1}, size_t{8}}) {
        ThreadPool pool(threads);
        transpose_blocked(src.data(), tmp.data(), R, C, pool);
        // Spot check transposed element
        LLV_CHECK_EQ(tmp[17 * R + 42], src[42 * C + 17]);
        transpose_blocked(tmp.data(), dst.data(), C, R, pool);
        LLV_CHECK(dst == src);
    }

    // Rectangular transpose test (e.g. 2048 x 4096)
    {
        constexpr size_t RR = 2048;
        constexpr size_t CC = 4096;
        std::vector<uint64_t> r_src(RR * CC);
        std::vector<uint64_t> r_tmp(RR * CC);
        std::vector<uint64_t> r_dst(RR * CC);
        for (size_t i = 0; i < RR * CC; ++i) {
            r_src[i] = i + 1;
        }
        ThreadPool pool(4);
        transpose_blocked(r_src.data(), r_tmp.data(), RR, CC, pool);
        LLV_CHECK_EQ(r_tmp[3000 * RR + 123], r_src[123 * CC + 3000]);
        transpose_blocked(r_tmp.data(), r_dst.data(), CC, RR, pool);
        LLV_CHECK(r_dst == r_src);
    }

    // Field448 (64-byte) transpose test (1024 x 1024)
    {
        constexpr size_t FR = 1024;
        constexpr size_t FC = 1024;
        std::vector<proth448::Field448> f_src(FR * FC);
        std::vector<proth448::Field448> f_tmp(FR * FC);
        std::vector<proth448::Field448> f_dst(FR * FC);
        for (size_t i = 0; i < FR * FC; ++i) {
            f_src[i] = proth448::Field448{{i, i * 3 + 1, 0, 0, 0, 0, 0, i % 25}};
        }
        ThreadPool pool(4);
        transpose_blocked(f_src.data(), f_tmp.data(), FR, FC, pool);
        LLV_CHECK(f_tmp[77 * FR + 13] == f_src[13 * FC + 77]);
        transpose_blocked(f_tmp.data(), f_dst.data(), FC, FR, pool);
        LLV_CHECK(f_dst == f_src);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
