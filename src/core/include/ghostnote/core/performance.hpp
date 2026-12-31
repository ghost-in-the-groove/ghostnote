// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of a song as they sound: absolute times, ties joined.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::core {

struct Beat;
struct Note;
class Song;

/// One attack and how long it sounds, in whole notes from the start of the song
/// (seconds come from Song::secondsAt). Notes tied to it are part of its length.
struct SoundingNote {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::uint32_t voice = 0;
    // What a hairpin adds to the velocity by the note's end: a tremolo or a roll grows with it.
    std::int32_t swell = 0;
    Fraction start{};
    Fraction length{};
    int key = 60;      // sounding MIDI key; percussion: the General MIDI percussion key
    int velocity = 80; // from the note's dynamic (dynamicVelocity), ramped by hairpins
    // Where the attack is: its beat in its voice of `measure`, and its note in
    // that beat, or in the beat's grace `grace - 1` when `grace` is not 0
    // (ADR-0079); the note holds its effects. These sizes keep the struct at
    // 80 bytes.
    std::uint32_t beat = 0;
    std::uint16_t note = 0;
    std::uint16_t grace = 0;
    std::size_t measure = 0;

    friend bool operator==(const SoundingNote&, const SoundingNote&) = default;
};

/// How a note is touched, as far as a sampler library or a General MIDI program
/// can tell (ADR-0445): what playback applies to a palm mute, a dead note or a
/// harmonic (audio::Touch), and the bass techniques of the note's beat.
enum class Technique : std::uint8_t { Plain, PalmMute, Dead, Harmonic, Tap, Slap, Pop };
template <>
struct EnumNames<Technique> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"plain", "palm-mute", "dead", "harmonic", "tap", "slap", "pop"});
};
static_assert(namesEnd(Technique::Pop));
inline constexpr std::size_t kTechniqueCount = 7;

/// One note as playback plays it, in seconds from the start of the performance
/// (repeats unrolled): the written note with its articulations applied
/// (ADR-0022) and its own velocity and played timing (ADR-0303, ADR-0306), each
/// attack of a tremolo, a trill, an ornament or a strum a note of its own. What
/// audio::Sequence::performance() answers and the MIDI export as it sounds
/// writes (ADR-0440); 24 bytes: its track shares four with its palm, and whether it is
/// struck a byte with its technique.
struct PerformedNote {
    static constexpr std::uint8_t kUnstruck = 0x80; // in `how`
    double start = 0.0;
    double end = 0.0;
    std::uint32_t track : 24 = 0;
    std::uint32_t palm : 8 = 0; ///< of a palm mute, PalmMute::percent
    std::uint8_t key = 60;      ///< sounding MIDI key; percussion: the General MIDI percussion key
    std::uint8_t velocity = 80; ///< accents, ghosting and hairpins included
    /// Of a fretted staff; 0 without a fret position; below 0, where the pedal
    /// of a hi-hat is: use hatPedal().
    std::int8_t string = 0;
    /// A Technique (ADR-0445), and kUnstruck when it is a hammer-on, a pull-off
    /// or a legato slide's end; 0 for a plain note struck. Use howOf(), struck()
    /// and touch(). Of a hi-hat that says its pedal, where the pedal has gone by
    /// the end of the note: use hatPedalTo().
    std::uint8_t how = 0;

    [[nodiscard]] static constexpr std::uint8_t howOf(bool struck, Technique technique) noexcept {
        return static_cast<std::uint8_t>(static_cast<std::uint8_t>(technique) |
                                         (struck ? 0 : kUnstruck));
    }
    /// Whether it is struck: false for a hammer-on, a pull-off or a legato slide's end.
    [[nodiscard]] constexpr bool struck() const noexcept { return (how & kUnstruck) == 0; }
    /// How it is touched.
    [[nodiscard]] constexpr Technique touch() const noexcept {
        return string < 0 ? Technique{} : static_cast<Technique>(how & ~kUnstruck);
    }

    /// `string` of a hi-hat struck with its pedal at `pedal` (HatPedal, ADR-0508).
    [[nodiscard]] static constexpr std::int8_t stringOfPedal(int pedal) noexcept {
        return static_cast<std::int8_t>(pedal - 128);
    }
    /// Where the hi-hat's pedal is, -1 when the note does not say.
    [[nodiscard]] constexpr int hatPedal() const noexcept { return string < 0 ? string + 128 : -1; }
    /// ...and where it has gone by the end of the note (ADR-0511).
    [[nodiscard]] constexpr int hatPedalTo() const noexcept {
        return string < 0 ? how & ~kUnstruck : -1;
    }

    friend bool operator==(const PerformedNote&, const PerformedNote&) = default;
};
static_assert(sizeof(PerformedNote) == 24);

/// What a sampler library answers to for one technique (ADR-0445): a keyswitch,
/// a key below or above the instrument's range that the library takes as the
/// choice of its regions, or a controller turned up to 127.
struct TechniqueControl {
    std::int16_t keyswitch = -1; ///< the key that switches to its regions, or -1
    std::int16_t cc = -1;        ///< the controller that plays it at 127, or -1

    [[nodiscard]] constexpr bool found() const noexcept { return keyswitch >= 0 || cc >= 0; }

    friend bool operator==(const TechniqueControl&, const TechniqueControl&) = default;
};

/// The controls of the sampler library a track plays through, by technique:
/// what the MIDI export as it sounds writes before a note that has the
/// technique (ADR-0445). `Plain` is the keyswitch that brings the plain notes
/// back; a controller comes back by itself, to 0. A track without a library,
/// or whose library has none of them, has none of them found.
struct TrackTechniques {
    std::array<TechniqueControl, kTechniqueCount> controls{};

