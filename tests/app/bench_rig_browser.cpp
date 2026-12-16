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
#include "rig_library_model.hpp"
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
using ghostnote::app::RigLibraryModel;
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
// cost worked out; the milliseconds that took, and the bytes it holds.
struct Opened {
    double milliseconds = 0.0;
    double bytes = 0.0;
};

Opened openOnce(const QString& folder, int rigs) {
    const std::size_t before = privateBytes();
    const auto start = Clock::now();
    auto browser = std::make_unique<RigBrowser>();
    browser->setCostsFile(folder + QStringLiteral("/costs-none.txt"));
    browser->setFolder(folder);
    browser->start();
    const auto expected = static_cast<int>(core::builtinRigs().size()) + rigs;
    while (browser->list()->total() != expected || browser->list()->library()->loading() ||
           browser->list()->costing()) {
        QCoreApplication::processEvents();
    }
    const auto end = Clock::now();
    const std::size_t after = privateBytes();
    return {.milliseconds = std::chrono::duration<double, std::milli>(end - start).count(),
            .bytes = static_cast<double>(after > before ? after - before : 0)};
}

void measure(int rigs) {
    const std::filesystem::path folder =
        ghostnote::testing::temporaryPath("ghostnote-bench-rig-browser");
    const ghostnote::testing::RemovedAfter removed(folder);
    const QString path = QString::fromStdString(folder.string());
    {
        RigLibraryModel library;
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
    std::vector<double> cold;
    std::vector<double> warm;
    std::vector<double> bytes;
    for (int run = 0; run < 7; ++run) {
        std::filesystem::remove(folder / "index.json");
        cold.push_back(openOnce(path, rigs).milliseconds);
        const Opened again = openOnce(path, rigs);
        warm.push_back(again.milliseconds);
        bytes.push_back(again.bytes);
    }
    // One rig read to be heard.
    RigLibraryModel library;
    library.setFolder(path);
    library.refreshNow();
    std::vector<double> read;
    if (rigs > 0) {
        for (int run = 0; run < 15; ++run) {
            const auto start = Clock::now();
            const auto rig = library.openRig(library.fileAt(run % rigs), nullptr);
            read.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            REQUIRE(rig.has_value());
        }
    }
    std::printf("%d rigs of the player's: open, index cold %.1f ms; warm %.1f ms; held %.0f KiB; "
                "read one to hear %.2f ms\n",
                rigs, median(cold), median(warm), median(bytes) / 1024.0,
                read.empty() ? 0.0 : median(read));
}

} // namespace

TEST_CASE("Rig browser benchmarks", "[!benchmark][app][rigbrowser][.]") {
    measure(0);
    measure(200);
}
