// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/library_scan.hpp>
#include <ghostnote/audio/sfz_bank.hpp>

#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ghostnote::audio {

struct GpVoice {
    std::string pickup{};
    Attack attack = Attack::Auto;
    bool brushes = false;
};
struct GpHit {
    int key;
    std::string articulation;
};
using GpPieces = std::map<std::filesystem::path, std::vector<GpHit>>;
[[nodiscard]] OpenedBank openGpInstrument(const std::filesystem::path& path, const GpVoice& voice,
                                          BankLoader& loader, const StopFlag& stop = {});
[[nodiscard]] OpenedBank openGpKit(const GpPieces& pieces, const std::string& name, bool brushes,
                                   BankLoader& loader, const StopFlag& stop = {});

/// An instrument of either kind, an .sfz file or a local Guitar Pro bank, as
/// chosen by hand. Run on a worker, never from a song path. An .sfz file reads
/// its samples now, or `asPlayed` (LoadLimits::asPlayed).
[[nodiscard]] OpenedBank openSampleBank(const std::filesystem::path& path, BankLoader& loader,
                                        const StopFlag& stop = {}, bool asPlayed = false);

} // namespace ghostnote::audio
