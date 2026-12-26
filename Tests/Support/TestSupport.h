//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>
#include <string>

namespace lightmorphtest {
inline void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}
inline void check(bool condition, const char *expression, const char *file, int line) {
    if (!condition) {
        throw std::runtime_error(std::string(file) + ":" + std::to_string(line) + ": " + expression);
    }
}
inline void removeFromEnvironment(const char *name) {
#if defined(_WIN32)
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}
struct TestCase { const char *name; void (*run)(); };
inline int runTests(std::initializer_list<TestCase> tests) {
    unsigned failures = 0;
    for (const auto &test : tests) {
        try {
            test.run();
        } catch (const std::exception &error) {
            ++failures;
            std::fprintf(stderr, "%s: %s\n", test.name, error.what());
        }
    }
    std::printf("%zu cases, %u failures\n", tests.size(), failures);
    return failures ? 1 : 0;
}
} // namespace lightmorphtest

#define CHECK(condition, ...) lightmorphtest::check((condition), #condition, __FILE__, __LINE__)
#define CHECK_FALSE(condition, ...) CHECK(!(condition))
#define CHECK_EQUAL(a, b, ...) CHECK((a) == (b))
#define CHECK_LESS(a, b, ...) CHECK((a) < (b))
#define CHECK_LESS_EQUAL(a, b, ...) CHECK((a) <= (b))
#define CHECK_GREATER(a, b, ...) CHECK((a) > (b))
#define CHECK_GREATER_EQUAL(a, b, ...) CHECK((a) >= (b))
#define CHECK_NEAR(a, b, tolerance, ...) CHECK(std::fabs((a) - (b)) <= (tolerance))
