// Copyright 2026 The Lumen Glass Authors
// SPDX-License-Identifier: Apache-2.0
//
// A deliberately tiny test harness, so the project has no test dependencies.
// In Debug builds every test also fails if it leaks heap memory.

#pragma once

#include <cmath>
#include <cstdio>
#include <vector>

namespace lumen::test {

using TestFunction = void (*)();

struct TestCase {
    const char* name;
    TestFunction body;
};

std::vector<TestCase>& Registry();
void ReportFailure(const char* file, int line, const char* expression);

struct Registrar {
    Registrar(const char* name, TestFunction body) { Registry().push_back({name, body}); }
};

} // namespace lumen::test

#define LUMEN_CONCAT_INNER(a, b) a##b
#define LUMEN_CONCAT(a, b) LUMEN_CONCAT_INNER(a, b)

#define TEST(name)                                                                               \
    static void name();                                                                          \
    static ::lumen::test::Registrar LUMEN_CONCAT(registrar_, name)(#name, name);                 \
    static void name()

#define CHECK(...)                                                                               \
    do {                                                                                         \
        if (!(__VA_ARGS__)) ::lumen::test::ReportFailure(__FILE__, __LINE__, #__VA_ARGS__);      \
    } while (0)

#define CHECK_NEAR(a, b, tolerance) CHECK(std::abs((a) - (b)) <= (tolerance))
