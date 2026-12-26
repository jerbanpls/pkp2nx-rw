// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

// Whether a DXBC container is whole (third_party/lsfg-deko3d/src/dxbc_container.cpp), on made-up
// ones. Their checksums are from a second program, written from the format alone.
// test_dxbc_container.py builds and runs this.

#include <lsfg/common/dxbc_module.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

void put(Bytes& bytes, const std::size_t at, const std::uint32_t word) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(word >> (8 * i));
    }
}

Bytes container(const std::size_t size, const std::array<std::uint32_t, 4>& sum) {
    Bytes bytes(size);
    for (std::size_t i = 32; i < size; ++i) {
        bytes[i] = static_cast<std::uint8_t>(i * 7);
    }
    put(bytes, 0, 0x43425844);
    for (std::size_t i = 0; i < 4; ++i) {
        put(bytes, 4 + 4 * i, sum[i]);
    }
    put(bytes, 20, 1);
    put(bytes, 24, static_cast<std::uint32_t>(size));
    return bytes;
}

}

int main() {
    struct Case {
        std::size_t size;
        std::array<std::uint32_t, 4> sum;
    };
    // Behind the last whole block: 12, 55 (the most that fits beside the lengths), 56 and 0 bytes.
    static const Case cases[] = {
        {32, {{0x4c0786fe, 0xe9c22f40, 0xa34f0f0e, 0xc05b06bf}}},
        {75, {{0x4311fc3b, 0xabf77cfd, 0x49b55bdb, 0x2a40d73c}}},
        {76, {{0x91e1213a, 0x8fab504d, 0xb357894c, 0xa4c1cfe2}}},
        {84, {{0x544361f4, 0x765a7a5f, 0xe718491a, 0xd2cb82a0}}},
    };
    int wrong = 0;
    const auto expect = [&](const char* what, const std::size_t size, const bool got, const bool want) {
        if (got != want) {
            ++wrong;
            std::printf("%s, %zu bytes: %d\n", what, size, got);
        }
    };
    for (const Case& one : cases) {
        Bytes bytes = container(one.size, one.sum);
        expect("whole", one.size, lsfg::dxbc::is_intact(bytes), true);
        for (const std::size_t at : {std::size_t{0}, std::size_t{4}, std::size_t{24}, one.size - 1}) {
            bytes[at] ^= 1;
            expect("damaged", one.size, lsfg::dxbc::is_intact(bytes), false);
            bytes[at] ^= 1;
        }
        bytes.pop_back();
        expect("cut short", one.size, lsfg::dxbc::is_intact(bytes), false);
    }
    expect("empty", 0, lsfg::dxbc::is_intact({}), false);
    return wrong != 0;
}
