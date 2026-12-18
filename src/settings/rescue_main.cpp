#include "o2n/config.h"
#include "rescue.hpp"
#include "swupd_key.h"
#include <cstdio>
#include <switch.h>

namespace swupd {
void idle() {
  u64 pid = 0, self = 0;
  require(R_SUCCEEDED(pmdmntInitialize()),
          "Cannot check running game. Use the PC.");
  Result rc = pmdmntGetApplicationProcessId(&pid);
  pmdmntExit();
  require(R_SUCCEEDED(rc) &&
              R_SUCCEEDED(svcGetProcessId(&self, CUR_PROCESS_HANDLE)) &&
              pid == self,
          "Close the game. Use full application mode.");
}
void space(size_t bytes) {
  auto fs = fsdevGetDeviceFileSystem("sdmc");
  s64 free = 0;
  require(fs && R_SUCCEEDED(fsFsGetFreeSpace(fs, "/", &free)) &&
              free >= s64(bytes + 1024 * 1024),
          "Insufficient SD space. Use PC recovery.");
}
} // namespace swupd
int main() {
  using namespace swupd;
  consoleInit(nullptr);
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  PadState pad;
  padInitializeDefault(&pad);
  Paths p{O2N_SD_ROOT,
          "sdmc:/atmosphere/contents/" + string(updateTitle) + "/exefs", 0};
  printf("PKP2NX Rescue  |  Offline scan\n\n");
  Scan report{};
  bool ready = false, confirm = false;
  try {
    report = scan(p);
    printf("Backup runtime: %s\nTarget runtime: %s\n\n%s\n",
           report.kit.from == "-" ? "Installed title" : report.kit.from.c_str(),
           report.kit.to.c_str(), report.changes.c_str());
    ready = !report.changes.empty();
    puts(ready ? "A: review restore. Displaced files will be kept."
               : "Original files verified. No changes needed.");
  } catch (const std::exception &e) {
    puts(e.what());
  }
  puts("B: exit");
  while (appletMainLoop()) {
    padUpdate(&pad);
    auto down = padGetButtonsDown(&pad);
    if (down & HidNpadButton_B)
      break;
    if (ready && confirm && (down & HidNpadButton_Plus)) {
      ready = false;
      try {
        repair(p, report);
        puts("Original files verified. Review update history on PC. B: exit");
      } catch (const std::exception &e) {
        puts(e.what());
      }
    } else if (ready && !confirm && (down & HidNpadButton_A)) {
      confirm = true;
      puts("Restore listed files? Press + to confirm, B to exit.");
    }
    consoleUpdate(nullptr);
  }
  consoleExit(nullptr);
  return 0;
}
