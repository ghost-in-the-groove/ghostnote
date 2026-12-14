// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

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

/// Stacks `layers` on top of `base` in order: each non-null layer plays its
/// `tracks` and falls back to the bank stacked below it, down to `base` (or
/// `builtinBank()` when `base` is null). Later layers take precedence when two
/// layers claim the same tracks. When every layer is null, `base` is returned
/// unchanged.
[[nodiscard]] std::shared_ptr<const SoundBank>
stackSoundBanks(std::shared_ptr<const SoundBank> base, std::span<const SfzLayer> layers);

/// Stacks `specs` on top of `base` (or `builtinBank()` when `base` is null)
/// via `stackSoundBanks()`, reading each distinct file path once.
[[nodiscard]] std::expected<std::shared_ptr<const SoundBank>, std::string>
openSoundBankChain(std::shared_ptr<const SoundBank> base, std::span<const SfzLayerSpec> specs);

} // namespace ghostnote::audio
