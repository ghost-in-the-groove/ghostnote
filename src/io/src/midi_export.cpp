// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI export (ADR-0009): the song's sounding notes as a format 1 Standard MIDI File.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/pitch_line.hpp>
#include <ghostnote/core/tempo_map.hpp>
#include <ghostnote/io/midi.hpp>

#include "archive.hpp"
#include "midi_shared.hpp"
#include "parallel.hpp"
#include "smf.hpp"
#include "warnings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

using core::Beat;
using core::Fraction;
using core::Note;
using core::Song;
using core::SoundingNote;
using core::Track;
using detail::MidiEvent;
using detail::MidiTrack;
using detail::Warnings;

constexpr int kBaseDivision = 960; // divisible by 2..6, 8, 10, 12, 15, 16...

// A gradual tempo change goes in steps this long (ADR-0082).
const Fraction kRampStep(1, 16);

/// A tempo change and where it falls in the song.
struct PlacedChange {
    Fraction at{};
    const core::TempoChange* change = nullptr;
};

std::vector<PlacedChange> placeChanges(const Song& song) {
    std::vector<PlacedChange> placed;
    Fraction start;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const core::MeasureHeader& header = song.measureHeader(m);
        for (const core::TempoChange& change : header.tempoChanges) {
            placed.push_back(PlacedChange{.at = start + change.offset, .change = &change});
        }
        start += header.timeSignature.measureLength();
    }
    return placed;
}

/// Whether the change at `index` ramps to the next one: gradual, and to another speed.
bool ramps(const std::vector<PlacedChange>& changes, std::size_t index) {
    return index + 1 < changes.size() && changes[index].change->gradual &&
           changes[index].change->tempo.wholesPerSecond() !=
               changes[index + 1].change->tempo.wholesPerSecond();
}

/// The measures in the order they are played (ADR-0083): the written measure of
/// each and where it starts in the file, and where each written measure starts.
struct PlayedMeasures {
    std::vector<std::size_t> order{};
    std::vector<Fraction> start{};   // one more than `order`: the end of the file
    std::vector<Fraction> written{}; // one more than the measures: the song's length
    bool straight = true;            // every measure played once, as written
    bool swings = false;

    // Where `offset` whole notes into the k-th measure played is in the file:
    // as its triplet feel plays it (ADR-0104), the way to place anything timed.
    [[nodiscard]] Fraction at(const Song& song, std::size_t k, const Fraction& offset) const {
        return start[k] + core::playedOffset(song, order[k], offset);
    }
    // The same for a place in the voice of `note`, whose tuplets do not swing:
    // past the end of the measure, as far into those played after it.
    [[nodiscard]] Fraction at(const Song& song, std::size_t k, Fraction offset,
                              const SoundingNote& note) const {
        while (k + 1 < order.size() && offset > start[k + 1] - start[k]) {
            offset -= start[k + 1] - start[k];
            ++k;
        }
        return start[k] + core::playedOffset(song, note, order[k], offset);
    }
};

PlayedMeasures playedMeasures(const Song& song) {
    PlayedMeasures played;
    played.order = song.playOrder();
    played.written.reserve(song.measureCount() + 1);
    Fraction position;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        played.written.push_back(position);
        const auto& header = song.measureHeader(m);
        position += header.timeSignature.measureLength();
        played.swings = played.swings || header.tripletFeel != core::TripletFeel::None;
    }
    played.written.push_back(position);
    played.straight = played.order.size() == song.measureCount();
    played.start.reserve(played.order.size() + 1);
    position = Fraction();
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        const std::size_t m = played.order[k];
        played.start.push_back(position);
        position += played.written[m + 1] - played.written[m];
        played.straight = played.straight && m == k;
    }
    played.start.push_back(position);
    return played;
}

struct NoteOccurrence {
    const SoundingNote* note;
    const Beat* beat; // as core::beatOf(), which looks for it again on each call
    std::size_t pass;

    /// As core::noteOf().
    [[nodiscard]] const Note& written() const {
        return (note->grace == 0 ? beat->notes : beat->graces.at(note->grace - 1U).notes)
            .at(note->note);
    }
};

using NotesByTrack = std::vector<std::vector<NoteOccurrence>>;

// Keep the written positions for assigning simultaneous notes to strings.
NotesByTrack notesByTrack(const Song& song, const std::vector<SoundingNote>& notes,
                          const PlayedMeasures& played) {
    // The measure each measure of each staff sounds, found once (ADR-0102).
    std::vector<std::vector<std::vector<std::size_t>>> sources(song.trackCount());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            sources[t].push_back(core::repeatSources(song, song.track(t).staff(s)));
        }
    }
    const auto beatOf = [&](const SoundingNote& note) {
        const core::Measure& measure = song.track(note.track)
                                           .staff(note.staff)
                                           .measure(sources[note.track][note.staff][note.measure]);
        return &measure.voices.at(note.voice).beats.at(note.beat);
    };
    NotesByTrack tracks(song.trackCount());
    if (played.straight) {
        for (const SoundingNote& note : notes) {
            tracks[note.track].push_back(
                {.note = &note, .beat = beatOf(note), .pass = note.measure});
        }
        return tracks;
    }

    // Bucket by measure, retaining the notes' order within each bucket.
    const std::size_t count = played.written.size() - 1;
    std::vector<std::size_t> firstOf(count + 2);
    for (const SoundingNote& note : notes) {
        ++firstOf[note.measure + 2];
    }
    for (std::size_t m = 2; m < firstOf.size(); ++m) {
        firstOf[m] += firstOf[m - 1];
    }
    std::vector<const SoundingNote*> byMeasure(notes.size());
    for (const SoundingNote& note : notes) {
        byMeasure[firstOf[note.measure + 1]++] = &note;
    }
    for (std::size_t pass = 0; pass < played.order.size(); ++pass) {
        const std::size_t m = played.order[pass];
        for (std::size_t i = firstOf[m]; i < firstOf[m + 1]; ++i) {
            const SoundingNote* note = byMeasure[i];
            tracks[note->track].push_back({.note = note, .beat = beatOf(*note), .pass = pass});
        }
    }
    return tracks;
}

struct NoteTimes {
    Fraction start;
    Fraction end;
};

NoteTimes noteTimesOf(const NoteOccurrence& occurrence, const core::NoteTiming& timing,
                      const Song& song, const PlayedMeasures& played) {
    const SoundingNote& note = *occurrence.note;
    if (!timing.isCustom()) [[likely]] {
        if (played.swings) {
            const Fraction offset = note.start - played.written[note.measure];
            return {.start = played.at(song, occurrence.pass, offset, note),
                    .end = played.at(song, occurrence.pass, offset + note.length, note)};
        }
        NoteTimes times{.start = note.start, .end = note.start + note.length};
        if (!played.straight) {
            const Fraction shift = played.start[occurrence.pass] - played.written[note.measure];
            times.start += shift;
            times.end += shift;
        }
        return times;
    }
    const Fraction length = timing.hasPlayedLength() ? timing.playedLengthWholes() : note.length;
    std::size_t pass = occurrence.pass;
    Fraction offset = note.start - played.written[note.measure] + timing.startOffsetWholes();
    if (!played.swings) {
        const Fraction at = std::max(Fraction(), played.start[pass] + offset);
        return {.start = at, .end = at + length};
    }
    // Move on the written grid in playing order before applying each measure's
    // swing, as the sequencer does. An early attack cannot precede the song.
    while (pass > 0 && offset < Fraction()) {
        --pass;
        offset += played.start[pass + 1] - played.start[pass];
    }
    offset = std::max(Fraction(), offset);
    return {.start = played.at(song, pass, offset, note),
            .end = played.at(song, pass, offset + length, note)};
}

// Ticks per quarter note: the base, or a multiple of it that makes every time in
// the song a whole number of ticks while the format allows it.
struct Timing {
    int division = kBaseDivision;
    bool exact = true;

    [[nodiscard]] std::int64_t ticks(const Fraction& wholeNotes) const {
        const Fraction quarters = wholeNotes * Fraction(4 * std::int64_t{division});
        const std::int64_t num = quarters.numerator();
        const std::int64_t den = quarters.denominator();
        // Round half up; times are never negative.
        return (2 * num + den) / (2 * den);
    }
};

// Whole ticks for the written times and where each measure is played mean
// whole ticks for the played ones, which are their differences and sums.
Timing chooseTiming(const Song& song, const PlayedMeasures& played,
                    const std::vector<SoundingNote>& notes, const NotesByTrack& tracks) {
    std::int64_t needed = kBaseDivision;
    bool exact = true;
    const auto add = [&](const Fraction& wholeNotes) {
        // The denominator in quarter notes, without building the fraction.
        const std::int64_t den = wholeNotes.denominator() / std::gcd(wholeNotes.denominator(), 4);
        if (exact && needed % den != 0) {
            needed = std::lcm(needed, den);
            exact = needed <= detail::kMaxDivision;
        }
    };
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const Fraction& start = played.written[m];
        add(start);
        for (const core::TempoChange& change : song.measureHeader(m).tempoChanges) {
            add(start + change.offset);
            if (change.gradual) {
                add(start + change.offset + kRampStep);
            }
        }
    }
    if (!played.straight) {
        std::ranges::for_each(played.start, add);
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (const core::MixChange& change : song.track(t).mixChanges()) {
            add(played.written[change.measure] +
                core::playedOffset(song, change.measure, change.offset));
        }
    }
    if (played.swings) {
        for (const auto& track : tracks) {
            for (const NoteOccurrence& occurrence : track) {
                const auto& timing = occurrence.written().effects.timing;
                const NoteTimes times = noteTimesOf(occurrence, timing, song, played);
                add(times.start);
                add(times.end);
            }
        }
    } else {
        for (const SoundingNote& note : notes) {
            // Whole ticks for the start and the length mean whole ticks for the end.
            add(note.start);
            add(note.length);
        }
    }
    return exact ? Timing{.division = static_cast<int>(needed), .exact = true}
                 : Timing{.division = kBaseDivision, .exact = false};
}

MidiEvent meta(std::int64_t tick, std::uint8_t type, std::string payload) {
    return MidiEvent{
        .tick = tick, .status = detail::kMetaEvent, .type = type, .payload = std::move(payload)};
}

MidiEvent channel(std::int64_t tick, int kind, int channelNumber, int first, int second = 0) {
    return MidiEvent{.tick = tick,
                     .status = static_cast<std::uint8_t>(kind | channelNumber),
                     .data = {static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second)}};
}

std::string bytes(std::initializer_list<int> values) {
    std::string out;
    for (const int value : values) {
        out.push_back(static_cast<char>(static_cast<std::uint8_t>(value)));
    }
    return out;
}

// MIDI clocks (24 per quarter note) per metronome click: the dotted beat in
// compound meters (6/8, 9/8, 12/8), the denominator's note otherwise.
int clocksPerClick(const core::TimeSignature& time) {
    const bool compound =
        time.numerator() % 3 == 0 && time.numerator() > 3 && time.denominator() >= 8;
    const int clocks = compound ? 288 / time.denominator() : 96 / time.denominator();
    return std::max(clocks, 1);
}

double quarterBpm(const core::Tempo& tempo) {
    return tempo.bpm() * tempo.beatUnit().length().toDouble() * 4.0;
}

/// A tempo written at a tick, in microseconds per quarter note.
struct TempoAt {
    std::int64_t tick = 0;
    long long micros = 0;
};

/// What a fermata holds, in ticks of the played song (ADR-0085).
struct HeldTicks {
    std::int64_t start = 0;
    std::int64_t end = 0;
    double stretch = 1.0;
};

/// The tempos `written` (tick-ordered) with the holds (ordered and apart)
/// played slower: at a hold's start the tempo in force times its stretch, any
/// tempo inside it stretched too, and at its end the tempo in force again.
std::vector<TempoAt> holdTempos(const std::vector<TempoAt>& written,
                                const std::vector<HeldTicks>& holds) {
    const auto stretched = [](long long micros, double stretch) {
        return std::clamp(std::llround(static_cast<double>(micros) * stretch), 1LL, 0xFFFFFFLL);
    };
    std::vector<TempoAt> out;
    out.reserve(written.size() + 2 * holds.size());
    long long inForce = detail::microsecondsFromBpm(120.0); // the MIDI default
    std::size_t w = 0;
    // Writes the tempos before `tick`, stretched by `stretch`.
    const auto writeUpTo = [&](std::int64_t tick, double stretch) {
        for (; w < written.size() && written[w].tick < tick; ++w) {
            inForce = written[w].micros;
            out.push_back({written[w].tick, stretched(inForce, stretch)});
        }
    };
    for (std::size_t h = 0; h < holds.size(); ++h) {
        const HeldTicks& hold = holds[h];
        writeUpTo(hold.start, 1.0);
        for (; w < written.size() && written[w].tick == hold.start; ++w) {
            inForce = written[w].micros; // replaced by its stretched tempo
        }
        out.push_back({hold.start, stretched(inForce, hold.stretch)});
        writeUpTo(hold.end, hold.stretch);
        const bool next = h + 1 < holds.size() && holds[h + 1].start == hold.end;
        const bool writtenThere = w < written.size() && written[w].tick == hold.end;
        if (!next && !writtenThere) {
            out.push_back({hold.end, inForce});
        }
    }
    writeUpTo(std::numeric_limits<std::int64_t>::max(), 1.0);
    return out;
}

