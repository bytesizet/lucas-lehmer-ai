#include "checkpoint.hpp"
#include "cli.hpp"
#include "engine.hpp"
#include "engine_ibdwt.hpp"
#include "engine_ref.hpp"
#include "preflight.hpp"
#include "thread_pool.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

std::atomic<bool> g_interrupted{false};

extern "C" void handle_signal(int) {
    g_interrupted.store(true, std::memory_order_release);
}

#if defined(_WIN32)
BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT) {
        g_interrupted.store(true, std::memory_order_release);
        return TRUE;
    }
    return FALSE;
}
#endif

void install_signal_handlers() {
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
#if defined(_WIN32)
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
}

std::string format_hex64(uint64_t v) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << v;
    return oss.str();
}

std::string format_eta(double seconds) {
    if (seconds < 0.0 || !std::isfinite(seconds)) return "0m";
    uint64_t total = static_cast<uint64_t>(seconds);
    uint64_t hours = total / 3600;
    uint64_t mins = (total % 3600) / 60;
    uint64_t secs = total % 60;
    std::ostringstream oss;
    if (hours > 0) {
        oss << hours << "h " << mins << "m";
    } else if (mins > 0) {
        oss << mins << "m " << secs << "s";
    } else {
        oss << secs << "s";
    }
    return oss.str();
}

void emit_json(uint64_t p,
               const std::string& status,
               uint64_t iterations,
               uint64_t fft_len,
               double max_roundoff,
               uint64_t residue_64,
               double elapsed_sec) {
    std::cout << "{\n"
              << "  \"p\": " << p << ",\n"
              << "  \"status\": \"" << status << "\",\n"
              << "  \"iterations\": " << iterations << ",\n"
              << "  \"fft_len\": " << fft_len << ",\n"
              << "  \"max_roundoff\": " << std::fixed << std::setprecision(4) << max_roundoff << ",\n"
              << "  \"residue_64\": \"" << format_hex64(residue_64) << "\",\n"
              << "  \"elapsed_sec\": " << std::fixed << std::setprecision(1) << elapsed_sec << "\n"
              << "}\n";
}

