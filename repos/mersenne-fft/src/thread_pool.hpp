#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fstream>
#include <set>
#include <string>
#include <filesystem>
#endif

namespace llv {

inline unsigned detect_physical_cores() {
#if defined(_WIN32)
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len > 0) {
        std::vector<std::byte> buf(len);
        if (GetLogicalProcessorInformationEx(
                RelationProcessorCore,
                reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),
                &len)) {
            unsigned cores = 0;
            DWORD offset = 0;
            while (offset < len) {
                auto* info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(
                    buf.data() + offset);
                if (info->Relationship == RelationProcessorCore) {
                    ++cores;
                }
                offset += info->Size;
            }
            if (cores > 0) return cores;
        }
    }
#elif defined(__linux__)
    namespace fs = std::filesystem;
    std::error_code ec;
    std::set<std::pair<std::string, std::string>> unique_cores;
    for (const auto& entry : fs::directory_iterator("/sys/devices/system/cpu", ec)) {
        auto name = entry.path().filename().string();
        if (name.rfind("cpu", 0) != 0 || name.size() <= 3) continue;
        if (name[3] < '0' || name[3] > '9') continue;
        std::ifstream pkg(entry.path() / "topology/physical_package_id");
        std::ifstream cid(entry.path() / "topology/core_id");
        std::string p_str, c_str;
        if (std::getline(pkg, p_str) && std::getline(cid, c_str)) {
            unique_cores.emplace(p_str, c_str);
        }
    }
    if (!unique_cores.empty()) {
        return static_cast<unsigned>(unique_cores.size());
    }
#endif
    unsigned hc = std::thread::hardware_concurrency();
    return hc > 0 ? hc : 1;
}

class ThreadPool {
public:
    explicit ThreadPool(unsigned num_threads = 0)
        : num_threads_(num_threads == 0 ? detect_physical_cores() : num_threads) {
        if (num_threads_ < 1) num_threads_ = 1;
        if (num_threads_ > 1) {
            workers_.reserve(num_threads_ - 1);
            for (unsigned i = 1; i < num_threads_; ++i) {
                workers_.emplace_back([this, i](std::stop_token st) {
                    worker_loop(i, st);
                });
            }
        }
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stop_ = true;
            ++epoch_;
        }
        cv_work_.notify_all();
        workers_.clear(); // jthreads join automatically
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    unsigned size() const noexcept { return num_threads_; }

    template <typename Fn>
    void parallel_for(size_t total, Fn&& fn) {
        if (total == 0) return;
        if (num_threads_ == 1 || total == 1) {
            fn(size_t{0}, total);
            return;
        }

        const unsigned active = static_cast<unsigned>(
            total < num_threads_ ? total : num_threads_);
        if (active == 1) {
            fn(size_t{0}, total);
            return;
        }

        std::function<void(size_t, size_t)> task = [&](size_t b, size_t e) {
            fn(b, e);
        };

        {
            std::lock_guard<std::mutex> lk(mtx_);
            task_ = &task;
            total_items_ = total;
            active_workers_ = active;
            remaining_.store(active - 1, std::memory_order_release);
            ++epoch_;
        }
        cv_work_.notify_all();

        // Thread 0 executes its own slice
        run_slice(0, total, active, task);

        // Wait for worker threads
        while (remaining_.load(std::memory_order_acquire) > 0) {
            std::unique_lock<std::mutex> lk(done_mtx_);
            cv_done_.wait(lk, [&] {
                return remaining_.load(std::memory_order_acquire) == 0;
            });
        }
    }

private:
    static void run_slice(unsigned tid, size_t total, unsigned active,
                          const std::function<void(size_t, size_t)>& fn) {
        size_t base = total / active;
        size_t rem = total % active;
        size_t begin = tid * base + (tid < rem ? tid : rem);
        size_t count = base + (tid < rem ? 1 : 0);
        if (count > 0) {
            fn(begin, begin + count);
        }
    }

    void worker_loop(unsigned tid, std::stop_token st) {
        uint64_t seen_epoch = 0;
        while (!st.stop_requested()) {
            const std::function<void(size_t, size_t)>* local_task = nullptr;
            size_t local_total = 0;
            unsigned local_active = 0;

            {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_work_.wait(lk, [&] {
                    return stop_ || epoch_ != seen_epoch;
                });
                if (stop_) return;
                seen_epoch = epoch_;
                local_task = task_;
                local_total = total_items_;
                local_active = active_workers_;
            }

            if (tid < local_active && local_task != nullptr) {
                run_slice(tid, local_total, local_active, *local_task);
                if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard<std::mutex> lk(done_mtx_);
                    cv_done_.notify_one();
                }
            }
        }
    }

    unsigned num_threads_;
    std::vector<std::jthread> workers_;

    std::mutex mtx_;
    std::condition_variable cv_work_;
    std::mutex done_mtx_;
    std::condition_variable cv_done_;

    bool stop_ = false;
    uint64_t epoch_ = 0;
    const std::function<void(size_t, size_t)>* task_ = nullptr;
    size_t total_items_ = 0;
    unsigned active_workers_ = 0;
    std::atomic<unsigned> remaining_{0};
};

} // namespace llv