MidiTrack conductorTrack(const Song& song, const PlayedMeasures& played, const Timing& timing,
                         bool sounds, Warnings& warnings) {
    MidiTrack track;
    const core::SongInfo& info = song.info();
    if (!info.title.empty()) {
        track.events.push_back(meta(0, detail::kMetaTrackName, info.title));
    }
    if (!info.copyright.empty()) {
        track.events.push_back(meta(0, detail::kMetaCopyright, info.copyright));
    }
    const bool otherInfo = !info.subtitle.empty() || !info.artist.empty() || !info.album.empty() ||
                           !info.words.empty() || !info.music.empty() ||
                           !info.transcriber.empty() || !info.notes.empty();
    if (otherInfo) {
        warnings.add("", "song info other than the title and copyright dropped");
    }
    detail::reportLayoutDropped(song, warnings);
    detail::reportOwnDataDropped(song, warnings, sounds);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (!song.track(t).shortName().empty()) {
            warnings.add({}, "track short names dropped");
            break;
        }
    }

    // Returns the microseconds per quarter note written. The tempos go into
    // the track at the end, with what fermatas hold.
    std::vector<TempoAt> tempos;
    const auto tempoMeta = [&](std::int64_t tick, double bpm) {
        const long long micros = std::clamp(detail::microsecondsFromBpm(bpm), 1LL, 0xFFFFFFLL);
        tempos.push_back({tick, micros});
        return micros;
    };
    const auto checkBeatUnit = [&](const core::Tempo& tempo, std::size_t m) {
        if (tempo.beatUnit() != core::Duration{}) {
            warnings.add(
                "", "tempos in beat units other than the quarter note written in quarter notes", m);
        }
    };
    // A tempo is reported where it is written, the first time its measure is played.
    const auto tempoEvent = [&](std::int64_t tick, const core::Tempo& tempo, std::size_t m,
                                bool report) {
        const double bpm = quarterBpm(tempo);
        const long long micros = tempoMeta(tick, bpm);
        if (report) {
            checkBeatUnit(tempo, m);
            if (std::abs(detail::bpmFromMicroseconds(micros) - bpm) > 1e-9) {
                warnings.add("", "tempos rounded to whole microseconds per quarter note", m);
            }
        }
    };

    const std::vector<PlacedChange> changes = placeChanges(song);
    // The changes of measure m are changes[firstChange[m] .. firstChange[m + 1]].
    std::vector<std::size_t> firstChange(song.measureCount() + 1);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        firstChange[m + 1] = firstChange[m] + song.measureHeader(m).tempoChanges.size();
    }

    // The tempo set by the last of the first `count` changes.
    const auto tempoBefore = [&](std::size_t count) -> const core::Tempo& {
        return count == 0 ? song.startTempo() : changes[count - 1].change->tempo;
    };

    // The steps of the ramp from change i over [from, to) of the written song,
    // moved by `shift`: one at `from`, then one every sixteenth from the change.
    // A step lasts as long as its stretch of the ramp, so the song keeps its
    // timing (to the microsecond a quarter note); `to` is at most the end of a
    // measure, so every barline falls where it is written.
    const auto rampEvents = [&](std::size_t i, Fraction from, Fraction to, Fraction shift) {
        const PlacedChange& ramp = changes[i];
        const PlacedChange& next = changes[i + 1];
        const double speed = ramp.change->tempo.wholesPerSecond();
        const double slope =
            (next.change->tempo.wholesPerSecond() - speed) / (next.at - ramp.at).toDouble();
        for (Fraction step = from; step < to;) {
            const Fraction into = step - ramp.at;
            const Fraction sixteenths = into / kRampStep;
            const Fraction stepEnd = std::min(
                to, ramp.at + kRampStep *
                                  Fraction(sixteenths.numerator() / sixteenths.denominator() + 1));
            const double length = (stepEnd - step).toDouble();
            const double seconds =
                core::rampSeconds(speed + slope * into.toDouble(), slope, length);
            tempoMeta(timing.ticks(step + shift), length / seconds * 240.0); // wholes/s -> q/min
            step = stepEnd;
        }
    };

    // Measure by measure as played (ADR-0083). After a jump the tempo in force
    // where the music lands is set again; a measure inside a ramp starts with a
    // step.
    std::vector<bool> reported(song.measureCount());
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        const std::size_t m = played.order[k];
        const core::MeasureHeader& header = song.measureHeader(m);
        const Fraction& start = played.written[m];
        const Fraction& end = played.written[m + 1];
        const Fraction shift = played.start[k] - start;
        const std::int64_t tick = timing.ticks(played.start[k]);
        const core::MeasureHeader* previous =
            k == 0 ? nullptr : &song.measureHeader(played.order[k - 1]);
        if (previous == nullptr || previous->timeSignature != header.timeSignature) {
            const core::TimeSignature& time = header.timeSignature;
            track.events.push_back(
                meta(tick, detail::kMetaTimeSignature,
                     bytes({time.numerator(),
                            std::countr_zero(static_cast<unsigned>(time.denominator())),
                            clocksPerClick(time), 8})));
        }
        if (!header.section.empty()) { // ADR-0062
            track.events.push_back(meta(tick, detail::kMetaMarker, header.section));
        }
        if (previous == nullptr || previous->keySignature != header.keySignature) {
            const core::KeySignature& key = header.keySignature;
            track.events.push_back(
                meta(tick, detail::kMetaKeySignature,
                     bytes({key.fifths(), key.mode() == core::KeyMode::Minor ? 1 : 0})));
        }

        const bool jumped = k == 0 || played.order[k - 1] + 1 != m;
        const bool report = !reported[m];
        reported[m] = true;
        const std::size_t first = firstChange[m];
        const std::size_t last = firstChange[m + 1];
        const bool changesAtStart = first < last && changes[first].change->offset == Fraction(0);
        if (first > 0 && ramps(changes, first - 1) && changes[first].at > start) {
            // A ramp comes into the measure (and ends at a later change).
            const Fraction& rampEnd = changes[first].at;
            rampEvents(first - 1, start, std::min(end, rampEnd), shift);
        } else if (jumped && !changesAtStart) {
            // Set again unless the measure played before ends at that same speed.
            const std::size_t before = k == 0 ? 0 : firstChange[played.order[k - 1] + 1];
            const bool same =
                k > 0 && !(before > 0 && ramps(changes, before - 1)) &&
                tempoBefore(before).wholesPerSecond() == tempoBefore(first).wholesPerSecond();
            if (!same) {
                tempoEvent(tick, tempoBefore(first), m, k == 0);
            }
        } else if (k == 0) {
            // It sounds the same, but reads back as the start tempo.
            warnings.add("", "a tempo change at the start replaces the start tempo", m);
        }
        for (std::size_t i = first; i < last; ++i) {
            const PlacedChange& change = changes[i];
            if (ramps(changes, i)) {
                if (report) {
                    checkBeatUnit(change.change->tempo, m);
                }
                const Fraction& rampEnd = changes[i + 1].at;
                rampEvents(i, change.at, std::min(end, rampEnd), shift);
            } else {
                tempoEvent(timing.ticks(change.at + shift), change.change->tempo, m, report);
            }
        }
    }
    if (played.order.empty()) {
        tempoEvent(0, song.startTempo(), 0, true);
    }

    // What fermatas hold plays slower (ADR-0085), on every pass.
    std::vector<HeldTicks> holds;
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        for (const core::FermataHold& hold : song.fermataHolds(played.order[k])) {
            const Fraction start = played.start[k] + hold.start;
            const HeldTicks held{.start = timing.ticks(start),
                                 .end = timing.ticks(played.start[k] + hold.end),
                                 .stretch = hold.stretch};
            if (held.end > held.start) {
                holds.push_back(held);
            }
        }
    }
    std::ranges::stable_sort(tempos, std::less<>{}, &TempoAt::tick);
    for (const TempoAt& tempo : holdTempos(tempos, holds)) {
        const long long micros = tempo.micros;
        track.events.push_back(
            meta(tempo.tick, detail::kMetaTempo,
                 bytes({static_cast<int>((micros >> 16) & 0xFF),
                        static_cast<int>((micros >> 8) & 0xFF), static_cast<int>(micros & 0xFF)})));
    }
    std::ranges::stable_sort(track.events, std::less<>{}, &MidiEvent::tick);
    track.end = timing.ticks(played.start.back());
    return track;
}

// The key a drum is written as: the kit's own it is on (ADR-0507), the place
// of the hi-hat its pedal opens, or its stroke's in the General MIDI map
// (ADR-0470).
int drumKeyOf(const Note& note) {
    const int key = note.pitch.midiNumber();
    return core::drumKitKey(key) || note.effects.hatPedal.isSet() ? key
                                                                  : core::drumExchangeKey(note);
}

// Notation MIDI cannot carry, reported once per kind and track. Written a
// channel a string (`strung`, ADR-0258), a track keeps its notes' strings and
// frets, its capo, and their bends, slides, vibrato and whammy bar as pitch
// bend. `played` is the export as it sounds (ADR-0440): what playback applies to
// the notes is in the file, so it is not reported as dropped; `carried` says
// which techniques its notes are written with (ADR-0445).
void reportDropped(const Track& track, Warnings& warnings, bool strung, bool played,
                   const std::array<bool, core::kTechniqueCount>& carried) {
    const std::string& who = track.name();
    // The reverb send is controller 91; MIDI holds no other effect (ADR-0347).
    if (track.sends().delay > 0.0 || core::hasChanges(track, core::MixParameter::DelaySend)) {
        warnings.add(who, "delay send dropped");
    }
    if (std::ranges::any_of(track.effects(), core::changesSound)) {
        warnings.add(who, "effects dropped");
    }
    if (detail::hasSoundingRig(track)) {
        warnings.add(who, "rig dropped");
    }
    detail::reportDrumKitDropped(track, warnings);
    const bool percussion = track.instrument().kind == core::InstrumentKind::Percussion;
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const core::Staff& staff = track.staff(s);
        if (staff.capo() > 0 && !strung) {
            warnings.add(who, "capo dropped", 0);
        }
        for (std::size_t m = 0; m < staff.measureCount(); ++m) {
            for (const core::Voice& voice : staff.measure(m).voices) {
                for (const Beat& beat : voice.beats) {
                    const core::BeatEffects& be = beat.effects;
                    const auto drop = [&](bool present, LossPhrase what) {
                        if (present) {
                            warnings.add(who, what, m);
                        }
                    };
                    drop(be.wah != core::Wah::None, "wah marks dropped");
                    drop(be.pizzicato != core::Pizzicato::None, "pizzicato and arco marks dropped");
                    if (!beat.notes.empty()) {
                        drop(!be.whammyBar.isEmpty() && !strung, "whammy bar dropped");
                        drop(be.pickStroke != core::PickStroke::None, "pick strokes dropped");
                        drop(be.strum != core::Strum::None && !played, "strums dropped");
                        drop(be.tremoloPicking.has_value() && !played, "tremolo picking dropped");
                        const bool bassCarried =
                            played && carried[static_cast<std::size_t>(
                                          be.bassTechnique == core::BassTechnique::Tap ||
                                                  be.bassTechnique == core::BassTechnique::LeftTap
                                              ? core::Technique::Tap
                                          : be.bassTechnique == core::BassTechnique::Slap
                                              ? core::Technique::Slap
                                              : core::Technique::Pop)];
                        drop(be.bassTechnique != core::BassTechnique::None && !bassCarried,
                             "bass techniques (tap, slap, pop) dropped");
                        drop(be.barVibrato != core::Vibrato::None && !strung,
                             "whammy bar vibrato dropped");
                        drop(be.fade != core::Fade::None, "fades within a note dropped");
                        drop(be.stress != core::Stress::None && !played,
                             "sforzandos and fortepianos dropped");
                        drop(be.pickScrape != core::PickScrape::None, "pick scrapes dropped");
                        drop(be.golpe, "golpes dropped");
                        drop(be.buzzRoll && !played, "buzz rolls dropped");
                    }
                    // Grace notes sound (ADR-0079), with what MIDI drops of any note.
                    const auto dropFrom = [&](const Note& note) {
                        const core::NoteEffects& e = note.effects;
                        drop(note.position.has_value() && !strung, "fret positions dropped");
                        drop(percussion && !e.hatPedal.isSet() &&
                                 drumKeyOf(note) != core::drumId(note),
                             "drum strokes written as the key they sound");
                        drop(!e.bend.isEmpty() && !strung, "bends dropped");
                        drop(!strung && (e.slideIn != core::SlideIn::None ||
                                         e.slideOut != core::SlideOut::None),
                             "slides dropped");
                        drop(e.legatoFromPrevious && !played, "hammer-ons and pull-offs dropped");
                        drop(e.legatoFromPrevious && played && !strung,
                             "hammer-ons and pull-offs struck again");
                        drop(e.vibrato != core::Vibrato::None && !strung, "vibrato dropped");
                        // A dead note plays before a harmonic before a palm mute: the others
                        // of a note that has several are not written.
                        const bool harmonic = e.harmonic.kind != core::HarmonicKind::None;
                        const auto written = [&](core::Technique technique) {
                            const core::Technique first = e.deadNote ? core::Technique::Dead
                                                          : harmonic ? core::Technique::Harmonic
                                                                     : core::Technique::PalmMute;
                            return played && first == technique &&
                                   carried[static_cast<std::size_t>(technique)];
                        };
                        drop(harmonic && !written(core::Technique::Harmonic), "harmonics dropped");
                        drop(e.palmMute && !written(core::Technique::PalmMute),
                             "palm mutes dropped");
                        drop(e.deadNote && !written(core::Technique::Dead), "dead notes dropped");
                        drop(e.ghost && !played, "ghost notes dropped");
                        drop(e.letRing && !played, "let ring dropped");
                        drop(e.staccato && !played, "staccato dropped");
                        drop(e.staccatissimo && !played, "staccatissimo dropped");
                        drop(e.tenuto && !played, "tenuto dropped");
                        drop(e.trill.isTrill() && !played, "trills dropped");
                        drop(e.ornament != core::Ornament::None && !played,
                             "mordents and turns dropped");
                        drop(e.accent != core::Accent::None && !played, "accents dropped");
                        drop(e.sticking != core::Sticking::None, "stickings dropped");
                    };
                    std::ranges::for_each(beat.notes, dropFrom);
                    for (const core::Grace& grace : beat.graces) {
                        std::ranges::for_each(grace.notes, dropFrom);
                    }
                }
            }
        }
    }
}

