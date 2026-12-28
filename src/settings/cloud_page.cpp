// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Extras, Cloud Islands: finding the player's own island server and asking before it is used.

#include "cloud_islands.hpp"
#include "games.hpp"
#include "platform.h"
#include "screens.hpp"

extern "C" {
#include "o2n/util.h"
}

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace o2n::ui;

namespace
{
using Use = std::function<bool(const std::string& address)>;

void choose(const std::string& title, const std::vector<std::string>& answers, std::function<void(size_t)> then)
{
    auto chosen = std::make_shared<int>(-1);
    auto* list  = new brls::Dropdown(
        title, answers, [chosen](int number) { *chosen = number; }, -1, [chosen, then = std::move(then)](int) {
            if (*chosen >= 0)
                then(static_cast<size_t>(*chosen));
        });
    brls::Application::pushActivity(new brls::Activity(list));
}

// `work` off the screen's thread, with a window over the page until it is done.
template <class Work, class Then>
void whileWaiting(const std::string& words, Work work, Then then)
{
    auto* box = column({text(words, 22.0f)});
    box->setPadding(40.0f, 40.0f, 40.0f, 40.0f);
    // Unseen, or the frame around the chosen row of the page would lie across the words.
    box->setFocusable(true);
    box->setHideHighlight(true);
    auto* window = new brls::Dialog(box);
    window->setCancelable(false);
    window->open();
    // The window has nothing to choose, so the buttons would reach the page under it.
    brls::Application::blockInputs(true);
    brls::async([window, work, then] {
        auto result = std::make_shared<decltype(work())>(work());
        brls::sync([window, then, result] {
            brls::Application::unblockInputs();
            window->close([then, result] { then(*result); });
        });
    });
}

void take(const IslandServer& server, const Use& use)
{
    if (server.certificate.empty() && !hasIslandCertificate())
        return alert("Update Your Server", "Your island server at " + server.address +
                                               " answers, but it is an older version that can't set up a console. Update "
                                               "pkp2nx-cloud-server, then try again.");
    confirm("Use the island server at " + server.address + " for Cloud Islands? The game will trust this server.", "Use It",
            [server, use] {
                if (!server.certificate.empty() && !keepIslandCertificate(server.certificate))
                    return alert("Couldn't Save", "Could not write cloud_ca.der to the SD card.");
                if (!use(server.address))
                    return; // it said why
                alert("Cloud Islands Ready", server.islands
                                                 ? "Start the game, go to the PC in your town, and choose Link Play, then Play on a "
                                                   "Cloud Island."
                                                 : "The settings are saved, but the server's port 443 does not answer. The game "
                                                   "needs it: check the server's ports.");
            });
}

void ask(const std::string& address, const Use& use)
{
    uint8_t ip[4];
    if (!o2n_parse_ipv4(address.c_str(), ip))
        return alert("Not an Address", "Type the server's address as numbers, for example 192.168.1.50.");
    whileWaiting(
        "Asking " + address + "...", [address] { return askIslandServer(address); }, [address, use](const IslandServer& server) {
            if (server.address.empty())
                return alert("No Answer", "No island server answers at " + address +
                                              ". Check that it is running, that its port 8080 is on, and that this console is "
                                              "on the same network.");
            take(server, use);
        });
}

void search(const Use& use)
{
    uint8_t own[4];
    if (!o2n_ui_address(own))
        return alert("No Wi-Fi", "This console is not connected to a network.");
    whileWaiting(
        "Looking for your island server. This takes about 10 seconds...",
        [ip = std::vector<uint8_t>(own, own + 4)] { return findIslandServers(ip.data()); },
        [use](const std::vector<IslandServer>& servers) {
            if (servers.empty())
                return alert("No Server Found", "Check that your island server is running and on the same network, or type its "
                                                "address yourself.");
            if (servers.size() == 1)
                return take(servers[0], use);
            std::vector<std::string> names;
            for (const IslandServer& one : servers)
                names.push_back(one.address);
            choose("Which Server?", names, [servers, use](size_t i) { take(servers[i], use); });
        });
}

void type(const std::string& before, const Use& use)
{
    if (brls::ImeManager* const keys = brls::Application::getImeManager())
        keys->openForText([use](std::string typed) { ask(typed, use); }, "Address of Your Island Server",
                          "For example 192.168.1.50", 15, before);
}
} // namespace

void o2n::ui::setUpCloudIslands(const std::string& now, Use use)
{
    std::vector<std::string> ways = {"Find It for Me", "Type Its Address"};
    if (!now.empty() || hasIslandCertificate()) // the address alone goes with Reset to Defaults
        ways.push_back("Turn Off");
    choose("Your Island Server", ways, [now, use = std::move(use)](size_t way) {
        if (way == 0)
            return search(use);
        if (way == 1)
            return type(now, use);
        if (!dropIslandCertificate())
            return alert("Couldn't Turn Off", "Could not rename cloud_ca.der on the SD card.");
        use("");
    });
}
