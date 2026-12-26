// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include <lsfg/common/dxbc_module.hpp>

#include <lsfg/common/shader_set.hpp>

#include <dxbc_modinfo.h>
#include <dxbc_module.h>
#include <dxbc_reader.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <utility>

namespace lsfg::dxbc {
namespace {

// Where the translator puts the kinds of a compute shader's resources (its dxbc_util.h), and
// where the DLL's SPIR-V modules have them.
struct Range {
    std::uint32_t from;
    std::uint32_t base;
};

const std::array<Range, 4> ranges{{
    {dxvk::computeConstantBufferBinding(dxvk::DxbcProgramType::ComputeShader, 0),
     shaders::binding_base_uniform_buffer},
    {dxvk::computeSamplerBinding(dxvk::DxbcProgramType::ComputeShader, 0),
     shaders::binding_base_sampler},
    {dxvk::computeSrvBinding(dxvk::DxbcProgramType::ComputeShader, 0), shaders::binding_base_image},
    {dxvk::computeUavBinding(dxvk::DxbcProgramType::ComputeShader, 0),
     shaders::binding_base_storage_image},
}};

// The binding decorations count each kind from its base, in the order of its registers.
[[nodiscard]] ErrorCode number_bindings(dxvk::SpirvCodeBuffer& code) {
    struct Found {
        std::uint32_t binding;
        std::uint32_t word;
    };
    std::vector<Found> found;
    for (auto instruction : code) {
        if (instruction.opCode() == spv::OpDecorate
            && instruction.arg(2) == spv::DecorationBinding) {
            found.push_back({instruction.arg(3), instruction.offset() + 3});
        }
    }
    std::ranges::sort(found, {}, &Found::binding);

    std::array<std::uint32_t, ranges.size()> count{};
    for (const Found& one : found) {
        std::size_t kind = ranges.size();
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            if (one.binding >= ranges[index].from
                && (kind == ranges.size() || ranges[index].from > ranges[kind].from)) {
                kind = index;
            }
        }
        if (kind == ranges.size() || count[kind] == shaders::binding_range) {
            return ErrorCode::shader_interface_mismatch;
        }
        code.data()[one.word] = ranges[kind].base + count[kind]++;
    }
    return ErrorCode::ok;
}

}

ErrorCode to_spirv(const std::span<const std::uint8_t> bytes, std::vector<std::uint8_t>& out) {
    out.clear();
    if (!is_intact(bytes)) {
        return ErrorCode::shader_set_unknown;
    }

    try {
        dxvk::DxbcReader reader(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        dxvk::DxbcModule module(reader);
        dxvk::SpirvCodeBuffer code = module.compile(dxvk::DxbcModuleInfo{}, "CS");
        if (const ErrorCode result = number_bindings(code); !succeeded(result)) {
            return result;
        }
        const auto* const first = reinterpret_cast<const std::uint8_t*>(code.data());
        out.assign(first, first + code.size());
    } catch (const dxvk::DxvkError&) { // not a std::exception
        return ErrorCode::shader_compile_failed;
    } catch (const std::exception&) {
        return ErrorCode::shader_compile_failed;
    }
    return ErrorCode::ok;
}

}
