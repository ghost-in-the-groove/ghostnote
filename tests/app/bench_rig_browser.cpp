// SPDX-License-Identifier: AGPL-3.0-or-later
// What the browser of rigs costs (ADR-0441, section 9): opening it over the
// six rigs of Ghostnote alone and over 200 of the player's, with the library's
// index warm and cold, the time until every cost is worked out, one rig read to
// be heard, and the memory the open browser holds. Hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "[rigbrowser]"`; the figures are
// recorded in docs/performance.md.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/rig.hpp>

#include "../temporary_path.hpp"
#include "rig_browser.hpp"
#include "rig_browser_list.hpp"
#include "rig_library.hpp"
#include <QCoreApplication>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// windows.h first
#include <psapi.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace core = ghostnote::core;
using ghostnote::app::RigBrowser;
using ghostnote::app::RigLibrary;
using Clock = std::chrono::steady_clock;

// The bytes this process holds privately, where the system says (Windows); 0 elsewhere.
std::size_t privateBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)) != 0) {
        return counters.PrivateUsage;
    }
#endif
    return 0;
}

double median(std::vector<double> values) {
    std::ranges::sort(values);
    return values[values.size() / 2];
}

// Opens a browser over `folder` and waits until its list is complete and every
// cost worked out: when the list could be shown (every row there), when the
// library stopped listing and when the last cost came, in milliseconds from the
// start; the longest the interface's thread was held in one go (the start, or
// one turn of the event loop); and the bytes it holds.
struct Opened {
    double shown = 0.0;
    double listed = 0.0;
    double costed = 0.0;
    double longest = 0.0;
    double bytes = 0.0;
    int opened = 0; // rig files opened to cost them
};

double since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

Opened openOnce(const QString& folder, int rigs) {
    const std::size_t before = privateBytes();
    Opened result;
    const auto start = Clock::now();
    auto browser = std::make_unique<RigBrowser>();
    browser->setFolder(folder);
    browser->start();
    result.longest = since(start);
    const auto expected = static_cast<int>(core::builtinRigs().size()) + rigs;
    bool shown = false;
    bool listed = false;
    while (true) {
        const bool rows = browser->list()->total() == expected;
        const bool loading = browser->list()->library()->loading();
        const bool costing = browser->list()->costing();
        if (rows && !shown) {
            shown = true;
            result.shown = since(start);
        }
        if (rows && !loading && !listed) {
            listed = true;
            result.listed = since(start);
        }
        if (rows && !loading && !costing) {
            break;
        }
        const auto turn = Clock::now();
        QCoreApplication::processEvents();
        result.longest = std::max(result.longest, since(turn));
    }
    result.costed = since(start);
    result.opened = browser->list()->filesCosted();
    const std::size_t after = privateBytes();
    result.bytes = static_cast<double>(after > before ? after - before : 0);
    return result;
}

void measure(int rigs) {
    const std::filesystem::path folder =
        ghostnote::testing::temporaryPath("ghostnote-bench-rig-browser");
    const ghostnote::testing::RemovedAfter removed(folder);
    const QString path = QString::fromStdString(folder.string());
    {
        RigLibrary library;
        library.setFolder(path);
        library.refreshNow();
        for (int at = 0; at < rigs; ++at) {
            core::Rig rig =
                core::builtinRigs()[static_cast<std::size_t>(at) % core::builtinRigs().size()].rig;
            rig.id = 1;
            rig.name = "Rig " + std::to_string(1000 + at);
            (void)library.saveRig(rig, {});
        }
    }
    struct Series {
        std::vector<double> shown, listed, costed, longest, bytes, opened;
        void add(const Opened& one) {
            shown.push_back(one.shown);
            listed.push_back(one.listed);
            costed.push_back(one.costed);
            longest.push_back(one.longest);
            bytes.push_back(one.bytes);
            opened.push_back(one.opened);
        }
    };
    Series cold;
    Series warm;
    for (int run = 0; run < 7; ++run) {
        std::filesystem::remove(folder / "index.json");
        std::filesystem::remove(folder / "cost_keys.json");
        cold.add(openOnce(path, rigs));
        warm.add(openOnce(path, rigs));
    }
    // One rig read to be heard.
    RigLibrary library;
    library.setFolder(path);
    library.refreshNow();
    std::vector<double> read;
    if (rigs > 0) {
        for (int run = 0; run < 15; ++run) {
            const auto start = Clock::now();
            const auto rig = library.openRig(
                library.entries()[static_cast<std::size_t>(run % rigs)].file, nullptr);
            read.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            REQUIRE(rig.has_value());
        }
    }
    const auto line = [&](const char* name, const Series& series) {
        std::printf("%d rigs, %s: rows shown %.1f ms; library listed %.1f ms; costs done %.1f ms; "
                    "longest hold of the interface %.1f ms; %.0f KiB; rig files opened %.0f\n",
                    rigs, name, median(series.shown), median(series.listed), median(series.costed),
                    median(series.longest), median(series.bytes) / 1024.0, median(series.opened));
    };
    line("cold index", cold);
    line("warm index", warm);
    std::printf("%d rigs: read one to hear %.2f ms\n", rigs, read.empty() ? 0.0 : median(read));
}

} // namespace

TEST_CASE("Rig browser benchmarks", "[!benchmark][app][rigbrowser][.]") {
    measure(0);
    measure(200);
}
