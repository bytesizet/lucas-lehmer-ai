#pragma once

#include <atomic>
#include <filesystem>

namespace llv {

/// Install SIGINT / SIGTERM handlers setting the internal stop flag.
void install_signal_handlers() noexcept;

/// Returns true if SIGINT or SIGTERM was received.
bool stop_requested() noexcept;

/// Reset stop flag (for tests).
void reset_stop_requested() noexcept;

/// Flush file descriptor / handle to stable storage and close it, then atomically replace dst with tmp.
/// Throws std::runtime_error on failure.
void flush_and_atomic_rename(const std::filesystem::path& tmp_path,
                             const std::filesystem::path& dst_path);

} // namespace llv