std::string_view kindName(core::InstrumentKind kind) {
    switch (kind) {
    case core::InstrumentKind::Fretted:
        return "fretted";
    case core::InstrumentKind::Percussion:
        return "percussion";
    case core::InstrumentKind::Keyboard:
        return "keyboard";
    case core::InstrumentKind::Pitched:
        return "pitched";
    }
    return "pitched";
}

// The lyrics of the track's first staff that sings, a Lyric meta event per
// syllable at its beat, with a hyphen after it when the word goes on, a space
// when it ends (ADR-0084) and a carriage return when its line does (ADR-0480). MIDI has one line of
// lyrics: each pass through a repeated measure sings the verse of that pass (the first verse on the
// first pass) when the measure has it, else the first verse.
std::vector<MidiEvent> lyricEvents(const Song& song, std::size_t t, const PlayedMeasures& played,
                                   const Timing& timing, Warnings& warnings) {
    const Track& track = song.track(t);
    const core::Staff* sung = nullptr;
    std::size_t sungStaff = 0;
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        if (core::verseCount(track.staff(s)) == 0) {
            continue;
        }
        if (sung == nullptr) {
            sung = &track.staff(s);
            sungStaff = s;
        } else {
            warnings.add(track.name(), "lyrics of a second staff dropped");
            break;
        }
    }
    if (sung == nullptr) {
        return {};
    }
    // The verses each measure sings anywhere, and those its passes sang.
    std::vector<std::uint32_t> verses(sung->measureCount());
    for (std::size_t m = 0; m < sung->measureCount(); ++m) {
        for (const core::Voice& voice : sung->measure(m).voices) {
            for (const Beat& beat : voice.beats) {
                if (!beat.lyrics) {
                    continue;
                }
                for (std::size_t v = 0; v < beat.lyrics->size() && v < core::kMaxVerses; ++v) {
                    if (!(*beat.lyrics)[v].text.empty()) {
                        verses[m] |= 1U << v;
                    }
                }
            }
        }
    }
    std::vector<std::uint32_t> sang(sung->measureCount());
    std::vector<std::size_t> passes(sung->measureCount());
    std::vector<MidiEvent> events;
    bool extenders = false;
    struct Placed {
        Fraction start{};
        std::size_t voice = 0;
        const core::Syllable* syllable = nullptr;
    };
    std::vector<Placed> placed;
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        const std::size_t m = played.order[k];
        const std::size_t pass = passes[m]++;
        const std::size_t verse =
            pass < core::kMaxVerses && (verses[m] >> pass & 1U) != 0 ? pass : 0;
        if ((verses[m] >> verse & 1U) == 0) {
            continue;
        }
        sang[m] |= 1U << verse;
        // The first syllable at each place, voices in order.
        placed.clear();
        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            const core::Voice& voice = sung->measure(m).voices[v];
            Fraction start;
            for (const Beat& beat : voice.beats) {
                if (beat.lyrics && verse < beat.lyrics->size() &&
                    !(*beat.lyrics)[verse].text.empty() &&
                    std::ranges::find(placed, start, &Placed::start) == placed.end()) {
                    placed.push_back(
                        {.start = start, .voice = v, .syllable = &(*beat.lyrics)[verse]});
                }
                start += beat.duration.length();
            }
        }
        std::ranges::sort(placed, {}, &Placed::start);
        for (const Placed& at : placed) {
            const core::Syllable& syllable = *at.syllable;
            extenders = extenders || syllable.extend;
            // Sung with the notes, as the triplet feel plays them.
            const SoundingNote sungWith{
                .track = t, .staff = sungStaff, .voice = static_cast<std::uint32_t>(at.voice)};
            events.push_back(meta(timing.ticks(played.at(song, k, at.start, sungWith)),
                                  detail::kMetaLyric,
                                  syllable.text + (syllable.lineEnd  ? '\r'
                                                   : syllable.hyphen ? '-'
                                                                     : ' ')));
        }
    }
    for (std::size_t m = 0; m < verses.size(); ++m) {
        if ((verses[m] & ~sang[m]) != 0) {
            warnings.add(track.name(), "verses no repeat sings dropped", m);
        }
    }
    if (extenders) {
        warnings.add(track.name(), "lyric extenders dropped");
    }
    return events;
}

struct NoteTicks {
    std::int64_t start = 0;
    std::int64_t end = 0;
};

NoteTicks noteTicksOf(const NoteOccurrence& occurrence, const core::NoteTiming& noteTiming,
                      const Song& song, const PlayedMeasures& played, const Timing& timing) {
    const NoteTimes times = noteTimesOf(occurrence, noteTiming, song, played);
    const std::int64_t start = timing.ticks(times.start);
    return {.start = start, .end = std::max(timing.ticks(times.end), start + 1)};
}

// A note's attack or release on one key.
struct NoteEdge {
    std::int64_t tick = 0;
    bool on = false;
    int key = 0;
    int velocity = 0;
    std::uint8_t technique = 0; // a core::Technique of an attack (ADR-0445)
    std::int64_t end = 0;       // where the note of an attack ends, 0 as it is played
    int hatPedal = -1;          // controller 4 at an attack, -1 to leave it; its value with no key
    std::uint8_t palm = 0;      // of a palm mute, in percent (ADR-0523)
};

// ---- Techniques as keyswitches or programs (ADR-0445) ---------------------------

// The General MIDI programs that stand for a technique on a track of
// `instrument`, -1 where there is none: a guitar's muted and harmonics
// programs, a bass's slap programs. Neither has a dead note or tapping.
constexpr int kMutedGuitar = 28;
constexpr int kGuitarHarmonics = 31;
constexpr int kSlapBass = 36;
constexpr int kPopBass = 37;

std::array<int, core::kTechniqueCount> techniquePrograms(const core::Instrument& instrument) {
    std::array<int, core::kTechniqueCount> programs;
    programs.fill(-1);
    const auto at = [&programs](core::Technique technique) -> int& {
        return programs[static_cast<std::size_t>(technique)];
    };
    if (instrument.kind == core::InstrumentKind::Percussion) {
        return programs;
    }
    if (instrument.midiProgram >= 24 && instrument.midiProgram <= 31) {
        at(core::Technique::PalmMute) = kMutedGuitar;
        at(core::Technique::Harmonic) = kGuitarHarmonics;
    } else if (instrument.midiProgram >= 32 && instrument.midiProgram <= 39) {
        at(core::Technique::Slap) = kSlapBass;
        at(core::Technique::Pop) = kPopBass;
    }
    return programs;
}

// What a track's notes with a technique need before their attack: the keyswitch
// or controller of the library it plays through (`table`), or, without one, the
// General MIDI program of the technique, taken back to the one in force
// (`programs`, `base`). A note with a technique the track cannot write is
// played plain.
//
// A keyswitch is a short note on the note's channel, right before it, written
// when the note's technique differs from the last one written, on the
// note's channel or on any (a sampler that reads every channel as one keeps a
// single keyswitch). A controller is set to 127 for the technique's notes and
// back to 0 for the others. A program change lasts until the next, so the notes
// that ring through one keep the sound they were struck with only in players
// that choose a sound when a note starts (General MIDI's do); a track on one
// channel changes it between the attacks of a chord as the notes come, never
// reordering them. Nothing is written for a track whose notes have none.
//
// How much of the palm is on a string (ADR-0523) is the value of the library's own
// controller for a palm mute. With no such controller it is that of 21 besides, for
// a track with one that presses less than all of it (`palms`).
class Articulator {
public:
    // A program in force from a tick on: the instrument's, then the song's sound changes.
    struct Base {
        std::int64_t tick = 0;
        int program = 0;
    };

    Articulator(const core::TrackTechniques* table, std::array<int, core::kTechniqueCount> programs,
                std::vector<Base> base, std::size_t channels, std::int64_t length, bool palms)
        : table_(table), programs_(programs), base_(std::move(base)), length_(length) {
        level_.assign(channels, std::array<std::uint8_t, core::kMidiValues>{});
        palms_ = palms && (table == nullptr || table->of(core::Technique::PalmMute).cc < 0);
        if (table_ != nullptr) {
            const int plain = table_->of(core::Technique::Plain).keyswitch;
            channelKey_.assign(channels, plain);
            allKey_ = plain;
            for (std::size_t i = 1; i < core::kTechniqueCount; ++i) {
                const int cc = table_->controls[i].cc;
                if (cc >= 0 && table_->carries(static_cast<core::Technique>(i)) &&
                    !std::ranges::contains(controllers_, cc)) {
                    controllers_.push_back(cc);
                }
            }
        } else {
            current_.assign(channels, -1);
        }
    }

    // Ends the keyswitches whose note is due by `tick`.
    void release(MidiTrack& out, std::int64_t tick) {
        for (; head_ < pressed_.size() && pressed_[head_].off <= tick; ++head_) {
            const Pressed& key = pressed_[head_];
            if (key.key >= 0) {
                out.events.push_back(channel(key.off, detail::kNoteOff, key.channel, key.key, 64));
                out.end = std::max(out.end, key.off);
            }
        }
    }

    // Writes what a note of `technique` struck at `tick` on `channelNumber`, the
    // `index`-th channel of its track, needs.
    void before(MidiTrack& out, std::int64_t tick, int channelNumber, std::size_t index,
                std::uint8_t technique, std::uint8_t palm) {
        const int pressed =
            static_cast<core::Technique>(technique) == core::Technique::PalmMute
                ? (palm == 0 ? core::PalmMute(true) : core::PalmMute::of(palm)).controller()
                : 0;
        if (palms_) {
            control(out, tick, channelNumber, index, detail::kPalmController, pressed);
        }
        if (table_ != nullptr) {
            keyed(out, tick, channelNumber, index, static_cast<core::Technique>(technique),
                  pressed);
        } else {
            programmed(out, tick, channelNumber, index, static_cast<core::Technique>(technique));
        }
    }

private:
    struct Pressed {
        std::int64_t off = 0;
        int key = 0; // -1 once ended early
        int channel = 0;
    };

