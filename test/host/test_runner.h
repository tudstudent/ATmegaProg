/*
  test_runner.h
  Tiny dependency-free C++ test registry + assertion macros for the host
  test binaries. No exceptions, no external frameworks.

  Usage:
    TEST_CASE(my_test) {
      CHECK(1 + 1 == 2);
      CHECK_EQ(add(2, 3), 5);
    }
  main() calls testRunAll(argc, argv, "suite name"); an optional first
  argument filters test names by substring.
*/

#pragma once

#include <sstream>
#include <stdint.h>
#include <string>
#include <type_traits>
#include <vector>

struct TestCase {
  const char* name;
  void (*fn)();
};

void testRegister(const char* name, void (*fn)());
void testFail(const char* file, int line, const std::string& message);
void testFailEq(const char* file, int line, const char* exprA, const char* exprB,
                const std::string& a, const std::string& b);
void testCheckBytes(const char* file, int line, const char* what,
                    const std::vector<uint8_t>& actual,
                    const std::vector<uint8_t>& expected);
int testRunAll(int argc, char** argv, const char* suiteName);

// ---- value formatting for assertion diagnostics ----
inline std::string testToString(bool v) { return v ? "true" : "false"; }
inline std::string testToString(char v) { return std::to_string((int)v); }
inline std::string testToString(signed char v) { return std::to_string((int)v); }
inline std::string testToString(unsigned char v) { return std::to_string((unsigned)v); }
template <typename T>
inline typename std::enable_if<std::is_integral<T>::value &&
                                   !std::is_same<T, bool>::value &&
                                   !std::is_same<T, char>::value &&
                                   !std::is_same<T, signed char>::value &&
                                   !std::is_same<T, unsigned char>::value,
                               std::string>::type
testToString(T v) {
  std::ostringstream os;
  os << v;
  return os.str();
}
inline std::string testToString(const char* v) { return v ? std::string(v) : "(null)"; }
inline std::string testToString(const std::string& v) { return v; }

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
template <typename A, typename B>
inline void testCheckEq(const char* file, int line, const char* exprA,
                        const char* exprB, const A& a, const B& b) {
  if (!(a == b)) {
    testFailEq(file, line, exprA, exprB, testToString(a), testToString(b));
  }
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

std::string testHex(const std::vector<uint8_t>& bytes);

#define TEST_CASE(name)                                                       \
  static void name();                                                         \
  static const int name##_registered = (testRegister(#name, name), 0);       \
  static void name()

#define CHECK(cond)                                                           \
  do {                                                                        \
    if (!(cond)) testFail(__FILE__, __LINE__, "CHECK(" #cond ")");            \
  } while (0)

#define CHECK_EQ(actual, expected)                                            \
  testCheckEq(__FILE__, __LINE__, #actual, #expected, (actual), (expected))

#define CHECK_BYTES_EQ(actualBytes, expectedBytes)                            \
  testCheckBytes(__FILE__, __LINE__, #actualBytes, (actualBytes),             \
                 (expectedBytes))

#define FAIL_MSG(msg) testFail(__FILE__, __LINE__, (msg))
