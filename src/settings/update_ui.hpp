#pragma once
namespace brls {
class Box;
}
namespace swupd {
void init(const char *);
// After borealis starts (its romfs holds the Rescue app): the folder rename.
void prepareFolder();
brls::Box *controls();
bool logsConfigured();
void sendLogs();
void tick();
void shutdown();
} // namespace swupd
