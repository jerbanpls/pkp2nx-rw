#include "o2n/config.h"
#include "repair_flow.hpp"
#include "swupd_key.h"
#include <cstring>
#include <switch.h>

namespace swupd {
void idle() {
  u64 pid = 0, self = 0;
  require(R_SUCCEEDED(pmdmntInitialize()),
          "Cannot check running game. Use the PC.");
  Result rc = pmdmntGetApplicationProcessId(&pid);
  pmdmntExit();
  // From the Album there is no application at all: closing games does not help.
  require(R_SUCCEEDED(rc), "Hold R while you start any game. Open Rescue in the "
                           "homebrew menu that appears.");
  require(R_SUCCEEDED(svcGetProcessId(&self, CUR_PROCESS_HANDLE)) && pid == self,
          "A game is still open. Close it on the HOME Menu, then try again.");
}
void space(size_t bytes) {
  auto fs = fsdevGetDeviceFileSystem("sdmc");
  s64 free = 0;
  require(fs && R_SUCCEEDED(fsFsGetFreeSpace(fs, "/", &free)) &&
              free >= s64(bytes + 1024 * 1024),
          "Insufficient SD space. Use PC recovery.");
}
} // namespace swupd
namespace {
using namespace o2n::repair;

// One picture on the screen. The picture is copied line by line, as the screen's lines can be
// longer.
void show(Framebuffer &screen, View &view, const Words &words, float held) {
  view.draw(words, held);
  u32 stride = 0;
  auto *to = static_cast<u8 *>(framebufferBegin(&screen, &stride));
  if (to)
    for (int y = 0; y < HEIGHT; y++)
      memcpy(to + size_t(y) * stride, view.pixels().data() + size_t(y) * WIDTH, WIDTH * 4);
  framebufferEnd(&screen);
}
} // namespace

int main() {
  using namespace swupd;
  constexpr float HOLD = 1.2f; // seconds; A opened this app, so one press must not be enough
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  PadState pad;
  padInitializeAny(&pad);
  Framebuffer screen{};
  framebufferCreate(&screen, nwindowGetDefault(), WIDTH, HEIGHT, PIXEL_FORMAT_RGBA_8888, 2);
  framebufferMakeLinear(&screen);
  View view;
  PlFontData font{};
  plInitialize(PlServiceType_User);
  if (R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard)))
    view.useFont(static_cast<const unsigned char *>(font.address));

  Flow flow({O2N_SD_ROOT, "sdmc:/atmosphere/contents/" + string(updateTitle) + "/exefs", 0});
  show(screen, view, flow.words(), 0);
  u64 since = 0; // when A went down
  bool released = false, shown = true;
  while (appletMainLoop()) {
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_B)
      break;
    const bool down = padGetButtons(&pad) & HidNpadButton_A;
    released |= !down;
    if (down && released && flow.canRepair()) {
      if (!since)
        since = armGetSystemTick();
      const float held = armTicksToNs(armGetSystemTick() - since) / 1e9f / HOLD;
      show(screen, view, flow.words(), held);
      shown = false;
      if (held < 1)
        continue;
      show(screen, view, Flow::working(), 0);
      flow.repair();
      released = false;
    }
    since = 0;
    if (!shown) {
      show(screen, view, flow.words(), 0);
      shown = true;
    }
    svcSleepThread(16'000'000);
  }
  framebufferClose(&screen);
  plExit();
  return 0;
}
