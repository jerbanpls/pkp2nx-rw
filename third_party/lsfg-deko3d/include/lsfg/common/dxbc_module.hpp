// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Added to lsfg-deko3d by PKP2NX: the shaders of a Lossless.dll that has only DXBC ones.
#pragma once

#include <lsfg/common/error.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace lsfg::dxbc {

// Whether the bytes are a whole DXBC container: its size, and the checksum Direct3D's compiler
// wrote into it. The translator does not survive every damaged one, so ask this first.
[[nodiscard]] bool is_intact(std::span<const std::uint8_t> bytes) noexcept;

// Translates a compute shader to SPIR-V with the bindings of the DLL's own SPIR-V modules
// (shader_set.hpp, binding_base_*). It is not in the console's part of the library.
[[nodiscard]] ErrorCode to_spirv(std::span<const std::uint8_t> bytes, std::vector<std::uint8_t>& out);

}