int run_ll_loop(const llv::RunConfig& cfg,
                llv::SquaringEngine& engine,
                uint64_t p,
                uint64_t start_iter,
                bool& slot_b) {
    const uint64_t total_iters = p - 2;
    auto t_start = std::chrono::steady_clock::now();
    auto t_last_log = t_start;
    auto t_last_ckpt = t_start;

    for (uint64_t iter = start_iter; iter < total_iters; ++iter) {
        engine.square_sub_2();
        uint64_t completed = iter + 1;

        if ((completed % cfg.verify_every == 0 || completed == total_iters) &&
            engine.max_roundoff() > 0.40) {
            std::cerr << "\n[ERROR] Roundoff exceeded 0.40 (" << engine.max_roundoff()
                      << ") at iter " << completed << "\n";
            return 2;
        }

        auto now = std::chrono::steady_clock::now();

        if (g_interrupted.load(std::memory_order_acquire)) {
            if (cfg.engine == llv::EngineKind::Ibdwt) {
                auto ckpt_file = llv::checkpoint_slot_path(cfg.checkpoint_dir, p, slot_b);
                llv::write_checkpoint(ckpt_file, p, completed, engine.fft_len(),
                                      engine.max_roundoff(), engine.raw_state());
                std::cerr << "\n[INTERRUPTED] Saved checkpoint at iter " << completed
                          << " to " << ckpt_file.string() << "\n";
            }
            return 3;
        }

        double since_log = std::chrono::duration<double>(now - t_last_log).count();
        if (since_log >= 1.0 || completed == total_iters) {
            double elapsed = std::chrono::duration<double>(now - t_start).count();
            uint64_t done_this_run = completed - start_iter;
            double rate = elapsed > 0.0 ? static_cast<double>(done_this_run) / elapsed : 0.0;
            double pct = 100.0 * static_cast<double>(completed) / static_cast<double>(total_iters);
            double eta = rate > 0.0 ? static_cast<double>(total_iters - completed) / rate : 0.0;

            std::cerr << "\r[p=" << p << "] iter " << completed << "/" << total_iters
                      << " (" << std::fixed << std::setprecision(2) << pct << "%) | "
                      << std::setprecision(1) << rate << " it/s | max_err="
                      << std::setprecision(3) << engine.max_roundoff()
                      << " | ETA " << format_eta(eta) << "   " << std::flush;
            t_last_log = now;
        }

        if (cfg.engine == llv::EngineKind::Ibdwt && cfg.checkpoint_interval_sec > 0) {
            double since_ckpt = std::chrono::duration<double>(now - t_last_ckpt).count();
            if (since_ckpt >= static_cast<double>(cfg.checkpoint_interval_sec)) {
                auto ckpt_file = llv::checkpoint_slot_path(cfg.checkpoint_dir, p, slot_b);
                llv::write_checkpoint(ckpt_file, p, completed, engine.fft_len(),
                                      engine.max_roundoff(), engine.raw_state());
                slot_b = !slot_b;
                t_last_ckpt = now;
            }
        }
    }
    std::cerr << "\n";

    auto t_end = std::chrono::steady_clock::now();
    double elapsed_sec = std::chrono::duration<double>(t_end - t_start).count();
    bool prime = engine.is_zero();
    uint64_t res64 = engine.residue_64();
    std::string status = prime ? "prime" : "composite";

    if (cfg.json) {
        emit_json(p, status, total_iters, engine.fft_len(),
                  engine.max_roundoff(), res64, elapsed_sec);
    } else {
        std::cout << "M" << p << " is " << (prime ? "PRIME" : "COMPOSITE")
                  << " (residue_64=" << format_hex64(res64)
                  << ", max_roundoff=" << std::fixed << std::setprecision(4)
                  << engine.max_roundoff()
                  << ", elapsed=" << std::setprecision(2) << elapsed_sec << "s)\n";
    }

    return prime ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    install_signal_handlers();

    llv::RunConfig cfg;
    try {
        cfg = llv::parse_cli(argc, argv);
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        llv::print_usage(std::cerr);
        return 2;
    }

    try {
        if (cfg.cmd == llv::Command::Info) {
            std::filesystem::path resolved;
            auto ckpt = llv::load_checkpoint_auto(cfg.ckpt_path, &resolved);
            if (cfg.json) {
                std::cout << "{\n"
                          << "  \"file\": \"" << resolved.generic_string() << "\",\n"
                          << "  \"p\": " << ckpt.header.p << ",\n"
                          << "  \"iteration\": " << ckpt.header.iteration << ",\n"
                          << "  \"fft_len\": " << ckpt.header.fft_len << ",\n"
                          << "  \"max_roundoff\": " << std::fixed << std::setprecision(4)
                          << ckpt.header.max_roundoff << ",\n"
                          << "  \"payload_bytes\": " << ckpt.header.payload_bytes << "\n"
                          << "}\n";
            } else {
                std::cout << "Checkpoint: " << resolved.string() << "\n"
                          << "  p            : " << ckpt.header.p << "\n"
                          << "  iteration    : " << ckpt.header.iteration << "\n"
                          << "  fft_len      : " << ckpt.header.fft_len << "\n"
                          << "  max_roundoff : " << std::fixed << std::setprecision(4)
                          << ckpt.header.max_roundoff << "\n"
                          << "  payload_bytes: " << ckpt.header.payload_bytes << "\n";
            }
            return 0;
        }

        if (cfg.cmd == llv::Command::Bench) {
            if (!llv::validate_exponent(cfg.p)) {
                std::cerr << "Error: exponent p=" << cfg.p << " must be a prime > 2\n";
                return 2;
            }
            if (cfg.engine == llv::EngineKind::Ref && cfg.p > 100000) {
                std::cerr << "Error: ref engine rejected for p > 100000\n";
                return 2;
            }

            llv::ThreadPool pool(cfg.threads);
            std::unique_ptr<llv::SquaringEngine> engine;
            if (cfg.engine == llv::EngineKind::Ref) {
                engine = std::make_unique<llv::ReferenceEngine>(cfg.p);
            } else {
                engine = std::make_unique<llv::IbdwtCpuEngine>(cfg.p, cfg.fft_len, &pool);
            }

            auto t0 = std::chrono::steady_clock::now();
            for (uint64_t it = 0; it < cfg.bench_iters; ++it) {
                engine->square_sub_2();
                if (engine->max_roundoff() > 0.40) {
                    std::cerr << "Error: roundoff exceeded 0.40 (" << engine->max_roundoff() << ")\n";
                    return 2;
                }
                if (g_interrupted.load(std::memory_order_acquire)) {
                    return 3;
                }
            }
            auto t1 = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(t1 - t0).count();
            double it_per_sec = elapsed > 0.0 ? static_cast<double>(cfg.bench_iters) / elapsed : 0.0;

            if (cfg.json) {
                emit_json(cfg.p, "bench", cfg.bench_iters, engine->fft_len(),
                          engine->max_roundoff(), engine->residue_64(), elapsed);
            } else {
                std::cout << "Bench p=" << cfg.p << " | threads=" << pool.size()
                          << " | fft_len=" << engine->fft_len()
                          << " | iters=" << cfg.bench_iters
                          << " | " << std::fixed << std::setprecision(2) << it_per_sec << " it/s"
                          << " | max_roundoff=" << std::setprecision(4) << engine->max_roundoff()
                          << " | elapsed=" << std::setprecision(2) << elapsed << "s\n";
            }
            return 0;
        }

        if (cfg.cmd == llv::Command::Resume) {
            std::filesystem::path resolved;
            auto ckpt = llv::load_checkpoint_auto(cfg.ckpt_path, &resolved);
            if (!llv::validate_exponent(ckpt.header.p)) {
                std::cerr << "Error: invalid exponent in checkpoint: " << ckpt.header.p << "\n";
                return 2;
            }
            if (cfg.fft_len != 0 && cfg.fft_len != ckpt.header.fft_len) {
                std::cerr << "Error: --fft-len (" << cfg.fft_len
                          << ") does not match checkpoint fft_len (" << ckpt.header.fft_len << ")\n";
                return 2;
            }

            llv::ThreadPool pool(cfg.threads);
            auto engine = std::make_unique<llv::IbdwtCpuEngine>(
                ckpt.header.p, ckpt.header.fft_len, &pool);
            engine->load_state(ckpt.payload);
            engine->set_max_roundoff(ckpt.header.max_roundoff);

            bool slot_b = resolved.filename().string().rfind(".ckpt.a") != std::string::npos;
            return run_ll_loop(cfg, *engine, ckpt.header.p, ckpt.header.iteration, slot_b);
        }

        // Command::Test
        if (!llv::validate_exponent(cfg.p)) {
            std::cerr << "Error: exponent p=" << cfg.p << " must be a prime > 2\n";
            return 2;
        }
        if (cfg.engine == llv::EngineKind::Ref && cfg.p > 100000) {
            std::cerr << "Error: ref engine rejected for p > 100000\n";
            return 2;
        }

        llv::ThreadPool pool(cfg.threads);
        std::unique_ptr<llv::SquaringEngine> engine;
        if (cfg.engine == llv::EngineKind::Ref) {
            engine = std::make_unique<llv::ReferenceEngine>(cfg.p);
        } else {
            engine = std::make_unique<llv::IbdwtCpuEngine>(cfg.p, cfg.fft_len, &pool);
        }

        bool slot_b = false;
        return run_ll_loop(cfg, *engine, cfg.p, 0, slot_b);

    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 2;
    }
}
