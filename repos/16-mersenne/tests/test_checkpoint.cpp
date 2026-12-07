#include "checkpoint/checkpoint.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace llv::checkpoint;
using namespace llv::preflight;

int main() {
    const auto temp_dir = std::filesystem::temp_directory_path() / "llv_test_ckpt";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    auto pf = validate_and_size(127ULL);
    LLV_CHECK(pf.ok);

    DualSlotCheckpointer ckpt(temp_dir, 127ULL);
    std::vector<uint64_t> limbs_a(pf.params.L, 0ULL);
    limbs_a[0] = 42ULL;
    auto w1 = ckpt.save(pf.params, 10ULL, limbs_a);
    LLV_CHECK(w1.ok);
    LLV_CHECK_EQ(w1.written_path.filename().string(), std::string("127.ckpt.a"));

    std::vector<uint64_t> limbs_b(pf.params.L, 0ULL);
    limbs_b[0] = 99ULL;
    auto w2 = ckpt.save(pf.params, 20ULL, limbs_b);
    LLV_CHECK(w2.ok);
    LLV_CHECK_EQ(w2.written_path.filename().string(), std::string("127.ckpt.b"));

    // Latest valid should be iteration 20 (slot b)
    auto latest = ckpt.load_latest_valid();
    LLV_CHECK(latest.ok);
    LLV_CHECK_EQ(latest.data.header.iteration, 20ULL);
    LLV_CHECK_EQ(latest.data.limbs[0], 99ULL);

    // Corrupt slot b (simulating mid-write / disk corruption) -> must reject slot b and recover slot a!
    {
        std::fstream fs(ckpt.slot_b_path(), std::ios::in | std::ios::out | std::ios::binary);
        LLV_CHECK(fs.is_open());
        fs.seekp(10, std::ios::beg);
        char bad = 0x7F;
        fs.write(&bad, 1);
    }

    auto bad_read = read_checkpoint(ckpt.slot_b_path());
    LLV_CHECK(!bad_read.ok);

    auto recovered = ckpt.load_latest_valid();
    LLV_CHECK(recovered.ok);
    LLV_CHECK_EQ(recovered.data.header.iteration, 10ULL);
    LLV_CHECK_EQ(recovered.data.limbs[0], 42ULL);

    // Corrupt payload of slot a -> both fail
    {
        std::fstream fs(ckpt.slot_a_path(), std::ios::in | std::ios::out | std::ios::binary);
        LLV_CHECK(fs.is_open());
        fs.seekp(-1, std::ios::end);
        char bad = 0x55;
        fs.write(&bad, 1);
    }
    LLV_CHECK(!read_checkpoint(ckpt.slot_a_path()).ok);
    LLV_CHECK(!ckpt.load_latest_valid().ok);

    std::filesystem::remove_all(temp_dir, ec);
    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
