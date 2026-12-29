// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// prepare() of lsfg_make.hpp with third_party/lsfg-deko3d. In a library of its own
// (CMakeLists.txt): that one's headers are C++20.

#include "lsfg_make.hpp"
#include "../../tools/lsfg/options.hpp"

#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/pe_resources.hpp>
#include <lsfg/common/shader_set.hpp>

#include <exception>
#include <new>

namespace
{

struct Stopped
{
};

// How many shaders there will be. An error for anything that is no DLL with a set we know.
lsfg::ErrorCode count(const std::vector<uint8_t>& dll, const lsfg::prepare::Options& options, unsigned& shaders)
{
    lsfg::pe::ResourceTable table;
    lsfg::shaders::ShaderSet set;
    std::vector<lsfg::shaders::ModuleRequest> wanted;
    lsfg::ErrorCode error = lsfg::pe::enumerate_resources(dll, table);
    if (lsfg::succeeded(error))
        error = lsfg::shaders::identify(dll, table.resources, set);
    if (lsfg::succeeded(error))
        error = lsfg::shaders::required_modules(set, options.precision, options.graph.performance, wanted);
    shaders = static_cast<unsigned>(wanted.size());
    return error;
}

} // namespace

o2n::lsfg::Failure o2n::lsfg::prepare(const std::vector<uint8_t>& dll, const std::string& into,
                                      Progress& progress, const Say& say, std::string& detail)
try
{
    const auto failed = [&detail](::lsfg::ErrorCode error, Failure as) {
        detail = ::lsfg::error_name(error);
        return error == ::lsfg::ErrorCode::out_of_memory ? Failure::Memory : as;
    };
    const ::lsfg::prepare::Options chosen = options();
    unsigned shaders                      = 0;
    ::lsfg::ErrorCode error               = count(dll, chosen, shaders);
    if (!::lsfg::succeeded(error))
        return failed(error, Failure::WrongFile);
    progress.total = shaders;

    ::lsfg::prepare::Result made;
    error = ::lsfg::prepare::run(dll, chosen, made, [&](const ::lsfg::prepare::ModuleReport& shader) {
        watchMemory(progress);
        say("shader " + std::to_string(++progress.done) + " of " + std::to_string(shaders) + ": " +
            shader.name + ", " + std::to_string(shader.dksh_bytes) + " bytes");
        if (progress.cancel)
            throw Stopped();
    });
    if (!::lsfg::succeeded(error))
        return failed(error, Failure::Shader);

    error = ::lsfg::cache::write(into, made.contents);
    if (!::lsfg::succeeded(error))
        return failed(error, Failure::Write);
    ::lsfg::cache::Loaded there;
    error = ::lsfg::cache::read(into, there);
    if (!::lsfg::succeeded(error))
        return failed(error, Failure::ReadBack);
    if (::lsfg::cache::same_modules(there, made.contents))
        return Failure::None;
    detail = "the files differ";
    return Failure::ReadBack;
}
catch (const Stopped&)
{
    return Failure::Cancelled;
}
catch (const std::bad_alloc&)
{
    detail = "bad_alloc";
    return Failure::Memory;
}
catch (const std::exception& problem)
{
    detail = problem.what();
    return Failure::Shader;
}
