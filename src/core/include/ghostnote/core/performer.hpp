// SPDX-License-Identifier: AGPL-3.0-or-later
// How a player plays what is written plain: with a human touch (ADR-0513) and the
// articulations a player chooses (ADR-0514).
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/pitch_line.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ghostnote::core {

struct Beat;
struct Instrument;
struct Note;
class PlayedStrokes;
class Song;
class TempoMap;
class Track;

/// Where on its drum a stroke lands when the player chooses (ADR-0514): `Own` is where the
/// score says, or anywhere.
enum class DrumPlace : std::uint8_t {
    Own,
    Edge,      ///< the edge of a hi-hat, with the shoulder of the stick
    Rim,       ///< the head and the rim of a snare at once
    OffCentre, ///< the head of a snare away from its middle, where a soft stroke is lighter
};

/// Whether whoever plays `instrument` has articulations to choose
/// (Track::smartArticulations()): where each drum is struck, which notes of a guitar shake.
[[nodiscard]] bool choosesArticulations(const Instrument& instrument) noexcept;

/// Whether a person plays `instrument`: nobody an orchestra hit or a sound effect, which a
/// human touch leaves as they are written.
[[nodiscard]] bool hasPlayer(const Instrument& instrument) noexcept;

/// Whether the grace notes of `beat`, on a drum, are the light strokes of a flam or a drag: a
/// drummer strikes them just before it, wherever the score has room. None is written on it.
[[nodiscard]] bool isFlam(const Beat& beat) noexcept;

/// What the player makes of a note.
struct Rendition {
    double seconds = 0.0; ///< later than written, or earlier below 0
    double hand = 0.0;    ///< ...how much of that is the whole hand's, which lets go so too
    int velocity = 0;     ///< added to the one written
    float force = 0.0f;   ///< how far one stroke strays from the next, in velocity: 0 stays
    std::uint64_t seed = 0;
    std::uint64_t together = 0; ///< ...and one for all the hand plays at once
    DrumPlace place = DrumPlace::Own;
    bool strummed = false;   ///< the hand goes over its chord: `seconds` holds when it gets here
    bool vibrato = false;    ///< a slight one, with none written
    bool barVibrato = false; ///< ...with the whammy bar
    bool eased = false;      ///< its pick only brushes the string, inside a quick run

    friend bool operator==(const Rendition&, const Rendition&) = default;
};

/// How a note is let go before the next one.
struct Release {
    float gap = 0.0f;  ///< seconds of silence the hand needs before it plays there again
    bool line = false; ///< ...before any note of its voice: a mouth or a bow has one line
};

/// The players of the tracks with a human touch or that choose their articulations. The
/// score decides: a note with a velocity of its own keeps it and one moved by hand stays
/// where it is, an accent is not weighed again and an articulation written is the one
/// played. Each measure is read alone,
/// but for a slur that goes on into it, and the same song is always played the same.
class Performer {
public:
    /// `sounding` is every note of `song`, by measure and start, and `written` where each
    /// measure starts.
    Performer(const Song& song, const TempoMap& tempo, const PlayedStrokes& picked,
              std::span<const SoundingNote> sounding, std::span<const Fraction> written);

    /// Whether any track is played with a human touch.
    [[nodiscard]] bool touchesAny() const noexcept { return !touched_.empty(); }
    /// Whether `track` is: of() moves its notes.
    [[nodiscard]] bool touches(std::size_t track) const noexcept {
        return track < touched_.size() && touched_[track] != 0;
    }

    /// Note `i` of `sounding`, written `time` seconds into the song, in the measure played
    /// `pass`-th. None of what is written from `from` seconds on, when the sound of its track
    /// last changes, comes before that. Nothing for a track without a player.
    [[nodiscard]] Rendition of(std::size_t i, std::size_t pass, double time,
                               double from = 0.0) const noexcept;

    /// How note `i` of a touched track is let go.
    [[nodiscard]] Release release(std::size_t i) const noexcept {
        return i < strokes_.size() ? strokes_[i].release : Release{};
    }

private:
    class Reader;
    static constexpr std::uint32_t kNone = 0xFFFFFFFFU;
    // What one player does at one time. Seconds and velocities are standard deviations unless
    // they say otherwise.
    struct Gesture {
        std::uint64_t seed = 0; // of the player and the place in the measure
        std::uint32_t track = 0;
        float place = 0.0f;       // that place, 1 the end of the measure
        float loose = 0.0f;       // seconds it strays from the pulse
        float hands = 0.0f;       // ...and each hand from the other
        float spread = 0.0f;      // seconds from the first string struck to the last
        float early = 0.0f;       // ...and the share of them before the beat
        float reach = 0.0f;       // seconds its first note may come before the beat at most
        float graced = 0.0f;      // ...or the grace stroke of its flam
        std::uint8_t strings = 1; // ...struck in `spread`
    };
    struct Stroke {
        std::uint32_t gesture = kNone; // none without a human touch
        float late = 0.0f;             // seconds it is written after the beat it belongs to
        float offset = 0.0f;           // ...and it is played after it
        float stray = 0.0f;            // seconds it strays from the rest of the gesture
        float force = 0.0f;            // velocity it strays by
        Release release{};
        std::int8_t weight = 0; // velocity added
        std::uint8_t order = 0; // its place in the gesture, or in the strum
        std::uint8_t staff = 0; // the hand it is of
        DrumPlace place = DrumPlace::Own;
        bool ownForce : 1 = false; // its velocity is written: it stays
        bool ownTime : 1 = false;  // and so does its time
        bool vibrato : 1 = false;
        bool barVibrato : 1 = false;
        bool eased : 1 = false;
    };
    std::vector<std::uint8_t> touched_; // by track; empty without a human touch
    bool wanders_ = false; // the pulse does: not where a part keeps to the grid, nor the rest then
    std::vector<Gesture> gestures_;
    std::vector<Stroke> strokes_; // by note of `sounding`; empty when no track has a player
};

/// How the player of `track` strays from the pitch of `note`, written there alone or not
/// (`alone`), when it is played at `place`, a seed for each time and beat (ADR-0513). An
/// even line for a track without a human touch.
[[nodiscard]] PitchTouch pitchTouchOf(const Track& track, const Note& note, bool alone,
                                      std::uint64_t place) noexcept;

} // namespace ghostnote::core
