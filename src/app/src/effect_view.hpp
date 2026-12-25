// SPDX-License-Identifier: AGPL-3.0-or-later
// How an effect's full view groups its parameters (ADR-0413): the ones heard
// most first, the expert ones in sections that fold, apart from Qt Quick so
// that they are tested without a window.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>

#include <QString>

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace ghostnote::app {

/// One section of an effect's full view: a title (empty for the first,
/// which holds what is heard most), whether it is for the expert (folded
/// until opened, marked when not at its defaults), and its parameters by
/// their places in core::effectParameters(), in the order shown.
struct EffectSection {
    QString title;
    bool expert = false;
    /// For one of the groups a kind repeats (an equaliser's bands): which,
    /// from 0; -1 for another section.
    int group = -1;
    std::vector<std::size_t> parameters{};

    friend bool operator==(const EffectSection&, const EffectSection&) = default;
};

/// The sections of `kind`'s full view: its main parameters, then its expert
/// sections, each of the groups it repeats (core::repeatedParameters()) as a
/// section of its own, and last "More" for any parameter none of these
/// names (a parameter added to a kind later lands there). Every parameter is
/// in exactly one section; a section without parameters is left out.
[[nodiscard]] std::vector<EffectSection> effectSections(core::EffectKind kind);

/// A macro as the window names it (core::Macro::name is the native
/// format's), translated: "Lows in mono" for "lows-in-mono".
[[nodiscard]] QString formatEffectMacroName(std::string_view name);

/// A preset as the window names it (core::EffectPreset::name is the native
/// format's), translated: "Compressor pedal" for the compressor's "pedal".
[[nodiscard]] QString formatEffectPresetName(core::EffectKind kind, std::string_view name);
/// The name of a preset file that comes with Ghostnote (ADR-0457) as the
/// window writes it: the file's own name, translated; any other as it is.
[[nodiscard]] QString formatPresetFileName(std::string_view name);
/// What a chain's preset does, in a few words: written for those that come
/// with Ghostnote, the names of its effects for any other.
[[nodiscard]] QString formatPresetChainWords(const core::PresetFile& preset);
/// Whether `name` is one of those the window translates.
[[nodiscard]] bool knownPresetFileName(std::string_view name) noexcept;
/// A preset's tag as the window writes it: one of Ghostnote's presets'
/// translated, any other as it is.
[[nodiscard]] QString formatPresetTag(std::string_view tag);
/// Whether `tag` is one of those the window translates.
[[nodiscard]] bool knownPresetTag(std::string_view tag) noexcept;

/// A name in a rig that comes with the program (ADR-0437): its title, a macro
/// or a snapshot, translated; nothing for a name the window does not know.
[[nodiscard]] std::optional<QString> formatBuiltinRigText(std::string_view name);
/// A name in a rig as the window shows it: that translation, or the name itself.
[[nodiscard]] QString shownRigText(std::string_view name);

} // namespace ghostnote::app
