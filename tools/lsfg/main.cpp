// SPDX-License-Identifier: GPL-3.0-or-later
// o2n-lsfg-prep --dll PATH --out DIR
// Runs the lsfg-deko3d prepare step on the user's own Lossless.dll and writes
// the shader cache (.dksh modules + manifest) with the library's cache writer.
// Fixed options: 2x, flow scale 0.25, performance on, fp32, hdr off.
// Never prints shader or DLL contents.

#include <lsfg/common/cache_format.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/prepare.hpp>
#include <lsfg/common/sha256.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <sys/stat.h>

static bool make_dirs(const std::string& path) {
    for (std::size_t i = 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            const std::string part = path.substr(0, i);
            if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
    }
    return true;
}

int main(int argc, char** argv) {
    std::string dll_path, out_dir;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--dll") && i + 1 < argc) dll_path = argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out_dir = argv[++i];
        else { std::fprintf(stderr, "usage: %s --dll PATH --out DIR\n", argv[0]); return 2; }
    }
    if (dll_path.empty() || out_dir.empty()) {
        std::fprintf(stderr, "usage: %s --dll PATH --out DIR\n", argv[0]);
        return 2;
    }

    std::vector<std::uint8_t> dll;
    {
        std::ifstream f(dll_path, std::ios::binary);
        if (!f) { std::fprintf(stderr, "cannot read the DLL\n"); return 1; }
        dll.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    if (dll.empty() || dll.size() > 256u * 1024 * 1024) { std::fprintf(stderr, "bad DLL size\n"); return 1; }

    lsfg::prepare::Options options;
    options.precision = lsfg::shaders::Precision::high;      // fp32 (Switch 1)
    options.graph.performance = true;
    options.graph.hdr = false;
    options.graph.generated_frames = 1;                      // 2x
    options.graph.flow_numerator = 1;                        // flow scale 0.25
    options.graph.flow_denominator = 4;

    lsfg::prepare::Result prepared;
    unsigned done = 0;
    auto status = lsfg::prepare::run(dll, options, prepared, [&](const lsfg::prepare::ModuleReport&) {
        ++done;
        if (done % 10 == 0) std::fprintf(stderr, "compiled %u modules\n", done);
    });
    if (!lsfg::succeeded(status)) {
        std::fprintf(stderr, "prepare failed (error %d)\n", int(status));
        return 1;
    }

    // The library's own layout: DIR/<key>/ holds manifest and modules.
    const std::string cache_dir = lsfg::prepare::directory_for(out_dir, prepared);
    if (!make_dirs(cache_dir)) { std::fprintf(stderr, "cannot create output folder\n"); return 1; }
    status = lsfg::cache::write(cache_dir, prepared.contents);
    if (!lsfg::succeeded(status)) {
        std::fprintf(stderr, "cache write failed (error %d)\n", int(status));
        return 1;
    }
    lsfg::cache::Loaded check;
    if (!lsfg::succeeded(lsfg::cache::read(cache_dir, check)) ||
        !lsfg::cache::same_modules(check, prepared.contents)) {
        std::fprintf(stderr, "read-back check failed\n");
        return 1;
    }

    std::uint64_t total = 0;
    for (const auto& p : prepared.contents.passes) total += p.dksh.size();
    const auto hex = lsfg::to_hex(prepared.key);

    {
        std::ofstream k(out_dir + "/key.txt");
        k << "key=" << hex.data() << "\n"
          << "cache_dir=" << cache_dir << "\n"
          << "generated_frames=1\nmultiplier=2\nflow_scale=0.25\nperformance=1\n"
          << "precision=fp32\nhdr=0\n"
          << "passes=" << prepared.contents.passes.size() << "\nbytes=" << total << "\n";
    }
    std::printf("passes: %zu\ntotal dksh bytes: %llu\ncache: %s\n", prepared.contents.passes.size(),
                (unsigned long long)total, cache_dir.c_str());
    std::puts("Experimental LSFG: copy manifest.bin and all .dksh files from the cache directory above "
              "directly into /switch/ounce2nx/lsfg/cache/ on your SD card. Do not copy the enclosing folder.");
    return 0;
}
