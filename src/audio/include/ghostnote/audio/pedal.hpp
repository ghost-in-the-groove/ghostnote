// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Foot pedals that play, pause and turn pages through MIDI (ADR-0199): what a
// pedal sends when pressed, and which action each press asks for; and one that
// moves a rig's macro (ADR-0441): what a message moves and how far.

#include <ghostnote/core/rig.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::audio {

/// A MIDI message as a device sends it: the status byte, then up to two data
/// bytes (0 where the message has fewer).
struct MidiMessage {
    std::uint8_t status = 0;
    std::uint8_t data1 = 0;
    std::uint8_t data2 = 0;

    /// "B0 40 7F": the bytes in hexadecimal, as MIDI monitors show them.
    [[nodiscard]] std::string toString() const;
    /// Two or three bytes in hexadecimal separated by spaces, a status byte
    /// first; nothing for anything else.
    [[nodiscard]] static std::optional<MidiMessage> parse(std::string_view text);

    friend bool operator==(const MidiMessage&, const MidiMessage&) = default;
};

/// What a pedal can do.
enum class PedalAction : std::uint8_t { PlayPause, NextPage, PreviousPage };

inline constexpr std::array kPedalActions{PedalAction::PlayPause, PedalAction::NextPage,
                                          PedalAction::PreviousPage};

/// "play-pause", "next-page", "previous-page".
[[nodiscard]] std::string_view pedalActionName(PedalAction action) noexcept;
[[nodiscard]] std::optional<PedalAction> pedalActionNamed(std::string_view name) noexcept;

/// What a pedal sends when it is pressed, on one channel (0 to 15): a
/// controller going to 64 or above (a sustain pedal, most page turners), a
/// note starting, or a program change.
struct PedalTrigger {
    enum class Kind : std::uint8_t { Controller, Note, Program };

    Kind kind = Kind::Controller;
    std::uint8_t number = 0; // the controller, the note or the program, 0 to 127
    std::uint8_t channel = 0;

    /// "cc 64 ch 1", "note 60 ch 10", "program 3 ch 1": the channel from 1.
    [[nodiscard]] std::string toString() const;
    /// What toString() writes; nothing for anything else.
    [[nodiscard]] static std::optional<PedalTrigger> parse(std::string_view text);

    friend bool operator==(const PedalTrigger&, const PedalTrigger&) = default;
};

/// The trigger `message` presses: a controller at 64 or above, a note-on with
/// a velocity, a program change. Nothing for a release (a controller below
/// 64, a note-off) or any other message.
[[nodiscard]] std::optional<PedalTrigger> pressOf(const MidiMessage& message) noexcept;

/// What moves with a pedal's position rather than its presses (ADR-0441): a
/// controller (0 to 119: 120 and above are channel modes, not a pedal), the
/// pitch bend or the channel pressure of one channel (0 to 15). A pair of
/// controllers making one 14-bit value is not read: a foot controller sends 7
/// bits, and the pitch bend is the one source whose 14 bits are in one message.
struct PedalSource {
    enum class Kind : std::uint8_t { Controller, PitchBend, Pressure };

    Kind kind = Kind::Controller;
    std::uint8_t number = 0; // the controller, 0 to 119; 0 for the others
    std::uint8_t channel = 0;

    /// "cc 74 ch 1", "bend ch 1", "pressure ch 1": the channel from 1.
    [[nodiscard]] std::string toString() const;
    /// What toString() writes; nothing for anything else.
    [[nodiscard]] static std::optional<PedalSource> parse(std::string_view text);

    friend bool operator==(const PedalSource&, const PedalSource&) = default;
};

/// The source `message` moves, whatever its value: a controller below 120, a
/// pitch bend or a channel pressure. Nothing for any other message.
[[nodiscard]] std::optional<PedalSource> sourceOf(const MidiMessage& message) noexcept;

/// Where `message` puts its source, from 0 (heel) to 1 (toe): a controller's
/// or a pressure's 7 bits, a pitch bend's 14. Nothing when it moves no source.
[[nodiscard]] std::optional<double> positionOf(const MidiMessage& message) noexcept;

/// A source that moves a macro (ADR-0441), with the macro's value at the
/// pedal's heel and at its toe, in whole percent: a toe below the heel inverts
/// it.
struct PedalMacro {
    PedalSource source{};
    std::uint8_t heel = 0;
    std::uint8_t toe = 100;

    [[nodiscard]] bool inverted() const noexcept { return toe < heel; }
    /// The macro's value, 0 to 1, with the pedal at `position` (0 to 1).
    [[nodiscard]] double valueAt(double position) const noexcept;

    /// "cc 74 ch 1 from 0 to 100": the range in whole percent of the macro.
    [[nodiscard]] std::string toString() const;
    /// What toString() writes, or a source alone for the whole range; nothing
    /// for anything else.
    [[nodiscard]] static std::optional<PedalMacro> parse(std::string_view text);

    friend bool operator==(const PedalMacro&, const PedalMacro&) = default;
};

/// A macro in `slot` set to `value` (0 to 1) by a message.
struct PedalMove {
    std::uint8_t slot = 0;
    double value = 0.0;

    friend bool operator==(const PedalMove&, const PedalMove&) = default;
};

/// Which trigger asks for each action, and the presses a stream of messages
/// makes: a controller presses once as it goes to 64 or above and must go
/// below again before it presses again, as a pedal held down sends the same
/// value over and over and an expression pedal sends every value on its way.
class PedalMap {
public:
    /// `trigger` asks for `action` from now on, in place of what did, and of
    /// any other action it asked for.
    void bind(PedalAction action, PedalTrigger trigger) noexcept;
    void unbind(PedalAction action) noexcept;
    [[nodiscard]] std::optional<PedalTrigger> trigger(PedalAction action) const noexcept;

    /// The action `message` asks for, if it presses a trigger bound to one.
    [[nodiscard]] std::optional<PedalAction> take(const MidiMessage& message) noexcept;

    /// `macro`'s source moves the macro in `slot` (below core::kMaxMacros)
    /// from now on, in place of what did, and of any macro or controller
    /// press it moved: one source does one thing, as bind() keeps for the
    /// presses. A slot out of range changes nothing.
    void bindMacro(std::uint8_t slot, PedalMacro macro) noexcept;
    void unbindMacro(std::uint8_t slot) noexcept;
    /// The range of the macro in `slot`, in whole percent (clamped to 100);
    /// nothing changes for a slot with no source.
    void setMacroRange(std::uint8_t slot, std::uint8_t heel, std::uint8_t toe) noexcept;
    [[nodiscard]] std::optional<PedalMacro> macro(std::uint8_t slot) const noexcept;
    /// Whether any macro has a source.
    [[nodiscard]] bool movesMacros() const noexcept;

    /// The macro `message` moves and where it puts it, if its source is
    /// bound to one. Every message moves it (there is no press to wait for),
    /// and does not allocate.
    [[nodiscard]] std::optional<PedalMove> move(const MidiMessage& message) const noexcept;

    friend bool operator==(const PedalMap& a, const PedalMap& b) noexcept {
        return a.triggers_ == b.triggers_ && a.macros_ == b.macros_;
    }

private:
    std::array<std::optional<PedalTrigger>, kPedalActions.size()> triggers_{};
    std::array<std::optional<PedalMacro>, core::kMaxMacros> macros_{};
    std::array<bool, kPedalActions.size()> down_{}; // a controller at 64 or above
};

} // namespace ghostnote::audio
