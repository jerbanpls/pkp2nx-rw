// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// withoutHome() of src/gui/paths.cpp: what the Activity page shows of paths.
#include "../src/gui/paths.hpp"

#include <cstdio>

int main()
{
    const std::string win = "C:\\Users\\Ann B. (x)";
    const struct { std::string text, home, wanted; } cases[] = {
        {"Checkout: C:\\Users\\Ann B. (x)\\AppData\\Local", win, "Checkout: ~\\AppData\\Local"},
        {"c:/users/ann b. (x)/a and C:\\\\Users\\\\Ann B. (x)\\\\b", win, "~/a and ~\\\\b"},
        {"\"C:\\Users\\Ann B. (x)\"", win, "\"~\""},
        {"C:\\Users\\Public\\x", win, "C:\\Users\\Public\\x"},
        {"/people/ann/x /people/anna/x /people/ann-2 /people/ann: no", "/people/ann", "~/x /people/anna/x /people/ann-2 ~: no"},
        {"/people/ann/x", "/people/ann/", "~/x"},
        {"/people/a+b/x", "/people/a+b", "~/x"},
        {"/root/x", "/root", "/root/x"},
        {"/var/people/ann/x and /people/ann/x", "/people/ann", "~/x and ~/x"},
        {"/x", "/", "/x"},
        {"/x", "", "/x"},
        {"C:\\Users\\J\xc3\xb6rg\\x", "C:\\Users\\J\xc3\xb6rg", "~\\x"},
    };
    int wrong = 0;
    for (const auto& one : cases)
    {
        const std::string got = o2n::gui::withoutHome(one.text, one.home);
        if (got != one.wanted && ++wrong)
            std::printf("%s\n  became %s\n  not    %s\n", one.text.c_str(), got.c_str(), one.wanted.c_str());
    }
    if (!wrong)
        std::puts("HOME_NAME_PASS");
    return wrong != 0;
}
