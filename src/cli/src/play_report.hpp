// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/sequence.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace ghostnote::cli {

/// Attached recording metadata reported by `ghostnote-cli play`.
struct RecordingReport {
    std::string path;
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
    std::size_t syncPoints = 0;
};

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
    audio::FirstSampleTiming firstSample{};
    std::optional<RecordingReport> recording{};
};

[[nodiscard]] std::string playReportJson(const PlayReport& report);
[[nodiscard]] std::string playReportText(const PlayReport& report);

} // namespace ghostnote::cli
