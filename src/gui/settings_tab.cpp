// Settings: how shader packs are built (threads, memory for compiles, the
// better of two versions of each shader, what a rebuild writes). Each value
// goes to the engine as it starts a build (O2N_SHADER_JOBS,
// O2N_SHADER_MEM_GIB, O2N_SHADER_BEST_OF_TWO, O2N_SHADER_FIX_PACK); empty
// means the builder's default.
#include <algorithm>
#include <memory>
#include <string>
#include <thread>

#include "desk.hpp"
#include "engine.hpp"
#include "pick.hpp"
#include "tasks.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "widgets.hpp"

namespace o2n::gui
{
namespace
{
using namespace o2n::desk;

const float LABEL_W = 112;

brls::Box* formRow(const std::string& label, brls::View* v)
{
    auto r = hbox();
    r->setMarginTop(gap::m);
    auto l = text(label, size::body, color::text2());
    l->setWidth(LABEL_W);
    l->setShrink(0);
    r->addView(l);
    r->addView(v);
    return r;
}

int cpuThreads()
{
    return std::max(1, (int)std::thread::hardware_concurrency());
}

// The builder's default (o2n_shbuild.py default_jobs): every thread but two.
int defaultThreads()
{
    return std::max(1, cpuThreads() - 2);
}

// A whole number from lo to hi, else -1.
int number(const std::string& v, int lo, int hi)
{
    if (v.empty() || v.size() > 6 ||
        !std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return -1;
    }
    int n = std::stoi(v);
    return n >= lo && n <= hi ? n : -1;
}

class SettingsTab : public brls::Box
{
  public:
    SettingsTab()
        : Box(brls::Axis::COLUMN)
        , listener([this](const std::string& key) {
            if (key.empty() || key == "updates") {
                showUpdate();
            }
        })
    {
        Page p = page();
        p.root->setGrow(1);
        addView(p.root);
        pageHead(p.header, "Settings");

        // The community server: a plain link, opened in the browser only when the button is pressed.
        auto cm = heading("Community");
        cm->setMarginTop(0);
        cm->setMarginBottom(gap::m);
        p.column->addView(cm);
        auto cp = panel();
        cp->addView(body("Join the NX2NX1 Discord, a study and research community for porting NX2 games to "
                         "NX1, mostly through Ounce2NX forks like PKP2NX. Ask for help, share test results, "
                         "and show off your fork. Bring your own copy of the game: no game files, keys, "
                         "or piracy."));
        auto crow = hbox();
        crow->setMarginTop(gap::m);
        crow->addView(button("Join the Discord", Kind::Primary, [] { openFolder("https://discord.pkp2nx.com"); }));
        cp->addView(crow);
        p.column->addView(cp);

        auto t = heading("Shader packs");
        t->setMarginTop(gap::xl);
        t->setMarginBottom(gap::m);
        p.column->addView(t);
        auto c = panel();

        int most = cpuThreads();
        threads  = numberRow(c, "Threads", std::to_string(defaultThreads()), "", &settings().threads,
                             1, most, "1 to " + std::to_string(most));
        memory   = numberRow(c, "Memory", "Auto", "GiB", &settings().memory, 1, 4096, "Whole GiB");

        bestOfTwo = new Segmented({ "On", "Off" }, settings().bestOfTwo == "on" ? 0 : 1, [](int i) {
            settings().bestOfTwo = i == 0 ? "on" : "";
            saveSettings();
        });
        c->addView(formRow("Best of two", bestOfTwo));

        // Full pack: a rebuild writes the whole pack again (less room on the
        // card, a longer copy). Fix pack: only the changed shaders, in a
        // file beside the pack that alone is copied.
        rebuilds = new Segmented({ "Full pack", "Fix pack" }, settings().fixPack == "on" ? 1 : 0,
                                 [](int i) {
                                     settings().fixPack = i == 1 ? "on" : "";
                                     saveSettings();
                                 });
        c->addView(formRow("Rebuilds", rebuilds));
        p.column->addView(c);

        // Games whose profile is still being made: hidden from the Games
        // list unless asked for.
        auto g = heading("Games");
        g->setMarginTop(gap::xl);
        g->setMarginBottom(gap::m);
        p.column->addView(g);
        auto gp = panel();
        experimental = new Segmented({ "Hidden", "Shown" }, settings().experimental == "off" ? 0 : 1,
                                     [](int i) {
                                         settings().experimental = i == 1 ? "on" : "off";
                                         saveSettings();
                                         gamesChanged();
                                     });
        auto er = formRow("Experimental", experimental);
        er->setMarginTop(0);
        gp->addView(er);
        p.column->addView(gp);

        // Notify only: nothing is downloaded or installed, and nothing is
        // asked of GitHub until Check is pressed.
        if (!payloadRepo().empty()) {
            auto u = heading("Updates");
            u->setMarginTop(gap::xl);
            u->setMarginBottom(gap::m);
            p.column->addView(u);
            auto up = panel();
            up->addView(body("This is PKP2NX " O2N_UI_VERSION ". The app can update itself: "
                             "it asks before installing, and checks that each download is "
                             "signed by PKP2NX."));
            autoUpdate = new Segmented({ "Off", "On" }, settings().autoUpdate == "off" ? 0 : 1,
                                       [](int i) {
                                           settings().autoUpdate = i == 0 ? "off" : "";
                                           saveSettings();
                                       });
            up->addView(formRow("Check at start", autoUpdate));
            testBuilds = new Segmented({ "Off", "On" }, settings().testBuilds == "on" ? 1 : 0, [this](int i) {
                if (i == 1 && settings().testBuilds != "on") {
                    // Stays Off unless the question is answered yes.
                    testBuilds->setChosen(0);
                    auto still = alive;
                    confirm("Include test builds?",
                            "Test builds are early versions for testers. They can have bugs. "
                            "The check will also name a test build when it is newer than the "
                            "full release.",
                            "Include", [this, still] {
                                settings().testBuilds = "on";
                                saveSettings();
                                if (*still) {
                                    testBuilds->setChosen(1);
                                }
                            }, false, false);
                    return;
                }
                settings().testBuilds = i == 1 ? "on" : "";
                saveSettings();
            });
            up->addView(formRow("Test builds", testBuilds));
            auto row = hbox();
            row->setMarginTop(gap::m);
            checkButton = button("Check for updates", Kind::Secondary, [] {
                std::vector<std::string> args = { "updates", payloadRepo(), O2N_UI_VERSION };
                if (settings().testBuilds == "on") {
                    args.push_back("--testing");
                }
                startFetchTask("updates", args);
            });
            row->addView(checkButton);
            openPage = button("Open download page", Kind::Secondary, [] {
                std::string url = task("updates").result["url"].str();
                if (url.rfind("https://github.com/", 0) == 0) {
                    openFolder(url);
                }
            });
            openPage->setMarginLeft(gap::s);
            row->addView(openPage);
            // A test build only installs from here, never by itself.
            updateNow = button("Update now", Kind::Primary, [] {
                const json::Value& r = task("updates").result;
                offerAppUpdate(r["version"].str(), r["state"].str() == "test");
            });
            updateNow->setMarginLeft(gap::s);
            row->addView(updateNow);
            up->addView(row);
            updateLine = new StatusLine(2);
            updateLine->setMarginTop(gap::s);
            up->addView(updateLine);
            p.column->addView(up);
            showUpdate();
        }
    }

