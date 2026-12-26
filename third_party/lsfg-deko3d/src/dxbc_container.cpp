// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include <lsfg/common/dxbc_module.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>

namespace lsfg::dxbc {
namespace {

// "DXBC", the checksum (4 words), 1, the size, the number of chunks.
constexpr std::size_t header_bytes = 32;
constexpr std::size_t checksum_at = 4;
constexpr std::size_t summed_from = 20; // behind the checksum
constexpr std::size_t size_at = 24;

constexpr std::size_t block_bytes = 64;
using Block = std::array<std::uint8_t, block_bytes>;
using State = std::array<std::uint32_t, 4>;

std::uint32_t word_at(const std::span<const std::uint8_t> bytes, const std::size_t at) noexcept {
    return static_cast<std::uint32_t>(bytes[at]) | (static_cast<std::uint32_t>(bytes[at + 1]) << 8U)
         | (static_cast<std::uint32_t>(bytes[at + 2]) << 16U)
         | (static_cast<std::uint32_t>(bytes[at + 3]) << 24U);
}

void put_word(Block& block, const std::size_t at, const std::uint32_t value) noexcept {
    for (std::size_t byte = 0; byte < 4; ++byte) {
        block[at + byte] = static_cast<std::uint8_t>(value >> (8 * byte));
    }
}

// MD5's step for one block (RFC 1321).
void mix(State& state, const std::span<const std::uint8_t> block) noexcept {
    static constexpr std::array<std::array<int, 4>, 4> turns{
        {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}}};
    auto [a, b, c, d] = state;
    for (std::uint32_t i = 0; i < 64; ++i) {
        std::uint32_t f = 0;
        std::uint32_t from = 0;
        switch (i / 16) {
        case 0: f = (b & c) | (~b & d); from = i; break;
        case 1: f = (d & b) | (~d & c); from = 5 * i + 1; break;
        case 2: f = b ^ c ^ d; from = 3 * i + 5; break;
        default: f = c ^ (b | ~d); from = 7 * i; break;
        }
        const auto added = static_cast<std::uint32_t>(std::fabs(std::sin(i + 1.0)) * 4294967296.0);
        const std::uint32_t sum = a + f + added + word_at(block, 4 * (from % 16));
        a = d;
        d = c;
        c = b;
        b += std::rotl(sum, turns[i / 16][i % 4]);
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

// The container's checksum is MD5 but for the end: the length stands before the last bytes, and
// a second form of it in the last word.
State checksum(const std::span<const std::uint8_t> bytes) noexcept {
    State state{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U};
    const std::size_t whole = bytes.size() / block_bytes * block_bytes;
    for (std::size_t at = 0; at < whole; at += block_bytes) {
        mix(state, bytes.subspan(at, block_bytes));
    }

    const std::span<const std::uint8_t> rest = bytes.subspan(whole);
    const auto bits = static_cast<std::uint32_t>(bytes.size() * 8);
    const bool alone = rest.size() >= 56; // no room for the lengths: they get the next block
    Block last{};
    std::ranges::copy(rest, last.begin() + (alone ? 0 : 4));
    last[rest.size() + (alone ? 0 : 4)] = 0x80;
    if (alone) {
        mix(state, last);
        last.fill(0);
    }
    put_word(last, 0, bits);
    put_word(last, 60, (bits >> 2U) | 1U);
    mix(state, last);
    return state;
}

}

bool is_intact(const std::span<const std::uint8_t> bytes) noexcept {
    static constexpr std::array<std::uint8_t, 4> name{'D', 'X', 'B', 'C'};
    if (bytes.size() < header_bytes || !std::ranges::equal(bytes.first(4), name)
        || word_at(bytes, size_at) != bytes.size()) {
        return false;
    }
    const State sum = checksum(bytes.subspan(summed_from));
    for (std::size_t word = 0; word < sum.size(); ++word) {
        if (sum[word] != word_at(bytes, checksum_at + 4 * word)) {
            return false;
        }
    }
    return true;
}

}
