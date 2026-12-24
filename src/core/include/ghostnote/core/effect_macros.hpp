// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's macros (ADR-0413, ADR-0417): up to four knobs on its card, each
// moving several of its parameters together along ranges its kind gives it.
// A macro keeps no value of its own: its position is read from the
// parameters it moves, so the card and the full view never disagree.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::core {

/// One parameter a macro moves: at position 0 of the macro it has the value
/// `from`, at position 1 the value `to`. Between them it moves along the
/// parameter's own travel (parameterShare()), as a lane and a knob do, so a
/// frequency moves by octaves and a ratio as its knob does; `from` may be
/// above `to`. A switch or a choice is rounded to its nearest value.
struct MacroMove {
    std::size_t parameter = 0;
    double from = 0.0;
    double to = 1.0;
};

/// A parameter a macro sets, whatever its position, when it first moves a
/// place nobody has used (see Macro::setup).
struct MacroSetting {
    std::size_t parameter = 0;
    double value = 0.0;
};

/// What an effect must be for a macro to apply: its parameter `parameter` is
/// `value`, or is not when `equal` is false.
struct MacroNeed {
    std::size_t parameter = 0;
    double value = 0.0;
    bool equal = true;
};

/// A macro of a kind of effect.
///
/// **Its position**, from 0 to 1, is read from the first of its moves, its
/// lead: where the lead parameter's value stands between that move's `from`
/// and `to` along the parameter's travel, held to 0 and 1 outside them. The
/// other parameters are not read: when they disagree with the lead (edited
/// in the full view), the lead says where the macro is, and the next move
/// puts them all where the position says.
///
/// **A macro moved** sets every parameter of its moves (macroValues()).
///
/// **Whether it applies** to an effect: with no `need`, always; with one,
/// while it holds. A macro whose place nobody has used yet (the equaliser's
/// bands start out as no band) also applies: its `need` names the parameter
/// that says so (the band's shape) and `setup` gives the values that make
/// the place what the macro assumes, set along with the first move.
struct Macro {
    /// Its name, as `ghostnote-cli` writes it ("low", "lows-in-mono").
    std::string_view name;
    /// What it moves; the first is its lead.
    std::span<const MacroMove> moves;
    std::optional<MacroNeed> need{};
    std::span<const MacroSetting> setup{};
};

/// The most macros a card shows.
inline constexpr std::size_t kMostMacros = 4;
/// The most parameters one macro sets: its moves and its setup.
inline constexpr std::size_t kMostMacroValues = 8;

/// A parameter and the value to give it.
struct ParameterValue {
    std::size_t parameter = 0;
    double value = 0.0;

    friend bool operator==(const ParameterValue&, const ParameterValue&) = default;
};

/// What setting a macro sets: up to kMostMacroValues values, none of which
/// takes memory of its own.
struct MacroValues {
    std::array<ParameterValue, kMostMacroValues> values{};
    std::size_t count = 0;

    [[nodiscard]] std::span<const ParameterValue> span() const noexcept {
        return std::span<const ParameterValue>(values.data(), count);
    }
};

/// The macros of `kind`, in the order its card shows them. Some may not
/// apply to an effect (macroApplies()); at most kMostMacros do.
[[nodiscard]] std::span<const Macro> effectMacros(EffectKind kind) noexcept;

/// Whether `macro` (of `effect.kind`) applies to `effect` as it is.
[[nodiscard]] bool macroApplies(const Effect& effect, const Macro& macro) noexcept;

/// The places in effectMacros(effect.kind) of the macros that apply to
/// `effect`, in order: what its card shows. `count` of them are set.
struct FaceMacros {
    std::array<std::size_t, kMostMacros> places{};
    std::size_t count = 0;
};
[[nodiscard]] FaceMacros faceMacros(const Effect& effect) noexcept;

/// The place of the macro of `effect`'s card named `name`, or nothing.
[[nodiscard]] std::optional<std::size_t> findMacro(const Effect& effect,
                                                   std::string_view name) noexcept;

/// Where `macro` stands for `effect`: 0 to 1, read from its lead (see Macro).
[[nodiscard]] double macroPosition(const Effect& effect, const Macro& macro) noexcept;

/// Where `macro` stands for an effect of `kind` at its defaults.
[[nodiscard]] double macroDefaultPosition(EffectKind kind, const Macro& macro) noexcept;

/// The value `macro` of a `kind` of effect gives its lead parameter at
/// `position` (0 to 1, held to them), the one a card writes beside the macro.
[[nodiscard]] double macroLeadValue(EffectKind kind, const Macro& macro, double position) noexcept;

