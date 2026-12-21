// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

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
[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
openGpInstrument(const std::filesystem::path& path, const GpVoice& voice);
[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
openGpKit(const GpPieces& pieces, std::string name, bool brushes);

/// Local instrument selection only. Run on a worker, never from a song path.
[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
openSampleBank(const std::filesystem::path& path);

} // namespace ghostnote::audio
