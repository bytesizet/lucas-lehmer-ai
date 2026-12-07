#include "checkpoint.hpp"
#include "engine_ibdwt.hpp"
#include "engine_ref.hpp"
#include "preflight.hpp"
#include "thread_pool.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "CHECK failed at line " << __LINE__ << ": " #cond     \
                      << "\n";                                                 \
            std::exit(1);                                                      \
        }                                                                      \
    } while (false)

namespace {

void test_preflight() {
    std::cout << "[test] preflight...\n";
    CHECK(!llv::validate_exponent(0));
    CHECK(!llv::validate_exponent(1));
    CHECK(!llv::validate_exponent(2));
    CHECK(!llv::validate_exponent(4));
    CHECK(!llv::validate_exponent(15));
    CHECK(!llv::validate_exponent(100000001ULL));

    CHECK(llv::validate_exponent(3));
    CHECK(llv::validate_exponent(7));
    CHECK(llv::validate_exponent(19937));
    CHECK(llv::validate_exponent(100000007ULL));

    CHECK(llv::select_fft_len(100000007ULL) == 8388608ULL);
    std::cout << "  PASS\n";
}

void test_engine_equivalence() {
    std::cout << "[test] engine equivalence...\n";
    llv::ThreadPool pool(2);

    const std::vector<uint64_t> primes = {7, 13, 31, 127, 521, 4423, 19937};
    for (uint64_t p : primes) {
        llv::ReferenceEngine ref(p);
        llv::IbdwtCpuEngine ibdwt(p, 0, &pool);
        for (uint64_t it = 0; it < p - 2; ++it) {
            ref.square_sub_2();
            ibdwt.square_sub_2();
        }
        CHECK(ref.is_zero() == true);
        CHECK(ibdwt.is_zero() == true);
        CHECK(ref.residue_64() == ibdwt.residue_64());
        CHECK(ibdwt.max_roundoff() < 0.40);
    }

    const std::vector<uint64_t> composites = {11, 23, 29, 37, 67};
    for (uint64_t p : composites) {
        llv::ReferenceEngine ref(p);
        llv::IbdwtCpuEngine ibdwt(p, 0, &pool);
        for (uint64_t it = 0; it < p - 2; ++it) {
            ref.square_sub_2();
            ibdwt.square_sub_2();
        }
        CHECK(ref.is_zero() == false);
        CHECK(ibdwt.is_zero() == false);
        CHECK(ref.residue_64() == ibdwt.residue_64());
        CHECK(ibdwt.max_roundoff() < 0.40);
    }
    std::cout << "  PASS\n";
}

void test_checkpoint_roundtrip_and_corruption() {
    std::cout << "[test] checkpoint round-trip & corruption rejection...\n";
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "llv_test_ckpt";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    const uint64_t p = 19937;
    llv::ThreadPool pool(2);

    // Run 10000 steps and save checkpoint
    llv::IbdwtCpuEngine eng1(p, 0, &pool);
    for (uint64_t it = 0; it < 10000; ++it) {
        eng1.square_sub_2();
    }
    fs::path ckpt_path = llv::checkpoint_slot_path(tmp_dir, p, false);
    llv::write_checkpoint(ckpt_path, p, 10000, eng1.fft_len(),
                          eng1.max_roundoff(), eng1.raw_state());

    // Load into new engine and finish remaining 9935 steps
    auto loaded = llv::read_checkpoint_file(ckpt_path);
    CHECK(loaded.header.p == p);
    CHECK(loaded.header.iteration == 10000);
    CHECK(loaded.header.fft_len == eng1.fft_len());

    llv::IbdwtCpuEngine eng2(p, loaded.header.fft_len, &pool);
    eng2.load_state(loaded.payload);
    eng2.set_max_roundoff(loaded.header.max_roundoff);
    for (uint64_t it = loaded.header.iteration; it < p - 2; ++it) {
        eng2.square_sub_2();
    }
    CHECK(eng2.is_zero() == true);

    // Compare against ReferenceEngine
    llv::ReferenceEngine ref(p);
    for (uint64_t it = 0; it < p - 2; ++it) {
        ref.square_sub_2();
    }
    CHECK(eng2.residue_64() == ref.residue_64());

    // Corrupt a byte in the saved checkpoint and verify rejection
    {
        std::fstream f(ckpt_path, std::ios::binary | std::ios::in | std::ios::out);
        CHECK(f.is_open());
        f.seekg(80);
        char b = 0;
        f.read(&b, 1);
        b ^= 0x55;
        f.seekp(80);
        f.write(&b, 1);
    }

    bool threw = false;
    try {
        (void)llv::read_checkpoint_file(ckpt_path);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);

    fs::remove_all(tmp_dir, ec);
    std::cout << "  PASS\n";
}

} // namespace

int main() {
    test_preflight();
    test_engine_equivalence();
    test_checkpoint_roundtrip_and_corruption();
    std::cout << "All unit/integration tests passed!\n";
    return 0;
}
