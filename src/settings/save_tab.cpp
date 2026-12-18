#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <exception>
#include <string>
#include <vector>

#include "kit.hpp"
#include "screens.hpp"
#include "../save_editor/save_reader.hpp"

namespace o2n::ui
{

static std::vector<std::string> listJksvZips(const std::string& dir)
{
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (struct dirent* e = readdir(d)) {
        std::string name(e->d_name);
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0)
            out.push_back(dir + "/" + name);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

brls::View* saveReaderCard()
{
    auto* c = card();
    c->addView(note("Experimental PokoHexNX (read-only). Inspects JKSV ZIP backups in "
                    "sdmc:/JKSV/Pokopia without writing or sending save data."));
    auto* status = note("No backup inspected yet.");
    c->addView(status);

    auto* btn = button("Inspect latest JKSV backup", ButtonKind::Plain, [status] {
        const std::string dir = "sdmc:/JKSV/Pokopia";
        auto zips = listJksvZips(dir);
        if (zips.empty()) {
            status->setText("No .zip backups found in sdmc:/JKSV/Pokopia.");
            return;
        }
        o2n::save::SaveReport rep;
        try {
            rep = o2n::save::read_jksv_backup(zips.back());
        } catch (const std::exception& e) {
            // Out of memory or a stream failure: report it, never close Settings.
            status->setText(std::string("Backup could not be read: ") + e.what());
            return;
        }
        if (!rep.ok) {
            status->setText("Backup rejected: " + rep.error);
            return;
        }
        char buf[256];
        if (rep.coins_available) {
            std::snprintf(buf, sizeof(buf), "Valid %s (0x%08x, %u B) | Life Coins: %d%s",
                          rep.version_label.c_str(), rep.save_id, rep.decoded_bytes,
                          rep.life_coins,
                          rep.coins_verified ? " (read-only)"
                                             : " (unverified: this version's coin location is "
                                               "not confirmed yet)");
        } else {
            std::snprintf(buf, sizeof(buf), "Valid %s (0x%08x, %u B) | Coins: unavailable",
                          rep.version_label.c_str(), rep.save_id, rep.decoded_bytes);
        }
        status->setText(buf);
    });
    c->addView(btn);
    return c;
}

} // namespace o2n::ui
