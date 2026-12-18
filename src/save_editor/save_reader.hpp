#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace o2n::save {

enum class LayoutStatus {
    Ok,
    Unsupported,
    Corrupt,
};

struct SaveReport {
    bool ok = false;
    LayoutStatus status = LayoutStatus::Corrupt;
    std::string version_label = "Unknown";
    uint32_t save_id = 0;
    uint32_t decoded_bytes = 0;
    bool coins_available = false;
    bool coins_verified = false;  // offset confirmed for this version
    int32_t life_coins = 0;
    std::string error;
};

SaveReport parse_cmndat(const uint8_t *data, size_t len);
SaveReport read_jksv_backup(const std::string &zip_path);

} // namespace o2n::save
