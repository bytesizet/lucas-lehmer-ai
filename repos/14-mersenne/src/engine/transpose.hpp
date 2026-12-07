#pragma once

#include "engine/thread_pool.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace llv::engine {

/// Cache-blocked (16x16 tile) out-of-place matrix transpose:
/// src (rows x cols) -> dst (cols x rows).
template <typename T>
inline void transpose_blocked(
    const T* src,
    T* dst,
    size_t rows,
    size_t cols,
    ThreadPool& pool) {
    constexpr size_t TILE = 16;
    const size_t tile_rows = (rows + TILE - 1) / TILE;

    pool.parallel_for(tile_rows, [&](size_t tr_begin, size_t tr_end) {
        for (size_t tr = tr_begin; tr < tr_end; ++tr) {
            const size_t r0 = tr * TILE;
            const size_t r_max = std::min(r0 + TILE, rows);
            for (size_t c0 = 0; c0 < cols; c0 += TILE) {
                const size_t c_max = std::min(c0 + TILE, cols);
                for (size_t r = r0; r < r_max; ++r) {
                    const T* s_row = src + r * cols;
                    for (size_t c = c0; c < c_max; ++c) {
                        dst[c * rows + r] = s_row[c];
                    }
                }
            }
        }
    });
}

} // namespace llv::engine
