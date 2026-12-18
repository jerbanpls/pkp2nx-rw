#include "log_bundle.hpp"
#include <cassert>
#include <iostream>

namespace swupd {
std::atomic_bool cancelled{false};
}

int main(int argc, char **argv) {
  using namespace swupd;
  assert(argc == 2);
  assert(!logName("../last.log") && !logName("a/b") && !logName(""));
  auto path = string(argv[1]);
  auto body = bundleLogs({{path, ""}, {path + "/demo", "demo"}}, "test", "1.0");
  assert(body.size() <= 8 * 1024 * 1024);
  std::cout << body;
  cancelled = true;
  try {
    bundleLogs({{path, ""}}, "test", "1.0");
    return 1;
  } catch (const std::runtime_error &) {
    return 0;
  }
}
