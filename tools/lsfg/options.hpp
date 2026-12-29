// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What frame generation files are made for: the runtime (src/runtime/nvn_lsfg.cpp) takes no
// others. For the PC program here and for the settings app, so that both make the same files.
#pragma once

#include <lsfg/common/prepare.hpp>

#include <cstddef>

namespace o2n::lsfg
{

// No Lossless.dll is larger.
inline constexpr std::size_t DLL_MOST = 256u << 20;

inline ::lsfg::prepare::Options options()
{
    ::lsfg::prepare::Options o;
    o.precision              = ::lsfg::shaders::Precision::high; // fp32 (Switch 1)
    o.graph.performance      = true;
    o.graph.hdr              = false;
    o.graph.generated_frames = 1; // 2x
    o.graph.flow_numerator   = 1; // flow scale 0.25
    o.graph.flow_denominator = 4;
    return o;
}

} // namespace o2n::lsfg
