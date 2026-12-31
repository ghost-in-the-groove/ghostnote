// SPDX-License-Identifier: AGPL-3.0-or-later
// How a track's strings are plucked where nothing is written (ADR-0495).
#pragma once

#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::core {

struct Beat;
struct BeatEffects;
struct NoteEffects;
struct SoundingNote;
struct Voice;
class Song;
class Track;

/// How the hand that plucks plays a track. A stroke or a finger written on a
/// note comes before it.
enum class PlayingStyle : std::uint8_t {
    Auto,             ///< the instrument's own, usualStyle()
    Pick,             ///< down on the beat and up between beats
    PickAlternate,    ///< down and up by turns, wherever the notes fall
    PickDown,         ///< every stroke down
    Fingers,          ///< a finger for each high string, the thumb for the rest
    FingersAlternate, ///< the index and the middle finger by turns
    Hybrid,           ///< the pick on the low strings, two fingers on the high ones
    Slap,             ///< the thumb strikes the low strings, the index pulls the two high ones
    ThreeFinger,      ///< thumb, index and middle, none twice in a row
    Clawhammer,       ///< the nail comes down on the strings, the thumb on the fifth
    Thumb,            ///< every note with the thumb
};
template <>
struct EnumNames<PlayingStyle> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"auto", "pick", "pick-alternate", "pick-down", "fingers", "fingers-alternate", "hybrid",
         "slap", "three-finger", "clawhammer", "thumb"});
};
static_assert(namesEnd(PlayingStyle::Thumb));

/// The styles `track` can be played in, its usual one first. None where no
/// string is plucked.
[[nodiscard]] std::span<const PlayingStyle> playingStyles(const Track& track) noexcept;

/// The style `track` is played in: its own, or the usual one of its instrument
/// when it has none or one its instrument is not played in. Auto where no
/// string is plucked.
[[nodiscard]] PlayingStyle playingStyleOf(const Track& track) noexcept;

/// What strikes a string.
enum class HandStroke : std::uint8_t { None, Down, Up, Thumb, Index, Middle, Ring, Slap, Pop };
template <>
struct EnumNames<HandStroke> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"none", "down", "up", "thumb", "index", "middle", "ring", "slap", "pop"});
};
static_assert(namesEnd(HandStroke::Pop));

/// What `style` gives the note of string `string` (from 1, 0 for none) in a
/// beat whose turn is `turn`, as addBeatTurns() has it.
[[nodiscard]] HandStroke strokeOn(PlayingStyle style, HandStroke turn, int string) noexcept;

/// The stroke written on a note of a beat, else `styled`, the one its track's playing style
/// gives it.
[[nodiscard]] HandStroke strokeOf(const BeatEffects& beat, const NoteEffects& effects,
                                  HandStroke styled) noexcept;

/// Whether the hand plucks something at `beat`: not at a rest, nor where every
/// note is tied, hammered on, pulled off or tapped.
[[nodiscard]] bool isPlucked(const Beat& beat) noexcept;

/// Adds to `turns` the pick's or the finger's turn at each beat of `voice`
/// played in `style`, None where each note goes by its string. Read from the
/// measure alone: it starts afresh in each one, and goes on from the strokes
/// written in it.
void addBeatTurns(PlayingStyle style, const Voice& voice, std::vector<HandStroke>& turns);

/// The strokes the playing styles of `song` give its notes.
class PlayedStrokes {
public:
    explicit PlayedStrokes(const Song& song);

    /// The one for `note` when it is written in measure `measure` (that of
    /// `note`, or the one it repeats) and on string `string`.
    [[nodiscard]] HandStroke of(const SoundingNote& note, std::size_t measure,
                                int string) const noexcept;

private:
    struct Part {
        PlayingStyle style = PlayingStyle::Auto;
        // Empty for a style that goes by the string alone.
        std::vector<std::uint32_t> starts; ///< of each voice, by staff and measure, in `turns`
        std::vector<HandStroke> turns;
    };
    std::vector<Part> tracks_;
    std::size_t measures_ = 0;
};

} // namespace ghostnote::core
