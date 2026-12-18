#include "games.hpp"

#include <dirent.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include <sys/stat.h>

#include <cstdio>
#include <ctime>
#include <utility>

extern "C" {
#include "o2n/dump.h"
}

namespace o2n::ui
{
namespace
{
std::vector<Game> g_games;
O2nUiApp g_app;
int g_appGame = -1;
}

std::string Game::displayName() const
{
    return hasInfo && info->name[0] ? std::string(info->name) : folder;
}

std::string Game::dir() const
{
    return root() + "/games/" + folder;
}

std::string Game::settingsPath() const
{
    return dir() + "/" + O2N_SETTINGS_NAME;
}

std::string root()
{
    return o2n_ui_root();
}

std::string Game::logDir() const
{
    return dir() + "/" + O2N_GAME_LOG_DIR;
}

std::string logDir()
{
    return root() + "/logs";
}

bool lastRun(std::string& summary, std::string& dir, std::string& game)
{
    std::vector<std::pair<std::string, std::string>> dirs = { { logDir(), "" } };
    for (const Game& g : g_games) {
        dirs.push_back({ g.logDir(), g.displayName() });
    }
    // A card without file times gives 0 for each: then the last game found.
    time_t newest = 0;
    bool found = false;
    for (auto& [d, name] : dirs) {
        struct stat st;
        if (stat((d + "/last-summary.txt").c_str(), &st) == 0 &&
            (!found || st.st_mtime >= newest)) {
            newest = st.st_mtime;
            dir = d;
            game = name;
            found = true;
        }
    }
    if (!found) {
        return false;
    }
    summary = readText(dir + "/last-summary.txt", 600);
    return true;
}

uint64_t folderBytes(const std::string& dir, int depth)
{
    DIR* dp = opendir(dir.c_str());
    if (!dp) {
        return 0;
    }
    uint64_t total = 0;
    std::vector<std::string> subs;
    while (struct dirent* e = readdir(dp)) {
        std::string n = e->d_name;
        if (n == "." || n == "..") {
            continue;
        }
        std::string p = dir + "/" + n;
        struct stat st;
        // lstat where there is one: a link is not followed into another tree.
#ifdef _WIN32
        if (stat(p.c_str(), &st) != 0) {
#else
        if (lstat(p.c_str(), &st) != 0) {
#endif
            continue;
        }
        if (S_ISREG(st.st_mode)) {
            total += (uint64_t)st.st_size;
        } else if (S_ISDIR(st.st_mode) && depth > 0) {
            subs.push_back(p);
        }
    }
    closedir(dp);
    for (const std::string& p : subs) {
        total += folderBytes(p, depth - 1);
    }
    return total;
}

std::string sizeText(uint64_t bytes)
{
    char b[32];
    const double k = 1024.0;
    if (bytes >= (uint64_t)(k * k * k)) {
        std::snprintf(b, sizeof(b), "%.1f GB", bytes / (k * k * k));
    } else if (bytes >= (uint64_t)(k * k)) {
        std::snprintf(b, sizeof(b), "%.1f MB", bytes / (k * k));
    } else {
        std::snprintf(b, sizeof(b), "%.0f KB", bytes / k);
    }
    return b;
}

int deleteLogs()
{
    std::vector<std::string> dirs = { logDir() };
    for (const Game& g : g_games) {
        dirs.push_back(g.logDir());
    }
    int left = 0;
    for (const std::string& d : dirs) {
        DIR* dp = opendir(d.c_str());
        if (!dp) {
            continue;
        }
        std::vector<std::string> files;
        while (struct dirent* e = readdir(dp)) {
            std::string p = d + "/" + e->d_name;
            struct stat st;
            if (stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
                files.push_back(p);
            }
        }
        closedir(dp);
        for (const std::string& p : files) {
            left += std::remove(p.c_str()) != 0;
        }
    }
    return left;
}

void loadGames()
{
    std::string games = root() + "/games";
#ifdef _WIN32
    _mkdir(root().c_str());
    _mkdir(games.c_str());
#else
    mkdir(root().c_str(), 0777);
    mkdir(games.c_str(), 0777);
#endif
    static char names[32][O2N_NAME_MAX];
    int n = o2n_dump_list(games.c_str(), names, 32);
    g_games.clear();
    for (int k = 0; k < n; k++) {
        Game g;
        g.folder = names[k];
        g.info = std::make_unique<O2nGameInfo>();
        std::string p = g.dir() + "/" + O2N_GAME_INFO_NAME;
        g.hasInfo = o2n_game_info_load(g.info.get(), p.c_str());
        g_games.push_back(std::move(g));
    }
    refreshApp();
}

std::vector<Game>& games()
{
    return g_games;
}

const O2nUiApp& runningApp()
{
    return g_app;
}

void refreshApp()
{
    o2n_ui_running_app(&g_app);
    g_appGame = -1;
    for (size_t k = 0; k < g_games.size(); k++) {
        if (g_app.tid && g_games[k].hasInfo && g_games[k].info->title_id == g_app.tid) {
            g_appGame = (int)k;
        }
    }
}

int runningGame()
{
    return g_app.self ? -1 : g_appGame;
}

std::string readText(const std::string& path, size_t limit)
{
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) {
        return "";
    }
    std::string s(limit, '\0');
    size_t n = std::fread(&s[0], 1, limit, f);
    std::fclose(f);
    s.resize(n);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) {
        s.pop_back();
    }
    return s;
}

std::string hex16(uint64_t v)
{
    char b[24];
    std::snprintf(b, sizeof(b), "%016llX", (unsigned long long)v);
    return b;
}
}
