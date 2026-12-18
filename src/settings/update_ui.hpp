#pragma once
namespace brls {
class Box;
}
namespace swupd {
void init(const char *);
brls::Box *controls();
bool logsConfigured();
void sendLogs();
void tick();
void shutdown();
} // namespace swupd
