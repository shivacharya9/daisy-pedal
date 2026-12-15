// A tiny test framework (no dependencies). Usage:
//
//   TEST(my_effect_does_thing) {
//     CHECK(x > 0);
//     CHECK_NEAR(y, 1.0, 1e-3);
//   }
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace check {

struct Test {
  const char* name;
  std::function<void()> fn;
};
inline std::vector<Test>& Registry() {
  static std::vector<Test> r;
  return r;
}
inline int& Failures() {
  static int f = 0;
  return f;
}
struct Registrar {
  Registrar(const char* n, std::function<void()> f) {
    Registry().push_back({n, std::move(f)});
  }
};

inline void Fail(const char* file, int line, const std::string& msg) {
  std::printf("    FAIL %s:%d: %s\n", file, line, msg.c_str());
  ++Failures();
}

}  // namespace check

#define CHECK_CAT2(a, b) a##b
#define CHECK_CAT(a, b) CHECK_CAT2(a, b)
#define TEST(name)                                                    \
  static void name();                                                 \
  static check::Registrar CHECK_CAT(reg_, name)(#name, name);         \
  static void name()

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) check::Fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
  } while (0)

#define CHECK_MSG(cond, msg)                                         \
  do {                                                               \
    if (!(cond)) check::Fail(__FILE__, __LINE__, (msg));             \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                \
  do {                                                                       \
    const double va_ = (a), vb_ = (b);                                       \
    if (!(std::fabs(va_ - vb_) <= (tol))) {                                  \
      char buf_[256];                                                        \
      std::snprintf(buf_, sizeof buf_, "%s = %g, expected %g +/- %g", #a,    \
                    va_, vb_, double(tol));                                  \
      check::Fail(__FILE__, __LINE__, buf_);                                 \
    }                                                                        \
  } while (0)