    void keyed(MidiTrack& out, std::int64_t tick, int channelNumber, std::size_t index,
               core::Technique technique, int pressed) {
        if (!table_->carries(technique)) {
            technique = core::Technique::Plain;
        }
        const core::TechniqueControl& control = table_->of(technique);
        const int key = control.keyswitch;
        if (key >= 0 && (channelKey_[index] != key || allKey_ != key)) {
            // The key may still be held from a technique just before.
            for (std::size_t i = head_; i < pressed_.size(); ++i) {
                if (pressed_[i].key == key) {
                    out.events.push_back(
                        channel(tick, detail::kNoteOff, pressed_[i].channel, key, 64));
                    pressed_[i].key = -1;
                }
            }
            out.events.push_back(
                channel(tick, detail::kNoteOn, channelNumber, key, kSwitchVelocity));
            pressed_.push_back({.off = tick + length_, .key = key, .channel = channelNumber});
            channelKey_[index] = key;
            allKey_ = key;
        }
        for (const int cc : controllers_) {
            this->control(out, tick, channelNumber, index, cc,
                          technique == core::Technique::Plain || control.cc != cc ? 0
                          : technique == core::Technique::PalmMute                ? pressed
                                                                                  : core::kMidiMax);
        }
    }

    // Puts controller `cc` at `wanted` on the channel, unless it is there.
    void control(MidiTrack& out, std::int64_t tick, int channelNumber, std::size_t index, int cc,
                 int wanted) {
        std::uint8_t& level = level_[index][static_cast<std::size_t>(cc)];
        if (level != wanted) {
            out.events.push_back(channel(tick, detail::kController, channelNumber, cc, wanted));
            level = static_cast<std::uint8_t>(wanted);
        }
    }

    void programmed(MidiTrack& out, std::int64_t tick, int channelNumber, std::size_t index,
                    core::Technique technique) {
        // A sound change of the song sets the program of every channel.
        for (; next_ < base_.size() && base_[next_].tick <= tick; ++next_) {
            baseNow_ = base_[next_].program;
            std::ranges::fill(current_, baseNow_);
        }
        const int own = programs_[static_cast<std::size_t>(technique)];
        const int wanted = own >= 0 ? own : baseNow_;
        if (current_[index] != wanted) {
            out.events.push_back(channel(tick, detail::kProgramChange, channelNumber, wanted));
            current_[index] = wanted;
        }
    }

    static constexpr int kSwitchVelocity = 100;

    const core::TrackTechniques* table_;
    std::array<int, core::kTechniqueCount> programs_;
    std::vector<Base> base_;
    std::int64_t length_;
    bool palms_ = false; // whether controller 21 says how much of the palm is on
    // Keyswitches: the last one written on each channel and on any, those still
    // held, and the controllers the table uses with their value on each channel.
    std::vector<int> channelKey_;
    int allKey_ = -1;
    std::vector<Pressed> pressed_;
    std::size_t head_ = 0;
    std::vector<int> controllers_;
    std::vector<std::array<std::uint8_t, core::kMidiValues>> level_;
    // Programs: the one on each channel, the one in force and how far `base_` has been read.
    std::vector<int> current_;
    std::size_t next_ = 0;
    int baseNow_ = 0;
};

// The note events of one track from its edges. A note struck again while the
// same key still sounds on the channel is retriggered; the key is released when
// the last of its notes ends. Notes struck at once that end at once, a unison on
// two strings, are not: each has its attack and its release. (Of two that end
// apart, the first release would silence both in most players: the longest is
// struck last, and lasts.) With
// `mergeAtOnce`, a key struck again at the very tick it was struck is not struck
// twice, as playback does (ADR-0440). With an `articulator`, a note's technique
// is written before its attack (ADR-0445).
void emitEdges(MidiTrack& track, int channelNumber, std::vector<NoteEdge>& edges,
               std::int64_t maxEndTick, bool mergeAtOnce, Articulator* articulator = nullptr) {
    std::ranges::stable_sort(edges, [](const NoteEdge& a, const NoteEdge& b) {
        return std::tie(a.tick, a.on, a.key, a.end) < std::tie(b.tick, b.on, b.key, b.end);
    });
    std::array<int, core::kMidiValues> sounding{};
    std::array<std::int64_t, core::kMidiValues> struckAt{};
    std::array<std::int64_t, core::kMidiValues> endsAt{};
    std::array<int, core::kMidiValues> attacks{}; // without their release yet
    int hatPedal = -1;
    const auto release = [&](std::int64_t tick, int key) {
        for (int& left = attacks[static_cast<std::size_t>(key)]; left > 0; --left) {
            track.events.push_back(channel(tick, detail::kNoteOff, channelNumber, key, 64));
        }
    };
    const auto movePedal = [&](std::int64_t tick, int pedal) {
        if (pedal >= 0 && pedal != hatPedal) {
            hatPedal = pedal;
            track.events.push_back(channel(tick, detail::kController, channelNumber, 4, pedal));
        }
    };
    for (const NoteEdge& edge : edges) {
        if (articulator != nullptr) {
            articulator->release(track, edge.tick);
        }
        if (edge.key < 0) {
            movePedal(edge.tick, edge.hatPedal);
            continue;
        }
        const auto key = static_cast<std::size_t>(edge.key);
        int& count = sounding[key];
        if (edge.on) {
            const bool atOnce = count > 0 && struckAt[key] == edge.tick;
            if (atOnce && mergeAtOnce) {
                ++count;
                continue;
            }
            if (articulator != nullptr) {
                articulator->before(track, edge.tick, channelNumber, 0, edge.technique, edge.palm);
            }
            if (!atOnce || endsAt[key] != edge.end) {
                release(edge.tick, edge.key);
            }
            movePedal(edge.tick, edge.hatPedal);
            track.events.push_back(channel(edge.tick, detail::kNoteOn, channelNumber, edge.key,
                                           core::clampVelocity(edge.velocity)));
            struckAt[key] = edge.tick;
            endsAt[key] = edge.end;
            ++attacks[key];
            ++count;
        } else if (--count == 0) {
            release(edge.tick, edge.key);
        }
    }
    if (articulator != nullptr) {
        articulator->release(track, std::numeric_limits<std::int64_t>::max());
    }
    track.end = std::max(track.end, maxEndTick);
}

// The pedal of a hi-hat that moves while it rings (ADR-0511), a value at a time,
// evenly over its note. Before its release, so that its note ends there.
void addPedalMove(std::vector<NoteEdge>& edges, std::int64_t start, std::int64_t end, int from,
                  int to) {
    const std::int64_t steps =
        from < 0 || to < 0 ? 0 : std::min<std::int64_t>(std::abs(to - from), end - start);
    for (std::int64_t s = 1; s <= steps; ++s) {
        edges.push_back({.tick = start + ((end - start) * s / steps),
                         .on = false,
                         .key = -1,
                         .hatPedal = from + static_cast<int>((to - from) * s / steps)});
    }
}

// Note events of one track, as written. With `hatPedal` every hi-hat is
// written with controller 4: beside one that says its pedal (ADR-0508), a plain
// one would keep that value.
void addNotes(MidiTrack& track, int channelNumber, const Song& song,
              const std::vector<NoteOccurrence>& notes, const PlayedMeasures& played,
              const Timing& timing, bool hatPedal) {
    std::vector<NoteEdge> edges;
    edges.reserve(notes.size() * 2);
    std::int64_t maxEndTick = 0;
    for (const NoteOccurrence& occurrence : notes) {
        const SoundingNote* note = occurrence.note;
        const core::Note& modelNote = occurrence.written();
        const NoteTicks span =
            noteTicksOf(occurrence, modelNote.effects.timing, song, played, timing);
        maxEndTick = std::max(maxEndTick, span.end);
        const int velocity = core::applyNoteVelocity(note->velocity, modelNote.effects.velocity);
        const int key =
            channelNumber == detail::kPercussionChannel ? drumKeyOf(modelNote) : note->key;
        edges.push_back({span.start, true, key, velocity, 0, span.end,
                         hatPedal ? core::hatPedalOf(modelNote) : -1});
        edges.push_back({span.end, false, key, 0});
        if (hatPedal && modelNote.effects.hatPedal.moves() && core::hatPedalOf(modelNote) >= 0) {
            addPedalMove(edges, span.start, span.end, modelNote.effects.hatPedal.value,
                         modelNote.effects.hatPedal.to);
        }
    }
    emitEdges(track, channelNumber, edges, maxEndTick, false);
}

// Where the played times, in seconds, fall in the file (ADR-0440): in the
// measure played then, by the song's own tempo, which the conductor track
// writes as tempo events. The notes' musical places are exact; a gradual tempo
// change is written in steps (kRampStep), so its seconds in a player may differ
// a little from playback's.
class PlayedClock {
public:
    PlayedClock(const Song& song, const PlayedMeasures& played, const Timing& timing)
        : tempo_(song), order_(played.order) {
        starts_.reserve(order_.size());
        startTicks_.reserve(order_.size());
        tempo_.forEachPlayedMeasure(
            song, order_, [&](std::size_t, double start, double) { starts_.push_back(start); });
        for (std::size_t k = 0; k < order_.size(); ++k) {
            startTicks_.push_back(timing.ticks(played.start[k]));
        }
        ticksPerWhole_ = 4.0 * timing.division;
    }

    // The written measure played at `seconds`.
    [[nodiscard]] std::size_t measureAt(double seconds) const noexcept {
        return order_.empty() ? 0 : order_[playedAt(seconds)];
    }

    [[nodiscard]] std::int64_t tickAt(double seconds) const noexcept {
        if (starts_.empty()) {
            return 0;
        }
        const std::size_t k = playedAt(seconds);
        const double wholes = tempo_.wholesInto(order_[k], seconds - starts_[k]);
        return std::max<std::int64_t>(0, startTicks_[k] +
                                             std::llround(std::max(0.0, wholes) * ticksPerWhole_));
    }

private:
    // The played measure `seconds` falls in: the last that starts by then.
    [[nodiscard]] std::size_t playedAt(double seconds) const noexcept {
        const auto after = std::ranges::upper_bound(starts_, seconds);
        return static_cast<std::size_t>(
            after == starts_.begin() ? 0 : std::distance(starts_.begin(), after) - 1);
    }

    core::TempoMap tempo_;
    const std::vector<std::size_t>& order_;
    std::vector<double> starts_;
    std::vector<std::int64_t> startTicks_;
    double ticksPerWhole_ = 0.0;
};

// Note events of one track as it sounds: `notes` are indices into `performance`.
void addPlayedNotes(MidiTrack& track, int channelNumber,
                    std::span<const core::PerformedNote> performance,
                    std::span<const std::uint32_t> notes, const PlayedClock& placed,
                    Articulator* articulator, bool hatPedal) {
    std::vector<NoteEdge> edges;
    edges.reserve(notes.size() * 2);
    std::int64_t maxEndTick = 0;
    for (const std::uint32_t index : notes) {
        const core::PerformedNote& note = performance[index];
        const std::int64_t start = placed.tickAt(note.start);
        const std::int64_t end = std::max(placed.tickAt(note.end), start + 1);
        maxEndTick = std::max(maxEndTick, end);
        const int pedal = !hatPedal                     ? -1
                          : note.hatPedal() >= 0        ? note.hatPedal()
                          : core::drumOnPedal(note.key) ? core::hatPedalOf(int{note.key})
                                                        : -1;
        edges.push_back({start, true, note.key, note.velocity,
                         static_cast<std::uint8_t>(note.touch()), 0, pedal,
                         static_cast<std::uint8_t>(note.palm)});
        edges.push_back({end, false, note.key, 0});
        if (hatPedal) {
            addPedalMove(edges, start, end, note.hatPedal(), note.hatPedalTo());
        }
    }
    emitEdges(track, channelNumber, edges, maxEndTick, true, articulator);
}

// The sustain pedal of track t as controller 64 (ADR-0092): 127 where it goes
// down, 0 where it comes up; a change lifts it and presses it again at once.
// A pedalling goes on into the next played measure only where that is the
// next written one.
void addPedal(MidiTrack& track, int channelNumber, const Song& song, std::size_t t,
              const PlayedMeasures& played, const Timing& timing) {
    struct Pedalling {
        Fraction start;
        Fraction end;
    };
    std::vector<std::vector<std::size_t>> sources;
    for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
        sources.push_back(core::repeatSources(song, song.track(t).staff(s)));
    }
    std::vector<Pedalling> spans;
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        const std::size_t m = played.order[k];
        const bool follows = k > 0 && played.order[k - 1] + 1 == m;
        for (const core::PedalSpan& span : song.pedalSpans(t, m, sources)) {
            const Pedalling pedalling{.start = played.at(song, k, span.start),
                                      .end = played.at(song, k, span.end)};
            if (!span.change && !spans.empty() && spans.back().end == pedalling.start &&
                (follows || !span.start.isZero())) {
                spans.back().end = pedalling.end;
            } else {
                spans.push_back(pedalling);
            }
        }
    }
    constexpr int kSustain = 64;
    for (const Pedalling& span : spans) {
        track.events.push_back(channel(timing.ticks(span.start), detail::kController, channelNumber,
                                       kSustain, core::kMidiMax));
        track.events.push_back(
            channel(timing.ticks(span.end), detail::kController, channelNumber, kSustain, 0));
    }
}

