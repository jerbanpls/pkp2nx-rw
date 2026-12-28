// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "cloud_islands.hpp"

#include "platform.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#ifndef _WIN32
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace o2n::ui;

namespace
{
constexpr size_t LARGEST_REPLY = 16 * 1024, LARGEST_CERTIFICATE = 8 * 1024; // as boot_apply.c takes it

fs::path certificateFile()
{
    return fs::path(o2n_ui_root()) / "cloud_ca.der";
}

bool isCertificate(const std::string& der)
{
    if (der.size() < 64 || der.size() > LARGEST_CERTIFICATE || der.compare(0, 2, "\x30\x82") != 0)
        return false;
    const size_t inside = static_cast<size_t>(static_cast<uint8_t>(der[2])) << 8 | static_cast<uint8_t>(der[3]);
    return inside + 4 == der.size();
}

#ifndef _WIN32
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr milliseconds NEAR{600}, REPLY{4000}; // a home network answers in a few

// A socket that connects without waiting; -1 when the console has none left.
int beginConnect(const in_addr& to, uint16_t port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0)
        return -1;
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port   = htons(port);
    at.sin_addr   = to;
    if (fcntl(fd, F_SETFL, O_NONBLOCK) == 0)
        (void)connect(fd, reinterpret_cast<const sockaddr*>(&at), sizeof(at)); // poll says how it went
    return fd;
}

bool connected(int fd)
{
    int wrong     = 0;
    socklen_t len = sizeof(wrong);
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &wrong, &len) == 0 && wrong == 0;
}

// Whether the socket is ready for `what` before the time is over.
bool ready(int fd, short what, Clock::time_point until)
{
    while (Clock::now() < until)
    {
        pollfd one{fd, what, 0};
        const int n = poll(&one, 1, 50);
        if (n > 0)
            return true;
        if (n < 0 && errno != EINTR)
            return false;
    }
    return false;
}

// Connected, or -1.
int reach(const std::string& address, uint16_t port)
{
    in_addr to{};
    if (inet_pton(AF_INET, address.c_str(), &to) != 1)
        return -1;
    const int fd = beginConnect(to, port);
    if (fd >= 0 && ready(fd, POLLOUT, Clock::now() + 3 * NEAR) && connected(fd))
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}

// GET over plain HTTP. False when there was no complete answer with "200".
bool fetch(const std::string& address, uint16_t port, const std::string& path, std::string& body)
{
    body.clear();
    const int fd = reach(address, port);
    if (fd < 0)
        return false;
    const auto until         = Clock::now() + REPLY;
    const std::string wanted = "GET " + path + " HTTP/1.1\r\nHost: " + address + "\r\nConnection: close\r\n\r\n";
    std::string all;
    bool ended = false;
    if (send(fd, wanted.data(), wanted.size(), 0) == static_cast<ssize_t>(wanted.size()))
        while (!ended && all.size() <= LARGEST_REPLY && ready(fd, POLLIN, until))
        {
            char some[4096];
            const ssize_t n = recv(fd, some, sizeof(some), 0);
            if (n > 0)
                all.append(some, static_cast<size_t>(n));
            else
                ended = n == 0;
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                break;
        }
    close(fd);

    const size_t head = all.find("\r\n\r\n");
    if (!ended || head == std::string::npos || all.compare(0, 7, "HTTP/1.") != 0 || all.compare(8, 5, " 200 ") != 0)
        return false;
    body = all.substr(head + 4);
    return true;
}

// Who of the addresses has this port open.
std::vector<std::string> whoAnswers(const uint8_t own[4], uint16_t port)
{
    struct Try
    {
        int fd;
        std::string address;
        Clock::time_point until;
    };
    constexpr size_t AT_ONCE = 24; // fewer when the console has no more sockets
    std::vector<std::string> found;
    std::vector<Try> open;
    int next = 1;
    while (next < 255 || !open.empty())
    {
        while (next < 255 && open.size() < AT_ONCE)
        {
            char address[16];
            std::snprintf(address, sizeof(address), "%u.%u.%u.%u", own[0], own[1], own[2], static_cast<unsigned>(next));
            in_addr to{};
            inet_pton(AF_INET, address, &to);
            const int fd = next == own[3] ? -1 : beginConnect(to, port);
            if (fd < 0 && next != own[3] && !open.empty())
                break; // again when one is free
            ++next;
            if (fd >= 0)
                open.push_back({fd, address, Clock::now() + NEAR});
        }
        std::vector<pollfd> all;
        for (const Try& one : open)
            all.push_back({one.fd, POLLOUT, 0});
        if (all.empty())
            continue;
        poll(all.data(), static_cast<nfds_t>(all.size()), 50);
        const auto now = Clock::now();
        for (size_t i = all.size(); i-- > 0;)
        {
            if (!all[i].revents && now < open[i].until)
                continue;
            if ((all[i].revents & POLLOUT) && connected(open[i].fd))
                found.push_back(open[i].address);
            close(open[i].fd);
            open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    return found;
}
#endif
} // namespace

IslandServer o2n::ui::askIslandServer(const std::string& address, uint16_t port, uint16_t game)
{
    IslandServer server;
#ifndef _WIN32
    std::string body;
    if (fetch(address, port, "/pkp/ca.der", body) && isCertificate(body))
        server.certificate = body;
    else if (!fetch(address, port, "/pkp/island-time", body) || body.find("\"offset\"") == std::string::npos)
        return server; // something else that has this port open
    server.address = address;
    const int fd   = reach(address, game);
    server.islands = fd >= 0;
    if (fd >= 0)
        close(fd);
#endif
    return server;
}

std::vector<IslandServer> o2n::ui::findIslandServers(const uint8_t own[4], uint16_t port, uint16_t game)
{
    std::vector<IslandServer> servers;
#ifndef _WIN32
    for (const std::string& address : whoAnswers(own, port))
    {
        IslandServer one = askIslandServer(address, port, game);
        if (!one.address.empty())
            servers.push_back(std::move(one));
    }
#endif
    return servers;
}

bool o2n::ui::hasIslandCertificate()
{
    std::error_code e;
    return fs::exists(certificateFile(), e);
}

bool o2n::ui::keepIslandCertificate(const std::string& certificate)
{
    const fs::path file = certificateFile(), part = file.string() + ".part";
    if (!isCertificate(certificate))
        return false;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(certificate.data(), static_cast<std::streamsize>(certificate.size()));
        out.close();
        if (!out)
            return false;
    }
    o2n_ui_card_flush();
    std::ifstream in(part, std::ios::binary);
    const std::string back{std::istreambuf_iterator<char>(in), {}};
    in.close();
    std::error_code e;
    if (back != certificate)
        return fs::remove(part, e), false;
    fs::remove(file, e); // FAT32 renames onto nothing
    fs::rename(part, file, e);
    o2n_ui_card_flush();
    return !e;
}

bool o2n::ui::dropIslandCertificate()
{
    const fs::path file = certificateFile(), off = file.string() + ".off";
    std::error_code e;
    if (!fs::exists(file, e))
        return true;
    fs::remove(off, e);
    fs::rename(file, off, e);
    o2n_ui_card_flush();
    return !e;
}
