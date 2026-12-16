// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of a song as they sound: absolute times, ties joined.
#pragma once

#include <ghostnote/core/fraction.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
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
    std::size_t voice = 0;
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

/// One note as playback plays it, in seconds from the start of the performance
/// (repeats unrolled): the written note with its articulations applied
/// (ADR-0022) and its own velocity and played timing (ADR-0303, ADR-0306), each
/// attack of a tremolo, a trill, an ornament or a strum a note of its own. What
/// audio::Sequence::performance() answers and the MIDI export as it sounds
/// writes (ADR-0440); 24 bytes.
struct PerformedNote {
    double start = 0.0;
    double end = 0.0;
    std::uint32_t track = 0;
    std::uint8_t key = 60;      ///< sounding MIDI key; percussion: the General MIDI percussion key
    std::uint8_t velocity = 80; ///< accents, ghosting and hairpins included
    std::int8_t string = 0;     ///< of a fretted staff; 0 without a fret position
    bool struck = true;         ///< false: a hammer-on, a pull-off or a legato slide's end

    friend bool operator==(const PerformedNote&, const PerformedNote&) = default;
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
/// finds them through each note's measure, beat and note.
[[nodiscard]] std::vector<SoundingNote> soundingNotes(const Song& song);

/// Where `offset` whole notes into measure `measure` is played, from the
/// measure's start: as its triplet feel plays it (ADR-0104, swung()). The one
/// way a place written in a measure reaches playback or a file, for notes,
/// syllables, the pedal and mix changes alike. Throws std::out_of_range for a
/// missing measure.
[[nodiscard]] Fraction playedOffset(const Song& song, std::size_t measure, const Fraction& offset);

/// Moves the start and the end of each of `notes` as the triplet feel of the
/// measure each falls in plays it (playedOffset()); exact, and in the same
/// order. Nothing moves in a song without a triplet feel.
void applyTripletFeel(const Song& song, std::span<SoundingNote> notes);

/// The beat holding the note `sounding` strikes, as written: in its measure,
/// or for a measure repeat in the measure repeated (repeatSource(), ADR-0102).
[[nodiscard]] const Beat& beatOf(const Song& song, const SoundingNote& sounding);

/// The note `sounding` strikes: a note of its beat or of one of the beat's
/// grace notes.
[[nodiscard]] const Note& noteOf(const Song& song, const SoundingNote& sounding);

} // namespace ghostnote::core
