// SPDX-License-Identifier: AGPL-3.0-or-later
// Presets held in files (ADR-0413, section 7; ADR-0457): the whole setting of
// one effect, or a whole chain of them, with a name and tags. Ghostnote's own
// come with the program; the player's are files in the settings folder. What
// they are, how they are checked, how one is applied to a song as one undo
// step and how they are found by words. Reading and writing the files is the
// io module's (native_format.hpp, preset_library.hpp).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// The extension of a preset file, with its dot.
inline constexpr std::string_view kPresetFileExtension = ".ghostpreset";
/// The longest a preset's name may be, in bytes of UTF-8.
inline constexpr std::size_t kMaxPresetName = 80;
/// The most tags a preset carries, and the longest one, in bytes of UTF-8.
inline constexpr std::size_t kMostPresetTags = 8;
inline constexpr std::size_t kMaxPresetTag = 32;
/// The tag that makes a player's preset of one effect their own default for
/// its kind: an effect of that kind starts from it, and a reset goes back to
/// it (ADR-0457).
inline constexpr std::string_view kDefaultPresetTag = "default";

/// A preset as its file holds it: one effect's every setting, or a chain.
///
/// **One effect**: `effects` holds it, `chain` is false. Its switch, its
/// identifier and its changes during the song are not part of it (they are
/// the song's): a preset opened into an effect sets every one of its values,
/// those the file leaves out to their defaults, and leaves the rest.
///
/// **A chain**: `effects` holds one to kMaxEffects effects in order, each
/// with its switch, none with an identifier or changes; opened, it replaces
/// the chain.
struct PresetFile {
    std::string name;
    /// Words the player finds it by ("warm", "vocal"), as presetTags() keeps
    /// them: lower case, each once, in the order given.
    std::vector<std::string> tags{};
    std::vector<Effect> effects{};
    bool chain = false;

    /// The kind of a preset of one effect; none for a chain's.
    [[nodiscard]] std::optional<EffectKind> kind() const noexcept;

    friend bool operator==(const PresetFile&, const PresetFile&) = default;
};

/// The tags written in `text`, separated by commas: each trimmed of spaces,
/// ASCII letters made lower case, empty ones and repeats left out, and cut
/// to kMaxPresetTag bytes at a character; at most kMostPresetTags.
[[nodiscard]] std::vector<std::string> presetTags(std::string_view text);

/// Throws std::invalid_argument unless `preset` is one a file may hold: a
/// name of 1 to kMaxPresetName bytes, its tags as presetTags() keeps them;
/// one effect, or one to kMaxEffects for a chain; no kind that sits only in
/// a rig (onlyInRig()) in a chain preset (one effect's may be a rig block's);
/// no identifier and no changes during the song; every value one its
/// parameter allows (checkEffects()).
void checkPresetFile(const PresetFile& preset);

/// The preset of `effect`'s every setting, named `name` with `tags`: its
/// switch, its identifier and its changes left out. Throws as
/// checkPresetFile() does.
[[nodiscard]] PresetFile effectPresetOf(const Effect& effect, std::string name,
                                        std::vector<std::string> tags = {});
/// The preset of the whole chain `chain`: each effect with its switch, its
/// identifier and its changes left out. The utility of a return's fader
/// (isReturnFader()) is left out too: it is the return's level, no effect of
/// its chain. Throws as checkPresetFile() does (a chain with no other effect,
/// a kind only a rig holds).
[[nodiscard]] PresetFile chainPresetOf(std::span<const Effect> chain, std::string name,
                                       std::vector<std::string> tags = {});

/// The values a preset of one effect gives every parameter of its kind, in
/// order: what its file holds, the defaults where it holds none.
[[nodiscard]] std::span<const double> presetValues(const PresetFile& preset) noexcept;

/// Opens the preset of one effect `preset` into effect `index` of the chain
/// at `place`: every value set as the preset has it, one "Apply preset". Its
/// switch, its identifier and its changes during the song stay. Null when it
/// stands so already. Throws std::out_of_range for a missing effect and
/// std::invalid_argument for a preset of a chain or of another kind.
[[nodiscard]] std::unique_ptr<Command>
applyEffectPreset(const Song& song, ChainPlace place, std::size_t index, const PresetFile& preset);

/// Replaces the chain at `place` by the effects of the chain preset `preset`:
/// one "Apply chain preset". The effects take new identifiers, above every
/// one the chain held (ADR-0415), so that nothing kept by the old ones (an
/// open view, an A/B) follows onto them. A return's fader (isReturnFader())
/// stays as it is, last in the chain. Null when the chain holds those
/// effects already, values and switches alike. Throws std::out_of_range for
/// a missing track and std::invalid_argument for a preset of one effect, or
/// one that with the fader is more than kMaxEffects.
[[nodiscard]] std::unique_ptr<Command> applyChainPreset(const Song& song, ChainPlace place,
                                                        const PresetFile& preset);

/// Whether the chain preset `preset` holds effects of the kinds of `chain`,
/// in its order, a return's fader aside: then it can be heard before it is chosen, value by value,
/// as a knob is (ADR-0413, section 7); else only once chosen.
[[nodiscard]] bool chainPresetFits(std::span<const Effect> chain,
                                   const PresetFile& preset) noexcept;

/// Whether every word of `search` (separated by spaces) is found in the
/// preset's name or in one of its tags, ASCII case ignored. An empty search
/// finds every preset.
[[nodiscard]] bool presetFound(std::string_view name, std::span<const std::string> tags,
                               std::string_view search);

/// A file name for a preset called `name`, ending in kPresetFileExtension,
/// made as rigFileNameFor() makes a rig's ("preset" for a name that leaves
/// nothing), "name 2", "name 3"... while `taken` says it is used.
[[nodiscard]] std::string presetFileNameFor(std::string_view name,
                                            const std::function<bool(std::string_view)>& taken);

} // namespace ghostnote::core
