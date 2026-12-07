#pragma once

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

namespace llv::test {

inline int& failure_count() {
    static int count = 0;
    return count;
}

inline void check(bool cond, const char* expr, const char* file, int line, const std::string& msg = "") {
    if (!cond) {
        ++failure_count();
        std::cerr << file << ":" << line << ": FAILED: " << expr;
        if (!msg.empty()) {
            std::cerr << " (" << msg << ")";
        }
        std::cerr << "\n";
    }
}

template <typename A, typename B>
void check_eq(const A& a, const B& b, const char* expr_a, const char* expr_b, const char* file, int line) {
    if (!(a == b)) {
        ++failure_count();
        std::cerr << file << ":" << line << ": FAILED: " << expr_a << " == " << expr_b
                  << " (got " << a << " vs " << b << ")\n";
    }
}

} // namespace llv::test

#define LLV_CHECK(cond) ::llv::test::check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)
#define LLV_CHECK_MSG(cond, msg) ::llv::test::check(static_cast<bool>(cond), #cond, __FILE__, __LINE__, (msg))
#define LLV_CHECK_EQ(a, b) ::llv::test::check_eq((a), (b), #a, #b, __FILE__, __LINE__)
