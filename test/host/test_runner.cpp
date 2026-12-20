/*
  test_runner.cpp
  See test_runner.h.
*/

#include "test_runner.h"

#include <cstdio>
#include <cstring>

namespace {

std::vector<TestCase>& registry() {
  static std::vector<TestCase> tests;
  return tests;
}

int g_failuresInTest = 0;

}  // namespace

void testRegister(const char* name, void (*fn)()) {
  TestCase tc;
  tc.name = name;
  tc.fn = fn;
  registry().push_back(tc);
}

void testFail(const char* file, int line, const std::string& message) {
  g_failuresInTest++;
  std::printf("    FAIL %s(%d): %s\n", file, line, message.c_str());
}

void testFailEq(const char* file, int line, const char* exprA, const char* exprB,
                const std::string& a, const std::string& b) {
  g_failuresInTest++;
  std::printf("    FAIL %s(%d): %s == %s  (actual %s, expected %s)\n", file,
              line, exprA, exprB, a.c_str(), b.c_str());
}

std::string testHex(const std::vector<uint8_t>& bytes) {
  static const char* digits = "0123456789ABCDEF";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t b : bytes) {
    out.push_back(digits[(b >> 4) & 0x0F]);
    out.push_back(digits[b & 0x0F]);
  }
  return out;
}

void testCheckBytes(const char* file, int line, const char* what,
                    const std::vector<uint8_t>& actual,
                    const std::vector<uint8_t>& expected) {
  if (actual == expected) return;
  g_failuresInTest++;
  std::printf("    FAIL %s(%d): %s mismatch\n      actual   [%u]: %s\n      expected [%u]: %s\n",
              file, line, what, (unsigned)actual.size(), testHex(actual).c_str(),
              (unsigned)expected.size(), testHex(expected).c_str());
}

int testRunAll(int argc, char** argv, const char* suiteName) {
  const char* filter = (argc > 1 && argv[1] && argv[1][0]) ? argv[1] : 0;
  const std::vector<TestCase>& tests = registry();
  int run = 0;
  int failedTests = 0;
  std::printf("[==========] %s: %u tests registered\n", suiteName,
              (unsigned)tests.size());
  for (const TestCase& tc : tests) {
    if (filter && !std::strstr(tc.name, filter)) continue;
    run++;
    std::printf("[ RUN      ] %s\n", tc.name);
    g_failuresInTest = 0;
    tc.fn();
    if (g_failuresInTest == 0) {
      std::printf("[       OK ] %s\n", tc.name);
    } else {
      failedTests++;
      std::printf("[  FAILED  ] %s (%d failure(s))\n", tc.name, g_failuresInTest);
    }
  }
  std::printf("[==========] %d test(s) run, %d failed\n", run, failedTests);
  return failedTests == 0 ? 0 : 1;
}
