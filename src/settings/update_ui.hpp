#pragma once
#include <string>
namespace brls {
class Box;
}
namespace swupd {
void init(const char *);
// After borealis starts (its romfs holds the Rescue app): the folder rename.
void prepareFolder();
// Once the first screen is there: says so when the app and the game are two versions.
void warnVersions();
brls::Box *controls();
// For the player when the game on the card is a version without the mods; else empty.
std::string modsNote();
bool logsConfigured();
void sendLogs();
void tick();
void shutdown();
} // namespace swupd
