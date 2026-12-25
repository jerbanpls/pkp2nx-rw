// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "onlyone.hpp"

#include "engine.hpp"
#include "paths.hpp"

#include <SDL.h>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using namespace o2n::gui;

namespace
{

constexpr std::chrono::milliseconds WAIT(3000), LOOK_EVERY(100);

// Whether another app has the file. If not it is held from now on, until this program ends, in
// whatever way: the system lets go of it. The programs that the app starts do not get it.
// A file that cannot be made stops nobody.
bool othersHave(const std::filesystem::path& file)
{
#ifdef _WIN32
    const HANDLE held = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    return held == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
#else
    const int held = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (held < 0 || flock(held, LOCK_EX | LOCK_NB) == 0)
        return false;
    const bool taken = errno == EWOULDBLOCK;
    close(held);
    return taken;
#endif
}

} // namespace

bool o2n::gui::onlyOneOpen()
{
    const std::filesystem::path folder = fromUtf8(dataDir());
    std::error_code ignored;
    std::filesystem::create_directories(folder, ignored);
    const auto until = std::chrono::steady_clock::now() + WAIT;
    while (othersHave(folder / "open.lock"))
    {
        if (std::chrono::steady_clock::now() >= until)
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "PKP2NX",
                                     "PKP2NX is already open. Look for its window.", nullptr);
            return false;
        }
        std::this_thread::sleep_for(LOOK_EVERY);
    }
    return true;
}