// A volume, pan or reverb send as the value of its controller: volume and send
// from 0 to 127, pan with 64 the centre, 1 hard left and 127 hard right
// (ADR-0020).
int controllerOf(core::MixParameter parameter, double value) {
    const double raw = parameter == core::MixParameter::Pan ? 64.0 + (value * 63.0) : value * 127.0;
    return core::clampMidi(static_cast<int>(std::lround(raw)));
}

// A track's reverb send as controller 91, from 0 to 127; 0 when it sends
// nothing (the controller is then left out, as a default volume is).
int reverbSendOf(const Track& track) {
    return core::clampMidi(static_cast<int>(std::lround(track.sends().reverb * 127.0)));
}

// The mix changes of track t as channel volume (7), pan (10) and reverb send
// (91), every time their measure is played (ADR-0191, ADR-0456). A gradual
// change steps the controller on by one value at a time, evenly, until the
// next change of the same parameter sets the value it moves to.
void addMixChanges(MidiTrack& track, int channelNumber, const Song& song, std::size_t t,
                   const PlayedMeasures& played, const Timing& timing) {
    struct Point {
        Fraction at;
        double value = 0.0;
        bool gradual = false;
    };
    for (const core::MixParameter parameter :
         {core::MixParameter::Volume, core::MixParameter::Pan, core::MixParameter::ReverbSend}) {
        if (!core::hasChanges(song.track(t), parameter)) {
            continue;
        }
        const int number = parameter == core::MixParameter::Volume
                               ? 7
                               : (parameter == core::MixParameter::Pan ? 10 : 91);
        std::vector<Point> points;
        core::forEachPlayed(song.track(t), played.order,
                            [&](std::size_t k, const core::MixChange& change) {
                                if (change.parameter == parameter) {
                                    points.push_back({.at = played.at(song, k, change.offset),
                                                      .value = change.value,
                                                      .gradual = change.gradual});
                                }
                            });
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Point& point = points[i];
            const int from = controllerOf(parameter, point.value);
            track.events.push_back(
                channel(timing.ticks(point.at), detail::kController, channelNumber, number, from));
            if (!point.gradual || i + 1 == points.size()) {
                continue;
            }
            const Point& next = points[i + 1];
            const int steps = std::abs(controllerOf(parameter, next.value) - from);
            const int direction = controllerOf(parameter, next.value) > from ? 1 : -1;
            for (int step = 1; step < steps; ++step) {
                const Fraction at = point.at + ((next.at - point.at) * Fraction(step, steps));
                track.events.push_back(channel(timing.ticks(at), detail::kController, channelNumber,
                                               number, from + (direction * step)));
            }
        }
    }
}

// Channel 10 has one kit, volume, pan and reverb send, the last set of each:
// whether the drum tracks, which all play on it (ADR-0009), want others.
bool drumTracksClash(const Song& song) {
    const auto setup = [](const Track& track) {
        return std::array{core::clampMidi(track.instrument().midiProgram),
                          controllerOf(core::MixParameter::Volume, track.mix().volume),
                          controllerOf(core::MixParameter::Pan, track.mix().pan),
                          reverbSendOf(track)};
    };
    const Track* first = nullptr;
    std::size_t drums = 0;
    bool differ = false;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        if (track.instrument().kind != core::InstrumentKind::Percussion) {
            continue;
        }
        ++drums;
        if (first == nullptr) {
            first = &track;
        }
        using enum core::MixParameter;
        differ =
            differ || setup(track) != setup(*first) ||
            std::ranges::any_of(std::array{Volume, Pan, Program, ReverbSend},
                                [&track, first](core::MixParameter parameter) {
                                    return !std::ranges::equal(core::changesOf(track, parameter),
                                                               core::changesOf(*first, parameter));
                                });
    }
    return drums > 1 && differ;
}

// Track t's sound changes as program changes, every time their measure is
// played (ADR-0208), in order of time.
void addProgramChanges(MidiTrack& track, int channelNumber, const Song& song, std::size_t t,
                       const PlayedMeasures& played, const Timing& timing) {
    if (!core::hasChanges(song.track(t), core::MixParameter::Program)) {
        return;
    }
    core::forEachPlayed(
        song.track(t), played.order, [&](std::size_t k, const core::MixChange& change) {
            if (change.parameter == core::MixParameter::Program) {
                track.events.push_back(channel(timing.ticks(played.at(song, k, change.offset)),
                                               detail::kProgramChange, channelNumber,
                                               static_cast<int>(change.value)));
            }
        });
}

// The program in force on track t from each tick on: the instrument's, then its
// sound changes (ADR-0208) every time their measure is played.
std::vector<Articulator::Base> programTimeline(const Song& song, std::size_t t, int program,
                                               const PlayedMeasures& played, const Timing& timing) {
    std::vector<Articulator::Base> base{{.tick = 0, .program = program}};
    if (core::hasChanges(song.track(t), core::MixParameter::Program)) {
        core::forEachPlayed(
            song.track(t), played.order, [&](std::size_t k, const core::MixChange& change) {
                if (change.parameter == core::MixParameter::Program) {
                    base.push_back({.tick = timing.ticks(played.at(song, k, change.offset)),
                                    .program = static_cast<int>(change.value)});
                }
            });
        std::ranges::stable_sort(base, {}, &Articulator::Base::tick);
    }
    return base;
}

// ---- A channel a string (ADR-0258) --------------------------------------------

// The pitch bend range set on each string's channel (RPN 0), in semitones
// either way: the most General MIDI players take, and two octaves, as far as
// a whammy-bar dive goes.
constexpr int kBendRange = 24;

// How many strings a track is written on, a channel each: those of its
// fretted staff's tunings, the most of any; 0 for a track of other staves.
int stringsOf(const Track& track) {
    if (track.instrument().kind == core::InstrumentKind::Percussion || track.staffCount() != 1 ||
        !track.staff(0).isFretted()) {
        return 0;
    }
    const core::Staff& staff = track.staff(0);
    int strings = staff.tuning()->stringCount();
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        if (const auto& tuning = staff.measure(m).tuning) {
            strings = std::max(strings, tuning->stringCount());
        }
    }
    return strings;
}

// The tuning in force at each written measure of a fretted staff.
std::vector<const core::Tuning*> tuningsByMeasure(const core::Staff& staff) {
    std::vector<const core::Tuning*> tunings(staff.measureCount());
    const core::Tuning* tuning = &*staff.tuning();
    for (std::size_t m = 0; m < tunings.size(); ++m) {
        if (const auto& change = staff.measure(m).tuning) {
            tuning = &*change;
        }
        tunings[m] = tuning;
    }
    return tunings;
}

// The text event that names a track's tuning (ADR-0257).
std::string tuningText(const core::Tuning& tuning, int capo) {
    std::string text = "tuning: " + tuning.toString();
    if (capo > 0) {
        text += std::format(", capo {}", capo);
    }
    return text;
}

// Microseconds per quarter note from each tick on, as the conductor track
// sets them: what turns a note's ticks into seconds.
struct TempoMap {
    std::vector<TempoAt> tempos; // by tick
    int division = kBaseDivision;

    [[nodiscard]] double secondsPerTick(std::int64_t tick) const {
        long long micros = detail::microsecondsFromBpm(120.0); // the MIDI default
        const auto after = std::ranges::upper_bound(tempos, tick, {}, &TempoAt::tick);
        if (after != tempos.begin()) {
            micros = std::prev(after)->micros;
        }
        return static_cast<double>(micros) / 1e6 / division;
    }
};

TempoMap tempoMapOf(const MidiTrack& conductor, int division) {
    TempoMap map{.tempos = {}, .division = division};
    for (const MidiEvent& event : conductor.events) {
        if (event.status == detail::kMetaEvent && event.type == detail::kMetaTempo &&
            event.payload.size() >= 3) {
            const auto byte = [&event](std::size_t i) {
                return static_cast<long long>(static_cast<std::uint8_t>(event.payload[i]));
            };
            map.tempos.push_back({event.tick, (byte(0) << 16) | (byte(1) << 8) | byte(2)});
        }
    }
    std::ranges::stable_sort(map.tempos, {}, &TempoAt::tick);
    return map;
}

// The 14-bit pitch bend that bends `cents`, as a value from -8192 to 8191;
// `beyond` tells of a bend past the range, cut at its end.
int bendValue(double cents, bool& beyond) {
    const double value = std::round(cents * 8192.0 / (kBendRange * 100.0));
    beyond = beyond || value < -8192.0 || value > 8191.0;
    return static_cast<int>(std::clamp(value, -8192.0, 8191.0));
}

// The text events that name a fretted staff's tuning and capo, written a
// channel a string: where the song starts, and where the tuning in force
// changes along the measures as played (ADR-0257).
std::vector<MidiEvent> tuningEvents(const core::Staff& staff, const PlayedMeasures& played,
                                    const Timing& timing) {
    const std::vector<const core::Tuning*> tuningAt = tuningsByMeasure(staff);
    std::vector<MidiEvent> events;
    const core::Tuning* inForce = nullptr;
    for (std::size_t k = 0; k < played.order.size(); ++k) {
        const core::Tuning* here = tuningAt[played.order[k]];
        if (inForce == nullptr || *here != *inForce) {
            events.push_back(meta(timing.ticks(played.start[k]), detail::kMetaText,
                                  tuningText(*here, staff.capo())));
            inForce = here;
        }
    }
    if (events.empty()) { // a song without measures
        events.push_back(meta(0, detail::kMetaText, tuningText(*staff.tuning(), staff.capo())));
    }
    return events;
}

// The channel messages that set each string's channel up: the track's
// program, volume and pan, and the pitch bend range (RPN 0, then closed).
void addStringSetup(MidiTrack& out, std::span<const int> channels, const Track& track,
                    std::span<const int> ranges = {}) {
    const int program = core::clampMidi(track.instrument().midiProgram);
    const core::TrackMix& mix = track.mix();
    for (std::size_t s = 0; s < channels.size(); ++s) {
        const int c = channels[s];
        // The range each string's bends need (the export as it sounds), or the
        // widest for all (ADR-0258); a string that never bends keeps the default.
        const int range = ranges.empty() ? kBendRange : ranges[s];
        out.events.push_back(channel(0, detail::kProgramChange, c, program));
        if (mix.volume != core::TrackMix::kDefaultVolume) {
            out.events.push_back(channel(0, detail::kController, c, 7,
                                         controllerOf(core::MixParameter::Volume, mix.volume)));
        }
        if (mix.pan != 0.0) {
            out.events.push_back(channel(0, detail::kController, c, 10,
                                         controllerOf(core::MixParameter::Pan, mix.pan)));
        }
        if (const int reverb = reverbSendOf(track); reverb > 0) {
            out.events.push_back(channel(0, detail::kController, c, 91, reverb));
        }
        if (range == 0) {
            continue;
        }
        for (const auto& [number, value] :
             {std::pair{101, 0}, std::pair{100, 0}, std::pair{6, range}, std::pair{38, 0},
              std::pair{101, 127}, std::pair{100, 127}}) {
            out.events.push_back(channel(0, detail::kController, c, number, value));
        }
    }
}

// A string's note-on, note-off or pitch bend, all of a track's strings sorted
// once together: small enough to sort, where the events they become are not.
struct StringEdge {
    std::int64_t tick;
    std::int32_t value; // a note-on's velocity, a bend's value
    std::int8_t key;
    std::int8_t order; // at one tick: note-offs, then bends, then note-ons
    std::uint8_t string;
    std::uint8_t technique = 0; // a core::Technique of a note-on (ADR-0445)
    std::uint8_t palm = 0;      // of a palm mute, in percent (ADR-0523)
};
constexpr std::int8_t kStringOff = 0;
constexpr std::int8_t kStringBend = 1;
constexpr std::int8_t kStringOn = 2;

