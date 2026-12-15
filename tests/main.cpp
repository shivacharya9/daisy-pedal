// Test runner. Run all tests, or only those whose name contains a filter:
//   fxtests            fxtests delay
#include <cstdio>
#include <cstring>

#include "check.h"

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int run = 0, failed_tests = 0;
  for (const auto& t : check::Registry()) {
    if (filter && !std::strstr(t.name, filter)) continue;
    const int before = check::Failures();
    std::printf("[ RUN  ] %s\n", t.name);
    t.fn();
    ++run;
    if (check::Failures() != before) {
      ++failed_tests;
      std::printf("[ FAIL ] %s\n", t.name);
    }
  }
  std::printf("\n%d tests, %d failed\n", run, failed_tests);
  return failed_tests ? 1 : 0;
}
