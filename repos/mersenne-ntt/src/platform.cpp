#include "llv/platform.hpp"

#include <csignal>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace llv {

namespace {
std::atomic<bool> g_stop_requested{false};

void signal_handler(int) noexcept {
    g_stop_requested.store(true, std::memory_order_relaxed);
}

#ifdef _WIN32
BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) noexcept {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_stop_requested.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}
#endif
} // namespace

void install_signal_handlers() noexcept {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
}

bool stop_requested() noexcept {
    return g_stop_requested.load(std::memory_order_relaxed);
}

void reset_stop_requested() noexcept {
    g_stop_requested.store(false, std::memory_order_relaxed);
}

void flush_and_atomic_rename(const std::filesystem::path& tmp_path,
                             const std::filesystem::path& dst_path) {
#ifdef _WIN32
    HANDLE h = CreateFileW(
        tmp_path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Failed to open temp checkpoint for FlushFileBuffers: " + tmp_path.string());
    }
    BOOL flushed = FlushFileBuffers(h);
    CloseHandle(h);
    if (!flushed) {
        throw std::runtime_error("FlushFileBuffers failed on: " + tmp_path.string());
    }
    if (!MoveFileExW(tmp_path.c_str(), dst_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("MoveFileExW failed replacing: " + dst_path.string());
    }
#else
    int fd = ::open(tmp_path.c_str(), O_RDONLY);
    if (fd < 0) {
        throw std::runtime_error("Failed to open temp checkpoint for fsync: " + std::string(std::strerror(errno)));
    }
    int rc = ::fsync(fd);
    ::close(fd);
    if (rc != 0) {
        throw std::runtime_error("fsync failed on temp checkpoint: " + std::string(std::strerror(errno)));
    }
    if (::rename(tmp_path.c_str(), dst_path.c_str()) != 0) {
        throw std::runtime_error("rename failed: " + std::string(std::strerror(errno)));
    }
    auto parent = dst_path.has_parent_path() ? dst_path.parent_path() : std::filesystem::path(".");
    int dir_fd = ::open(parent.c_str(), O_RDONLY);
    if (dir_fd >= 0) {
        ::fsync(dir_fd);
        ::close(dir_fd);
    }
#endif
}

} // namespace llv