// The track's events from its strings' edges: a key struck again while it
// sounds on its string is retriggered, as on any channel, and released when the
// last of its notes ends. `rawOf` gives a bend edge's 14-bit value, from 0 to
// 16383; with `skipSame` a bend that leaves the channel's as it is is not written.
template <typename RawBend>
void emitStringEdges(MidiTrack& out, std::span<const int> channels, std::vector<StringEdge>& edges,
                     RawBend rawOf, bool skipSame, Articulator* articulator = nullptr) {
    std::ranges::stable_sort(edges, [](const StringEdge& a, const StringEdge& b) {
        return a.tick < b.tick || (a.tick == b.tick && a.order < b.order);
    });
    out.events.reserve(out.events.size() + edges.size());
    // Per string: how many notes sound on each key, and the bend last written.
    struct Strung {
        std::array<int, core::kMidiValues> sounding{};
        int bent = 8192;
    };
    std::vector<Strung> strung(channels.size());
    for (const StringEdge& edge : edges) {
        const int c = channels[edge.string];
        if (articulator != nullptr) {
            articulator->release(out, edge.tick);
        }
        if (edge.order == kStringBend) {
            const int raw = rawOf(edge);
            if (skipSame) {
                if (raw == strung[edge.string].bent) {
                    continue;
                }
                strung[edge.string].bent = raw;
            }
            out.events.push_back(channel(edge.tick, detail::kPitchBend, c, raw & 0x7F, raw >> 7));
            continue;
        }
        int& count = strung[edge.string].sounding[static_cast<std::size_t>(edge.key)];
        if (edge.order == kStringOn) {
            if (articulator != nullptr) {
                articulator->before(out, edge.tick, c, edge.string, edge.technique, edge.palm);
            }
            if (count > 0) {
                out.events.push_back(channel(edge.tick, detail::kNoteOff, c, edge.key, 64));
            }
            out.events.push_back(
                channel(edge.tick, detail::kNoteOn, c, edge.key, core::clampVelocity(edge.value)));
            ++count;
        } else if (--count == 0) {
            out.events.push_back(channel(edge.tick, detail::kNoteOff, c, edge.key, 64));
        }
    }
    if (articulator != nullptr) {
        articulator->release(out, std::numeric_limits<std::int64_t>::max());
    }
}

// The notes of a track written a channel a string (ADR-0258): each on the
// channel of its string, string 1 on channels[0], and the line its pitch
// follows (core::pitchLine, as playback sounds it) as that channel's pitch
// bend, set before the note strikes and stepped along while it sounds. A note
// without a string takes the one tablature shows it on: the lowest fret on a
// string no note starting with it is on (ADR-0150). A key struck again while
// it sounds on its string is retriggered, as on any channel.
void addStringNotes(MidiTrack& out, std::span<const int> channels, const Song& song, std::size_t t,
                    const std::vector<NoteOccurrence>& notes, const PlayedMeasures& played,
                    const Timing& timing, const TempoMap& tempos, Warnings& warnings) {
    const core::Staff& staff = song.track(t).staff(0);
    const std::vector<const core::Tuning*> tuningAt = tuningsByMeasure(staff);
    // The string of each note, 1 to channels.size().
    std::vector<int> stringOf(notes.size());
    bool hasPlayedTiming = false;
    const auto writtenOnset = [&](const NoteOccurrence& occurrence) {
        const SoundingNote& note = *occurrence.note;
        return played.straight
                   ? note.start
                   : note.start + (played.start[occurrence.pass] - played.written[note.measure]);
    };
    for (std::size_t first = 0; first < notes.size();) {
        const Fraction onset = writtenOnset(notes[first]);
        std::size_t last = first;
        while (last < notes.size() && writtenOnset(notes[last]) == onset) {
            ++last;
        }
        std::array<bool, core::Tuning::kMaxStrings + 1> taken{};
        for (std::size_t i = first; i < last; ++i) {
            const Note& model = notes[i].written();
            hasPlayedTiming = hasPlayedTiming || model.effects.timing.isCustom();
            if (const auto& position = model.position) {
                stringOf[i] = position->string;
                taken[static_cast<std::size_t>(position->string)] = true;
            }
        }
        for (std::size_t i = first; i < last; ++i) {
            if (stringOf[i] != 0) {
                continue;
            }
            const Note& note = notes[i].written();
            std::optional<core::FretPosition> best;
            for (const core::FretPosition& place :
                 tuningAt[notes[i].note->measure]->positionsFor(note.pitch, staff.capo())) {
                if (!taken[static_cast<std::size_t>(place.string)] &&
                    (!best || place.fret < best->fret)) {
                    best = place;
                }
            }
            stringOf[i] = best ? best->string : 1; // no free string plays it: the first
            taken[static_cast<std::size_t>(stringOf[i])] = true;
        }
        first = last;
    }

    // Each string's notes, in order.
    std::vector<std::vector<std::size_t>> onString(channels.size());
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const auto s =
            static_cast<std::size_t>(std::clamp(stringOf[i], 1, static_cast<int>(channels.size())));
        onString[s - 1].push_back(i);
    }

    // Every string's note-ons, note-offs and bends.
    constexpr std::int8_t kOff = kStringOff;
    constexpr std::int8_t kBend = kStringBend;
    constexpr std::int8_t kOn = kStringOn;
    const std::int64_t step = std::max(1, timing.division / 32); // a 128th note
    bool beyond = false;
    std::vector<double> times;
    std::vector<core::PitchPoint> line;
    std::vector<StringEdge> edges;
    edges.reserve(2 * notes.size());
    std::int64_t maxEndTick = 0;
    std::vector<NoteTicks> playedTicks;
    for (std::size_t s = 0; s < channels.size(); ++s) {
        const auto string = static_cast<std::uint8_t>(s);
        int bend = 0; // the channel's pitch bend now
        auto& mine = onString[s];
        // Bend is shared by the channel, so notes that move must visit it in
        // played order, including when deciding which pitch the next slide targets.
        const auto hasTiming = [&](std::size_t index) {
            return notes[index].written().effects.timing.isCustom();
        };
        const bool custom = hasPlayedTiming && std::ranges::any_of(mine, hasTiming);
        if (custom) {
            playedTicks.resize(notes.size());
            for (const std::size_t index : mine) {
                const auto& noteTiming = notes[index].written().effects.timing;
                playedTicks[index] = noteTicksOf(notes[index], noteTiming, song, played, timing);
            }
            const auto onset = [&](std::size_t index) {
                return playedTicks[index].start;
            };
            if (!std::ranges::is_sorted(mine, {}, onset)) {
                std::ranges::stable_sort(mine, {}, onset);
            }
        }
        for (std::size_t j = 0; j < mine.size(); ++j) {
            const std::size_t index = mine[j];
            const SoundingNote& note = *notes[index].note;
            const core::NoteEffects& effects = notes[index].written().effects;
            const auto [start, end] =
                custom ? playedTicks[index]
                       : noteTicksOf(notes[index], effects.timing, song, played, timing);
            maxEndTick = std::max(maxEndTick, end);
            const bool hasNext = j + 1 < mine.size();
            const int next = hasNext ? notes[mine[j + 1]].note->key : -1;
            // A shared bend belongs to the newest note when moved notes overlap.
            const std::int64_t bendEnd =
                custom && hasNext ? std::min(end, playedTicks[mine[j + 1]].start) : end;
            const double perTick = tempos.secondsPerTick(start);
            // A grace note has none of its beat's whammy bar (ADR-0079), as in playback.
            static const core::BeatEffects kGraceBeat{};
            const core::BeatEffects& beat =
                note.grace == 0 ? notes[index].beat->effects : kGraceBeat;
            core::pitchLine(
                effects, beat.whammyBar, beat.barVibrato, staff.isFretted(),
                static_cast<double>(end - start) * perTick,
                core::slideOutCents(core::endMarksOf(song, note).slideOut, note.key, next), times,
                line);
            const int opening = line.empty() ? 0 : bendValue(line.front().cents, beyond);
            const auto key = static_cast<std::int8_t>(note.key);
            if (opening != bend) {
                edges.push_back({start, opening, 0, kBend, string});
                bend = opening;
            }
            edges.push_back({start, core::applyNoteVelocity(note.velocity, effects.velocity), key,
                             kOn, string});
            edges.push_back({end, 0, key, kOff, string});
            // The line, straight between its points, a step at a time while
            // the note sounds.
            const auto tickOf = [&](double seconds) -> std::int64_t {
                return start + static_cast<std::int64_t>(std::llround(seconds / perTick));
            };
            for (std::size_t p = 1; p < line.size(); ++p) {
                const core::PitchPoint& a = line[p - 1];
                const core::PitchPoint& b = line[p];
                const std::int64_t from = tickOf(a.time);
                const std::int64_t to = std::min(tickOf(b.time), bendEnd - 1);
                for (std::int64_t tick = from + step;; tick += step) {
                    const std::int64_t at = std::min(tick, to);
                    if (at <= from) {
                        break;
                    }
                    const double seconds = static_cast<double>(at - start) * perTick;
                    const double cents =
                        a.cents + ((b.cents - a.cents) *
                                   std::clamp((seconds - a.time) / (b.time - a.time), 0.0, 1.0));
                    const int value = bendValue(cents, beyond);
                    if (value != bend) {
                        edges.push_back({at, value, 0, kBend, string});
                        bend = value;
                    }
                    if (at == to) {
                        break;
                    }
                }
            }
        }
    }
    emitStringEdges(
        out, channels, edges, [](const StringEdge& edge) { return edge.value + 8192; }, false);
    out.end = std::max(out.end, maxEndTick);
    if (beyond) {
        warnings.addWith(song.track(t).name(), "pitch bends beyond {} semitones cut there",
                         {std::format("{}", kBendRange)});
    }
}

// ---- A channel a string, as it sounds (ADR-0443) --------------------------------

// The smallest pitch bend range a string that bends is given: what a player
// that ignores RPN 0 bends by.
constexpr int kMinBendRange = 2;
// A moving bend is written a step at a time: none larger than this many cents,
// or, when it would take more events than this spacing allows, one every few
// milliseconds. A step this small cannot be heard as one, and the spacing is
// what a MIDI controller sends.
constexpr double kBendCentsStep = 10.0;
constexpr double kBendSecondsStep = 0.005;
// A bend is kept in 64ths of a cent until its range is known.
constexpr double kBendSub = 64.0;

// What `planPlayedStrings` made for a track: its edges (a bend's value in
// 64ths of a cent), the pitch bend range each string needs, in semitones (0:
// it never bends), and where the last note ends.
struct PlayedStrings {
    std::vector<StringEdge> edges;
    std::vector<int> ranges;
    std::int64_t endTick = 0;
    bool beyond = false;
};

