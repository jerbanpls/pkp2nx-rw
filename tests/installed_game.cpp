// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Prints what installedGame says of the folder it is given. Built and run by
// tests/test_switch_update.py.
#include "update.hpp"
#include <cstdio>

int main(int, char **argv) {
  const auto game = swupd::installedGame({argv[1], "", 1});
  printf("%s|%s|%d", game.title.c_str(), game.module.c_str(), game.data);
}
