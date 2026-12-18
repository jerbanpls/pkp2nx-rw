#pragma once
namespace brls {
class Box;
}
namespace swupd {
void init(const char *);
brls::Box *controls();
void tick();
void shutdown();
} // namespace swupd