// The track's notes `notes` (indices into `performance`) on the channels of
// their strings, as they sound (ADR-0443). A note struck is a note-on; a note
// joined to it (a hammer-on, a pull-off, the end of a legato slide) is no
// note but a jump of the string's bend by the distance between their keys, and
// holds the first note until it ends. Each voice's pitch events (`pitch`, those
// of this track) are its bend: straight between the points playback reaches,
// in steps; the bend is at rest again before a note that starts anew.
PlayedStrings planPlayedStrings(const Song& song, std::size_t t, std::size_t strings,
                                std::span<const core::PerformedNote> performance,
                                std::span<const std::uint32_t> notes,
                                std::span<const core::PerformedPitch> pitch,
                                const PlayedClock& placed) {
    const core::Staff& staff = song.track(t).staff(0);
    const std::vector<const core::Tuning*> tuningAt = tuningsByMeasure(staff);
    const std::size_t count = notes.size();
    const auto local = [&](std::uint32_t index) {
        return static_cast<std::size_t>(std::ranges::lower_bound(notes, index) - notes.begin());
    };
    std::vector<std::int64_t> startTick(count);
    std::vector<std::int64_t> endTick(count);
    for (std::size_t i = 0; i < count; ++i) {
        const core::PerformedNote& note = performance[notes[i]];
        startTick[i] = placed.tickAt(note.start);
        endTick[i] = std::max(placed.tickAt(note.end), startTick[i] + 1);
    }

    // The pitch events of each voice, in time; the notes joined to a voice,
    // which have no attack and hold the voice until they end.
    std::vector<std::uint32_t> voiceOf(pitch.size());
    std::vector<std::uint32_t> firstOf(count + 1, 0);
    std::vector<char> joined(count, 0);
    for (std::size_t k = 0; k < pitch.size(); ++k) {
        const std::size_t voice = local(pitch[k].note);
        voiceOf[k] = static_cast<std::uint32_t>(voice);
        ++firstOf[voice + 1];
        if (pitch[k].joined != core::PerformedPitch::kNone) {
            const std::size_t join = local(pitch[k].joined);
            joined[join] = 1;
            endTick[voice] = std::max(endTick[voice], endTick[join]);
        }
    }
    std::partial_sum(firstOf.begin(), firstOf.end(), firstOf.begin());
    std::vector<std::uint32_t> byVoice(pitch.size());
    {
        std::vector<std::uint32_t> next(firstOf.begin(), firstOf.end() - 1);
        for (std::size_t k = 0; k < pitch.size(); ++k) {
            byVoice[next[voiceOf[k]]++] = static_cast<std::uint32_t>(k);
        }
    }

    // The string of each note: its own, or, without one, the lowest fret on a
    // string no note starting with it is on (ADR-0150), as in the export as written.
    std::vector<int> stringOf(count, 0);
    const int stringCount = static_cast<int>(strings);
    for (std::size_t first = 0; first < count;) {
        std::size_t last = first;
        while (last < count && startTick[last] == startTick[first]) {
            ++last;
        }
        std::array<bool, core::Tuning::kMaxStrings + 1> taken{};
        for (std::size_t i = first; i < last; ++i) {
            stringOf[i] = std::clamp<int>(performance[notes[i]].string, 0, stringCount);
            taken[static_cast<std::size_t>(stringOf[i])] = stringOf[i] != 0;
        }
        for (std::size_t i = first; i < last; ++i) {
            if (stringOf[i] != 0) {
                continue;
            }
            const core::PerformedNote& note = performance[notes[i]];
            const core::Tuning& tuning = *tuningAt[placed.measureAt(note.start)];
            int best = 0;
            int bestFret = 0;
            for (int s = 1; s <= std::min(stringCount, tuning.stringCount()); ++s) {
                const std::optional<int> fret = tuning.fretFor(s, note.key, staff.capo());
                if (fret && !taken[static_cast<std::size_t>(s)] &&
                    (best == 0 || *fret < bestFret)) {
                    best = s;
                    bestFret = *fret;
                }
            }
            stringOf[i] = best != 0 ? best : 1; // no free string plays it: the first
            taken[static_cast<std::size_t>(stringOf[i])] = true;
        }
        first = last;
    }

    // Each string's voices (the notes that strike), in order of attack.
    std::vector<std::vector<std::uint32_t>> onString(strings);
    for (std::size_t i = 0; i < count; ++i) {
        if (joined[i] == 0) {
            onString[static_cast<std::size_t>(stringOf[i] - 1)].push_back(
                static_cast<std::uint32_t>(i));
        }
    }

    PlayedStrings plan;
    plan.ranges.assign(strings, 0);
    plan.edges.reserve((2 * count) + pitch.size());
    std::vector<double> reach(strings, 0.0); // the most cents each string is bent by
    for (std::size_t s = 0; s < strings; ++s) {
        auto& voices = onString[s];
        if (!std::ranges::is_sorted(voices, {}, [&](std::uint32_t i) { return startTick[i]; })) {
            std::ranges::stable_sort(voices, {}, [&](std::uint32_t i) { return startTick[i]; });
        }
        const auto string = static_cast<std::uint8_t>(s);
        std::int32_t bend = 0;           // the channel's bend now, in 64ths of a cent
        std::size_t lastBend = SIZE_MAX; // the last bend edge, to replace one at its tick
        // Sets the bend to `cents` at `tick`, before any later bend; one at the
        // tick of another replaces it. Nothing from `cut` on: the next voice
        // on the string owns the bend from there.
        std::int64_t cut = 0;
        const auto setBend = [&](std::int64_t tick, double cents) {
            if (tick >= cut) {
                return;
            }
            reach[s] = std::max(reach[s], std::abs(cents));
            const auto value = static_cast<std::int32_t>(std::llround(cents * kBendSub));
            if (value == bend) {
                return;
            }
            if (lastBend != SIZE_MAX && plan.edges[lastBend].tick == tick) {
                plan.edges[lastBend].value = value;
            } else {
                lastBend = plan.edges.size();
                plan.edges.push_back({tick, value, 0, kStringBend, string});
            }
            bend = value;
        };
        for (std::size_t v = 0; v < voices.size(); ++v) {
            const std::uint32_t i = voices[v];
            const core::PerformedNote& note = performance[notes[i]];
            cut = v + 1 < voices.size() ? startTick[voices[v + 1]] : INT64_MAX;
            const std::int64_t attack = startTick[i];
            // The bend of a new voice starts at rest.
            setBend(attack, 0.0);
            const auto key = static_cast<std::int8_t>(note.key);
            plan.edges.push_back({attack, note.velocity, key, kStringOn, string,
                                  static_cast<std::uint8_t>(note.touch()),
                                  static_cast<std::uint8_t>(note.palm)});
            plan.edges.push_back({endTick[i], 0, key, kStringOff, string});
            plan.endTick = std::max(plan.endTick, endTick[i]);
            // The voice's line: from `from` at `start` to `to` at `end`, as straight
            // as playback moves it.
            struct Run {
                double start = 0.0;
                double from = 0.0;
                double end = 0.0;
                double to = 0.0;
            } run{.start = note.start, .from = 0.0, .end = note.start, .to = 0.0};
            const auto at = [&run](double time) {
                if (time >= run.end) {
                    return run.to;
                }
                if (time <= run.start) {
                    return run.from;
                }
                return run.from +
                       ((run.to - run.from) * (time - run.start) / (run.end - run.start));
            };
            std::span<std::uint32_t> events(byVoice.data() + firstOf[i],
                                            firstOf[i + 1] - firstOf[i]);
            if (!std::ranges::is_sorted(events, {},
                                        [&](std::uint32_t k) { return pitch[k].time; })) {
                std::ranges::stable_sort(events, {},
                                         [&](std::uint32_t k) { return pitch[k].time; });
            }
            for (const std::uint32_t k : events) {
                const core::PerformedPitch& move = pitch[k];
                const double glide = static_cast<double>(move.glide);
                const double target = move.cents;
                const double from = at(move.time);
                const std::int64_t begin = placed.tickAt(move.time);
                if (glide <= 0.0) {
                    setBend(begin, target);
                    run = {.start = move.time, .from = target, .end = move.time, .to = target};
                    continue;
                }
                setBend(begin, from);
                const std::int64_t finish = placed.tickAt(move.time + glide);
                const double change = std::abs(target - from);
                const double steps = std::min(std::ceil(change / kBendCentsStep),
                                              std::ceil(glide / kBendSecondsStep));
                const auto n = static_cast<std::int64_t>(std::clamp(
                    steps, 1.0, static_cast<double>(std::max<std::int64_t>(1, finish - begin))));
                for (std::int64_t j = 1; j <= n; ++j) {
                    const std::int64_t tick = begin + ((finish - begin) * j + n / 2) / n;
                    setBend(tick, from + ((target - from) * static_cast<double>(j) /
                                          static_cast<double>(n)));
                }
                run = {.start = move.time, .from = from, .end = move.time + glide, .to = target};
            }
        }
        if (reach[s] > 0.0) {
            plan.ranges[s] = std::clamp(static_cast<int>(std::ceil((reach[s] / 100.0) - 1e-9)),
                                        kMinBendRange, kBendRange);
            plan.beyond = plan.beyond || reach[s] > kBendRange * 100.0;
        }
    }
    return plan;
}

