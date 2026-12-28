#include "selfupdate.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <thread>
#include <vector>

#include <borealis.hpp>

#include "appupdate.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "paths.hpp"
#include "tasks.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace o2n::gui
{
using namespace o2n::desk;

namespace
{
#if defined(_WIN32) || defined(__APPLE__)
std::string pidText()
{
#ifdef _WIN32
    return std::to_string(GetCurrentProcessId());
#else
    return std::to_string(getpid());
#endif
}

// A file of the app's engine folder (next to o2n_fetch.py), or "".
fs::path engineFile(const char* name)
{
    std::string fetch = helperFile("o2n_fetch.py");
    std::error_code ec;
    fs::path p = fetch.empty() ? fs::path() : fromUtf8(fetch).parent_path() / name;
    return !p.empty() && fs::is_regular_file(p, ec) ? p : fs::path();
}

// The script and the download in a folder of their own outside the app,
// which the install moves.
bool stage(const fs::path& script, const std::string& file, fs::path& s, fs::path& z,
           std::string& why)
{
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / "pkp2nx-update";
    fs::create_directories(dir, ec);
    s = dir / script.filename();
    z = dir / fromUtf8(file).filename();
    if (!fs::copy_file(script, s, fs::copy_options::overwrite_existing, ec) ||
        !fs::copy_file(fromUtf8(file), z, fs::copy_options::overwrite_existing, ec)) {
        why = "cannot copy the update to " + toUtf8(dir) + " (" + ec.message() + ")";
        return false;
    }
    return true;
}
#endif

void failed(const std::string& why)
{
    alert("The Update Did Not Install",
          why + ". Nothing changed. You can download the new version by hand from the "
                "release page (Settings, Updates).");
}

// A copy, build or other task running: the update waits (the app must not
// quit in the middle of one).
bool busyNow(const char* what)
{
    if (running() == 0) {
        return false;
    }
    if (running("app-update")) {
        alert("The Update Is Downloading", "The app closes and starts the new version when it is done. "
                                           "Settings, Updates shows how far it is.");
        return true;
    }
    alert("Update Waits",
          std::string("A copy, build or other task is running. ") + what +
              " Try again when it has finished (Settings, Updates).");
    return true;
}

void install(const std::string& file, int waits = 0)
{
    // Called right after the download: its own task is still ending.
    if (waits > 0 && running() > 0) {
        brls::delay(250, [file, waits] { install(file, waits - 1); });
        return;
    }
    if (busyNow("The update is downloaded and installs when you press Update Now again.")) {
        return;
    }
    std::string why;
    std::vector<std::string> argv, drop;
#if defined(_WIN32)
    fs::path script = engineFile("apply-update.ps1"), s, z;
    if (script.empty()) {
        return failed("apply-update.ps1 is missing next to the app");
    }
    if (!stage(script, file, s, z, why)) {
        return failed(why);
    }
    const char* sys = std::getenv("SystemRoot");
    std::string ps = std::string(sys ? sys : "C:\\Windows") +
                     "\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    argv = { ps, "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File",
             toUtf8(s), "-AppPid", pidText(), "-Zip", toUtf8(z), "-Root",
             toUtf8(fromUtf8(appDir()).parent_path()) };
#elif defined(__APPLE__)
    fs::path script = engineFile("apply-update.sh"), s, z;
    if (script.empty()) {
        return failed("apply-update.sh is missing in the app");
    }
    if (!stage(script, file, s, z, why)) {
        return failed(why);
    }
    // <bundle>/Contents/MacOS/<exe>
    fs::path bundle = fromUtf8(appDir()).parent_path().parent_path();
    if (access(bundle.parent_path().c_str(), W_OK) != 0) {
        return failed("macOS does not let the app change the folder it is in. Close PKP2NX, move it "
                      "to your Applications folder in the Finder, open it from there and update again");
    }
    argv = { "/bin/sh", toUtf8(s), pidText(), toUtf8(z), toUtf8(bundle) };
#else
    const char* image = std::getenv("APPIMAGE");
    if (!image || !*image) {
        alert("Update Downloaded",
              "This copy of the app is not running as an AppImage, so it cannot replace "
              "itself. The new AppImage is here: " + file);
        return;
    }
    if (!appupdate::replaceAppImage(file, image, why)) {
        return failed(why);
    }
    argv = { image };
    // The new AppImage sets its own; the old mount's must not reach it.
    drop = { "APPDIR", "APPIMAGE", "ARGV0", "OWD", "LD_LIBRARY_PATH", "PYTHONHOME", "PYTHONPATH" };
#endif
    if (!appupdate::startDetached(argv, why, drop)) {
#if defined(_WIN32) || defined(__APPLE__)
        return failed(why);
#else
        alert("The Update Is Installed",
              "The new version is in place, but it could not be started (" + why +
                  "). Close PKP2NX and open it again by hand. The version you had is next to it, "
                  "with .previous at the end of its name.");
        return;
#endif
    }
    brls::Application::quit();
}

// Offers when no copy, build or other task runs; else looks again later.
void offerWhenIdle(const std::string& version)
{
    if (running() > 0) {
        std::thread([version] {
            std::this_thread::sleep_for(std::chrono::seconds(30));
            brls::sync([version] { offerWhenIdle(version); });
        }).detach();
        return;
    }
    offerAppUpdate(version);
}
}

void checkAppUpdateAtStart()
{
    static bool asked = false;
    if (asked || payload().repo.empty() || settings().autoUpdate != "on") {
        return;
    }
    asked = true;
    // Full releases only: test builds are never offered by themselves.
    startTask("app-update-check", { "updates", payload().repo, O2N_UI_VERSION },
              [](const Task& t) {
                  if (t.ok && t.result["state"].str() == "release") {
                      offerWhenIdle(t.result["version"].str());
                  }
              },
              Program::Fetcher);
}

void offerAppUpdate(const std::string& version, bool test)
{
    confirm((test ? "Test Build " : "PKP2NX ") + version + " Is Ready",
            "Update now? The app downloads it, checks that it is signed by PKP2NX, then "
            "closes and starts the new version. Your settings and games stay. The "
            "version you have now is kept, so you can go back by hand.",
            "Update Now", [test] { downloadAppUpdate(test); });
}

void downloadAppUpdate(bool test)
{
    if (busyNow("Nothing was downloaded.")) {
        return;
    }
    std::vector<std::string> args = { "app-update", payload().repo, O2N_UI_VERSION,
                                      toUtf8(fromUtf8(dataDir()) / "updates") };
    if (test) {
        args.push_back("--testing");
    }
    startTask("app-update", args, [](const Task& t) {
        if (!t.ok) {
            alert("The Update Did Not Download", t.trouble.text + (t.trouble.fix.empty() ? "" : " " + t.trouble.fix));
            return;
        }
        std::string state = t.result["state"].str();
        if (state != "release" && state != "test") {
            alert("Up to Date", "This is the newest version.");
            return;
        }
        std::string file = t.result["file"].str();
        brls::sync([file] { install(file, 20); });
    }, Program::Fetcher);
}
}
