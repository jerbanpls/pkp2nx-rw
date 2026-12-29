#include "update_ui.hpp"
#include "games.hpp"
#include "kit.hpp"
#include "swupd_key.h"
#include "update.hpp"
#include "version_check.hpp"
#include "log_bundle.hpp"
#include <sstream>
#include <cctype>
#include <cstring>
#include <switch.h>
#include <cerrno>
#include <sys/stat.h>
#include <thread>

extern "C" {
#include "o2n/config.h"
#include "o2n/nvn_pack.h"
#include "o2n/version.h"
}

// Borealis also releases the default mount in userAppExit. Never unmount
// it twice after a successful early release for a launcher swap.
static bool released = false;
extern "C" Result __real_romfsUnmount(const char *);
extern "C" Result __wrap_romfsUnmount(const char *name) {
  if (strcmp(name, "romfs"))
    return __real_romfsUnmount(name);
  if (released)
    return 0;
  Result rc = __real_romfsUnmount(name);
  released = R_SUCCEEDED(rc);
  return rc;
}
namespace swupd {
void releaseResources() {
  require(R_SUCCEEDED(romfsExit()),
          "Launcher still in use. Close the game or open Rescue.");
}
using namespace o2n::ui;
namespace {
Paths paths;
std::thread worker;
std::atomic_bool done{false};
string error;
Release offer;
Source server;
bool installing = false, sending = false;
bool offerTesting = false; // the feed of the last check
string reportId;
string folderNote; // prepareFolder
bool exitInstall = false, exitUndo = false;
brls::Box *progressBox = nullptr;
brls::Box *progressFill = nullptr;
brls::Label *progressText = nullptr;
brls::Label *statusText = nullptr;
// Greyed when there is nothing to cancel, undo or keep. They stay
// selectable: a press says why nothing happens.
brls::Button *cancelBtn = nullptr;
brls::Button *undoBtn = nullptr;
brls::Button *keepBtn = nullptr;
// The card with these views. They go with it, also while a check or a download runs.
class Controls : public brls::Box {
public:
  Controls() : brls::Box(brls::Axis::COLUMN) {
    setAlignItems(brls::AlignItems::STRETCH);
    addView(inside);
  }
  // A new page may be made before the old one is gone: only the last one counts.
  ~Controls() override {
    if (shown != this)
      return;
    shown = nullptr;
    progressBox = progressFill = nullptr;
    progressText = statusText = nullptr;
    cancelBtn = undoBtn = keepBtn = nullptr;
  }
  brls::Box *const inside = card();
  static Controls *shown;
};
Controls *Controls::shown = nullptr;
bool busy() { return worker.joinable() || exitInstall || exitUndo; }
bool downloading() { return worker.joinable() && !done && !cancelled; }
void shade(brls::Button *b, bool on) {
  if (b)
    b->setState(on ? brls::ButtonState::ENABLED : brls::ButtonState::DISABLED);
}
// Reads the installed files, so it runs when something changed, not every frame, and never while
// a download writes.
void refresh() {
  const Look now = busy() ? Look{} : look(paths);
  shade(cancelBtn, downloading());
  shade(undoBtn, now.canUndo);
  shade(keepBtn, now.canKeep);
  if (statusText && !busy())
    statusText->setText(now.status);
}

// The progress of what runs now, from its start; tick() goes on with it.
void showProgress() {
  if (!progressBox)
    return;
  progressFill->setWidthPercentage(0);
  progressText->setText(sending ? "Collecting logs..."
                        : installing ? "Downloading update..."
                                     : "Checking for updates...");
  progressBox->setVisibility(brls::Visibility::VISIBLE);
}

// Another version of the game than the one that releases and mods are made for.
bool otherGame() {
  const string module = installedGame(paths).module;
  return !module.empty() && module != updateModule;
}

// Releases are signed for one game version only.
string otherVersion() {
  return string("PC needed. Updates on the console are for game version ") +
         updateGame + ". For another one, such as 2.0.1a, get the new PKP2NX "
         "with the desktop app and copy the game to the console again.";
}

string first(const string &path, long offset, size_t n) {
  string data(n, '\0');
  FILE *f = fopen(path.c_str(), "rb");
  require(f, "PC needed. Missing game or shader pack.");
  bool ok = !fseek(f, offset, SEEK_SET) && fread(data.data(), 1, n, f) == n;
  fclose(f);
  require(ok, "PC needed. Can't read the game or pack header.");
  return data;
}

O2nUpdateConfig config() {
  O2nUpdateConfig c{};
  o2n_update_load(&c, (paths.root + "/update.ini").c_str());
  return c;
}

Source source() {
  auto c = config();
  require(c.enabled, "Turn on Updates first.");
  string relPrefix =
      "https://github.com/" + string(updateRepo) + "/releases/";
  if (!c.url[0]) {
    require(updateProdReady && !string(updateRepo).empty(),
            "This build has no release key.");
    return {feedBase(relPrefix, testingChannel(paths)), ""};
  }
  string url = c.url;
  require(url.rfind("https://", 0) == 0 && url.find('/', 8) != string::npos,
          "Check the update server address.");
  if (!string(updateRepo).empty() && url.rfind(relPrefix, 0) == 0) {
    require(updateProdReady, "This build has no release key.");
    return {url, ""};
  }
#ifdef PKP_RELEASE_ONLY
  throw std::runtime_error("Release updates only. Clear the custom update URL on PC.");
#else
  auto ca = readFile(paths.work() + "test-ca.der", 8192);
  require(!ca.empty(), "Missing local test CA.");
  Source src{url, ca};
  testHost(src);
  return src;
#endif
}

void begin(bool install) {
  if (busy())
    return;
  try {
    auto src = source();
    require(!install || (src.base == server.base && src.ca == server.ca),
            "Check again after changing servers.");
    server = src;
    if (!install)
      offerTesting = src.base == feedBase("https://github.com/" + string(updateRepo) + "/releases/", true);
    installing = install;
    cancelled = false;
    done = false;
    progressBytes = 0;
    progressTotal = 0;
    error.clear();
    showProgress();
    worker = std::thread([] {
      try {
        if (installing)
          stage(paths, server, offer);
        else
          offer = check(paths, server);
      } catch (const std::exception &e) {
        error = e.what();
      }
      done = true;
    });
    stayAwake(true);
    refresh();
    toast(install ? "Downloading and verifying..." : "Checking for updates...");
  } catch (const std::exception &e) {
    alert("Updates", e.what());
  }
}
} // namespace

void idle() {
  const O2nUiApp a = o2n_ui_running_app();
  require(a.rc || !a.pid || a.self,
          "A game is still open. Close it on the HOME Menu, then try again.");
  // Opened from the Album there is no application at all, and too little memory.
  require(!a.rc, "This needs more memory than the Album gives this app. Close it, "
                 "hold R while you start any game, and open PKP2NX in the "
                 "homebrew menu that appears.");
}

void preflight(const Paths &p) {
  idle();
  struct stat st{};
  auto base = p.exefs.substr(0, p.exefs.rfind('/'));
  require(hosversionIsAtmosphere(), "PC needed. Atmosphere was not detected.");
  // A game installed by the desktop app has no override folder yet: its
  // runtime is in the title. The install makes the folder (update.cpp, apply).
  require(stat(p.exefs.c_str(), &st) ? errno == ENOENT : S_ISDIR(st.st_mode),
          "PC needed. Check the Atmosphere override folder.");
  for (auto path :
       {base + "/exefs.nsp", p.exefs + "/main.npdm", p.exefs + "/main.stub"}) {
    require(stat(path.c_str(), &st) < 0 && errno == ENOENT,
            "PC needed. Conflicting override.");
  }
  const auto game = installedGame(p);
  require(game.title == updateTitle,
          "PC needed. Copy the game to the console again with the desktop app.");
  require(!game.module.empty() && game.data,
          "PC needed. Game files are missing: copy the game to the console "
          "again with the desktop app.");
  const auto pack = first(p.root + "/games/pokopia/shaders.pack", 0, 8);
  require(pack == O2N_PACK_MAGIC || pack == O2N_PACK_MAGIC_SMALL,
          "PC needed. The shader pack is missing: build it and copy it with "
          "the desktop app.");
  require(game.module == updateModule, otherVersion());
}

void space(size_t bytes) {
  auto fs = fsdevGetDeviceFileSystem("sdmc");
  s64 avail = 0;
  require(fs && R_SUCCEEDED(fsFsGetFreeSpace(fs, "/", &avail)) &&
              avail >= s64(bytes + 1024 * 1024),
          "Insufficient SD space or SD unavailable.");
}

void init(const char *arg) {
  paths = {O2N_SD_ROOT,
           "sdmc:/atmosphere/contents/" + string(updateTitle) + "/exefs", 0};
  string launch = arg ? arg : "";
  for (auto &c : launch)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  auto slash = launch.find_last_of("/\\");
  string base = slash == string::npos ? launch : launch.substr(slash + 1);
  paths.active = (base == "ounce2nx.nro") ? 2 : 1;
}

void prepareFolder() {
  try {
    folderNote = prepareMove(paths, "romfs:/rescue/PKP2NX-Rescue.nro");
  } catch (const std::exception &e) {
    folderNote = string("Folder rename not ready: ") + e.what();
  }
  try {
    renewRescue(paths, "romfs:/rescue/PKP2NX-Rescue.nro");
  } catch (const std::exception &e) {
    if (folderNote.empty())
      folderNote = string("PKP2NX Rescue is still an older version: ") + e.what();
  }
}

void warnVersions() {
  auto v = checkVersions(paths, O2N_VERSION);
  if (!v.differs)
    return;
  // Sure of it: ask. The title may have been installed again since its last
  // start: a hint, and the whole text on the Updates page.
  const bool updates = !otherGame();
  const string words = versionNote(v, O2N_VERSION, updates);
  if (v.installed && updates)
    confirm(words, "Check for Update", [] { begin(false); });
  else if (v.installed)
    alert("", words);
  else
    toast("The game and this app may be different versions. See App Settings, Updates.");
}

string modsNote() {
  if (!otherGame())
    return "";
  return string("The mods of PKP2NX and its tabs in the game's own Settings need game version ") +
         updateGame + ". The game on this console is another version, so they are off. "
         "The game runs without them.";
}

// Both read whole programs from the SD card first, which takes some seconds.
static void afterCheck(void (*ask)()) {
  if (busy())
    return;
  toast("Checking the installed files...");
  brls::delay(300, [ask] {
    if (!busy())
      ask();
  });
}

static void askKeep() {
  bool pending = false;
  try {
    pending = canKeep(paths);
  } catch (const std::exception &) {
  }
  if (!pending) {
    alert("Keep", "No installed update to keep.");
    return;
  }
  confirm("Keep the installed update? This page can then no longer undo it. PKP2NX Rescue can still "
          "go back until the next update.",
          "Keep", [] {
            try {
              keep(paths);
              prepareFolder();
              refresh();
              alert("Keep", folderNote.empty() ? "Update kept." : "Update kept. " + folderNote);
            } catch (const std::exception &e) {
              alert("Keep", e.what());
            }
          });
}

static void askUndo() {
  if (!look(paths).canUndo) {
    alert("Undo", "There is no update to go back to.");
    return;
  }
  confirm("Restore previous files? Damaged files will be moved aside.", "Restore", [] {
    if (busy())
      return;
    try {
      idle();
      require(paths.active && canUndo(paths), "No recoverable update found here.");
      exitUndo = true;
      brls::Application::quit();
    } catch (const std::exception &e) {
      alert("Undo", e.what());
    }
  });
}

brls::Box *controls() {
  auto view = Controls::shown = new Controls();
  auto box = view->inside;
  const bool other = otherGame();
  const string versions = versionNote(checkVersions(paths, O2N_VERSION), O2N_VERSION, !other);
  if (!versions.empty()) {
    auto vn = note(versions, 17);
    vn->setTextColor(color.warn);
    vn->setMarginBottom(10);
    box->addView(vn);
  }
  if (other) {
    auto on = note(otherVersion(), 17);
    on->setTextColor(color.warn);
    on->setMarginBottom(10);
    box->addView(on);
  }
  auto state = note(config().enabled ? "Enabled. Checks are manual."
                                     : "Off. No automatic connections.",
                    17);
  box->addView(state);
  auto addBtn = [&](const std::string &label, ButtonKind kind,
                    std::function<void()> fn) {
    auto b = button(label, kind, std::move(fn));
    b->setMarginTop(10);
    box->addView(b);
    return b;
  };
  addBtn("Turn Updates On / Off", ButtonKind::Plain, [state] {
    if (busy())
      return;
    auto c = config();
    c.enabled = !c.enabled;
    if (!o2n_update_save(&c, (paths.root + "/update.ini").c_str())) {
      alert("Updates", "Cannot save update preferences.");
      return;
    }
    state->setText(c.enabled ? "Enabled. Checks are manual."
                             : "Off. No automatic connections.");
  });
  auto channel = note(testingChannel(paths) ? "Test builds: on. Checks offer the newest test build."
                                            : "Test builds: off. Checks offer the full release.",
                      16);
  channel->setMarginTop(10);
  box->addView(channel);
  addBtn("Test Builds On / Off", ButtonKind::Plain, [channel] {
    if (busy())
      return;
    bool on = !testingChannel(paths);
    string text = on
        ? "Test builds are early versions for testers. They can have bugs, and a "
          "test build can change or break save editing or games. They are signed "
          "like full releases. Turn test builds on?"
        : "Turn test builds off? The next check offers the full release. "
          "Installing it replaces the test build you have.";
    confirm(text, on ? "Turn On" : "Turn Off", [channel, on] {
      try {
        setTestingChannel(paths, on);
      } catch (const std::exception &e) {
        alert("Updates", e.what());
        return;
      }
      channel->setText(on ? "Test builds: on. Checks offer the newest test build."
                          : "Test builds: off. Checks offer the full release.");
    });
  });
  addBtn("Check for Update", ButtonKind::Primary, [] { begin(false); });
  cancelBtn = addBtn("Cancel Download", ButtonKind::Plain, [] {
    if (!downloading()) {
      toast("Nothing is downloading.");
      return;
    }
    cancelled = true;
    refresh();
  });
  progressBox = column();
  progressBox->setMarginTop(12);
  progressBox->setMarginBottom(4);
  progressText = note("", 16);
  progressBox->addView(progressText);
  auto track = column();
  track->setHeight(8);
  track->setCornerRadius(4);
  track->setBackgroundColor(color.raised);
  track->setMarginTop(6);
  progressFill = column();
  progressFill->setHeight(8);
  progressFill->setCornerRadius(4);
  progressFill->setBackgroundColor(color.accent);
  progressFill->setWidthPercentage(0);
  track->addView(progressFill);
  progressBox->addView(track);
  progressBox->setVisibility(brls::Visibility::GONE);
  box->addView(progressBox);
  if (worker.joinable())
    showProgress(); // back on this page in the middle of it
  // The console opens no file for writing that is being read here: not in the
  // middle of a download. tick() fills it in.
  statusText = note("", 17);
  statusText->setMarginTop(10);
  box->addView(statusText);
  if (!folderNote.empty()) {
    auto fn = note(folderNote, 16);
    fn->setMarginTop(10);
    box->addView(fn);
  }
  keepBtn = addBtn("Keep This Update", ButtonKind::Plain, [] { afterCheck(askKeep); });
  undoBtn = addBtn("Undo Last Update", ButtonKind::Danger, [] { afterCheck(askUndo); });
  refresh();
  return view;
}

bool logsConfigured() {
  struct stat st{};
  return !stat((paths.work() + "logs.ini").c_str(), &st) && S_ISREG(st.st_mode);
}

void sendLogs() {
  if (busy())
    return;
  confirm("Send recent PKP2NX logs for all games to the server set up on your PC? "
          "Logs can contain addresses and serial numbers.", "Send", [] {
    if (busy())
      return;
    LogDirs dirs{{logDir(), ""}};
    for (const auto &g : games())
      dirs.emplace_back(g.logDir(), g.folder);
    cancelled = false;
    done = false;
    installing = false;
    sending = true;
    progressBytes = 0;
    progressTotal = 0;
    error.clear();
    showProgress();
    toast("Sending logs...");
    worker = std::thread([dirs] {
      try {
        std::istringstream ini(readFile(paths.work() + "logs.ini", 2048));
        string line, url, token;
        while (std::getline(ini, line)) {
          if (!line.empty() && line.back() == '\r')
            line.pop_back();
          if (line.rfind("log_url=", 0) == 0)
            url = line.substr(8);
          if (line.rfind("log_token=", 0) == 0)
            token = line.substr(10);
        }
        Source src{url, readFile(paths.work() + "logs-ca.der", 8192)};
        auto fw = hosversionGet();
        string firmware = std::to_string(HOSVER_MAJOR(fw)) + "." +
                          std::to_string(HOSVER_MINOR(fw)) + "." + std::to_string(HOSVER_MICRO(fw));
        reportId = postLogs(src, token, bundleLogs(dirs, O2N_UI_VERSION, firmware));
      } catch (const std::exception &e) {
        error = e.what();
      }
      done = true;
    });
    stayAwake(true);
    refresh();
  });
}

void tick() {
  if (worker.joinable() && !done && progressBox) {
    size_t got = progressBytes.load();
    size_t total = progressTotal.load();
    if ((installing || sending) && total > 0) {
      size_t pct = got >= total ? 100 : (got * 100) / total;
      progressFill->setWidthPercentage(static_cast<float>(pct));
      if (sending) {
        progressText->setText("Sending logs... " + std::to_string(pct) + "%");
      } else if (got >= total) {
        progressText->setText("Verifying signed files...");
      } else {
        progressText->setText("Downloading... " + std::to_string(pct) + "% (" +
                              std::to_string(got / 1024) + " / " +
                              std::to_string((total + 1023) / 1024) + " KiB)");
      }
    }
  }
  if (!worker.joinable() || !done)
    return;
  // Not over another window or work that has the buttons off: borealis closes whichever is on top.
  // The result waits until one of the app's own pages is there again.
  if (brls::Application::isInputBlocks() ||
      brls::Application::getActivitiesStack().size() > 1)
    return;
  if (progressBox)
    progressBox->setVisibility(brls::Visibility::GONE);
  worker.join();
  stayAwake(false);
  refresh();
  if (sending) {
    sending = false;
    alert("Send Logs", cancelled ? "Canceled." : error.empty() ? "Report ID: " + reportId : error);
    return;
  }
  if (cancelled) {
    toast("Canceled.");
    return;
  }
  if (!error.empty()) {
    alert("Updates", error);
    return;
  }
  if (installing) {
    confirm("Files verified. Close settings to install. Reopen Updates to "
            "check or undo. "
            "If settings will not open afterward, open PKP2NX Rescue.",
            "Install and Exit", [] {
              if (!busy()) {
                exitInstall = true;
                brls::Application::quit();
              }
            });
  } else if (offer.pc)
    alert("PC Needed", offer.reason);
  else
    confirm(string(offerTesting ? "Test build " : "Full release ") + offer.version +
                (olderVersion(offer.version, O2N_VERSION) ? " (older than your " O2N_VERSION ")"
                 : !offerTesting && string(O2N_VERSION).find("-pre") != string::npos ? " (replaces your test build)" : "") +
                "\n" + (offer.notes == offer.version ? "" : offer.notes + "\n") +
                std::to_string((offer.app.size + offer.runtime.size + 1023) /
                               1024) +
                " KiB. Download?",
            "Download", [] { begin(true); });
}

void shutdown() {
  // Work that was cut off by leaving never said that it ended, and borealis is
  // gone: the homebrew menu goes on in this process and may sleep.
  appletSetMediaPlaybackState(false);
  cancelled = true;
  if (worker.joinable())
    worker.join();
  if (!exitInstall && !exitUndo)
    return;
  // The UI loop is over. Release the read-only resources before changing its
  // NRO.
  try {
    finish(paths, exitUndo, &offer);
  } catch (const std::exception &) {
    // The persisted transaction remains recoverable on the next launch.
  }
}
} // namespace swupd