// The export as written, or as it sounds when `performance` is given.
ExportResult writeMidi(const Song& song, const MidiOptions& options,
                       const std::span<const core::PerformedNote>* performance,
                       std::span<const core::PerformedPitch> pitch = {}) {
    const bool sounds = performance != nullptr;
    const std::vector<SoundingNote> written =
        sounds ? std::vector<SoundingNote>{} : core::soundingNotes(song);
    const PlayedMeasures played = playedMeasures(song);
    const std::size_t trackCount = song.trackCount();
    const NotesByTrack byTrack =
        sounds ? NotesByTrack(trackCount) : notesByTrack(song, written, played);
    const Timing timing = chooseTiming(song, played, written, byTrack);
    Warnings warnings;
    if (!played.straight) {
        warnings.add("", "repeats and jumps written as played");
    }
    // The notes of the performance by track, as indices in their order, and
    // where each track's start (a counting sort: one pass, 4 bytes a note).
    std::vector<std::uint32_t> performedBy;
    std::vector<std::size_t> performedFirst(trackCount + 1, 0);
    // The same for the pitch events, by the track of the note they move.
    std::vector<core::PerformedPitch> pitchedBy;
    std::vector<std::size_t> pitchedFirst(trackCount + 1, 0);
    std::optional<PlayedClock> placement;
    if (sounds) {
        for (const core::PerformedNote& note : *performance) {
            if (note.track < trackCount) {
                ++performedFirst[note.track + 1];
            }
        }
        std::partial_sum(performedFirst.begin(), performedFirst.end(), performedFirst.begin());
        performedBy.resize(performedFirst.back());
        std::vector<std::size_t> next(performedFirst.begin(), performedFirst.end() - 1);
        for (std::size_t i = 0; i < performance->size(); ++i) {
            if (const auto track = (*performance)[i].track; track < trackCount) {
                performedBy[next[track]++] = static_cast<std::uint32_t>(i);
            }
        }
        placement.emplace(song, played, timing);
        if (options.stringChannels && !pitch.empty()) {
            const auto trackOf = [&](const core::PerformedPitch& event) {
                return event.note < performance->size() ? (*performance)[event.note].track
                                                        : static_cast<std::uint32_t>(trackCount);
            };
            for (const core::PerformedPitch& event : pitch) {
                if (trackOf(event) < trackCount) {
                    ++pitchedFirst[trackOf(event) + 1];
                }
            }
            std::partial_sum(pitchedFirst.begin(), pitchedFirst.end(), pitchedFirst.begin());
            pitchedBy.resize(pitchedFirst.back());
            std::vector<std::size_t> after(pitchedFirst.begin(), pitchedFirst.end() - 1);
            for (const core::PerformedPitch& event : pitch) {
                if (trackOf(event) < trackCount) {
                    pitchedBy[after[trackOf(event)]++] = event;
                }
            }
        }
    }
    if (sounds && options.stringChannels && pitch.empty() &&
        std::ranges::any_of(*performance,
                            [](const core::PerformedNote& note) { return !note.struck(); })) {
        warnings.add("", "hammer-ons and pull-offs struck again: no pitch events given");
    }
    if (!timing.exact) {
        warnings.addWith("", "times rounded to {} ticks per quarter note",
                         {std::format("{}", timing.division)});
    }

    std::vector<std::string> bodies(trackCount + 1);
    const MidiTrack conductor = conductorTrack(song, played, timing, sounds, warnings);
    bodies[0] = detail::encodeTrack(conductor);
    const TempoMap tempos =
        options.stringChannels ? tempoMapOf(conductor, timing.division) : TempoMap{};

    // Each track's channels: one, or a fretted track's one a string while the
    // fifteen channels other than the drums' hold them, in track order
    // (ADR-0258). Drums play on channel 10.
    constexpr std::array<int, 15> kPitchedChannels{0, 1,  2,  3,  4,  5,  6, 7,
                                                   8, 10, 11, 12, 13, 14, 15};
    std::vector<std::size_t> wanted(trackCount, 0); // channels each pitched track takes
    std::size_t pitchedTracks = 0;
    for (std::size_t t = 0; t < trackCount; ++t) {
        if (song.track(t).instrument().kind != core::InstrumentKind::Percussion) {
            wanted[t] = 1;
            ++pitchedTracks;
        }
    }
    std::vector<bool> strung(trackCount, false);
    std::vector<bool> crowded(trackCount, false); // its strings did not fit
    if (options.stringChannels) {
        std::size_t spare =
            pitchedTracks < kPitchedChannels.size() ? kPitchedChannels.size() - pitchedTracks : 0;
        for (std::size_t t = 0; t < trackCount; ++t) {
            const auto strings = static_cast<std::size_t>(stringsOf(song.track(t)));
            if (strings == 0) {
                continue;
            }
            if (strings - 1 <= spare) {
                strung[t] = true;
                wanted[t] = strings;
                spare -= strings - 1;
            } else {
                crowded[t] = true;
            }
        }
    }
    std::vector<std::vector<int>> channels(trackCount);
    std::size_t next = 0;
    for (std::size_t t = 0; t < trackCount; ++t) {
        if (wanted[t] == 0) {
            channels[t].push_back(detail::kPercussionChannel);
        }
        for (std::size_t c = 0; c < wanted[t]; ++c) {
            channels[t].push_back(kPitchedChannels[next++ % kPitchedChannels.size()]);
        }
    }

    // Each track only reads the song and its notes: encoded on several threads
    // into its own chunk, warnings merged in track order.
    const std::int64_t end = timing.ticks(played.start.back());
    std::vector<Warnings> trackWarnings(trackCount);
    const auto write = [&](std::size_t t) {
        const Track& track = song.track(t);
        const core::Instrument& instrument = track.instrument();
        const bool percussion = instrument.kind == core::InstrumentKind::Percussion;
        const std::vector<int>& mine = channels[t];
        const int channelNumber = mine.front();
        MidiTrack out;
        if (!track.name().empty()) {
            out.events.push_back(meta(0, detail::kMetaTrackName, track.name()));
        }
        if (!instrument.name.empty()) {
            out.events.push_back(meta(0, detail::kMetaInstrumentName, instrument.name));
        }
        const int program = core::clampMidi(instrument.midiProgram);
        const core::TrackMix& mix = track.mix();
        // The notes as they sound on a channel a string, made first for the
        // bend range each string needs.
        std::optional<PlayedStrings> strings;
        if (strung[t] && sounds) {
            strings.emplace(planPlayedStrings(
                song, t, mine.size(), *performance,
                std::span(performedBy)
                    .subspan(performedFirst[t], performedFirst[t + 1] - performedFirst[t]),
                std::span<const core::PerformedPitch>(pitchedBy).subspan(
                    pitchedFirst[t], pitchedFirst[t + 1] - pitchedFirst[t]),
                *placement));
        }
        // What the notes' techniques are written as: the keyswitches of the
        // library the track plays through, or General MIDI's programs, when a
        // note of the track has one (ADR-0445).
        std::optional<Articulator> articulator;
        std::array<bool, core::kTechniqueCount> carried{};
        if (sounds) {
            const core::TrackTechniques* table =
                t < options.techniques.size() && options.techniques[t].any()
                    ? &options.techniques[t]
                    : nullptr;
            if (t < options.techniques.size() && !options.techniques[t].any() &&
                std::ranges::any_of(
                    options.techniques[t].controls,
                    [](const core::TechniqueControl& control) { return control.found(); })) {
                trackWarnings[t].add(track.name(),
                                     "library keyswitches not written: none brings plain notes "
                                     "back");
            }
            const std::array<int, core::kTechniqueCount> programs = techniquePrograms(instrument);
            bool possible = false;
            for (std::size_t i = 1; i < core::kTechniqueCount; ++i) {
                carried[i] = table != nullptr ? table->carries(static_cast<core::Technique>(i))
                                              : programs[i] >= 0;
                possible = possible || carried[i];
            }
            const std::span<const std::uint32_t> trackNotes =
                std::span(performedBy)
                    .subspan(performedFirst[t], performedFirst[t + 1] - performedFirst[t]);
            // A palm that presses less has its controller whatever the sound is.
            const bool palms = std::ranges::any_of(trackNotes, [&](std::uint32_t index) {
                const core::PerformedNote& note = (*performance)[index];
                return note.touch() == core::Technique::PalmMute &&
                       core::PalmMute::of(static_cast<int>(note.palm)).partial();
            });
            if (palms) {
                carried[static_cast<std::size_t>(core::Technique::PalmMute)] = true;
                possible = true;
            }
            // Written only for a track with a note that has a technique it can write.
            if (possible) {
                if (std::ranges::any_of(trackNotes, [&](std::uint32_t index) {
                        return carried[static_cast<std::size_t>((*performance)[index].touch())];
                    })) {
                    articulator.emplace(
                        table, programs, programTimeline(song, t, program, played, timing),
                        mine.size(), std::max<std::int64_t>(1, timing.division / 16), palms);
                }
            }
        }
        Articulator* const articulate = articulator ? &*articulator : nullptr;
        if (strung[t]) {
            addStringSetup(out, mine, track,
                           strings ? std::span<const int>(strings->ranges)
                                   : std::span<const int>());
        } else {
            out.events.push_back(channel(0, detail::kProgramChange, channelNumber, program));
            // The mix as channel volume and pan; players assume the default ones.
            if (mix.volume != core::TrackMix::kDefaultVolume) {
                out.events.push_back(channel(0, detail::kController, channelNumber, 7,
                                             controllerOf(core::MixParameter::Volume, mix.volume)));
            }
            if (mix.pan != 0.0) {
                out.events.push_back(channel(0, detail::kController, channelNumber, 10,
                                             controllerOf(core::MixParameter::Pan, mix.pan)));
            }
            if (const int reverb = reverbSendOf(track); reverb > 0) {
                out.events.push_back(channel(0, detail::kController, channelNumber, 91, reverb));
            }
        }
        if (crowded[t]) {
            trackWarnings[t].add(track.name(),
                                 "strings share one channel: MIDI's channels are all taken");
        }
        if (mix.mute || mix.solo) {
            trackWarnings[t].add(track.name(), "mute and solo dropped");
        }
        if (mix.mono) {
            trackWarnings[t].add(track.name(), "mono dropped");
        }
        // A program change at the very start reads back as the instrument's.
        if (std::ranges::any_of(
                core::changesOf(core::changesIn(track, 0), core::MixParameter::Program),
                [](const core::MixChange& change) { return change.offset.isZero(); })) {
            trackWarnings[t].add(track.name(),
                                 "a sound change at the start replaces the track's sound", 0);
        }
        // Strings read back as a fretted track, whatever the program.
        if (const core::InstrumentKind back = detail::kindForProgram(program, percussion);
            back != instrument.kind && !strung[t]) {
            trackWarnings[t].addWith(
                track.name(), "{} instrument read back as {}",
                {std::string(kindName(instrument.kind)), std::string(kindName(back))});
        }
        const auto byTick = [](const MidiEvent& a, const MidiEvent& b) {
            return a.tick < b.tick;
        };
        const auto header = static_cast<std::ptrdiff_t>(out.events.size());
        // Merges the events added from `from` on into those before, after
        // those at the same tick; sorted first unless they come in order.
        const auto merge = [&](std::ptrdiff_t from, bool inOrder) {
            if (!inOrder) {
                std::stable_sort(out.events.begin() + from, out.events.end(), byTick);
            }
            std::inplace_merge(out.events.begin() + header, out.events.begin() + from,
                               out.events.end(), byTick);
        };
        // Several channels' events each come in order, but not together.
        const bool oneChannel = mine.size() == 1;
        // The tuning and lyric events go before the notes they start with.
        if (strung[t]) {
            const std::vector<MidiEvent> named = tuningEvents(track.staff(0), played, timing);
            out.events.insert(out.events.end(), named.begin(), named.end());
        }
        const auto lyricsFrom = static_cast<std::ptrdiff_t>(out.events.size());
        const std::vector<MidiEvent> lyrics =
            lyricEvents(song, t, played, timing, trackWarnings[t]);
        out.events.insert(out.events.end(), lyrics.begin(), lyrics.end());
        // A measure too full runs into the next, whose lyrics come after its own.
        merge(lyricsFrom, false);
        // Sound changes before the notes struck with them (ADR-0208).
        const auto programsFrom = static_cast<std::ptrdiff_t>(out.events.size());
        for (const int c : mine) {
            addProgramChanges(out, c, song, t, played, timing);
        }
        merge(programsFrom, oneChannel);
        const auto notesFrom = static_cast<std::ptrdiff_t>(out.events.size());
        if (strings) {
            const std::vector<int>& ranges = strings->ranges;
            emitStringEdges(
                out, mine, strings->edges,
                [&ranges](const StringEdge& edge) {
                    const double range = ranges[edge.string];
                    const double raw = std::round(static_cast<double>(edge.value) * 8192.0 /
                                                  (range * 100.0 * kBendSub));
                    return static_cast<int>(std::clamp(raw, -8192.0, 8191.0)) + 8192;
                },
                true, articulate);
            out.end = std::max(out.end, strings->endTick);
            if (strings->beyond) {
                trackWarnings[t].addWith(track.name(), "pitch bends beyond {} semitones cut there",
                                         {std::format("{}", kBendRange)});
            }
        } else if (sounds) {
            addPlayedNotes(
                out, channelNumber, *performance,
                std::span(performedBy)
                    .subspan(performedFirst[t], performedFirst[t + 1] - performedFirst[t]),
                *placement, articulate, core::tellsHatPedal(track));
        } else if (strung[t]) {
            addStringNotes(out, mine, song, t, byTrack[t], played, timing, tempos,
                           trackWarnings[t]);
        } else {
            addNotes(out, channelNumber, song, byTrack[t], played, timing,
                     core::tellsHatPedal(track));
        }
        merge(notesFrom, true);
        // The pedal after the notes struck with it.
        const auto pedalFrom = static_cast<std::ptrdiff_t>(out.events.size());
        for (const int c : mine) {
            addPedal(out, c, song, t, played, timing);
        }
        merge(pedalFrom, oneChannel);
        // The mix changes after the notes struck with them.
        const auto mixFrom = static_cast<std::ptrdiff_t>(out.events.size());
        for (const int c : mine) {
            addMixChanges(out, c, song, t, played, timing);
        }
        merge(mixFrom, false);
        reportDropped(track, trackWarnings[t], strung[t], sounds, carried);
        out.end = std::max(out.end, end);
        bodies[t + 1] = detail::encodeTrack(out);
    };
    const std::size_t noteCount =
        sounds ? performedBy.size()
               : std::accumulate(
                     byTrack.begin(), byTrack.end(), std::size_t{0},
                     [](std::size_t count, const auto& track) { return count + track.size(); });
    constexpr std::size_t kParallelNotes = 20'000; // measured on the benchmark song
    detail::forEachIndex(0, trackCount,
                         detail::threadsFor(options.threads, noteCount, kParallelNotes, trackCount),
                         write);
    for (const Warnings& track : trackWarnings) {
        warnings.append(track);
    }
    if (pitchedTracks > kPitchedChannels.size()) {
        warnings.add("", "more than 15 pitched tracks share MIDI channels");
    }
    if (drumTracksClash(song)) {
        warnings.add("", "drum tracks with different kits or mixes share MIDI channel 10");
    }
    for (const core::Bus bus : {core::Bus::Reverb, core::Bus::Delay, core::Bus::Master}) {
        // MIDI holds how much goes to the reverb, not what the reverb is: the
        // one at its defaults that an import adds for the sends says nothing.
        const std::vector<core::Effect>& chain = song.effects(core::ChainPlace::ofBus(bus));
        // Its identifier (ADR-0415) says where it is, not what it does.
        const core::Effect defaults = core::Effect::of(core::EffectKind::Reverb);
        const bool importedReverb =
            bus == core::Bus::Reverb && chain.size() == 1 && chain.front().kind == defaults.kind &&
            !chain.front().bypassed && chain.front().values == defaults.values &&
            chain.front().changes.empty();
        if (!importedReverb && std::ranges::any_of(chain, core::changesSound)) {
            warnings.addWith("", "{} effects dropped", {std::string(core::nameOf(bus))});
        }
    }
    return ExportResult{.data = detail::writeSmf(1, timing.division, bodies),
                        .warnings = warnings.losses()};
}

} // namespace

ExportResult exportMidi(const Song& song, const MidiOptions& options) {
    return writeMidi(song, options, nullptr);
}

ExportResult exportMidiAsPlayed(const Song& song, std::span<const core::PerformedNote> performance,
                                const MidiOptions& options) {
    return writeMidi(song, options, &performance);
}

ExportResult exportMidiAsPlayed(const Song& song, std::span<const core::PerformedNote> performance,
                                std::span<const core::PerformedPitch> pitch,
                                const MidiOptions& options) {
    return writeMidi(song, options, &performance, pitch);
}

std::vector<Loss> exportMidiFile(const Song& song, const std::filesystem::path& path,
                                 const MidiOptions& options) {
    ExportResult result = exportMidi(song, options);
    detail::writeFileAtomically(path, result.data);
    return std::move(result.warnings);
}

std::vector<Loss> exportMidiAsPlayedFile(const Song& song,
                                         std::span<const core::PerformedNote> performance,
                                         const std::filesystem::path& path,
                                         const MidiOptions& options) {
    ExportResult result = exportMidiAsPlayed(song, performance, options);
    detail::writeFileAtomically(path, result.data);
    return std::move(result.warnings);
}

std::vector<Loss> exportMidiAsPlayedFile(const Song& song,
                                         std::span<const core::PerformedNote> performance,
                                         std::span<const core::PerformedPitch> pitch,
                                         const std::filesystem::path& path,
                                         const MidiOptions& options) {
    ExportResult result = exportMidiAsPlayed(song, performance, pitch, options);
    detail::writeFileAtomically(path, result.data);
    return std::move(result.warnings);
}

} // namespace ghostnote::io
