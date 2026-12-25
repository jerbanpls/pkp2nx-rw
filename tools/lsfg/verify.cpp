// Local, read-only validation with the runtime's native cache reader.
#include <lsfg/common/cache_store.hpp>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>

namespace fs = std::filesystem;
using namespace lsfg;

// A file that macOS or Windows puts into a folder that is opened there: no part of a cache.
static bool ofTheSystem(std::string name) {
    for (char& c : name)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name.rfind("._", 0) == 0 || name == ".ds_store" || name == "desktop.ini" || name == "thumbs.db";
}

static bool verify(const fs::path& path) {
    if (!fs::is_directory(path) || fs::is_symlink(path)) return false;
    std::set<std::string> files;
    std::uintmax_t bytes = 0;
    for (const auto& entry : fs::directory_iterator(path)) {
        if (entry.is_symlink() || !entry.is_regular_file()) return false;
        if (ofTheSystem(entry.path().filename().string())) continue;
        bytes += entry.file_size();
        if (bytes > (256u << 20) || files.size() > cache::max_passes) return false;
        files.insert(entry.path().filename().string());
    }
    if (!files.erase("manifest.bin")) return false;
    for (unsigned i = 0; i < files.size(); ++i)
        if (!files.count(cache::module_name(i))) return false;

    cache::Loaded data;
    if (!succeeded(cache::read(path.string(), data)) || files.size() != data.passes.size())
        return false;
    graph::Config cfg{};
    cfg.performance = true;
    cfg.hdr = false;
    cfg.generated_frames = 1;
    cfg.flow_numerator = 1;
    cfg.flow_denominator = 4;
    const auto& h = data.header;
    if (h.shader_precision != static_cast<unsigned>(cache::Precision::high) ||
        h.backend_abi_version != cache::backend_abi_version ||
        cache::pack_options(cache::Precision::high, cache::configuration(h)) !=
            cache::pack_options(cache::Precision::high, cfg)) return false;
    graph::Graph expected;
    if (!succeeded(graph::build(cfg, expected))) return false;
    // These are the format's fixed-width, padding-free manifest records.
    auto same = [](const auto& a, const auto& b) {
        return a.size() == b.size() && (a.empty() ||
               std::memcmp(a.data(), b.data(), a.size() * sizeof(a.front())) == 0);
    };
    if (!same(data.graph.images, expected.images) ||
        !same(data.graph.dispatches, expected.dispatches) ||
        !same(data.graph.variants, expected.variants) ||
        data.graph.bindings != expected.bindings) return false;
    std::vector<cache::PassEntry> entries;
    std::vector<cache::SlotEntry> slots;
    for (const auto& pass : data.passes) {
        auto entry = pass.entry;
        entry.slot_first = slots.size();
        entries.push_back(entry);
        slots.insert(slots.end(), pass.slots.begin(), pass.slots.end());
    }
    if (!succeeded(cache::validate(h, entries, slots, expected))) return false;
    std::printf("%zu %llu\n", files.size() + 1, (unsigned long long)bytes);
    return true;
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && verify(argv[1])) return 0;
    } catch (const fs::filesystem_error&) {}
    std::fputs("Select the folder containing the original manifest and all 720p profile modules.\n", stderr);
    return 1;
}
