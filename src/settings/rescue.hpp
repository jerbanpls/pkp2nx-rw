#pragma once
#include "update.hpp"
#include <array>
namespace swupd {
struct Kit {
  unsigned sequence;
  string from, to;
  std::array<size_t, 3> size;
  std::array<string, 3> live, copy, old, fresh;
};
struct Scan {
  Kit kit;
  size_t bytes;
  string changes;
  std::array<string, 3> current;
};
// Whether an update on this console left anything to go back to.
bool kitLeft(const Paths &);
Kit inspectKit(const Paths &);
Scan scan(const Paths &);
void repair(const Paths &, const Scan &);
} // namespace swupd
