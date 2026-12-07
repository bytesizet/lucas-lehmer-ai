#include "test_harness.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

int run_cmd(const std::string& cmd, std::string* out = nullptr) {
#if defined(_WIN32)
    std::string full = "\"" + cmd + " 2>&1\"";
    FILE* pipe = _popen(full.c_str(), "r");
#else
    std::string full = cmd + " 2>&1";
    FILE* pipe = popen(full.c_str(), "r");
#endif
    if (!pipe) {
        return -1;
    }
    char buf[512];
    std::string captured;
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        captured += buf;
    }
#if defined(_WIN32)
    int rc = _pclose(pipe);
#else
    int rc = pclose(pipe);
#endif
    if (out) {
        *out = captured;
    }
    return rc;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: test_cli_integration <path-to-llv>\n";
        return 2;
    }
    const std::string llv = argv[1];
    const auto temp_dir = std::filesystem::temp_directory_path() / "llv_test_cli_int";
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    // 1. Prime Mersenne test (p = 127) with --json -> exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 127 --threads 2 --json", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("\"exponent\":127") != std::string::npos);
        LLV_CHECK(out.find("\"mersenne_prime\":true") != std::string::npos);
        LLV_CHECK(out.find("\"status\":\"prime\"") != std::string::npos);
    }

    // 2. Composite Mersenne test (p = 23) -> exit 1
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 23 --threads 2", &out);
        LLV_CHECK_EQ(rc, 1);
        LLV_CHECK(out.find("COMPOSITE") != std::string::npos);
    }

    // 3. Invalid / composite exponent (p = 100000000) -> exit 2
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 100000000", &out);
        LLV_CHECK_EQ(rc, 2);
    }

    // 4. Signal interruption + resume integration test
#if defined(_WIN32)
    {
        // Run p = 19937 with 1 thread so it runs long enough (~5s) to be interrupted mid-run
        std::string cmd_line = "\"" + llv + "\" test 19937 --threads 1 --check-interval 0 --checkpoint-dir \"" +
                               temp_dir.string() + "\"";
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<char> mutable_cmd(cmd_line.begin(), cmd_line.end());
        mutable_cmd.push_back('\0');

        BOOL created = CreateProcessA(
            nullptr,
            mutable_cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NEW_PROCESS_GROUP,
            nullptr,
            nullptr,
            &si,
            &pi);
        LLV_CHECK(created == TRUE);

        if (created) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            BOOL sent = GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId);
            LLV_CHECK(sent == TRUE);

            DWORD wait_rc = WaitForSingleObject(pi.hProcess, 15000);
            LLV_CHECK_EQ(wait_rc, WAIT_OBJECT_0);

            DWORD exit_code = 999;
            GetExitCodeProcess(pi.hProcess, &exit_code);
            LLV_CHECK_EQ(exit_code, 2UL);

            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);

            // Verify checkpoint exists, inspect with `llv info`, then `llv resume` to completion!
            const auto ckpt_a = temp_dir / "19937.ckpt.a";
            LLV_CHECK(std::filesystem::exists(ckpt_a));

            std::string info_out;
            int info_rc = run_cmd("\"" + llv + "\" info \"" + ckpt_a.string() + "\" --json", &info_out);
            LLV_CHECK_EQ(info_rc, 0);
            LLV_CHECK(info_out.find("\"exponent\":19937") != std::string::npos);

            std::string resume_out;
            int resume_rc = run_cmd(
                "\"" + llv + "\" resume \"" + ckpt_a.string() + "\" --threads 8 --check-interval 0 --json",
                &resume_out);
            LLV_CHECK_EQ(resume_rc, 0);
            LLV_CHECK(resume_out.find("\"status\":\"prime\"") != std::string::npos);

            std::string resume_gmp_out;
            int resume_gmp_rc = run_cmd(
                "\"" + llv + "\" resume \"" + ckpt_a.string() + "\" --gmp --check-interval 0 --json",
                &resume_gmp_out);
            LLV_CHECK_EQ(resume_gmp_rc, 0);
            LLV_CHECK(resume_gmp_out.find("\"status\":\"prime\"") != std::string::npos);
        }
    }
