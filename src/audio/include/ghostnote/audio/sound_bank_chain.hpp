// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// One SFZ instrument layer and the tracks it claims from the banks below it.
struct SfzLayer {
    std::shared_ptr<const SfzBank> bank;
    SfzTracks tracks = SfzTracks::Pitched;
};

/// A file path and track selection for an SFZ layer to open and stack.
struct SfzLayerSpec {
    std::filesystem::path path;
    SfzTracks tracks = SfzTracks::Pitched;
};

/// `layers` stacked on top of `base` (`builtinBank()` when it is null): the last
/// layer that claims a track plays it, and `base` those that none does. A drum
/// kit (SfzProgram::percussion) claims the percussion tracks, whatever its
/// layer's `tracks`. Null layers are left out; without any other, `base` is
/// returned unchanged.
[[nodiscard]] std::shared_ptr<const SoundBank>
stackSoundBanks(std::shared_ptr<const SoundBank> base, std::span<const SfzLayer> layers);

/// Stacks `specs` on top of `base` (or `builtinBank()` when `base` is null)
/// via `stackSoundBanks()`, each file opened by `open`.
[[nodiscard]] std::expected<std::shared_ptr<const SoundBank>, std::string>
openSoundBankChain(std::shared_ptr<const SoundBank> base, std::span<const SfzLayerSpec> specs,
                   const std::function<OpenedBank(const std::filesystem::path&)>& open);

/// What an SFZ layer answers to, found without reading its samples.
struct SfzLibrary {
    SfzTracks tracks = SfzTracks::Pitched;
    SfzTechniques techniques;
};

/// Reads the techniques of each layer of `specs` from its file, each distinct
/// path once, in the order of `specs` (readSfzTechniques()).
[[nodiscard]] std::expected<std::vector<SfzLibrary>, std::string>
readSfzLibraries(std::span<const SfzLayerSpec> specs);

/// The controls of the library each track of `song` plays through, by track
/// (ADR-0445): the last of `libraries` that plays it, as stackSoundBanks() lets
/// later layers take precedence. A track no library plays, or whose library has
/// no technique the MIDI export can write, has none of them found.
[[nodiscard]] std::vector<core::TrackTechniques>
trackTechniques(const core::Song& song, std::span<const SfzLibrary> libraries);

/// The same from the bank the tracks play through (SoundChoice::techniques),
/// which has read its libraries already.
[[nodiscard]] std::vector<core::TrackTechniques> trackTechniques(const core::Song& song,
                                                                 const SoundBank& bank);

} // namespace ghostnote::audio
