// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/sequence.hpp>

#include <optional>
#include <string>
#include <utility>

namespace ghostnote::cli {

/// Outcome and block timing summary of `ghostnote-cli play`.
struct PlayReport {
    std::string file;
    std::string device;
    double from = 0.0;
    double to = 0.0;
    bool finished = false;
    double speed = 1.0;
    bool metronome = false;
    audio::CountIn countIn{};
    std::optional<std::pair<double, double>> loop;
    audio::BlockTiming blocks{};
};

[[nodiscard]] std::string playReportJson(const PlayReport& report);
[[nodiscard]] std::string playReportText(const PlayReport& report);

} // namespace ghostnote::cli