#endif

    // 5. Corrupt checkpoint -> `llv info` exits with code 2
    {
        const auto bad_ckpt = temp_dir / "bad.ckpt";
        {
            std::ofstream ofs(bad_ckpt, std::ios::binary);
            ofs << "NOT_A_VALID_CHECKPOINT";
        }
        std::string out;
        int rc = run_cmd("\"" + llv + "\" info \"" + bad_ckpt.string() + "\"", &out);
        LLV_CHECK_EQ(rc, 2);
    }

    // 6. Proth448 bench for p = 100,000,007 -> N=1048576, R=1024, C=1024, exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench 100000007 --field proth448 --iterations 1 --json", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("\"field\":\"proth448\"") != std::string::npos);
        LLV_CHECK(out.find("\"N\":1048576") != std::string::npos);
        LLV_CHECK(out.find("\"R\":1024") != std::string::npos);
        LLV_CHECK(out.find("\"C\":1024") != std::string::npos);
    }

    // 7. Proth448 test for p = 127 -> exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 127 --field proth448", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("PRIME") != std::string::npos);
    }

    // 8. Proth832 bench for p = 100,000,007 -> N=524288, R=512, C=1024, exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench 100000007 --field proth832 --iterations 1 --json", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("\"field\":\"proth832\"") != std::string::npos);
        LLV_CHECK(out.find("\"N\":524288") != std::string::npos);
        LLV_CHECK(out.find("\"R\":512") != std::string::npos);
        LLV_CHECK(out.find("\"C\":1024") != std::string::npos);
    }

    // 9. Proth832 test for p = 127 -> exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 127 --field proth832", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("PRIME") != std::string::npos);
    }

    // 10. Invalid --field value -> exit 2
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench --field invalid", &out);
        LLV_CHECK_EQ(rc, 2);
    }

    // 11. --matrix-mode 1d on bench -> R=1, C=N, and JSON operation-count fields
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench 100000007 --field proth448 --matrix-mode 1d --iterations 1 --json", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("\"field\":\"proth448\"") != std::string::npos);
        LLV_CHECK(out.find("\"matrix_mode\":\"1d\"") != std::string::npos);
        LLV_CHECK(out.find("\"N\":1048576") != std::string::npos);
        LLV_CHECK(out.find("\"R\":1") != std::string::npos);
        LLV_CHECK(out.find("\"C\":1048576") != std::string::npos);
        LLV_CHECK(out.find("\"field_muls\":23068672") != std::string::npos);
        LLV_CHECK(out.find("\"field_adds\":41943040") != std::string::npos);
        LLV_CHECK(out.find("\"u64_muls\":1660944384") != std::string::npos);
    }

    // 12. --matrix-mode 1d on test -> exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 127 --matrix-mode 1d", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("PRIME") != std::string::npos);
    }

    // 13. Invalid --matrix-mode value -> exit 2
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench --matrix-mode 3d", &out);
        LLV_CHECK_EQ(rc, 2);
    }

    // 14. GMP test for prime p = 127 -> exit 0
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 127 --gmp", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("PRIME") != std::string::npos);
    }

    // 15. GMP test for composite p = 11 -> exit 1
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 11 --gmp", &out);
        LLV_CHECK_EQ(rc, 1);
        LLV_CHECK(out.find("COMPOSITE") != std::string::npos);
    }

    // 16. GMP bench for p = 127 -> exit 0, field=gmp, zero NTT op counts
    {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" bench 127 --gmp --iterations 5 --json", &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("\"field\":\"gmp\"") != std::string::npos);
        LLV_CHECK(out.find("\"field_muls\":0") != std::string::npos);
        LLV_CHECK(out.find("\"field_adds\":0") != std::string::npos);
        LLV_CHECK(out.find("\"u64_muls\":0") != std::string::npos);
    }

    // 17. GMP test for p = 11213 with --karatsuba-levels 1, 2, 3 -> exit 0
    for (int level : {1, 2, 3}) {
        std::string out;
        int rc = run_cmd("\"" + llv + "\" test 11213 --gmp --karatsuba-levels " + std::to_string(level), &out);
        LLV_CHECK_EQ(rc, 0);
        LLV_CHECK(out.find("PRIME") != std::string::npos);
    }

    // 18. Invalid or missing --karatsuba-levels -> exit 2
    {
        std::string out;
        LLV_CHECK_EQ(run_cmd("\"" + llv + "\" test 11213 --gmp --karatsuba-levels abc", &out), 2);
        LLV_CHECK_EQ(run_cmd("\"" + llv + "\" test 11213 --gmp --karatsuba-levels -1", &out), 2);
        LLV_CHECK_EQ(run_cmd("\"" + llv + "\" test 11213 --gmp --karatsuba-levels", &out), 2);
    }

    std::filesystem::remove_all(temp_dir, ec);
    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
