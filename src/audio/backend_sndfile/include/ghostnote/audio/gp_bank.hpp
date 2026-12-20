// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/sfz_bank.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <string>

namespace ghostnote::audio {

/// Local instrument selection only. Run on a worker, never from a song path.
[[nodiscard]] bool isGpBank(const std::filesystem::path& path);
[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
openSampleBank(const std::filesystem::path& path);

} // namespace ghostnote::audio