/// What moving `macro` of `effect` to `position` (0 to 1, held to them) sets:
/// each of its moves' parameters at its place along the move, and its setup
/// when the place was not used. Nothing when the macro does not apply.
[[nodiscard]] MacroValues macroValues(const Effect& effect, const Macro& macro,
                                      double position) noexcept;

/// Sets the parameters `values` of effect `index` of the chain at `place`
/// as one edit, named `name` ("Change effect" for a knob): each value is
/// held to what its parameter allows. Null when they are already so. Throws
/// std::out_of_range for a missing effect or a parameter its kind lacks.
[[nodiscard]] std::unique_ptr<Command>
setEffectParameters(const Song& song, ChainPlace place, std::size_t index,
                    std::span<const ParameterValue> values,
                    std::string_view name = edit_names::kChangeEffect);

/// Moves macro `macro` (its place in effectMacros(kind)) of effect `index`
/// to `position`: one "Change effect". Null when nothing changes or the macro
/// does not apply. Throws std::out_of_range for a missing effect or macro.
[[nodiscard]] std::unique_ptr<Command> setEffectMacro(const Song& song, ChainPlace place,
                                                      std::size_t index, std::size_t macro,
                                                      double position);

/// A named set of values for some parameters of one kind of effect: the
/// feel of a known piece of gear (ADR-0430). The parameters it does not name
/// stay as they are.
struct EffectPreset {
    std::string_view name;
    std::span<const ParameterValue> values;
};

/// The presets of a `kind` of effect, by name (a compressor pedal among the
/// compressor's); none for most kinds.
[[nodiscard]] std::span<const EffectPreset> effectPresets(EffectKind kind) noexcept;

/// The place in effectPresets(kind) of the preset called `name`, if any.
[[nodiscard]] std::optional<std::size_t> findPreset(EffectKind kind,
                                                    std::string_view name) noexcept;

/// Applies preset `preset` (its place in effectPresets(kind)) to effect
/// `index` of the chain at `place`: one "Apply preset". Null when its values
/// are there already. Throws std::out_of_range for a missing effect or preset.
[[nodiscard]] std::unique_ptr<Command> setEffectPreset(const Song& song, ChainPlace place,
                                                       std::size_t index, std::size_t preset);

// ---- The same for a rig's blocks (ADR-0441, section 10.4). A block is an
// effect, so its values, its macros and its presets are an effect's, edited
// by the same verbs at its address (effect_address.hpp, ADR-0464); each of
// these is one SetRigs, throws std::out_of_range for a missing track, rig,
// block, parameter, macro or preset, and is null when nothing would change.

/// Sets the parameters `values` of block `block` of rig `rig` of track
/// `track` as one edit, named `name` ("Change block" for a knob), each value
/// held to what its parameter allows, as setEffectParameters() holds a chain
/// effect's.
[[nodiscard]] std::unique_ptr<Command>
setRigBlockParameters(const Song& song, std::size_t track, RigId rig, RigBlockId block,
                      std::span<const ParameterValue> values,
                      std::string_view name = edit_names::kChangeBlock);

/// Sets what snapshot `slot` holds for several parameters of block `block` as
/// one step: "Change snapshot". Each value is held to what its parameter
/// allows. A value that is the rig's own is taken out of the snapshot, which
/// holds only what differs; the value of a parameter a snapshot cannot hold
/// (rigParameterMoves()) is the rig's own, written there for the whole rig. A
/// parameter a macro drives is refused. Null when nothing would change.
[[nodiscard]] std::unique_ptr<Command> setRigSnapshotValues(const Song& song, std::size_t track,
                                                            RigId rig, std::size_t slot,
                                                            RigBlockId block,
                                                            std::span<const ParameterValue> values);

/// Moves macro `macro` (its place in effectMacros(kind)) of a block to
/// `position`: one "Change block". Null when it does not apply.
[[nodiscard]] std::unique_ptr<Command> setRigBlockMacro(const Song& song, std::size_t track,
                                                        RigId rig, RigBlockId block,
                                                        std::size_t macro, double position);

/// Applies preset `preset` (its place in effectPresets(kind)) to a block:
/// one "Apply preset". An amp is shown as that circuit from then on.
[[nodiscard]] std::unique_ptr<Command> setRigBlockPreset(const Song& song, std::size_t track,
                                                         RigId rig, RigBlockId block,
                                                         std::size_t preset);

/// Shows amp `block` as circuit `circuit` (RigBlock::circuit), its values as
/// they are; null when it is shown so already or is no amp. Throws
/// std::out_of_range for a circuit there is not.
[[nodiscard]] std::unique_ptr<Command> setRigBlockCircuit(const Song& song, std::size_t track,
                                                          RigId rig, RigBlockId block,
                                                          std::size_t circuit);

} // namespace ghostnote::core