    // A question answers on its own time: after a tab change this page is gone.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    ~SettingsTab() override { *alive = false; }

  private:
    TaskListener listener;
    Segmented* testBuilds = nullptr;
    Button* checkButton = nullptr;
    Button* openPage = nullptr;
    Button* updateNow = nullptr;
    Segmented* autoUpdate = nullptr;
    StatusLine* updateLine = nullptr;

    void showUpdate()
    {
        if (!updateLine) {
            return;
        }
        const Task& t = task("updates");
        const auto& r = t.result;
        std::string state = r["state"].str();
        bool found = !t.running && t.ok && (state == "release" || state == "test") &&
                     !r["url"].str().empty();
        openPage->setVisibility(found ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        updateNow->setVisibility(found ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        if (t.running) {
            updateLine->setProgress(-1, "Asking GitHub...");
        } else if (t.ran && !t.ok) {
            updateLine->setText(t.error.empty() ? "The check failed." : t.error + " " + t.fix,
                                color::warn());
        } else if (t.ran && state == "up_to_date") {
            updateLine->setText("Up to date.", color::ok());
        } else if (t.ran && state == "release") {
            updateLine->setText("Full release " + r["version"].str() + " is available.", color::ok());
        } else if (t.ran && state == "test") {
            updateLine->setText("Test build " + r["version"].str() + " is available.", color::ok());
        } else {
            updateLine->clear();
        }
    }

    TextField* threads;
    TextField* memory;
    Segmented* bestOfTwo;
    Segmented* rebuilds;
    Segmented* experimental;

    // A row with a number field (empty: the default the placeholder shows),
    // an optional unit, and beside them what a refused value should be.
    TextField* numberRow(brls::Box* panel, const std::string& label, const std::string& placeholder,
                         const std::string& unit, std::string* value, int lo, int hi,
                         const std::string& rule)
    {
        auto f = new TextField(placeholder);
        f->setGrow(0);
        f->setWidth(120);
        f->setText(*value);
        auto row = hbox();
        row->addView(f);
        if (!unit.empty()) {
            auto u = text(unit, size::body, color::text2());
            u->setMarginLeft(gap::s);
            u->setShrink(0);
            row->addView(u);
        }
        auto why = text("", size::body, color::bad());
        why->setMarginLeft(gap::m);
        why->setShrink(0);
        row->addView(why);
        f->onCommit([f, why, value, lo, hi, rule](const std::string& v) {
            if (!v.empty() && number(v, lo, hi) < 0) {
                why->setText(rule);
                f->setText(*value);
                return;
            }
            why->setText("");
            *value = v;
            saveSettings();
        });
        auto r = formRow(label, row);
        if (panel->getChildren().empty()) {
            r->setMarginTop(0);
        }
        panel->addView(r);
        return f;
    }
};
} // namespace

brls::View* makeSettingsTab()
{
    return new SettingsTab();
}
} // namespace o2n::gui