    [[nodiscard]] constexpr const TechniqueControl& of(Technique technique) const noexcept {
        return controls[static_cast<std::size_t>(technique)];
    }
    [[nodiscard]] constexpr TechniqueControl& of(Technique technique) noexcept {
        return controls[static_cast<std::size_t>(technique)];
    }
    /// Whether the export can write `technique` and take the notes after it back
    /// to plain: it has a controller, or a keyswitch and a way back.
    [[nodiscard]] constexpr bool carries(Technique technique) const noexcept {
        const TechniqueControl& control = of(technique);
        return technique != Technique::Plain &&
               (control.cc >= 0 || (control.keyswitch >= 0 && of(Technique::Plain).keyswitch >= 0));
    }
    /// Whether any technique is carried.
    [[nodiscard]] constexpr bool any() const noexcept {
        for (std::size_t i = 1; i < kTechniqueCount; ++i) {
            if (carries(static_cast<Technique>(i))) {
                return true;
            }
        }
        return false;
    }

    friend bool operator==(const TrackTechniques&, const TrackTechniques&) = default;
};

/// What moves the pitch of the voice a struck note sounds on, as playback plays
/// it (ADR-0023): from `time` seconds on, over `glide` seconds, to `cents`
/// above the key of the note `note` of the performance, the struck note the
/// voice belongs to. Bends, slides, vibrato and the whammy bar are chains of
/// these (each starts where the one before reached); a hammer-on, a pull-off or
/// the end of a legato slide is one that is a `joined` note, which has no
/// attack of its own and sounds `cents` above the key of the note it joins.
/// What audio::Sequence::performedPitch() answers and the MIDI export as it
/// sounds writes a channel a string (ADR-0443); 24 bytes.
struct PerformedPitch {
    static constexpr std::uint32_t kNone = 0xFFFFFFFFU;

    double time = 0.0;
    float glide = 0.0f;
    std::uint32_t note = 0;       ///< the struck note whose voice moves
    std::uint32_t joined = kNone; ///< the note that joins that voice, or kNone
    std::int16_t cents = 0;

    friend bool operator==(const PerformedPitch&, const PerformedPitch&) = default;
};

/// Every note of the song as written: a tied note extends the note it is tied to
/// (the same pitch, and string on a fretted staff, in the previous beat of its
/// voice). Ordered by start, then track, staff, voice and key. Articulations
/// (staccato, bends, slides...) are not applied: that is playback's job, which
/// finds them through each note's measure, beat and note. What a voice holds
/// past the end of its measure sounds as far into the measures after it, over
/// their own music.
[[nodiscard]] std::vector<SoundingNote> soundingNotes(const Song& song);

/// Where `offset` whole notes into measure `measure` is played, from the
/// measure's start: as its triplet feel plays it (ADR-0104, swung()). The one
/// way a place written in a measure reaches playback or a file, for notes,
/// syllables, the pedal and mix changes alike. Throws std::out_of_range for a
/// missing measure.
[[nodiscard]] Fraction playedOffset(const Song& song, std::size_t measure, const Fraction& offset);

/// The same for a place in the music of the voice `note` is in, whichever
/// measure it falls in: what a tuplet holds keeps its even share of the time
/// the whole tuplet takes, since a feel swings the pairs written straight and
/// a triplet is already written as it is played. A tuplet that starts and ends
/// on the edges of the feel's pairs plays exactly as written.
[[nodiscard]] Fraction playedOffset(const Song& song, const SoundingNote& note, std::size_t measure,
                                    const Fraction& offset);

/// A place in a measure, in whole notes from its start: as it is written and
/// as its triplet feel plays it.
struct PlayedPlace {
    double written = 0.0;
    double played = 0.0;
    friend bool operator==(const PlayedPlace&, const PlayedPlace&) = default;
};

/// How time runs through measure `measure` under its triplet feel, every voice
/// of the song taken together: the places its beats start and the edges and
/// halves of the feel's pairs, from the start of the measure to its end, with
/// straight lines between them; empty without a feel. No place is written twice
/// and none is played after a later one: where voices disagree (a triplet
/// against swung eighths) the earlier time stands, so that nothing written at
/// a place or after it has started before the time played there. What the
/// playback cursor and starting from a note are read through. Throws
/// std::out_of_range for a missing measure.
[[nodiscard]] std::vector<PlayedPlace> playedPlaces(const Song& song, std::size_t measure);

/// The beat holding the note `sounding` strikes, as written: in its measure,
/// or for a measure repeat in the measure repeated (repeatSource(), ADR-0102).
[[nodiscard]] const Beat& beatOf(const Song& song, const SoundingNote& sounding);

/// The note `sounding` strikes: a note of its beat or of one of the beat's
/// grace notes.
[[nodiscard]] const Note& noteOf(const Song& song, const SoundingNote& sounding);

/// What happens as a note ends: a slide off it or to the next, the breath after
/// its beat, and whether a slur takes it to the next.
struct EndMarks {
    SlideOut slideOut = SlideOut::None;
    Breath breath = Breath::None;
    bool slurred = false;

    friend bool operator==(const EndMarks&, const EndMarks&) = default;
};

/// The marks that end the note `sounding` strikes. A chain sounds with its
/// head's effects (ADR-0394) but for these, which are written on the last of
/// the notes tied on: the last there is of each counts, wherever it is, but a
/// slur, which the last of the notes has or not. A grace note has a slide of its
/// own and no breath.
[[nodiscard]] EndMarks endMarksOf(const Song& song, const SoundingNote& sounding);

} // namespace ghostnote::core
