#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace llv::engine {

/// Persistent std::jthread worker pool for parallel range execution.
class ThreadPool {
public:
    explicit ThreadPool(size_t num_threads)
        : num_threads_(std::max<size_t>(1, num_threads)) {
        if (num_threads_ > 1) {
            workers_.reserve(num_threads_ - 1);
            for (size_t i = 0; i < num_threads_ - 1; ++i) {
                workers_.emplace_back([this, tid = i + 1](std::stop_token st) {
                    worker_loop(tid, st);
                });
            }
        }
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
            ++epoch_;
        }
        cv_work_.notify_all();
        workers_.clear();
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    size_t num_threads() const noexcept { return num_threads_; }

    /// Execute fn(begin, end) across [0, count) partitioned among threads.
    template <typename Func>
    void parallel_for(size_t count, const Func& fn) {
        if (count == 0) {
            return;
        }
        if (num_threads_ == 1 || count == 1) {
            fn(0, count);
            return;
        }

        const size_t active = std::min(num_threads_, count);
        std::function<void(size_t, size_t, size_t)> task = [&](size_t tid, size_t total_threads, size_t total_count) {
            if (tid >= total_threads) {
                return;
            }
            const size_t base = total_count / total_threads;
            const size_t rem = total_count % total_threads;
            const size_t begin = tid * base + std::min(tid, rem);
            const size_t end = begin + base + (tid < rem ? 1 : 0);
            if (begin < end) {
                fn(begin, end);
            }
        };

        {
            std::lock_guard<std::mutex> lk(mu_);
            current_task_ = &task;
            current_active_ = active;
            current_count_ = count;
            remaining_.store(static_cast<int>(num_threads_ - 1), std::memory_order_release);
            ++epoch_;
        }
        cv_work_.notify_all();

        // Main thread runs tid = 0
        task(0, active, count);

        // Wait for all worker threads to finish this epoch
        std::unique_lock<std::mutex> lk(mu_);
        cv_done_.wait(lk, [this] {
            return remaining_.load(std::memory_order_acquire) == 0;
        });
        current_task_ = nullptr;
    }

private:
    void worker_loop(size_t tid, std::stop_token st) {
        uint64_t seen_epoch = 0;
        while (!st.stop_requested()) {
            std::function<void(size_t, size_t, size_t)>* task_ptr = nullptr;
            size_t active = 0;
            size_t count = 0;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_work_.wait(lk, [&] {
                    return stop_ || st.stop_requested() || epoch_ != seen_epoch;
                });
                if (stop_ || st.stop_requested()) {
                    return;
                }
                seen_epoch = epoch_;
                task_ptr = current_task_;
                active = current_active_;
                count = current_count_;
            }

            if (task_ptr) {
                (*task_ptr)(tid, active, count);
            }

            if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(mu_);
                cv_done_.notify_one();
            }
        }
    }

    size_t num_threads_;
    std::mutex mu_;
    std::condition_variable cv_work_;
    std::condition_variable cv_done_;
    bool stop_ = false;
    uint64_t epoch_ = 0;
    std::atomic<int> remaining_{0};
    std::function<void(size_t, size_t, size_t)>* current_task_ = nullptr;
    size_t current_active_ = 0;
    size_t current_count_ = 0;
    std::vector<std::jthread> workers_;
};

} // namespace llv::engine
