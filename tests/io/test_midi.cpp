// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include "../common/portable_random.hpp"
#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <random>
#include <ranges>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Accent;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pedal;
using ghostnote::core::PedalSpan;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Syllable;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::core::Tuplet;
using ghostnote::io::exportMidi;
using ghostnote::io::ExportResult;
using ghostnote::io::importMidi;
using ghostnote::io::ImportResult;
using ghostnote::io::MidiOptions;

namespace {

std::string bytes(std::initializer_list<int> values) {
    std::string out;
    for (const int value : values) {
        out.push_back(static_cast<char>(static_cast<std::uint8_t>(value)));
    }
    return out;
}

std::vector<std::uint8_t> bytesOf(const std::string& data) {
    return {data.begin(), data.end()};
}

Song pianoSong(std::size_t measures) {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Track presetTrack(const char* id) {
    return Track::fromPreset(*ghostnote::core::findInstrumentPreset(id));
}

Beat noteBeat(Duration duration, int midi) {
    return Beat{.duration = duration, .notes = {Note{.pitch = Pitch::fromMidi(midi)}}};
}

Beat chordBeat(Duration duration, std::vector<Pitch> pitches, bool tied = false,
               Dynamic dynamic = Dynamic::MF) {
    Beat beat{.duration = duration};
    for (const Pitch& pitch : pitches) {
        Note note{.pitch = pitch};
        note.effects.tiedFromPrevious = tied;
        note.effects.dynamic = dynamic;
        beat.notes.push_back(note);
    }
    return beat;
}

Beat rest(Duration duration) {
    return Beat{.duration = duration};
}

int division(const std::string& smf) {
    return (static_cast<std::uint8_t>(smf[12]) << 8) | static_cast<std::uint8_t>(smf[13]);
}

// The ticks of every controller `number` set to `value` in a Standard MIDI
// File, in every track, in the order they come.
std::vector<std::int64_t> controllerTicks(const std::string& smf, int number, int value) {
    std::vector<std::int64_t> ticks;
    const auto at = [&smf](std::size_t i) {
        return static_cast<std::uint8_t>(smf[i]);
    };
    std::size_t chunk = 14;
    while (chunk + 8 <= smf.size()) {
        const std::size_t length = (static_cast<std::size_t>(at(chunk + 4)) << 24) |
                                   (static_cast<std::size_t>(at(chunk + 5)) << 16) |
                                   (static_cast<std::size_t>(at(chunk + 6)) << 8) | at(chunk + 7);
        std::size_t i = chunk + 8;
        const std::size_t end = i + length;
        std::int64_t tick = 0;
        std::uint8_t status = 0;
        const auto varLength = [&] {
            std::int64_t read = 0;
            std::uint8_t byte = 0;
            do {
                byte = at(i++);
                read = (read << 7) | (byte & 0x7F);
            } while ((byte & 0x80) != 0);
            return read;
        };
        while (i < end) {
            tick += varLength();
            if ((at(i) & 0x80) != 0) {
                status = at(i++);
            }
            if (status == 0xFF) {
                ++i; // the meta event's type
                i += static_cast<std::size_t>(varLength());
            } else if (status == 0xF0 || status == 0xF7) {
                i += static_cast<std::size_t>(varLength());
            } else if ((status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0) {
                ++i;
            } else {
                if ((status & 0xF0) == 0xB0 && at(i) == number && at(i + 1) == value) {
                    ticks.push_back(tick);
                }
                i += 2;
            }
        }
        chunk = end;
    }
    return ticks;
}

ImportResult reimport(const Song& song) {
    const auto exported = exportMidi(song);
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    return *imported;
}

// A tiny Standard MIDI File writer for hand-made input: events are {tick,
// bytes} with every status byte written out.
struct Event {
    std::int64_t tick;
    std::string data;
};

std::string varLength(std::uint32_t value) {
    std::string groups(1, static_cast<char>(value & 0x7F));
    while ((value >>= 7) != 0) {
        groups.insert(groups.begin(), static_cast<char>((value & 0x7F) | 0x80));
    }
    return groups;
}

std::string smf(int format, int ticksPerQuarter, const std::vector<std::vector<Event>>& tracks) {
    std::string out =
        bytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, format, 0, static_cast<int>(tracks.size()),
               ticksPerQuarter >> 8, ticksPerQuarter & 0xFF});
    for (const auto& events : tracks) {
        std::string body;
        std::int64_t tick = 0;
        for (const Event& event : events) {
            body += varLength(static_cast<std::uint32_t>(event.tick - tick)) + event.data;
            tick = event.tick;
        }
        body += bytes({0, 0xFF, 0x2F, 0});
        const auto size = static_cast<int>(body.size());
        out += bytes({'M', 'T', 'r', 'k', size >> 24, (size >> 16) & 0xFF, (size >> 8) & 0xFF,
                      size & 0xFF}) +
               body;
    }
    return out;
}

Event on(std::int64_t tick, int channel, int key, int velocity = 80) {
    return {tick, bytes({0x90 | channel, key, velocity})};
}

Event off(std::int64_t tick, int channel, int key) {
    return {tick, bytes({0x80 | channel, key, 0})};
}

Event program(std::int64_t tick, int channel, int number) {
    return {tick, bytes({0xC0 | channel, number})};
}

Event metaText(std::int64_t tick, int type, const std::string& text) {
    return {tick, bytes({0xFF, type}) + varLength(static_cast<std::uint32_t>(text.size())) + text};
}

std::vector<Duration> durationsOf(const ghostnote::core::Voice& voice) {
    std::vector<Duration> result;
    for (const Beat& beat : voice.beats) {
        result.push_back(beat.duration);
    }
    return result;
}

std::vector<int> keysOf(const ghostnote::core::Voice& voice) {
    std::vector<int> result;
    for (const Beat& beat : voice.beats) {
        result.push_back(beat.notes.empty() ? -1 : beat.notes.front().pitch.midiNumber());
    }
    return result;
}

// "v0: 4 C4, 8 D4 | v1: ..." for failure messages.
std::string describe(const ghostnote::core::Measure& measure) {
    std::string text;
    for (std::size_t v = 0; v < measure.voices.size(); ++v) {
        if (measure.voices[v].isEmpty()) {
            continue;
        }
        text += std::format("v{}:", v);
        for (const Beat& beat : measure.voices[v].beats) {
            text += " " + beat.duration.toString();
            for (const Note& note : beat.notes) {
                text += (note.effects.tiedFromPrevious ? "~" : "") + note.pitch.toString() +
                        std::format("@{}", static_cast<int>(note.effects.dynamic));
            }
            if (beat.notes.empty()) {
                text += "r";
            }
        }
        text += " | ";
    }
    return text;
}

// What a song plays, independent of how it is written: (track, start, length,
// key, velocity), sorted. Drum lengths are left out: the importer derives them.
using Played = std::tuple<std::size_t, Fraction, Fraction, int, int>;

std::vector<Played> played(const Song& song) {
    std::vector<Played> result;
    for (const auto& note : ghostnote::core::soundingNotes(song)) {
        const bool drums = song.track(note.track).instrument().kind == InstrumentKind::Percussion;
        result.emplace_back(note.track, note.start, drums ? Fraction(0) : note.length, note.key,
                            note.velocity);
    }
    std::ranges::sort(result);
    return result;
}

// Random songs written with what MIDI holds: preset instruments, one voice per
// staff (drums: hands and feet), chords, ties, rests, tuplets on beats, meter,
// key and tempo changes.
Song randomSong(std::uint32_t seed) {
    using namespace ghostnote::core;
    std::mt19937 random(seed);
    const auto pick = [&random](int low, int high) {
        return ghostnote::test::pick(random, low, high);
    };
    Song song;
    song.info().title = std::format("Random {}", seed);
    song.setStartTempo(Tempo(static_cast<double>(pick(50, 200))));
    constexpr std::array<TimeSignature, 6> kMeters{TimeSignature(4, 4), TimeSignature(3, 4),
                                                   TimeSignature(6, 8), TimeSignature(2, 2),
                                                   TimeSignature(7, 8), TimeSignature(5, 4)};
    song.appendMeasures(16);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        if (m % 4 == 0) {
            song.measureHeader(m).timeSignature = kMeters[static_cast<std::size_t>(pick(0, 5))];
            song.measureHeader(m).keySignature =
                KeySignature(pick(-4, 4), pick(0, 1) == 0 ? KeyMode::Major : KeyMode::Minor);
        } else {
            song.measureHeader(m) = song.measureHeader(m - 1).continuation();
        }
        if (m > 0 && pick(0, 3) == 0) {
            song.measureHeader(m).tempoChanges.push_back(
                TempoChange{.offset = Fraction(pick(0, 2), 8),
                            .tempo = Tempo(static_cast<double>(pick(40, 220)))});
        }
    }
    for (const char* preset :
         {"piano", "electric-guitar", "alto-sax", "electric-bass", "drum-kit"}) {
        song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    }

    const std::array<Duration, 8> kPlain{
        Duration(NoteValue::Half),       Duration(NoteValue::Quarter),
        Duration(NoteValue::Quarter, 1), Duration(NoteValue::Eighth),
        Duration(NoteValue::Eighth, 1),  Duration(NoteValue::Sixteenth),
        Duration(NoteValue::Sixteenth),  Duration(NoteValue::ThirtySecond)};
    const std::array<Dynamic, 4> kDynamics{Dynamic::P, Dynamic::MF, Dynamic::F, Dynamic::FF};
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        Track& track = song.track(t);
        const bool drums = track.instrument().kind == InstrumentKind::Percussion;
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            // Disjoint ranges keep the piano's staves apart (the importer splits at C4).
            int low = 40;
            int high = 76;
            if (track.staffCount() == 2) {
                low = s == 0 ? 60 : 36;
                high = s == 0 ? 84 : 59;
            }
            Dynamic dynamic = Dynamic::MF;
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                const TimeSignature& time = song.measureHeader(m).timeSignature;
                const Fraction length = time.measureLength();
                const bool compound = time.numerator() % 3 == 0 && time.numerator() > 3;
                for (std::size_t v = 0; v < (drums ? 2U : 1U); ++v) {
                    if (pick(0, 7) == 0) {
                        continue; // a measure rest
                    }
                    auto& beats = track.staff(s).measure(m).voices[v].beats;
                    Fraction used;
                    std::vector<int> previous;
                    while (used < length) {
                        std::vector<Duration> group;
                        const bool onBeat = (used / Fraction(1, 4)).denominator() == 1;
                        if (!drums && !compound && onBeat && used + Fraction(1, 4) <= length &&
                            pick(0, 6) == 0) {
                            group = pick(0, 1) == 0
                                        ? std::vector<Duration>(
                                              3, Duration(NoteValue::Eighth, 0, Tuplet(3, 2)))
                                        : std::vector<Duration>(
                                              5, Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4)));
                        } else {
                            const Duration plain = kPlain[static_cast<std::size_t>(pick(0, 7))];
                            if (used + plain.length() > length) {
                                group.emplace_back(NoteValue::ThirtySecond);
                                if (used + group.back().length() > length) {
                                    break;
                                }
                            } else {
                                group.push_back(plain);
                            }
                        }
                        if (pick(0, 7) == 0) {
                            dynamic = kDynamics[static_cast<std::size_t>(pick(0, 3))];
                        }
                        for (const Duration& duration : group) {
                            Beat beat{.duration = duration};
                            if (!previous.empty() && !drums && pick(0, 4) == 0) {
                                for (const int key : previous) { // tied on
                                    Note note{.pitch =
                                                  song.measureHeader(m).keySignature.spell(key)};
                                    note.effects.tiedFromPrevious = true;
                                    note.effects.dynamic =
                                        beats.back().notes.front().effects.dynamic;
                                    beat.notes.push_back(note);
                                }
                            } else if (pick(0, 5) != 0) {
                                std::vector<int> keys;
                                const int count = pick(1, 3);
                                for (int n = 0; n < count; ++n) {
                                    constexpr std::array kHands{38, 42, 46, 49, 51, 41, 45};
                                    const int key =
                                        drums ? (v == 1
                                                     ? 36
                                                     : kHands[static_cast<std::size_t>(pick(0, 6))])
                                              : pick(low, high);
                                    if (std::ranges::find(keys, key) == keys.end()) {
                                        keys.push_back(key);
                                    }
                                }
                                std::ranges::sort(keys, std::greater{});
                                for (const int key : keys) {
                                    Note note{
                                        .pitch =
                                            drums ? Pitch::fromMidi(key)
                                                  : song.measureHeader(m).keySignature.spell(key)};
                                    note.effects.dynamic = dynamic;
                                    beat.notes.push_back(note);
                                }
                            }
                            previous.clear();
                            for (const Note& note : beat.notes) {
                                previous.push_back(note.pitch.midiNumber());
                            }
                            used += duration.length();
                            beats.push_back(std::move(beat));
                        }
                    }
                    // Ties into an empty measure would join nothing.
                    while (used < length) {
                        beats.push_back(rest(Duration(NoteValue::ThirtySecond)));
                        used += Fraction(1, 32);
                    }
                }
            }
        }
    }
    return song;
}

} // namespace

// ---- Export ------------------------------------------------------------------

TEST_CASE("MIDI export writes a format 1 file byte for byte", "[io][midi]") {
    Song song = pianoSong(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Quarter), 60),
                                                         rest(Duration(NoteValue::Half, 1))};

    // Written from the Standard MIDI File 1.0 specification.
    const std::string expected =
        bytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 2, 0x03, 0xC0}) + // 960 per quarter
        bytes({'M', 'T', 'r', 'k', 0, 0, 0, 0x1A}) +
        bytes({0, 0xFF, 0x58, 4, 4, 2, 24, 8}) +      // 4/4, 24 clocks per click
        bytes({0, 0xFF, 0x59, 2, 0, 0}) +             // C major
        bytes({0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20}) + // 500000 us per quarter: 120 bpm
        bytes({0x9E, 0x00, 0xFF, 0x2F, 0}) +          // end of track at 3840 ticks
        bytes({'M', 'T', 'r', 'k', 0, 0, 0, 0x23}) +
        bytes({0, 0xFF, 0x03, 5, 'P', 'i', 'a', 'n', 'o'}) + // track name
        bytes({0, 0xFF, 0x04, 5, 'P', 'i', 'a', 'n', 'o'}) + // instrument name
        bytes({0, 0xC0, 0}) +                                // program 1
        bytes({0, 0x90, 60, 80}) +                           // mf
        bytes({0x87, 0x40, 0x80, 60, 64}) +                  // 960 ticks later
        bytes({0x96, 0x40, 0xFF, 0x2F, 0});
    const auto result = exportMidi(song);
    CHECK(result.data == expected);
    CHECK(result.warnings.empty());
}

TEST_CASE("MIDI export presses and lifts the sustain pedal", "[io][midi]") {
    // ADR-0092: controller 64 at 127 where the pedal goes down and at 0 where
    // it comes up, after the notes struck there; a change lifts it and
    // presses it again at once.
    Song song = pianoSong(1);
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {noteBeat(Duration(NoteValue::Quarter), 60), noteBeat(Duration(NoteValue::Quarter), 62),
             noteBeat(Duration(NoteValue::Half), 64)};
    beats[0].effects.pedal = beats[1].effects.pedal = Pedal::Down;
    beats[2].effects.pedal = Pedal::Change;
    const auto result = exportMidi(song);
    CHECK(result.warnings.empty());
    CHECK(result.data.contains(bytes({0, 0x90, 60, 80, 0, 0xB0, 64, 127})));
    // At 1920: 62 off, 64 on, the pedal up and down (running status).
    CHECK(result.data.contains(bytes({0, 0x90, 64, 80, 0, 0xB0, 64, 0, 0, 64, 127})));
    // At 3840, with the end of the note.
    CHECK(result.data.contains(bytes({0x8F, 0x00, 0x80, 64, 64, 0, 0xB0, 64, 0})));
}

TEST_CASE("MIDI export picks a division that keeps every tuplet exact", "[io][midi]") {
    Song song = pianoSong(1);
    const Duration septuplet(NoteValue::Sixteenth, 0, Tuplet(7, 4));
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    for (int i = 0; i < 7; ++i) {
        beats.push_back(noteBeat(septuplet, 60 + i));
    }
    const auto result = exportMidi(song);
    CHECK(division(result.data) == 6720); // 960 x 7
    CHECK(result.warnings.empty());

    // 7 x 11 x 13 does not fit in 15 bits: the base division, rounded.
    beats.clear();
    beats.push_back(noteBeat(Duration(NoteValue::Quarter, 0, Tuplet(7, 4)), 60));
    beats.push_back(noteBeat(Duration(NoteValue::Quarter, 0, Tuplet(11, 8)), 62));
    beats.push_back(noteBeat(Duration(NoteValue::Quarter, 0, Tuplet(13, 8)), 64));
    const auto rounded = exportMidi(song);
    CHECK(division(rounded.data) == 960);
    CHECK(ghostnote::core::toStrings(rounded.warnings) ==
          std::vector<std::string>{"times rounded to 960 ticks per quarter note"});
}

TEST_CASE("MIDI export plays a triplet feel's pairs long and short", "[io][midi][feel]") {
    // ADR-0104: two swung eighths and a quarter, exact at 960 ticks a quarter;
    // read back, the pair is the triplet quarter and eighth it was played as.
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    const Duration eighth(NoteValue::Eighth);
    song.track(0).staff(0).measure(0).voices[0].beats = {noteBeat(eighth, 60), noteBeat(eighth, 62),
                                                         noteBeat(Duration(NoteValue::Quarter), 64),
                                                         noteBeat(Duration(NoteValue::Half), 65)};
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    CHECK(division(exported.data) == 960);
    const ImportResult back = reimport(song);
    const auto& beats = back.song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 4);
    CHECK(beats[0].duration.length() == Fraction(1, 6));
    CHECK(beats[1].duration.length() == Fraction(1, 12));
    CHECK(beats[2].duration.length() == Fraction(1, 4));
}

TEST_CASE("MIDI export leaves a triplet even under a triplet feel", "[io][midi][feel]") {
    // ADR-0104: the pair after the triplet swings, the triplet does not.
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    const Duration third(NoteValue::Eighth, 0, Tuplet(3, 2));
    const Duration eighth(NoteValue::Eighth);
    song.track(0).staff(0).measure(0).voices[0].beats = {noteBeat(third, 60), noteBeat(third, 62),
                                                         noteBeat(third, 64), noteBeat(eighth, 65),
                                                         noteBeat(eighth, 67)};
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    CHECK(division(exported.data) == 960);
    const ImportResult back = reimport(song);
    const auto notes = ghostnote::core::soundingNotes(back.song);
    REQUIRE(notes.size() == 5);
    CHECK(notes[1].start == Fraction(1, 12));
    CHECK(notes[2].start == Fraction(1, 6));
    CHECK(notes[3].start == Fraction(1, 4));
    CHECK(notes[4].start == Fraction(5, 12));
}

TEST_CASE("MIDI export leaves the gap before a tied measure silent", "[io][midi][integrity]") {
    Song song = pianoSong(2);
    Staff& staff = song.track(0).staff(0);
    const auto note = Note{.pitch = Pitch::fromMidi(60)};
    const Duration quarter(NoteValue::Quarter);
    staff.measure(0).voices[0].beats = {Beat{.duration = quarter, .notes = {note}}};
    staff.measure(1).voices[0].beats = {Beat{.duration = quarter, .notes = {note}}};
    staff.measure(1).voices[0].beats.front().notes.front().effects.tiedFromPrevious = true;
    const auto exported = exportMidi(song);
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    const auto notes = ghostnote::core::soundingNotes(imported->song);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].length == Fraction(1, 4));
    CHECK(notes[1].start == Fraction(1));
}

TEST_CASE("MIDI export swings the pedal and mix changes as it swings notes", "[io][midi][feel]") {
    // ADR-0104: what a measure times plays with its triplet feel, as playback
    // plays it (audio::Sequence): the pedal and a mix change on the second
    // eighth of a swung pair come with that eighth, at two thirds of a quarter.
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    const Duration eighth(NoteValue::Eighth);
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {noteBeat(eighth, 60), noteBeat(eighth, 62), noteBeat(Duration(NoteValue::Quarter), 64),
             noteBeat(Duration(NoteValue::Half), 65)};
    beats[1].effects.pedal = Pedal::Down;
    song.setMixChanges(0, {{.measure = 0, .offset = Fraction(1, 8), .value = 0.5}});
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    REQUIRE(division(exported.data) == 960);
    constexpr int kSustain = 64;
    constexpr int kVolume = 7;
    CHECK(controllerTicks(exported.data, kSustain, 127) == std::vector<std::int64_t>{640});
    CHECK(controllerTicks(exported.data, kSustain, 0) == std::vector<std::int64_t>{960});
    CHECK(controllerTicks(exported.data, kVolume, 64) == std::vector<std::int64_t>{640});
}

TEST_CASE("MIDI export retriggers a key struck again while it sounds", "[io][midi]") {
    Song song = pianoSong(1);
    auto& measure = song.track(0).staff(0).measure(0);
    measure.voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 60)};
    measure.voices[1].beats = {rest(Duration(NoteValue::Half)),
                               noteBeat(Duration(NoteValue::Quarter), 60),
                               rest(Duration(NoteValue::Quarter))};
    const std::string data = exportMidi(song).data;
    // On at 0; off and on again at 1920; off once, at 3840 (when the longer note ends).
    const std::string notes = bytes({0, 0x90, 60, 80}) + bytes({0x8F, 0x00, 0x80, 60, 64}) +
                              bytes({0, 0x90, 60, 80}) + bytes({0x8F, 0x00, 0x80, 60, 64});
    CHECK(data.contains(notes));
}

TEST_CASE("MIDI export lists what MIDI cannot hold", "[io][midi]") {
    Song song;
    song.info().title = "Kept";
    song.info().artist = "Dropped";
    song.setStartTempo(Tempo(60, Duration(NoteValue::Quarter, 1)));
    song.appendMeasures(2);
    const std::size_t guitar = song.addTrack(presetTrack("electric-guitar"));
    auto& staff = song.track(guitar).staff(0);
    Note bent = staff.frettedNote(2, 7);
    bent.effects.bend = ghostnote::core::BendCurve::bend(200);
    Note muted = staff.frettedNote(6, 0);
    muted.effects.palmMute = true;
    staff.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {bent}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {muted}}};
    staff.measure(1).voices[0].beats[1].graces = {ghostnote::core::Grace{
        .duration = Duration(NoteValue::Eighth), .notes = {staff.frettedNote(6, 2)}}};
    song.addTrack(Track(
        "Banjo", Instrument{.name = "Banjo", .kind = InstrumentKind::Fretted, .midiProgram = 105},
        {Staff{}}));
    const auto result = exportMidi(song);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "song info other than the title and copyright dropped",
              "tempos in beat units other than the quarter note written in quarter notes "
              "(measure 1)",
              "Electric Guitar: fret positions dropped (3 times, first in measure 2)",
              "Electric Guitar: bends dropped (measure 2)",
              "Electric Guitar: palm mutes dropped (measure 2)",
              "Banjo: fretted instrument read back as pitched"});
    // The tempo still sounds the same: a dotted quarter at 60 is a quarter at 90.
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    CHECK(imported->song.startTempo() == Tempo(90));
}

TEST_CASE("MIDI export reports a tempo change at the very start", "[io][midi]") {
    Song song = pianoSong(1);
    song.setStartTempo(Tempo(100));
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction(0), .tempo = Tempo(70)});
    const auto result = exportMidi(song);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "a tempo change at the start replaces the start tempo (measure 1)"});
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    CHECK(imported->song.startTempo() == Tempo(70));
    CHECK(imported->song.measureHeader(0).tempoChanges.empty());
}

TEST_CASE("MIDI export steps a gradual tempo change along the way", "[io][midi]") {
    // ADR-0082: MIDI holds tempos at points only, so the ramp goes in steps of a
    // sixteenth, each as long as that stretch of the ramp.
    Song song = pianoSong(2);
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(100), .gradual = true});
    song.measureHeader(1).tempoChanges.push_back(TempoChange{.tempo = Tempo(140)});
    const auto result = exportMidi(song);
    CHECK(result.warnings.empty());
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const auto& steps = imported->song.measureHeader(0).tempoChanges;
    REQUIRE(steps.size() == 8);
    CHECK(steps[0].offset == Fraction(1, 2));
    CHECK(steps[7].offset == Fraction(15, 16));
    CHECK(steps[0].tempo.bpm() > 100.0);
    CHECK(steps[7].tempo.bpm() < 140.0);
    // Two quarters at 120, then quarter = 100 to 140 over two quarters: 3 ln 1.4 s
    // (to the hundredth of a BPM the importer reads tempos to).
    CHECK_THAT(imported->song.secondsAt(1), WithinAbs(1.0 + 3.0 * std::log(1.4), 1e-4));
    CHECK(imported->song.measureHeader(1).tempoChanges.front().tempo == Tempo(140));
}

TEST_CASE("MIDI export writes a gradual tempo change with nowhere to go as a sudden one",
          "[io][midi]") {
    Song song = pianoSong(2);
    song.measureHeader(1).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 4), .tempo = Tempo(90), .gradual = true});
    const auto result = exportMidi(song);
    CHECK(result.warnings.empty());
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.measureHeader(1).tempoChanges.size() == 1);
    CHECK(imported->song.measureHeader(1).tempoChanges[0].tempo == Tempo(90));
}

TEST_CASE("MIDI export holds nothing for a fermata past the end of its measure", "[io][midi]") {
    // As playback does: the measure the note sounds over keeps its own time.
    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    const Beat quarter = noteBeat(Duration(NoteValue::Quarter), 60);
    Beat held = noteBeat(Duration(NoteValue::Quarter), 64);
    held.effects.fermata = ghostnote::core::Fermata::Long;
    staff.measure(0).voices[0].beats = {quarter, quarter, quarter, quarter, held};
    staff.measure(1).voices[0].beats = {quarter, quarter, quarter, quarter};
    const auto imported = importMidi(bytesOf(exportMidi(song).data));
    REQUIRE(imported.has_value());
    CHECK(imported->song.measureHeader(0).tempoChanges.empty());
    CHECK(imported->song.measureHeader(1).tempoChanges.empty());
    CHECK_THAT(imported->song.durationSeconds(), WithinAbs(4.0, 1e-9));
}

TEST_CASE("MIDI export plays what fermatas hold at a slower tempo", "[io][midi]") {
    // ADR-0085: MIDI has no fermatas, so the stretch a fermata holds is
    // written at its tempo divided by the stretch, and the tempo comes back
    // after it; read back, the song lasts as long.
    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    Beat held = noteBeat(Duration(NoteValue::Half), 64);
    held.effects.fermata = ghostnote::core::Fermata::Normal;
    staff.measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Quarter), 60),
                                        noteBeat(Duration(NoteValue::Quarter), 62), held};
    staff.measure(1).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 65)};
    const auto result = exportMidi(song);
    CHECK(result.warnings.empty());
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const Song& back = imported->song;
    REQUIRE(back.measureHeader(0).tempoChanges.size() == 1);
    CHECK(back.measureHeader(0).tempoChanges[0].offset == Fraction(1, 2));
    CHECK(back.measureHeader(0).tempoChanges[0].tempo == Tempo(60));
    REQUIRE(back.measureHeader(1).tempoChanges.size() == 1);
    CHECK(back.measureHeader(1).tempoChanges[0].tempo == Tempo(120));
    CHECK_THAT(back.durationSeconds(), WithinAbs(5.0, 1e-9)); // 1 s, 2 s held, 2 s

    // In a gradual tempo change the steps under the fermata are stretched too.
    song.measureHeader(0).tempoChanges = {
        TempoChange{.offset = Fraction(0), .tempo = Tempo(100), .gradual = true}};
    song.measureHeader(1).tempoChanges = {TempoChange{.tempo = Tempo(140)}};
    const auto ramp = importMidi(bytesOf(exportMidi(song).data));
    REQUIRE(ramp.has_value());
    CHECK_THAT(ramp->song.secondsAt(1), WithinAbs(song.secondsAt(1), 1e-4));
    CHECK_THAT(ramp->song.durationSeconds(), WithinAbs(song.durationSeconds(), 1e-4));
}

TEST_CASE("MIDI export writes repeats and jumps as they are played", "[io][midi]") {
    // ADR-0083: MIDI has no repeats, so the file holds the measures in play
    // order, the way playback and audio render go through them.
    Song song = pianoSong(4);
    auto& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < 4; ++m) {
        staff.measure(m).voices[0].beats = {
            noteBeat(Duration(NoteValue::Whole), std::array{60, 62, 64, 65}[m])};
    }
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(80)});
    song.measureHeader(1).section = "Verse";
    song.measureHeader(2).alternateEndings = 0b01;
    song.measureHeader(2).repeatTimes = 2;
    song.measureHeader(3).alternateEndings = 0b10;
    song.measureHeader(3).timeSignature = TimeSignature(3, 4);
    staff.measure(3).voices[0].beats = {noteBeat(Duration(NoteValue::Half, 1), 65)};

    const auto result = exportMidi(song);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"repeats and jumps written as played"});
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const Song& played = imported->song;
    REQUIRE(played.measureCount() == 6); // 1, 2, first ending, 1, 2, second ending
    std::vector<std::pair<Fraction, int>> notes;
    for (const auto& note : ghostnote::core::soundingNotes(played)) {
        notes.emplace_back(note.start, note.key);
    }
    CHECK(notes == std::vector<std::pair<Fraction, int>>{{Fraction(0), 60},
                                                         {Fraction(1), 62},
                                                         {Fraction(2), 64},
                                                         {Fraction(3), 60},
                                                         {Fraction(4), 62},
                                                         {Fraction(5), 65}});
    // Each pass keeps its tempo change; going back to the start sets the tempo
    // in force there again.
    CHECK(played.measureHeader(1).tempoChanges.size() == 1);
    REQUIRE(played.measureHeader(3).tempoChanges.size() == 1);
    CHECK(played.measureHeader(3).tempoChanges[0].offset == Fraction(0));
    CHECK(played.measureHeader(3).tempoChanges[0].tempo == Tempo(120));
    CHECK(played.measureHeader(4).tempoChanges.size() == 1);
    CHECK(played.measureHeader(5).timeSignature == TimeSignature(3, 4));
    CHECK(played.measureHeader(4).section == "Verse");
    // 2 s, 1 + 1.5 s, 3 s, again 2 s and 2.5 s, then three quarters at 80.
    CHECK_THAT(played.secondsAt(played.measureCount()), WithinAbs(14.25, 1e-9));
}

TEST_CASE("MIDI export keeps the timing of a gradual tempo change over a repeat", "[io][midi]") {
    // A ramp from a triplet offset of measure 1 to measure 3, with measures 2 and 3
    // repeated: the second time, the music lands in the ramp off its sixteenths.
    Song song = pianoSong(3);
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 3), .tempo = Tempo(100), .gradual = true});
    song.measureHeader(2).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 4), .tempo = Tempo(140)});
    song.measureHeader(1).repeatStart = true;
    song.measureHeader(2).repeatTimes = 2;
    const auto result = exportMidi(song);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"repeats and jumps written as played"});
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const Song& played = imported->song;
    REQUIRE(played.measureCount() == 5);
    // Each measure lasts as long as written, in every pass (to the hundredth of a
    // BPM the importer reads the steps to).
    const auto lasts = [](const Song& s, std::size_t m) {
        return s.secondsAt(m + 1) - s.secondsAt(m);
    };
    const std::array<std::size_t, 5> order{0, 1, 2, 1, 2};
    for (std::size_t k = 0; k < order.size(); ++k) {
        CHECK_THAT(lasts(played, k), WithinAbs(lasts(song, order[k]), 1e-4));
    }
}

TEST_CASE("MIDI export of a song played straight through warns of nothing", "[io][midi]") {
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true; // a start repeat alone is played once
    const auto result = exportMidi(song);
    CHECK(result.warnings.empty());
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    CHECK(imported->song.measureCount() == 2);
}

TEST_CASE("MIDI export gives drums channel 10 and skips it for other tracks", "[io][midi]") {
    Song song;
    song.appendMeasures(1);
    for (int t = 0; t < 10; ++t) {
        song.addTrack(presetTrack("flute"));
    }
    song.addTrack(presetTrack("drum-kit"));
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.track(t).staff(0).measure(0).voices[0].beats = {
            noteBeat(Duration(NoteValue::Whole), t == 10 ? 38 : 60 + static_cast<int>(t))};
    }
    const std::string data = exportMidi(song).data;
    // The tenth flute plays on channel 11 (status 0x9A); the drums on channel 10.
    CHECK(data.contains(bytes({0x00, 0x9A, 69, 80})));
    CHECK(data.contains(bytes({0x00, 0x99, 38, 80})));
    const auto imported = importMidi(bytesOf(data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 11);
    CHECK(imported->song.track(10).instrument().kind == InstrumentKind::Percussion);
}

TEST_CASE("MIDI keeps the key of a drum on one of its kit's own", "[io][midi][drums]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(presetTrack("drum-kit"));
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole),
             .notes = {{.pitch = Pitch::fromMidi(99), .drumArticulation = 92}}}};
    const auto exported = exportMidi(song);
    CHECK(exported.data.contains(bytes({0x99, 99})));
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats.at(0).notes.at(0).pitch.midiNumber() == 99);
}

TEST_CASE("MIDI has how far open each hi-hat is on controller 4", "[io][midi][drums]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(presetTrack("drum-kit"));
    const auto hat = [](int key, int pedal) {
        Note note{.pitch = Pitch::fromMidi(key), .drumArticulation = 42};
        ghostnote::core::setHatPedal(note, {static_cast<std::int8_t>(pedal)});
        return note;
    };
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    const auto quarter = [](Note note) {
        return Beat{.duration = Duration(NoteValue::Quarter), .notes = {std::move(note)}};
    };
    beats = {quarter(hat(42, 70)), quarter(hat(18, 70)), quarter(ghostnote::core::drumNote(46)),
             quarter(hat(46, 127))};
    const auto written = song.track(0).staff(0).measure(0);
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    // Just before its hat, once while it does not move, and a plain one's too.
    CHECK(exported.data.contains(bytes({0xB9, 4, 70, 0, 0x99, 42})));
    CHECK_FALSE(exported.data.contains(bytes({0xB9, 4, 70, 0, 0x99, 18})));
    CHECK(exported.data.contains(bytes({0xB9, 4, 32, 0, 0x99, 46})));
    CHECK(exported.data.contains(bytes({0xB9, 4, 127, 0, 0x99, 46})));
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    const auto& read = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(read.size() == 4);
    CHECK(read[0].notes == written.voices[0].beats[0].notes);
    CHECK(read[1].notes == written.voices[0].beats[1].notes);
    CHECK(read[2].notes.at(0) == hat(46, 32));
    CHECK(read[3].notes == written.voices[0].beats[3].notes);
    // One that closes while it rings goes a value at a time, the last before its
    // note ends (ADR-0511).
    Note closing = hat(46, 100);
    ghostnote::core::setHatPedal(closing, {.value = 100, .to = 120});
    beats = {quarter(closing), quarter(hat(42, 100))};
    const auto moving = exportMidi(song);
    CHECK(moving.data.contains(bytes({0xB9, 4, 100, 0, 0x99, 46})));
    CHECK(moving.data.contains(bytes({0xB9, 4, 101})));
    for (int pedal = 102; pedal <= 120; ++pedal) { // the status is not said again
        CHECK(moving.data.contains(bytes({4, pedal})));
    }
    CHECK(moving.data.contains(bytes({4, 120, 0, 0x89, 46})));
    const auto moved = importMidi(bytesOf(moving.data));
    REQUIRE(moved.has_value());
    const auto& went = moved->song.track(0).staff(0).measure(0).voices[0].beats;
    CHECK(went.at(0).notes.at(0) == closing);
    CHECK(went.at(1).notes.at(0) == hat(42, 100));
    // Without a value nothing is told, and nothing is read.
    beats = {quarter(ghostnote::core::drumNote(42))};
    const auto plain = exportMidi(song);
    CHECK_FALSE(plain.data.contains(bytes({0xB9, 4})));
    const auto again = importMidi(bytesOf(plain.data));
    REQUIRE(again.has_value());
    CHECK(again->song.track(0).staff(0).measure(0).voices[0].beats.at(0).notes.at(0) ==
          ghostnote::core::drumNote(42));
}

TEST_CASE("MIDI of an electronic kit has its hi-hat's pedal in a track of its own",
          "[io][midi][drums]") {
    // Bow closed, edge closed, bow open, edge open: 42, 22, 46 and 26. The kit's
    // pedal goes from 0 to 90, and a snare is not a hi-hat.
    const std::string pedal =
        bytes({0, 0xB9, 4, 90, 0x86, 0, 0xB9, 4, 60, 0x86, 0, 0xB9, 4, 0, 0, 0xFF, 0x2F, 0});
    std::string notes;
    for (const int key : {42, 22, 46, 26}) {
        notes += bytes({0, 0x99, key, 100, 0x83, 0, 0x89, key, 0});
    }
    notes += bytes({0, 0x99, 38, 100, 0x83, 0, 0x89, 38, 0, 0, 0xFF, 0x2F, 0});
    const auto chunk = [](const std::string& body) {
        return "MTrk" + bytes({0, 0, 0, static_cast<int>(body.size())}) + body;
    };
    const std::string file =
        "MThd" + bytes({0, 0, 0, 6, 0, 1, 0, 2, 1, 0x80}) + chunk(pedal) + chunk(notes);
    // Another program's file, that sets the controller to 0 and no more, tells
    // of no pedal: its closed hi-hat stays closed.
    const std::string setUp =
        "MThd" + bytes({0, 0, 0, 6, 0, 0, 0, 1, 1, 0x80}) +
        chunk(bytes({0, 0xB9, 4, 0, 0, 0x99, 42, 100, 0x83, 0, 0x89, 42, 0, 0, 0xFF, 0x2F, 0}));
    const auto plain = importMidi(bytesOf(setUp));
    REQUIRE(plain.has_value());
    const Note& closed = plain->song.track(0).staff(0).measure(0).voices[0].beats.at(0).notes.at(0);
    CHECK(ghostnote::core::drumId(closed) == 42);
    CHECK_FALSE(closed.effects.hatPedal.isSet());

    const auto imported = importMidi(bytesOf(file));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    std::vector<std::array<int, 3>> hats;
    const Staff& staff = imported->song.track(0).staff(0);
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        for (const Beat& beat : staff.measure(m).voices[0].beats) {
            for (const Note& note : beat.notes) {
                hats.push_back({note.pitch.midiNumber(), ghostnote::core::drumId(note),
                                note.effects.hatPedal.value});
            }
        }
    }
    CHECK(hats == std::vector<std::array<int, 3>>{
                      {42, 42, 90}, {46, 42, 90}, {42, 92, 60}, {46, 92, 60}, {38, 38, -1}});
}

TEST_CASE("MIDI keeps a drum stroke that General MIDI has a key for", "[io][midi][drums]") {
    // A shaker sounds key 70 and a surdo key 41; each has a key of its own (ADR-0470).
    using ghostnote::core::drumNote;
    Song song;
    song.appendMeasures(1);
    song.addTrack(presetTrack("drum-kit"));
    const Duration quarter(NoteValue::Quarter);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = quarter, .notes = {drumNote(82)}},
        Beat{.duration = quarter, .notes = {drumNote(86)}},
        Beat{.duration = quarter, .notes = {drumNote(38)}},
        Beat{.duration = quarter, .notes = {drumNote(91)}}};
    const auto exported = exportMidi(song);
    CHECK(exported.data.contains(bytes({0x99, 82, 80})));
    CHECK_FALSE(exported.data.contains(bytes({0x99, 70, 80})));
    // A rimshot has none: it is written as the key it sounds, and that is told.
    CHECK(std::ranges::any_of(ghostnote::core::toStrings(exported.warnings), [](const auto& loss) {
        return loss.contains("drum strokes written as the key they sound");
    }));

    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 4);
    CHECK(ghostnote::core::drumId(beats[0].notes.at(0)) == 82);
    CHECK(beats[0].notes[0].pitch == drumNote(82).pitch);
    CHECK(ghostnote::core::drumId(beats[1].notes.at(0)) == 86);
    CHECK(ghostnote::core::drumId(beats[2].notes.at(0)) == 38);
    CHECK(ghostnote::core::drumId(beats[3].notes.at(0)) == 40);
}

TEST_CASE("MIDI export warns that drum tracks with different mixes share channel 10",
          "[io][midi]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(presetTrack("drum-kit"));
    song.addTrack(presetTrack("drum-kit"));
    const auto warned = [&song] {
        const auto warnings = ghostnote::core::toStrings(exportMidi(song).warnings);
        return std::ranges::any_of(warnings, [](const std::string& warning) {
            return warning.contains("drum tracks with different kits or mixes");
        });
    };
    CHECK_FALSE(warned());
    song.track(0).setMix(TrackMix{.volume = 0.2});
    CHECK(warned());
    song.track(1).setMix(TrackMix{.volume = 0.2});
    CHECK_FALSE(warned());
    const ghostnote::core::MixChange pan{.parameter = ghostnote::core::MixParameter::Pan,
                                         .value = 0.5};
    song.setMixChanges(1, {pan});
    CHECK(warned());
    // The same changes lose nothing, and MIDI writes no delay send here.
    song.setMixChanges(
        0, {pan, {.parameter = ghostnote::core::MixParameter::DelaySend, .value = 0.5}});
    CHECK_FALSE(warned());
}

TEST_CASE("MIDI files are written atomically", "[io][midi]") {
    const auto folder = ghostnote::testing::temporaryPath("ghostnote-midi-test");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    Song song = pianoSong(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 64)};
    const auto path = folder / "song.mid";
    CHECK(ghostnote::io::exportMidiFile(song, path).empty());
    const auto imported = ghostnote::io::importMidiFile(path);
    REQUIRE(imported.has_value());
    CHECK(keysOf(imported->song.track(0).staff(0).measure(0).voices[0]) == std::vector<int>{64});
    CHECK_FALSE(std::filesystem::exists(folder / "song.mid.saving"));
    const auto missing = folder / "no-such-folder" / "song.mid";
    CHECK_THROWS_AS(ghostnote::io::exportMidiFile(song, missing), std::runtime_error);
    CHECK_FALSE(std::filesystem::exists(missing));
    std::filesystem::remove_all(folder);
}

// ---- Import ------------------------------------------------------------------

TEST_CASE("MIDI import gives back a song written the way the importer writes", "[io][midi]") {
    Song song;
    song.info().title = "Round trip";
    song.info().copyright = "CC0";
    song.setStartTempo(Tempo(96));
    song.appendMeasures(4);
    song.measureHeader(0).keySignature = KeySignature(1, KeyMode::Major);
    song.measureHeader(1) = song.measureHeader(0).continuation();
    song.measureHeader(1).tempoChanges.push_back({.offset = Fraction(1, 2), .tempo = Tempo(132.5)});
    song.measureHeader(2).timeSignature = TimeSignature(3, 4);
    song.measureHeader(2).keySignature = KeySignature(-5, KeyMode::Minor);
    song.measureHeader(3) = song.measureHeader(2).continuation();
    song.measureHeader(3).timeSignature = TimeSignature(6, 8);
    // Sections are markers at their measures (ADR-0062).
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Chorus";
    const std::size_t piano = song.addTrack(presetTrack("piano"));
    const std::size_t guitar = song.addTrack(presetTrack("electric-guitar"));
    const std::size_t drums = song.addTrack(presetTrack("drum-kit"));
    const std::size_t trumpet = song.addTrack(presetTrack("trumpet"));

    const Duration whole(NoteValue::Whole);
    const Duration half(NoteValue::Half);
    const Duration dottedHalf(NoteValue::Half, 1);
    const Duration quarter(NoteValue::Quarter);
    const Duration dottedQuarter(NoteValue::Quarter, 1);
    const Duration eighth(NoteValue::Eighth);
    const Duration dottedEighth(NoteValue::Eighth, 1);
    const Duration sixteenth(NoteValue::Sixteenth);
    const Duration triplet(NoteValue::Eighth, 0, Tuplet(3, 2));
    const Duration quintuplet(NoteValue::Sixteenth, 0, Tuplet(5, 4));
    // Pitches spelled in the key of their measure, as the importer spells them.
    const auto k = [&song](std::size_t m, int midi) {
        return song.measureHeader(m).keySignature.spell(midi);
    };

    auto& treble = song.track(piano).staff(0);
    treble.measure(0).voices[0].beats = {
        chordBeat(quarter, {k(0, 67)}), chordBeat(eighth, {k(0, 69)}),
        chordBeat(eighth, {k(0, 71)}), chordBeat(half, {k(0, 79), k(0, 74)}, false, Dynamic::FF)};
    treble.measure(1).voices[0].beats = {
        chordBeat(triplet, {k(1, 72)}), chordBeat(triplet, {k(1, 74)}),
        chordBeat(triplet, {k(1, 76)}), rest(quarter), chordBeat(half, {k(1, 79)})};
    treble.measure(2).voices[0].beats = {
        chordBeat(quarter, {k(2, 79)}, true), chordBeat(dottedEighth, {k(2, 77)}),
        chordBeat(sixteenth, {k(2, 75)}), chordBeat(quarter, {k(2, 73)})};
    treble.measure(3).voices[0].beats = {
        chordBeat(eighth, {k(3, 70)}), chordBeat(eighth, {k(3, 72)}), chordBeat(eighth, {k(3, 73)}),
        chordBeat(dottedQuarter, {k(3, 75)})};
    auto& bass = song.track(piano).staff(1);
    bass.measure(0).voices[0].beats = {chordBeat(whole, {k(0, 43)})};
    bass.measure(1).voices[0].beats = {chordBeat(half, {k(1, 48)}), chordBeat(half, {k(1, 50)})};
    bass.measure(2).voices[0].beats = {chordBeat(dottedHalf, {k(2, 46)})};
    bass.measure(3).voices[0].beats = {chordBeat(dottedQuarter, {k(3, 41)}),
                                       chordBeat(dottedQuarter, {k(3, 46)})};
    // The sustain pedal down from measure 2, changed in its middle and held to
    // the end (ADR-0092).
    bass.measure(1).voices[0].beats[0].effects.pedal = Pedal::Down;
    bass.measure(1).voices[0].beats[1].effects.pedal = Pedal::Change;
    bass.measure(2).voices[0].beats[0].effects.pedal = Pedal::Down;
    for (Beat& beat : bass.measure(3).voices[0].beats) {
        beat.effects.pedal = Pedal::Down;
    }

    auto& strings = song.track(guitar).staff(0);
    strings.measure(0).voices[0].beats = {
        chordBeat(eighth, {k(0, 64)}), chordBeat(eighth, {k(0, 67)}),
        chordBeat(dottedQuarter, {k(0, 69)}), chordBeat(eighth, {k(0, 71)}), rest(quarter)};
    auto& m1 = strings.measure(1).voices[0].beats;
    for (const int midi : {64, 66, 67, 69, 71}) {
        m1.push_back(chordBeat(quintuplet, {k(1, midi)}));
    }
    m1.push_back(chordBeat(quarter, {k(1, 67)}));
    m1.push_back(chordBeat(half, {k(1, 64), k(1, 59), k(1, 52)}));

    auto& kit = song.track(drums).staff(0).measure(0);
    for (int i = 0; i < 8; ++i) {
        std::vector<Pitch> hit{Pitch::fromMidi(42)};
        if (i == 2 || i == 6) {
            hit.push_back(Pitch::fromMidi(38));
        }
        kit.voices[0].beats.push_back(chordBeat(eighth, hit));
    }
    kit.voices[1].beats = {chordBeat(quarter, {Pitch::fromMidi(36)}), rest(quarter),
                           chordBeat(quarter, {Pitch::fromMidi(36)}), rest(quarter)};

    song.track(trumpet).staff(0).measure(3).voices[0].beats = {
        chordBeat(dottedQuarter, {k(3, 72)}), chordBeat(dottedQuarter, {k(3, 74)})};

    REQUIRE(exportMidi(song).warnings.empty());
    // The guitar's notes come back on the strings tablature shows them on.
    REQUIRE(ghostnote::core::giveStrings(song).empty());
    const ImportResult imported = reimport(song);
    CHECK(imported.warnings.empty());
    CHECK(imported.song.info() == song.info());
    CHECK(imported.song.startTempo() == song.startTempo());
    REQUIRE(imported.song.measureCount() == song.measureCount());
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        CHECK(imported.song.measureHeader(m) == song.measureHeader(m));
    }
    REQUIRE(imported.song.trackCount() == song.trackCount());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        INFO("track " << t);
        CHECK(imported.song.track(t).name() == song.track(t).name());
        CHECK(imported.song.track(t).instrument() == song.track(t).instrument());
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                INFO("staff " << s << ", measure " << m);
                INFO("imported: " << describe(imported.song.track(t).staff(s).measure(m)));
                INFO("expected: " << describe(song.track(t).staff(s).measure(m)));
                CHECK(imported.song.track(t).staff(s).measure(m) ==
                      song.track(t).staff(s).measure(m));
            }
        }
    }
    CHECK(imported.song == song);
}

TEST_CASE("MIDI import clamps a tempo out of range and says so, as every format does",
          "[io][midi]") {
    // ADR-0393: MIDI holds tempos from about 3.6 to 60 million bpm; the song
    // holds 10 to 999. Those outside are clamped, and the import says so.
    const auto tempo = [](std::int64_t tick, int micros) {
        return Event{tick, bytes({0xFF, 0x51, 3, (micros >> 16) & 0xFF, (micros >> 8) & 0xFF,
                                  micros & 0xFF})};
    };
    const std::string file =
        smf(0, 480, {{tempo(0, 0xFFFFFF), on(0, 0, 60), tempo(1920, 50'000), off(3840, 0, 60)}});
    const auto imported = importMidi(bytesOf(file));
    REQUIRE(imported.has_value());
    CHECK(imported->song.startTempo() == Tempo(Tempo::kMinBpm));
    REQUIRE(imported->song.measureCount() == 2);
    CHECK(imported->song.measureHeader(1).tempoChanges ==
          std::vector{TempoChange{.tempo = Tempo(Tempo::kMaxBpm)}});
    CHECK(std::ranges::count(ghostnote::core::toStrings(imported->warnings),
                             "tempos outside 10-999 bpm clamped (2 times, first in measure 1)") ==
          1);
}

TEST_CASE("MIDI import quantizes played music to the written rhythm", "[io][midi]") {
    // A flute plays a quarter, two eighths, an eighth-note triplet and a quarter
    // at 480 ticks per quarter, early or late by up to 15 ticks, releasing early.
    const std::vector<std::pair<int, int>> times{
        {0, 410}, {492, 690}, {708, 935}, {962, 1100}, {1125, 1265}, {1271, 1420}, {1450, 1880}};
    std::vector<Event> notes;
    int key = 72;
    for (const auto& [start, end] : times) {
        notes.push_back(on(start, 0, key));
        notes.push_back(off(end, 0, key));
        ++key;
    }
    std::ranges::stable_sort(notes, {}, &Event::tick);
    std::vector<Event> events{program(0, 0, 73)};
    events.insert(events.end(), notes.begin(), notes.end());

    const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
    REQUIRE(imported.has_value());
    const Song& song = imported->song;
    REQUIRE(song.measureCount() == 1);
    REQUIRE(song.trackCount() == 1);
    CHECK(song.track(0).instrument().name == "Flute");
    const auto& voice = song.track(0).staff(0).measure(0).voices[0];
    const Duration triplet(NoteValue::Eighth, 0, Tuplet(3, 2));
    CHECK(durationsOf(voice) == std::vector<Duration>{Duration(NoteValue::Quarter),
                                                      Duration(NoteValue::Eighth),
                                                      Duration(NoteValue::Eighth), triplet, triplet,
                                                      triplet, Duration(NoteValue::Quarter)});
    CHECK(keysOf(voice) == std::vector<int>{72, 73, 74, 75, 76, 77, 78});
    CHECK(imported->warnings.empty());
}

TEST_CASE("MIDI import reads the exact rhythm of notes that end early", "[io][midi]") {
    // Notation programs lift each note a little before the next one starts: a
    // quintuplet, a septuplet, sixteen 64ths and a quarter, on the grid.
    std::vector<Event> events{program(0, 0, 73)};
    int key = 60;
    std::int64_t beat = 0;
    for (const int parts : {5, 7, 16, 1}) {
        for (int i = 0; i < parts; ++i) {
            const std::int64_t start = beat + (i * 480 / parts);
            events.push_back(on(start, 0, key));
            events.push_back(off(start + (480 / parts * 19 / 20) - 1, 0, key));
            key = key == 71 ? 60 : key + 1;
        }
        beat += 480;
    }
    const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
    REQUIRE(imported.has_value());
    std::vector<Duration> expected(5, Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4)));
    expected.insert(expected.end(), 7, Duration(NoteValue::Sixteenth, 0, Tuplet(7, 4)));
    expected.insert(expected.end(), 16, Duration(NoteValue::SixtyFourth));
    expected.push_back(Duration(NoteValue::Quarter));
    CHECK(durationsOf(imported->song.track(0).staff(0).measure(0).voices[0]) == expected);
    CHECK(imported->warnings.empty());
}

TEST_CASE("MIDI import reads played eighths as eighths in a file of few ticks a quarter",
          "[io][midi]") {
    // At 96 ticks a quarter a triplet of 64ths is four ticks a note: every start
    // here is within a tick of that grid, which says nothing.
    const std::vector<std::pair<int, int>> times{{0, 42},    {45, 90},   {99, 138},  {147, 186},
                                                 {191, 230}, {237, 278}, {285, 326}, {333, 378}};
    std::vector<Event> events{program(0, 0, 73)};
    int key = 72;
    for (const auto& [start, end] : times) {
        events.push_back(on(start, 0, key));
        events.push_back(off(end, 0, key));
        ++key;
    }
    const auto imported = importMidi(bytesOf(smf(0, 96, {events})));
    REQUIRE(imported.has_value());
    CHECK(durationsOf(imported->song.track(0).staff(0).measure(0).voices[0]) ==
          std::vector<Duration>(8, Duration(NoteValue::Eighth)));
}

TEST_CASE("MIDI import keeps swung and late notes off the grids of tuplets", "[io][midi]") {
    // At 480 ticks a quarter a fine grid has a step within a tick of any of these.
    const auto written = [](const std::vector<std::pair<int, int>>& times) {
        std::vector<Event> events{program(0, 0, 73)};
        int key = 60;
        for (const auto& [start, end] : times) {
            events.push_back(on(start, 0, key));
            events.push_back(off(end, 0, key));
            ++key;
        }
        const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
        REQUIRE(imported.has_value());
        return durationsOf(imported->song.track(0).staff(0).measure(0).voices[0]);
    };
    std::vector<std::pair<int, int>> eighths;    // swung at 57 %
    std::vector<std::pair<int, int>> sixteenths; // swung at 62 %
    for (int beat = 0; beat < 1920; beat += 480) {
        eighths.insert(eighths.end(), {{beat, beat + 231}, {beat + 274, beat + 451}});
        for (const int start : {0, 149, 240, 389}) {
            sixteenths.emplace_back(beat + start, beat + start + 84);
        }
    }
    CHECK(written(eighths) == std::vector<Duration>(8, Duration(NoteValue::Eighth)));
    CHECK(written(sixteenths) ==
          std::vector<Duration>(24, Duration(NoteValue::Sixteenth, 0, Tuplet(3, 2))));
    CHECK(written({{15, 1893}}) == std::vector<Duration>{Duration(NoteValue::Whole)});
}

// The dynamic, accent and ghost flag of each note of a voice, in order.
std::vector<std::tuple<Dynamic, Accent, bool>> loudnessOf(const ghostnote::core::Voice& voice) {
    std::vector<std::tuple<Dynamic, Accent, bool>> result;
    for (const Beat& beat : voice.beats) {
        for (const Note& note : beat.notes) {
            result.emplace_back(note.effects.dynamic, note.effects.accent, note.effects.ghost);
        }
    }
    return result;
}

// A flute playing quarter notes B4 at 96 ticks per quarter, one per velocity.
std::vector<Event> quartersAt(const std::vector<int>& velocities) {
    std::vector<Event> events{program(0, 0, 73)};
    std::int64_t tick = 0;
    for (const int velocity : velocities) {
        events.push_back(on(tick, 0, 71, velocity));
        events.push_back(off(tick + 96, 0, 71));
        tick += 96;
    }
    return events;
}

TEST_CASE("MIDI import keeps velocities written from dynamics note by note", "[io][midi]") {
    // Ghostnote's own velocities, and others' within two of them (pp 33, p 49, fff 126).
    const auto imported =
        importMidi(bytesOf(smf(0, 96, {quartersAt({48, 80, 112, 96, 33, 49, 126, 64})})));
    REQUIRE(imported.has_value());
    const auto& song = imported->song;
    REQUIRE(song.measureCount() == 2);
    using T = std::tuple<Dynamic, Accent, bool>;
    CHECK(loudnessOf(song.track(0).staff(0).measure(0).voices[0]) ==
          std::vector<T>{{Dynamic::P, Accent::None, false},
                         {Dynamic::MF, Accent::None, false},
                         {Dynamic::FF, Accent::None, false},
                         {Dynamic::F, Accent::None, false}});
    CHECK(loudnessOf(song.track(0).staff(0).measure(1).voices[0]) ==
          std::vector<T>{{Dynamic::PP, Accent::None, false},
                         {Dynamic::P, Accent::None, false},
                         {Dynamic::FFF, Accent::None, false},
                         {Dynamic::MP, Accent::None, false}});
}

TEST_CASE("MIDI import reads played velocities as a dynamic per measure, accents and ghost notes",
          "[io][midi]") {
    // Measure 1 around 76: mf, the last note well above it. Measure 2 around
    // 84: still mf, the last note well below it. Measure 3 around 101: f.
    // Measure 4 around 103: still f, one note well above it, the others near.
    const auto imported = importMidi(bytesOf(
        smf(0, 96,
            {quartersAt({75, 78, 72, 105, 85, 88, 82, 50, 100, 104, 98, 102, 96, 127, 110, 70})})));
    REQUIRE(imported.has_value());
    const auto& staff = imported->song.track(0).staff(0);
    REQUIRE(imported->song.measureCount() == 4);
    using T = std::tuple<Dynamic, Accent, bool>;
    constexpr T kMf{Dynamic::MF, Accent::None, false};
    constexpr T kF{Dynamic::F, Accent::None, false};
    CHECK(loudnessOf(staff.measure(0).voices[0]) ==
          std::vector<T>{kMf, kMf, kMf, {Dynamic::MF, Accent::Accent, false}});
    CHECK(loudnessOf(staff.measure(1).voices[0]) ==
          std::vector<T>{kMf, kMf, kMf, {Dynamic::MF, Accent::None, true}});
    CHECK(loudnessOf(staff.measure(2).voices[0]) == std::vector<T>{kF, kF, kF, kF});
    CHECK(loudnessOf(staff.measure(3).voices[0]) ==
          std::vector<T>{kF, {Dynamic::F, Accent::Accent, false}, kF, kF});
}

TEST_CASE("MIDI import gives a note held over a barline the loudness it was struck with",
          "[io][midi]") {
    // At 96 ticks per quarter: three soft quarters, a loud half note from beat
    // 4 over the barline, then three loud quarters.
    std::vector<Event> events{program(0, 0, 73)};
    const std::vector<std::pair<int, int>> notes{{0, 60},   {96, 62},   {192, 58}, {288, 100},
                                                 {480, 98}, {576, 102}, {672, 99}};
    for (const auto& [tick, velocity] : notes) {
        events.push_back(on(tick, 0, 71, velocity));
        events.push_back(off(tick + (tick == 288 ? 192 : 96), 0, 71));
    }
    const auto imported = importMidi(bytesOf(smf(0, 96, {events})));
    REQUIRE(imported.has_value());
    const auto& staff = imported->song.track(0).staff(0);
    using T = std::tuple<Dynamic, Accent, bool>;
    // Measure 1 at mp: the loud note is an accent. Measure 2 at f: the held
    // note keeps mp and only sustains.
    CHECK(loudnessOf(staff.measure(0).voices[0]) ==
          std::vector<T>{{Dynamic::MP, Accent::None, false},
                         {Dynamic::MP, Accent::None, false},
                         {Dynamic::MP, Accent::None, false},
                         {Dynamic::MP, Accent::Marcato, false}});
    const auto measure2 = loudnessOf(staff.measure(1).voices[0]);
    REQUIRE(measure2.size() == 4);
    // Parenthesized so Catch::Decomposer avoids libstdc++ std::tuple operator<=> under Clang 20.
    CHECK((measure2[0] == T{Dynamic::MP, Accent::None, false}));
    CHECK(staff.measure(1).voices[0].beats[0].notes[0].effects.tiedFromPrevious);
    CHECK((measure2[1] == T{Dynamic::F, Accent::None, false}));
}

TEST_CASE("MIDI import puts held notes in their own voice", "[io][midi]") {
    // At 96 ticks per quarter: C5 held for a whole note under E5, F5 and G5.
    const std::vector<Event> events{program(0, 0, 73), on(0, 0, 72),    on(0, 0, 76),
                                    off(96, 0, 76),    on(96, 0, 77),   off(192, 0, 77),
                                    on(192, 0, 79),    off(384, 0, 79), off(384, 0, 72)};
    const auto imported = importMidi(bytesOf(smf(0, 96, {events})));
    REQUIRE(imported.has_value());
    const auto& measure = imported->song.track(0).staff(0).measure(0);
    CHECK(keysOf(measure.voices[0]) == std::vector<int>{76, 77, 79});
    CHECK(durationsOf(measure.voices[0]) == std::vector<Duration>{Duration(NoteValue::Quarter),
                                                                  Duration(NoteValue::Quarter),
                                                                  Duration(NoteValue::Half)});
    CHECK(keysOf(measure.voices[1]) == std::vector<int>{72});
    CHECK(durationsOf(measure.voices[1]) == std::vector<Duration>{Duration(NoteValue::Whole)});
    CHECK(imported->warnings.empty());
}

TEST_CASE("MIDI import keeps no measure for a release just after the last barline", "[io][midi]") {
    // At 96 ticks per quarter: a whole note released 5 ticks late (the track
    // ends there too), as played music often is.
    const std::vector<Event> late{program(0, 0, 0), on(0, 0, 60), off(389, 0, 60)};
    const auto played = importMidi(bytesOf(smf(0, 96, {late})));
    REQUIRE(played.has_value());
    CHECK(played->song.measureCount() == 1);
    CHECK(durationsOf(played->song.track(0).staff(0).measure(0).voices[0]) ==
          std::vector<Duration>{Duration(NoteValue::Whole)});

    // A note that starts after the barline, or a release a sixteenth or more
    // late, still gets its measure.
    const std::vector<Event> startsLate{program(0, 0, 0), on(0, 0, 60), off(384, 0, 60),
                                        on(386, 0, 62), off(389, 0, 62)};
    const auto second = importMidi(bytesOf(smf(0, 96, {startsLate})));
    REQUIRE(second.has_value());
    CHECK(second->song.measureCount() == 2);
    const std::vector<Event> heldOver{program(0, 0, 0), on(0, 0, 60), off(408, 0, 60)};
    const auto held = importMidi(bytesOf(smf(0, 96, {heldOver})));
    REQUIRE(held.has_value());
    CHECK(held->song.measureCount() == 2);
}

TEST_CASE("MIDI import splits a format 0 file by channel and names tracks by program",
          "[io][midi]") {
    const std::vector<Event> events{metaText(0, 0x03, "Demo"),
                                    program(0, 0, 33),
                                    program(0, 1, 0),
                                    on(0, 9, 36),
                                    on(0, 0, 40),
                                    on(0, 1, 64),
                                    on(0, 1, 48),
                                    off(480, 9, 36),
                                    off(1920, 0, 40),
                                    off(1920, 1, 64),
                                    off(1920, 1, 48)};
    const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
    REQUIRE(imported.has_value());
    const Song& song = imported->song;
    CHECK(song.info().title == "Demo");
    REQUIRE(song.trackCount() == 3);
    // Tracks in the order their channels are first used.
    CHECK(song.track(0).name() == "Electric Bass (finger)");
    CHECK(song.track(0).instrument().kind == InstrumentKind::Fretted);
    CHECK(song.track(0).staff(0).isFretted());
    CHECK(song.track(1).name() == "Acoustic Grand Piano");
    REQUIRE(song.track(1).staffCount() == 2);
    // The piano is split at middle C.
    CHECK(keysOf(song.track(1).staff(0).measure(0).voices[0]) == std::vector<int>{64});
    CHECK(keysOf(song.track(1).staff(1).measure(0).voices[0]) == std::vector<int>{48});
    CHECK(song.track(2).name() == "Drums");
    CHECK(song.track(2).instrument().kind == InstrumentKind::Percussion);
    // A drum hit lasts until the end of its beat.
    CHECK(durationsOf(song.track(2).staff(0).measure(0).voices[1]) ==
          std::vector<Duration>{Duration(NoteValue::Quarter), Duration(NoteValue::Quarter),
                                Duration(NoteValue::Half)});
}

TEST_CASE("MIDI import gives a setup track's programs and volumes to the notes, and makes no "
          "empty tracks",
          "[io][midi]") {
    const auto volume = [](std::int64_t tick, int channel, int value) {
        return Event{tick, bytes({0xB0 | channel, 7, value})};
    };
    const std::vector<Event> setup{metaText(0, 0x03, "Song"), program(0, 0, 29), program(0, 1, 33),
                                   program(0, 2, 40),         volume(0, 0, 100), volume(0, 1, 60),
                                   program(960, 0, 30)};
    const std::vector<Event> lead{on(0, 0, 64), off(480, 0, 64), on(1440, 0, 64), off(1920, 0, 64)};
    const std::vector<Event> bass{on(0, 1, 40), off(1920, 1, 40)};
    const auto imported = importMidi(bytesOf(smf(1, 480, {setup, lead, bass})));
    REQUIRE(imported.has_value());
    const Song& song = imported->song;
    CHECK(song.info().title == "Song");
    REQUIRE(song.trackCount() == 2);
    CHECK(song.track(0).instrument().midiProgram == 29);
    CHECK(song.track(1).instrument().midiProgram == 33);
    CHECK(song.track(0).mix().volume > 0.78);
    CHECK(song.track(0).mix().volume < 0.79);
    CHECK(song.track(1).mix().volume > 0.47);
    CHECK(song.track(1).mix().volume < 0.48);
    // The program set after the lead's first note is a change of its sound.
    CHECK_FALSE(song.track(0).mixChanges().empty());

    // A reset of all sixteen channels beside the notes of one.
    std::vector<Event> reset;
    for (int channel = 0; channel < 16; ++channel) {
        reset.push_back(program(0, channel, 0));
    }
    reset.push_back(on(0, 0, 60));
    reset.push_back(off(1920, 0, 60));
    const auto one = importMidi(bytesOf(smf(0, 480, {reset})));
    REQUIRE(one.has_value());
    CHECK(one->song.trackCount() == 1);

    // A wind quintet set up apart from its notes is no guitar's five strings.
    const std::array<int, 5> winds{73, 68, 71, 60, 70};
    const std::array<int, 5> keys{76, 72, 67, 60, 52};
    std::vector<Event> quintet;
    std::vector<Event> chord;
    for (int c = 0; c < 5; ++c) {
        quintet.push_back(program(0, c, winds.at(static_cast<std::size_t>(c))));
        chord.push_back(on(0, c, keys.at(static_cast<std::size_t>(c))));
    }
    for (int c = 0; c < 5; ++c) {
        chord.push_back(off(1920, c, keys.at(static_cast<std::size_t>(c))));
    }
    const auto five = importMidi(bytesOf(smf(1, 480, {quintet, chord})));
    REQUIRE(five.has_value());
    REQUIRE(five->song.trackCount() == 5);
    CHECK(five->song.track(4).instrument().midiProgram == 70);

    // A reset, then the real setup: the last by tick holds. A volume alone,
    // on a channel no program is set on, holds too.
    const std::vector<Event> zeros{program(0, 0, 0), program(0, 1, 0), volume(0, 2, 60)};
    const std::vector<Event> real{program(10, 0, 29), program(10, 1, 33)};
    const std::vector<Event> guitar{on(480, 0, 64), off(960, 0, 64)};
    const std::vector<Event> flute{program(0, 2, 73), on(480, 2, 72), off(960, 2, 72)};
    const auto twice = importMidi(bytesOf(smf(1, 480, {zeros, real, guitar, flute})));
    REQUIRE(twice.has_value());
    REQUIRE(twice->song.trackCount() == 2);
    CHECK(twice->song.track(0).instrument().midiProgram == 29);
    CHECK(twice->song.track(1).mix().volume > 0.47);
    CHECK(twice->song.track(1).mix().volume < 0.48);

    // Without any note, the instruments set up are the song.
    const std::vector<Event> silent{program(0, 0, 29), program(0, 1, 33)};
    for (const int format : {0, 1}) {
        const auto kept = importMidi(bytesOf(smf(format, 480, {silent})));
        REQUIRE(kept.has_value());
        CHECK(kept->song.trackCount() == 2);
    }

    // Ghostnote's own empty tracks, a drum one beside another on channel 10 too.
    Song written = pianoSong(1);
    for (const char* id : {"electric-guitar", "drum-kit", "drum-kit"}) {
        written.addTrack(presetTrack(id));
    }
    CHECK(reimport(written).song.trackCount() == 4);
}

// ---- A channel a string (ADR-0257) -------------------------------------------

// Each note of a voice as (MIDI key, string, fret), beat by beat and highest
// first; a note without a place on the strings is (key, 0, -1).
std::vector<std::tuple<int, int, int>> placesOf(const ghostnote::core::Voice& voice) {
    std::vector<std::tuple<int, int, int>> places;
    for (const Beat& beat : voice.beats) {
        for (const Note& note : beat.notes) {
            places.emplace_back(note.pitch.midiNumber(), note.position ? note.position->string : 0,
                                note.position ? note.position->fret : -1);
        }
    }
    return places;
}

// A note on `channel` from `start` for `length` ticks.
void strike(std::vector<Event>& events, int channel, std::int64_t start, std::int64_t length,
            int key) {
    events.push_back(on(start, channel, key));
    events.push_back(off(start + length, channel, key));
}

// Events in the order of their ticks, note-offs first at one tick, as a file
// holds them.
std::vector<Event> inOrder(std::vector<Event> events) {
    std::ranges::stable_sort(events, [](const Event& a, const Event& b) {
        const auto offFirst = [](const Event& e) {
            return (static_cast<std::uint8_t>(e.data[0]) & 0xF0) == 0x80 ? 0 : 1;
        };
        return std::pair(a.tick, offFirst(a)) < std::pair(b.tick, offFirst(b));
    });
    return events;
}

// A MIDI guitar in mono mode, as it sends and Guitar Pro's MIDI capture takes
// it: string 1 on the first channel to string 6 on the sixth, and no program.
// An E minor chord, then E4 on the B string, E4 on the E string, and a run
// down the low strings, where A2 is played on both the A and the E string.
std::vector<Event> midiGuitar() {
    std::vector<Event> events{metaText(0, 0x03, "MIDI Guitar")};
    const std::array<int, 6> chord{64, 59, 55, 52, 47, 40}; // strings 1 to 6
    for (int s = 0; s < 6; ++s) {
        strike(events, s, 0, 960, chord[static_cast<std::size_t>(s)]);
    }
    strike(events, 1, 960, 480, 64);  // string 2, fret 5
    strike(events, 0, 1440, 480, 64); // string 1, open
    strike(events, 5, 1920, 480, 43); // string 6, fret 3
    strike(events, 4, 2400, 480, 45); // string 5, open
    strike(events, 5, 2880, 480, 45); // string 6, fret 5
    strike(events, 5, 3360, 480, 40); // string 6, open
    return inOrder(std::move(events));
}

TEST_CASE("MIDI import gives a guitar's notes strings, in a tuning that holds them", "[io][midi]") {
    const auto guitarOf = [](std::initializer_list<int> keys, int instrument) {
        std::vector<Event> events{program(0, 0, instrument)};
        std::int64_t tick = 0;
        for (const int key : keys) {
            strike(events, 0, tick, 480, key);
            tick += 480;
        }
        auto read = importMidi(bytesOf(smf(1, 480, {inOrder(std::move(events))})));
        REQUIRE(read.has_value());
        return *std::move(read);
    };
    const auto tuningOf = [](const ImportResult& read) {
        return read.song.track(0).staff(0).tuning();
    };
    using ghostnote::core::Tuning;
    using Places = std::vector<std::tuple<int, int, int>>;
    const ImportResult usual = guitarOf({40, 60, 64, 76}, 29);
    CHECK(tuningOf(usual) == Tuning::standardGuitar());
    CHECK(usual.warnings.empty());
    CHECK(placesOf(usual.song.track(0).staff(0).measure(0).voices[0]) ==
          Places{{40, 6, 0}, {60, 2, 1}, {64, 1, 0}, {76, 1, 12}});
    // D2 is under a guitar's strings, B1 under a drop D's, B0 under a bass's.
    CHECK(tuningOf(guitarOf({38, 50}, 29)) == Tuning::preset("guitar-drop-d"));
    CHECK(tuningOf(guitarOf({35, 50}, 29)) == Tuning::preset("guitar-7"));
    CHECK(tuningOf(guitarOf({23, 30}, 33)) == Tuning::preset("bass-5"));

    // None holds a C1 for a guitar: it stays in the score, and that is said.
    const ImportResult low = guitarOf({24, 50}, 29);
    CHECK(tuningOf(low) == Tuning::standardGuitar());
    const auto& beats = low.song.track(0).staff(0).measure(0).voices[0].beats;
    CHECK_FALSE(beats[0].notes[0].position.has_value());
    CHECK(beats[1].notes[0].position.has_value());
    REQUIRE(low.warnings.size() == 1);
    CHECK(low.warnings[0].what == "notes no free string can play left without a fret");
    CHECK(low.warnings[0].count == 1);
}

TEST_CASE("MIDI import reads a guitar sent a channel a string as one track", "[io][midi]") {
    const auto imported = importMidi(bytesOf(smf(1, 480, {{}, midiGuitar()})));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const Song& song = imported->song;
    REQUIRE(song.trackCount() == 1);
    const Track& guitar = song.track(0);
    CHECK(guitar.name() == "MIDI Guitar");
    CHECK(guitar.instrument().kind == InstrumentKind::Fretted);
    REQUIRE(guitar.staff(0).tuning() == ghostnote::core::Tuning::standardGuitar());
    // Each note on its channel's string, whatever string would be nearer.
    using Places = std::vector<std::tuple<int, int, int>>;
    CHECK(placesOf(guitar.staff(0).measure(0).voices[0]) == Places{{64, 1, 0},
                                                                   {59, 2, 0},
                                                                   {55, 3, 0},
                                                                   {52, 4, 2},
                                                                   {47, 5, 2},
                                                                   {40, 6, 0},
                                                                   {64, 2, 5},
                                                                   {64, 1, 0}});
    CHECK(placesOf(guitar.staff(0).measure(1).voices[0]) ==
          Places{{43, 6, 3}, {45, 5, 0}, {45, 6, 5}, {40, 6, 0}});
}

TEST_CASE("MIDI import finds a guitar's strings on any channels, around the drums'", "[io][midi]") {
    // A format 0 file: a piano's chords on channel 1, then the guitar on
    // channels 8, 9, 11, 12, 13 and 14, around the drums on channel 10.
    std::vector<Event> events{program(0, 0, 0)};
    strike(events, 0, 0, 1920, 60);
    strike(events, 0, 0, 1920, 64);
    const std::array<int, 6> channels{7, 8, 10, 11, 12, 13};
    for (const Event& event : midiGuitar()) {
        Event moved = event;
        const auto status = static_cast<std::uint8_t>(moved.data[0]);
        if (status < 0xF0) {
            moved.data[0] = static_cast<char>((status & 0xF0) |
                                              channels[static_cast<std::size_t>(status & 0x0F)]);
        }
        events.push_back(moved);
    }
    strike(events, 9, 0, 120, 36);
    const auto imported = importMidi(bytesOf(smf(0, 480, {inOrder(std::move(events))})));
    REQUIRE(imported.has_value());
    const Song& song = imported->song;
    REQUIRE(song.trackCount() == 3);
    CHECK(song.track(0).instrument().kind == InstrumentKind::Keyboard);
    CHECK(song.track(2).instrument().kind == InstrumentKind::Percussion);
    const Track& guitar = song.track(1);
    REQUIRE(guitar.staff(0).tuning() == ghostnote::core::Tuning::standardGuitar());
    CHECK(placesOf(guitar.staff(0).measure(1).voices[0]) ==
          std::vector<std::tuple<int, int, int>>{{43, 6, 3}, {45, 5, 0}, {45, 6, 5}, {40, 6, 0}});
}

TEST_CASE("MIDI import takes the tuning that fits the strings' notes", "[io][midi]") {
    SECTION("a bass, by its program") {
        // Strings 1 to 4 of a bass on channels 3 to 6, program 34 on each.
        std::vector<Event> events;
        for (int s = 0; s < 4; ++s) {
            events.push_back(program(0, 2 + s, 33));
        }
        strike(events, 2, 0, 480, 43);    // G string, open
        strike(events, 3, 480, 480, 40);  // D string, fret 2
        strike(events, 4, 960, 480, 36);  // A string, fret 3
        strike(events, 5, 1440, 480, 28); // E string, open
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        REQUIRE(imported->song.trackCount() == 1);
        const Track& bass = imported->song.track(0);
        CHECK(bass.instrument().midiProgram == 33);
        REQUIRE(bass.staff(0).tuning() == ghostnote::core::Tuning::standardBass());
        CHECK(
            placesOf(bass.staff(0).measure(0).voices[0]) ==
            std::vector<std::tuple<int, int, int>>{{43, 1, 0}, {40, 2, 2}, {36, 3, 3}, {28, 4, 0}});
    }
    SECTION("a dropped low string") {
        std::vector<Event> events = midiGuitar();
        strike(events, 5, 3840, 480, 38); // D2 on string 6
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        REQUIRE(imported->song.trackCount() == 1);
        CHECK(imported->song.track(0).staff(0).tuning() ==
              ghostnote::core::Tuning::preset("guitar-drop-d"));
    }
    SECTION("the low strings only") {
        // A riff on strings 4 to 6, sent on channels 4 to 6: no tuning fits
        // them as strings 1 to 3, the standard one as strings 4 to 6.
        std::vector<Event> events{program(0, 3, 29), program(0, 4, 29), program(0, 5, 29)};
        strike(events, 5, 0, 480, 40);   // E2, open
        strike(events, 4, 480, 480, 47); // B2, fret 2
        strike(events, 3, 960, 480, 52); // E3, fret 2
        strike(events, 4, 1440, 480, 45);
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        REQUIRE(imported->song.trackCount() == 1);
        const Track& guitar = imported->song.track(0);
        CHECK(guitar.instrument().midiProgram == 29);
        CHECK(guitar.staff(0).tuning() == ghostnote::core::Tuning::standardGuitar());
        CHECK(
            placesOf(guitar.staff(0).measure(0).voices[0]) ==
            std::vector<std::tuple<int, int, int>>{{40, 6, 0}, {47, 5, 2}, {52, 4, 2}, {45, 5, 0}});
    }
}

TEST_CASE("MIDI import reads the tuning and capo a text event names", "[io][midi]") {
    // Open G with a capo at the second fret: D2 sounds E2 open on string 6.
    std::vector<Event> events{metaText(0, 0x01, "tuning: D2 G2 D3 G3 B3 D4, capo 2")};
    for (int s = 0; s < 6; ++s) {
        events.push_back(program(0, s, 25));
    }
    strike(events, 5, 0, 480, 40);   // string 6, fret 0 above the capo
    strike(events, 0, 0, 480, 69);   // string 1, fret 5
    strike(events, 2, 480, 480, 57); // string 3, fret 0
    const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    const ghostnote::core::Staff& staff = imported->song.track(0).staff(0);
    CHECK(staff.tuning() == ghostnote::core::Tuning::preset("guitar-open-g"));
    CHECK(staff.capo() == 2);
    CHECK(placesOf(staff.measure(0).voices[0]) ==
          std::vector<std::tuple<int, int, int>>{{69, 1, 5}, {40, 6, 0}, {57, 3, 0}});
}

TEST_CASE("MIDI import picks a bass for named strings that reach no higher than F3", "[io][midi]") {
    // No program to go by, and a top string above C3.
    std::vector<Event> events{metaText(0, 0x01, "tuning: E1 A1 D2 E3")};
    strike(events, 0, 0, 480, 52); // string 1, open
    const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    CHECK(imported->song.track(0).instrument().midiProgram == 33);
    CHECK(imported->song.track(0).staff(0).clef() == ghostnote::core::Clef::Bass8vb);
}

TEST_CASE("MIDI import cuts a string's note where its next one starts", "[io][midi]") {
    // A pitch tracker may send a string's next note a little before the
    // last one's note-off: a string sounds one note at a time.
    std::vector<Event> events = midiGuitar();
    strike(events, 0, 3840, 500, 67); // string 1, fret 3, 20 ticks too long
    strike(events, 0, 4320, 480, 69);
    const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    const auto& voices = imported->song.track(0).staff(0).measure(2).voices;
    CHECK(placesOf(voices[0]) == std::vector<std::tuple<int, int, int>>{{67, 1, 3}, {69, 1, 5}});
    CHECK(voices[1].beats.empty());
}

TEST_CASE("MIDI import keeps channels that are no strings as tracks of their own", "[io][midi]") {
    SECTION("a channel that plays chords") {
        std::vector<Event> events = midiGuitar();
        strike(events, 2, 3840, 480, 55);
        strike(events, 2, 3840, 480, 59);
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        CHECK(imported->song.trackCount() == 6);
    }
    SECTION("notes below a string's open note") {
        std::vector<Event> events = midiGuitar();
        strike(events, 0, 3840, 480, 50); // D3 on string 1
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        CHECK(imported->song.trackCount() == 6);
    }
    SECTION("four voices without a program") {
        // Too few channels to be strings without a guitar's program: a choir
        // in a format 0 file may look like the four low strings.
        std::vector<Event> events;
        const std::array<int, 4> voices{60, 55, 48, 43};
        for (int v = 0; v < 4; ++v) {
            strike(events, v, 0, 1920, voices[static_cast<std::size_t>(v)]);
        }
        const auto imported = importMidi(bytesOf(smf(0, 480, {inOrder(std::move(events))})));
        REQUIRE(imported.has_value());
        CHECK(imported->song.trackCount() == 4);
    }
    SECTION("channels of different instruments") {
        // Two channels of a guitar, two of a flute, two of another guitar:
        // no three channels of one program.
        std::vector<Event> events = midiGuitar();
        const std::array<int, 6> programs{25, 25, 73, 73, 27, 27};
        for (int s = 0; s < 6; ++s) {
            events.insert(events.begin(), program(0, s, programs[static_cast<std::size_t>(s)]));
        }
        const auto imported = importMidi(bytesOf(smf(1, 480, {{}, events})));
        REQUIRE(imported.has_value());
        CHECK(imported->song.trackCount() == 6);
    }
}

// ---- Exported a channel a string (ADR-0258) -----------------------------------

// An event of a Standard MIDI File: a channel message with its data bytes,
// or a meta event (status 0xFF) with its type and text.
struct Message {
    std::size_t track = 0; // its MTrk chunk, 0 the conductor's
    std::int64_t tick = 0;
    int status = 0;
    int a = 0; // the first data byte, or a meta event's type
    int b = 0;
    std::string text{};

    [[nodiscard]] int channel() const { return status & 0x0F; }
    [[nodiscard]] bool is(int kind) const { return status != 0xFF && (status & 0xF0) == kind; }
    [[nodiscard]] bool isNoteOn() const { return is(0x90) && b > 0; }
    // A pitch bend's value, from -8192 to 8191.
    [[nodiscard]] int bend() const { return (a | (b << 7)) - 8192; }
};

std::vector<Message> messagesOf(const std::string& smf) {
    std::vector<Message> messages;
    const auto at = [&smf](std::size_t i) {
        return static_cast<int>(static_cast<std::uint8_t>(smf[i]));
    };
    std::size_t chunk = 14;
    for (std::size_t track = 0; chunk + 8 <= smf.size(); ++track) {
        const auto length = static_cast<std::size_t>((at(chunk + 4) << 24) | (at(chunk + 5) << 16) |
                                                     (at(chunk + 6) << 8) | at(chunk + 7));
        std::size_t i = chunk + 8;
        const std::size_t end = i + length;
        std::int64_t tick = 0;
        int status = 0;
        const auto varLength = [&] {
            std::int64_t read = 0;
            int byte = 0;
            do {
                byte = at(i++);
                read = (read << 7) | (byte & 0x7F);
            } while ((byte & 0x80) != 0);
            return read;
        };
        while (i < end) {
            tick += varLength();
            if ((at(i) & 0x80) != 0) {
                status = at(i++);
            }
            Message message{.track = track, .tick = tick, .status = status};
            if (status == 0xFF) {
                message.a = at(i++);
                const auto size = static_cast<std::size_t>(varLength());
                message.text = smf.substr(i, size);
                i += size;
            } else if ((status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0) {
                message.a = at(i++);
            } else {
                message.a = at(i);
                message.b = at(i + 1);
                i += 2;
            }
            messages.push_back(std::move(message));
        }
        chunk = end;
    }
    return messages;
}

// The (channel, key) of each note struck in MIDI track `track` at `tick`.
std::vector<std::pair<int, int>> strikesAt(const std::vector<Message>& messages, std::size_t track,
                                           std::int64_t tick) {
    std::vector<std::pair<int, int>> strikes;
    for (const Message& m : messages) {
        if (m.track == track && m.tick == tick && m.isNoteOn()) {
            strikes.emplace_back(m.channel(), m.a);
        }
    }
    std::ranges::sort(strikes);
    return strikes;
}

const MidiOptions kStringChannels{.stringChannels = true};

using Places = std::vector<std::tuple<int, int, int>>;

TEST_CASE("MIDI export writes a guitar a channel a string, and reads back its strings and frets",
          "[io][midi]") {
    // A guitar in drop D with a capo, a bass, drums and a piano. The guitar's
    // notes sit where tablature would not put them; one has no string.
    Song song;
    song.appendMeasures(2);
    const std::size_t g = song.addTrack(presetTrack("electric-guitar"));
    Staff& guitar = song.track(g).staff(0);
    guitar.setTuning(ghostnote::core::Tuning::preset("guitar-drop-d"), 2);
    Beat chord{.duration = Duration(NoteValue::Half)};
    for (int s = 1; s <= 6; ++s) {
        chord.notes.push_back(guitar.frettedNote(s, s == 6 ? 0 : 2));
    }
    guitar.measure(0).voices[0].beats = {
        chord, Beat{.duration = Duration(NoteValue::Quarter), .notes = {guitar.frettedNote(2, 10)}},
        noteBeat(Duration(NoteValue::Quarter), 62)};
    guitar.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole),
             .notes = {guitar.frettedNote(4, 9), guitar.frettedNote(5, 7)}}};
    const std::size_t b = song.addTrack(presetTrack("electric-bass"));
    Staff& bass = song.track(b).staff(0);
    bass.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {bass.frettedNote(4, 5)}}};
    bass.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {bass.frettedNote(1, 0)}}};
    song.addTrack(presetTrack("drum-kit"));
    song.track(2).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 36)};
    song.addTrack(presetTrack("piano"));
    song.track(3).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 60)};

    const ExportResult result = exportMidi(song, kStringChannels);
    // The strings, frets and capo are kept: nothing to warn of.
    CHECK(result.warnings.empty());
    // String 1 to 6 of the guitar on channels 1 to 6, the bass's four on 7,
    // 8, 9 and 11 around the drums' 10, the piano on 12.
    const std::vector<Message> messages = messagesOf(result.data);
    CHECK(strikesAt(messages, 1, 0) ==
          std::vector<std::pair<int, int>>{{0, 68}, {1, 63}, {2, 59}, {3, 54}, {4, 49}, {5, 40}});
    CHECK(strikesAt(messages, 2, 0) == std::vector<std::pair<int, int>>{{10, 33}});
    CHECK(strikesAt(messages, 3, 0) == std::vector<std::pair<int, int>>{{9, 36}});
    CHECK(strikesAt(messages, 4, 0) == std::vector<std::pair<int, int>>{{11, 60}});
    // The tuning and capo in a text event.
    CHECK(std::ranges::any_of(messages, [](const Message& m) {
        return m.track == 1 && m.status == 0xFF && m.a == 0x01 &&
               m.text == "tuning: D2 A2 D3 G3 B3 E4, capo 2";
    }));

    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const Song& back = imported->song;
    REQUIRE(back.trackCount() == 4);
    const Staff& guitarBack = back.track(0).staff(0);
    CHECK(back.track(0).instrument().midiProgram == song.track(g).instrument().midiProgram);
    CHECK(guitarBack.tuning() == ghostnote::core::Tuning::preset("guitar-drop-d"));
    CHECK(guitarBack.capo() == 2);
    // The note without a string went on the lowest fret it has: string 2.
    CHECK(placesOf(guitarBack.measure(0).voices[0]) == Places{{68, 1, 2},
                                                              {63, 2, 2},
                                                              {59, 3, 2},
                                                              {54, 4, 2},
                                                              {49, 5, 2},
                                                              {40, 6, 0},
                                                              {71, 2, 10},
                                                              {62, 2, 1}});
    CHECK(placesOf(guitarBack.measure(1).voices[0]) == Places{{61, 4, 9}, {54, 5, 7}});
    const Staff& bassBack = back.track(1).staff(0);
    CHECK(bassBack.tuning() == ghostnote::core::Tuning::standardBass());
    CHECK(placesOf(bassBack.measure(0).voices[0]) == Places{{33, 4, 5}});
    CHECK(placesOf(bassBack.measure(1).voices[0]) == Places{{43, 1, 0}});
    CHECK(back.track(2).instrument().kind == InstrumentKind::Percussion);
    CHECK(back.track(3).instrument().kind == InstrumentKind::Keyboard);
}

TEST_CASE("MIDI export names each change of a guitar's tuning, a channel a string", "[io][midi]") {
    Song song;
    song.appendMeasures(2);
    const std::size_t g = song.addTrack(presetTrack("electric-guitar"));
    Staff& guitar = song.track(g).staff(0);
    guitar.measure(1).tuning = ghostnote::core::SharedOptional<ghostnote::core::Tuning>(
        *ghostnote::core::Tuning::preset("guitar-drop-d"));
    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {guitar.frettedNoteAt(0, 6, 0)}}};
    guitar.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {guitar.frettedNoteAt(1, 6, 0)}}};

    const ExportResult result = exportMidi(song, kStringChannels);
    CHECK(result.warnings.empty());
    std::vector<std::pair<std::int64_t, std::string>> texts;
    for (const Message& m : messagesOf(result.data)) {
        if (m.status == 0xFF && m.a == 0x01) {
            texts.emplace_back(m.tick, m.text);
        }
    }
    const std::int64_t bar = 4LL * division(result.data);
    CHECK(texts == std::vector<std::pair<std::int64_t, std::string>>{
                       {0, "tuning: E2 A2 D3 G3 B3 E4"}, {bar, "tuning: D2 A2 D3 G3 B3 E4"}});

    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const Staff& back = imported->song.track(0).staff(0);
    CHECK(back.tuning() == ghostnote::core::Tuning::standardGuitar());
    REQUIRE(back.measure(1).tuning);
    CHECK(*back.measure(1).tuning == *ghostnote::core::Tuning::preset("guitar-drop-d"));
    CHECK(placesOf(back.measure(0).voices[0]) == Places{{40, 6, 0}});
    CHECK(placesOf(back.measure(1).voices[0]) == Places{{38, 6, 0}});
}

TEST_CASE("MIDI export writes bends, slides and vibrato as their string's pitch bend",
          "[io][midi]") {
    // At 60 quarter notes a minute: a second a quarter note.
    Song song;
    song.setStartTempo(Tempo(60));
    song.appendMeasures(1);
    const std::size_t g = song.addTrack(presetTrack("electric-guitar"));
    Staff& guitar = song.track(g).staff(0);
    Note bent = guitar.frettedNote(3, 7);
    bent.effects.bend = ghostnote::core::BendCurve::bend(200); // a whole tone up by half the note
    Note slid = guitar.frettedNote(2, 5);
    slid.effects.slideOut = ghostnote::core::SlideOut::Downwards;
    Note shaken = guitar.frettedNote(1, 12);
    shaken.effects.vibrato = ghostnote::core::Vibrato::Wide;
    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {bent}},
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {slid}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {shaken}}};

    const ExportResult result = exportMidi(song, kStringChannels);
    CHECK(result.warnings.empty());
    const std::int64_t quarter = division(result.data);
    const std::vector<Message> messages = messagesOf(result.data);
    const auto bendsOn = [&messages](int channel) {
        std::vector<std::pair<std::int64_t, int>> bends;
        for (const Message& m : messages) {
            if (m.is(0xE0) && m.channel() == channel) {
                bends.emplace_back(m.tick, m.bend());
            }
        }
        return bends;
    };
    // Each string's channel bends 24 semitones either way (RPN 0, then closed).
    for (int c = 0; c < 6; ++c) {
        std::vector<std::pair<int, int>> controllers;
        for (const Message& m : messages) {
            if (m.is(0xB0) && m.channel() == c) {
                controllers.emplace_back(m.a, m.b);
            }
        }
        CHECK(controllers == std::vector<std::pair<int, int>>{
                                 {101, 0}, {100, 0}, {6, 24}, {38, 0}, {101, 127}, {100, 127}});
    }
    // The bend on string 3 rises to a whole tone (683 of 8192 for 24
    // semitones) by half the note, a step at a time, and holds there.
    const auto bend = bendsOn(2);
    REQUIRE(bend.size() > 4);
    CHECK(std::ranges::is_sorted(bend, {}, [](const auto& b) { return b.second; }));
    CHECK(bend.front().second > 0);
    CHECK(bend.back() == std::pair<std::int64_t, int>{quarter / 2, 683});
    // The slide on string 2 falls over the last fifth of a second of the
    // note, towards five semitones down (-1707) at its end.
    const auto slide = bendsOn(1);
    REQUIRE(slide.size() > 4);
    CHECK(slide.front().first > quarter + (quarter * 8 / 10));
    CHECK(slide.back().first < 2 * quarter);
    CHECK(std::ranges::is_sorted(slide, std::greater<>{}, [](const auto& b) { return b.second; }));
    CHECK(slide.back().second < -1650);
    CHECK(slide.back().second >= -1707);
    // Wide vibrato on string 1 goes a quarter tone (171) either way.
    const auto vibrato = bendsOn(0);
    REQUIRE(vibrato.size() > 20);
    const auto [low, high] = std::ranges::minmax(vibrato | std::views::values);
    CHECK(high >= 160);
    CHECK(high <= 171);
    CHECK(low <= -160);
    CHECK(low >= -171);
    // Strings with no bend send none.
    for (int c = 3; c < 6; ++c) {
        CHECK(bendsOn(c).empty());
    }
}

TEST_CASE("MIDI export a channel a string leaves a grace note out of its beat's whammy bar",
          "[io][midi]") {
    Song song;
    song.appendMeasures(1);
    Staff& guitar = song.track(song.addTrack(presetTrack("electric-guitar"))).staff(0);
    Beat dived{.duration = Duration(NoteValue::Quarter), .notes = {guitar.frettedNote(3, 7)}};
    dived.graces = {ghostnote::core::Grace{.duration = Duration(NoteValue::Eighth),
                                           .notes = {guitar.frettedNote(3, 5)}}};
    dived.effects.whammyBar =
        ghostnote::core::BendCurve({{.position = 0, .cents = 0}, {.position = 100, .cents = -300}});
    guitar.measure(0).voices[0].beats = {rest(Duration(NoteValue::Quarter)), dived,
                                         rest(Duration(NoteValue::Half))};

    const std::vector<Message> messages = messagesOf(exportMidi(song, kStringChannels).data);
    const auto struck = [&messages](int key) {
        const auto note = std::ranges::find_if(
            messages, [key](const Message& m) { return m.isNoteOn() && m.a == key; });
        REQUIRE(note != messages.end());
        return note->tick;
    };
    const auto bend = std::ranges::find_if(messages, [](const Message& m) { return m.is(0xE0); });
    REQUIRE(bend != messages.end());
    CHECK(struck(60) < struck(62));
    CHECK(bend->tick > struck(62)); // only the main note dives
}

TEST_CASE("MIDI export writes strings on one channel when MIDI's channels run out, and says so",
          "[io][midi]") {
    // Four pitched tracks leave eleven channels: five more strings for each
    // of two guitars, and too few for the third.
    Song song;
    song.appendMeasures(1);
    for (int n = 1; n <= 3; ++n) {
        const std::size_t g = song.addTrack(presetTrack("electric-guitar"));
        song.track(g).setName(std::format("Guitar {}", n));
        Staff& guitar = song.track(g).staff(0);
        guitar.measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Whole), .notes = {guitar.frettedNote(2, 3)}}};
    }
    song.addTrack(presetTrack("piano"));
    song.track(3).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 60)};

    const ExportResult result = exportMidi(song, kStringChannels);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{
              "Guitar 3: strings share one channel: MIDI's channels are all taken",
              "Guitar 3: fret positions dropped (measure 1)"});
    const std::vector<Message> messages = messagesOf(result.data);
    CHECK(strikesAt(messages, 1, 0) == std::vector<std::pair<int, int>>{{1, 62}});
    CHECK(strikesAt(messages, 2, 0) == std::vector<std::pair<int, int>>{{7, 62}});
    CHECK(strikesAt(messages, 3, 0) == std::vector<std::pair<int, int>>{{13, 62}});
    CHECK(strikesAt(messages, 4, 0) == std::vector<std::pair<int, int>>{{14, 60}});

    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 4);
    for (std::size_t t = 0; t < 2; ++t) {
        CHECK(placesOf(imported->song.track(t).staff(0).measure(0).voices[0]) ==
              Places{{62, 2, 3}});
    }
}

// Channel volume (controller 7) and pan (controller 10) before the first note
// set the track's mix; the last value before the notes wins, as after a reset.
// Later ones are the track's mix changes, where they happen (ADR-0191).
TEST_CASE("MIDI import reads each channel's volume and pan into its track's mix and changes",
          "[io][midi]") {
    const auto control = [](std::int64_t tick, int channel, int number, int value) {
        return Event{tick, bytes({0xB0 | channel, number, value})};
    };
    const std::vector<Event> events{
        control(0, 0, 7, 100),
        control(0, 0, 7, 127),
        control(0, 0, 10, 0),
        control(0, 1, 10, 127),
        control(0, 2, 7, 64), // a channel without notes: no track
        on(0, 0, 60),
        on(0, 1, 64),
        control(960, 1, 7, 0),     // halfway: silent
        control(1200, 1, 7, 64),   // a later value at one place counts
        control(1200, 1, 7, 127),  //
        control(1440, 1, 10, 127), // the pan it already has: no change
        control(1440, 0, 10, 64),  // to the centre
        off(1920, 0, 60),
        off(1920, 1, 64),
        control(1920, 1, 7, 90)}; // at the end of the song: nothing left to change
    const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
    REQUIRE(imported.has_value());
    const Song& song = imported->song;
    REQUIRE(song.trackCount() == 2);
    CHECK(song.track(0).mix() == TrackMix{.volume = 1.0, .pan = -1.0});
    CHECK(song.track(1).mix() == TrackMix{.volume = TrackMix::kDefaultVolume, .pan = 1.0});
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    CHECK(song.track(0).mixChanges() ==
          std::vector<MixChange>{
              {.measure = 0, .offset = Fraction(3, 4), .parameter = MixParameter::Pan}});
    CHECK(song.track(1).mixChanges() ==
          std::vector<MixChange>{
              {.measure = 0, .offset = Fraction(1, 2), .parameter = MixParameter::Volume},
              {.measure = 0,
               .offset = Fraction(5, 8),
               .parameter = MixParameter::Volume,
               .value = 1.0}});
    CHECK(imported->warnings.empty());
}

// ADR-0191: mix changes go out as channel volume and pan where they are
// played, a gradual one as a step each time the controller's value moves on,
// and come back as sudden changes.
TEST_CASE("MIDI export writes sound changes as program changes, and reads them back",
          "[io][midi]") {
    // ADR-0208: each before the notes struck with it, every time its measure
    // is played.
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song = pianoSong(3);
    for (std::size_t m = 0; m < 3; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            noteBeat(Duration(NoteValue::Whole), 60)};
    }
    const std::vector<MixChange> changes{
        {.measure = 1, .parameter = MixParameter::Program, .value = 4},
        {.measure = 2, .offset = Fraction(1, 2), .parameter = MixParameter::Program, .value = 0}};
    song.setMixChanges(0, changes);
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    REQUIRE(imported->song.trackCount() == 1);
    CHECK(imported->song.track(0).instrument().midiProgram == 0);
    CHECK(imported->song.track(0).mixChanges() == changes);

    // One at the very start is read back as the instrument's.
    song.setMixChanges(0, {{.parameter = MixParameter::Program, .value = 4}});
    const auto atStart = exportMidi(song);
    CHECK(ghostnote::core::toStrings(atStart.warnings) ==
          std::vector<std::string>{
              "Piano: a sound change at the start replaces the track's sound (measure 1)"});
    const auto back = importMidi(bytesOf(atStart.data));
    REQUIRE(back.has_value());
    CHECK(back->song.track(0).instrument().midiProgram == 4);
    CHECK(back->song.track(0).mixChanges().empty());
}

TEST_CASE("MIDI export a channel a string: a change before a string first sounds is read back",
          "[io][midi]") {
    // Every string's channel is told of the change, those still silent as if
    // they started with it: the guitar starts as its first string does.
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song;
    song.appendMeasures(3);
    const std::size_t b = song.addTrack(presetTrack("electric-bass"));
    Staff& bass = song.track(b).staff(0);
    const int program = song.track(b).instrument().midiProgram;
    for (std::size_t m = 0; m < 3; ++m) {
        bass.measure(m).voices[0].beats = {Beat{.duration = Duration(NoteValue::Whole),
                                                .notes = {bass.frettedNote(m == 0 ? 4 : 1, 2)}}};
    }
    const std::vector<MixChange> changes{
        {.measure = 1, .parameter = MixParameter::Program, .value = 38},
        {.measure = 2, .parameter = MixParameter::Pan, .value = -1.0}};
    song.setMixChanges(b, changes);

    const auto imported = importMidi(bytesOf(exportMidi(song, kStringChannels).data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    const Track& back = imported->song.track(0);
    CHECK(back.instrument().midiProgram == program);
    CHECK(back.mixChanges() == changes);
    CHECK(back.staff(0).measure(1).voices[0] == bass.measure(1).voices[0]);
}

TEST_CASE("MIDI export writes mix changes as controllers, and reads them back", "[io][midi]") {
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song = pianoSong(3);
    for (std::size_t m = 0; m < 3; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            noteBeat(Duration(NoteValue::Whole), 60)};
    }
    song.setMixChanges(
        0,
        {{.measure = 0, .offset = Fraction(1, 2), .parameter = MixParameter::Volume, .value = 0.0},
         {.measure = 1, .parameter = MixParameter::Pan, .value = -1.0, .gradual = true},
         {.measure = 2, .parameter = MixParameter::Pan, .value = 1.0}});
    const auto exported = exportMidi(song);
    CHECK(exported.warnings.empty());
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);
    const std::vector<MixChange>& back = imported->song.track(0).mixChanges();
    REQUIRE(!back.empty());
    CHECK(back.front() == MixChange{.measure = 0,
                                    .offset = Fraction(1, 2),
                                    .parameter = MixParameter::Volume,
                                    .value = 0.0});
    // The pan sweeps from hard left at measure 2 to hard right at measure 3,
    // one controller value at a time.
    std::vector<MixChange> pans(back.begin() + 1, back.end());
    REQUIRE(pans.size() == 127);
    CHECK(pans.front() == MixChange{.measure = 1, .parameter = MixParameter::Pan, .value = -1.0});
    CHECK(pans.back() == MixChange{.measure = 2, .parameter = MixParameter::Pan, .value = 1.0});
    for (std::size_t i = 1; i < pans.size(); ++i) {
        CHECK(pans[i].parameter == MixParameter::Pan);
        CHECK(pans[i].value > pans[i - 1].value);
        CHECK_FALSE(pans[i].gradual);
    }
}

TEST_CASE("MIDI export writes volume and pan, and reads them back", "[io][midi]") {
    Song song = pianoSong(1);
    song.addTrack(presetTrack("electric-bass"));
    song.addTrack(presetTrack("violin"));
    song.track(0).setMix(TrackMix{.volume = 1.0, .pan = -1.0});
    song.track(1).setMix(TrackMix{.volume = 0.0, .pan = 1.0, .mute = true});
    const auto exported = exportMidi(song);
    CHECK(std::ranges::contains(ghostnote::core::toStrings(exported.warnings),
                                "Electric Bass: mute and solo dropped"));
    const auto imported = importMidi(bytesOf(exported.data));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 3);
    CHECK(imported->song.track(0).mix() == TrackMix{.volume = 1.0, .pan = -1.0});
    CHECK(imported->song.track(1).mix() == TrackMix{.volume = 0.0, .pan = 1.0});
    // The default mix writes no controllers and reads back exactly.
    CHECK(imported->song.track(2).mix() == TrackMix{});
}

TEST_CASE("MIDI import rejects what is not a Standard MIDI File", "[io][midi]") {
    const auto text = importMidi(bytesOf("hello"));
    REQUIRE_FALSE(text.has_value());
    CHECK(text.error().message.contains("not a Standard MIDI File"));

    const auto smpte =
        importMidi(bytesOf(bytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 0, 0xE7, 0x28})));
    REQUIRE_FALSE(smpte.has_value());
    CHECK(smpte.error().message.contains("SMPTE"));

    // A data byte where a status byte must come first.
    const std::string damaged = bytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96}) +
                                bytes({'M', 'T', 'r', 'k', 0, 0, 0, 4, 0, 0x40, 0x40, 0});
    const auto bad = importMidi(bytesOf(damaged));
    REQUIRE_FALSE(bad.has_value());
    CHECK(bad.error().message ==
          "MIDI: data byte without a status byte in the event at byte 22 (track 1)");
}

TEST_CASE("MIDI import lists what the model cannot hold", "[io][midi]") {
    const std::vector<Event> events{
        program(0, 0, 0),    {0, bytes({0xE0, 0, 0x50})}, // pitch bend up
        on(0, 0, 60),        on(0, 9, 38),
        off(240, 9, 38),     off(480, 0, 60),
        program(480, 9, 40), // a drum kit changing
        on(480, 0, 62),      // never released
    };
    const auto imported = importMidi(bytesOf(smf(1, 480, {events})));
    REQUIRE(imported.has_value());
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"pitch bends dropped",
                                   "notes without a note-off end with their track",
                                   "Drums: instrument changes dropped (measure 1)"});
}

TEST_CASE("MIDI import keeps a channel's later programs as its sound changes", "[io][midi]") {
    // ADR-0208: the last program before the channel's first note is its
    // instrument's; one after changes its sound from there, unless it keeps it.
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    const std::vector<Event> events{
        program(0, 0, 24), program(0, 0, 25), // the second counts
        on(0, 0, 60),      off(480, 0, 60),   program(480, 0, 29),
        on(480, 0, 62),    off(960, 0, 62),   program(960, 0, 29), // no change
        on(960, 0, 64),    off(1920, 0, 64),
    };
    const auto imported = importMidi(bytesOf(smf(1, 480, {events})));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    REQUIRE(imported->song.trackCount() == 1);
    CHECK(imported->song.track(0).instrument().midiProgram == 25);
    CHECK(imported->song.track(0).mixChanges() ==
          std::vector<MixChange>{{.measure = 0,
                                  .offset = Fraction(1, 4),
                                  .parameter = MixParameter::Program,
                                  .value = 29}});
}

TEST_CASE("MIDI import reads the sustain pedal into the beats it holds", "[io][midi]") {
    // ADR-0092: a piano played at 480 ticks per quarter, the pedal going down
    // just after the beats it holds and coming up just before or after the
    // next. Up and down again together is a change. The beats of the lowest
    // staff with notes carry it.
    std::vector<Event> events{program(0, 0, 0)};
    const auto play = [&events](std::int64_t start, std::int64_t end, int key) {
        events.push_back(on(start, 0, key));
        events.push_back(off(end, 0, key));
    };
    const auto pedal = [&events](std::int64_t tick, int value) {
        events.push_back({tick, bytes({0xB0, 64, value})});
    };
    // Measure 1: C3 in quarters under E5 in halves; down on the first two,
    // changed on the third, up for the fourth.
    for (std::int64_t i = 0; i < 4; ++i) {
        play(480 * i, 480 * i + 470, 48);
    }
    play(0, 950, 76);
    play(960, 1910, 76);
    pedal(30, 127);
    pedal(950, 0);
    pedal(990, 100);
    pedal(1420, 10);
    // Measure 2: E5 alone, under the pedal. Measure 3: C3 alone, the pedal
    // changed at the barline (up at 3800, down at 3860).
    play(1920, 3830, 76);
    pedal(1940, 127);
    pedal(3800, 0);
    play(3840, 5750, 48);
    pedal(3860, 127);
    pedal(5730, 0);
    std::ranges::stable_sort(events, {}, &Event::tick);

    const auto imported = importMidi(bytesOf(smf(0, 480, {events})));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const Song& song = imported->song;
    REQUIRE(song.measureCount() == 3);
    REQUIRE(song.track(0).staffCount() == 2);
    const auto pedals = [&song](std::size_t staff, std::size_t measure) {
        std::vector<Pedal> found;
        for (const Beat& beat : song.track(0).staff(staff).measure(measure).voices[0].beats) {
            found.push_back(beat.effects.pedal);
        }
        return found;
    };
    CHECK(pedals(1, 0) == std::vector<Pedal>{Pedal::Down, Pedal::Down, Pedal::Change, Pedal::None});
    CHECK(pedals(0, 0) == std::vector<Pedal>{Pedal::None, Pedal::None});
    CHECK(pedals(0, 1) == std::vector<Pedal>{Pedal::Down});
    CHECK(pedals(1, 2) == std::vector<Pedal>{Pedal::Change});
    CHECK(song.pedalSpans(0, 0) ==
          std::vector<PedalSpan>{{.start = Fraction(0), .end = Fraction(1, 2)},
                                 {.start = Fraction(1, 2), .end = Fraction(3, 4), .change = true}});
}

TEST_CASE("MIDI import of random songs keeps every note, and a second pass changes nothing",
          "[io][midi]") {
    for (const std::uint32_t seed : {1U, 2U, 3U, 4U, 20261123U}) {
        INFO("seed " << seed);
        const Song song = randomSong(seed);
        REQUIRE(exportMidi(song).warnings.empty());
        const ImportResult first = reimport(song);
        for (const auto& warning : first.warnings) { // its guitar plays chords of any keys
            CHECK(warning.what == "notes no free string can play left without a fret");
        }
        CHECK(played(first.song) == played(song));
        CHECK(first.song.measureCount() == song.measureCount());
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            CHECK(first.song.measureHeader(m) == song.measureHeader(m));
        }
        const ImportResult second = reimport(first.song);
        CHECK(second.song == first.song);
        CHECK(exportMidi(second.song).data == exportMidi(first.song).data);
    }
}

TEST_CASE("MIDI import and export give the same result on any number of threads", "[io][midi]") {
    for (const std::uint32_t seed : {5U, 6U}) {
        INFO("seed " << seed);
        const Song song = randomSong(seed);
        const ExportResult exported = exportMidi(song, MidiOptions{.threads = 1});
        const ExportResult exportedInParallel = exportMidi(song, MidiOptions{.threads = 4});
        CHECK(exportedInParallel.data == exported.data);
        CHECK(exportedInParallel.warnings == exported.warnings);
        const auto& data = exported.data;
        const auto serial = importMidi(bytesOf(data), MidiOptions{.threads = 1});
        const auto parallel = importMidi(bytesOf(data), MidiOptions{.threads = 4});
        REQUIRE(serial.has_value());
        REQUIRE(parallel.has_value());
        CHECK(parallel->song == serial->song);
        CHECK(parallel->warnings == serial->warnings);
    }
}

TEST_CASE("MIDI import counts a warning of tracks with the same name once", "[io][midi]") {
    // Two tracks named alike, each with five notes sounding at once.
    const auto crowded = [](int channel) {
        std::vector<Event> events{metaText(0, 0x03, "Lead"), program(0, channel, 0)};
        for (int i = 0; i < 5; ++i) {
            events.push_back(on(0, channel, 60 + 2 * i));
        }
        for (int i = 0; i < 5; ++i) {
            events.push_back(off(480 * (i + 1), channel, 60 + 2 * i));
        }
        return events;
    };
    const auto data = bytesOf(smf(1, 480, {crowded(0), crowded(1)}));
    for (const unsigned threads : {1U, 2U}) {
        INFO("threads " << threads);
        const auto imported = importMidi(data, MidiOptions{.threads = threads});
        REQUIRE(imported.has_value());
        CHECK(ghostnote::core::toStrings(imported->warnings) ==
              std::vector<std::string>{
                  "Lead: notes overlapping more than four voices shortened (2 times)"});
    }
}

// The first verse of each beat, "-" after a syllable joined to the next and
// "_" after a held one; "" for a beat that sings nothing.
std::vector<std::string> lyricsOf(const ghostnote::core::Voice& voice, std::size_t verse = 0) {
    std::vector<std::string> out;
    for (const Beat& beat : voice.beats) {
        std::string text;
        if (beat.lyrics && verse < beat.lyrics->size()) {
            const Syllable& syllable = (*beat.lyrics)[verse];
            text = syllable.text + (syllable.hyphen ? "-" : "") + (syllable.extend ? "_" : "");
        }
        out.push_back(text);
    }
    return out;
}

TEST_CASE("MIDI import puts lyric events on the notes they start with", "[io][midi][lyrics]") {
    // ADR-0084: a syllable per Lyric event; a hyphen after it (or before the
    // next) joins it to the next; spaces, line ends and karaoke's "/" and "\"
    // around it are not part of it.
    const std::vector<Event> events{
        metaText(0, 0x05, "Twin-"),
        on(0, 0, 60),
        off(480, 0, 60),
        metaText(480, 0x05, "kle "),
        metaText(480, 0x05, "\r"),
        on(480, 0, 60),
        off(960, 0, 60),
        on(960, 0, 67),
        metaText(962, 0x05, "lit"), // a little late
        off(1440, 0, 67),
        metaText(1440, 0x05, "-tle"),
        on(1440, 0, 67),
        off(1920, 0, 67),
        metaText(1920, 0x05, "\\star"),
        on(1920, 0, 69),
        off(2400, 0, 69),
        metaText(2600, 0x05, " oops"), // over a rest
    };
    const auto imported = importMidi(bytesOf(smf(1, 480, {events})));
    REQUIRE(imported.has_value());
    CHECK(ghostnote::core::toStrings(imported->warnings) ==
          std::vector<std::string>{"lyrics off the notes dropped"});
    const auto& staff = imported->song.track(0).staff(0);
    CHECK(lyricsOf(staff.measure(0).voices[0]) ==
          std::vector<std::string>{"Twin-", "kle", "lit-", "tle"});
    CHECK(lyricsOf(staff.measure(1).voices[0]).front() == "star");
}

TEST_CASE("MIDI import gives a lyrics track without notes to the melody it sings",
          "[io][midi][lyrics]") {
    // The words in a track of their own go to the track whose notes start
    // with most of them: the melody, not the bass under it.
    const auto data = bytesOf(
        smf(1, 480,
            {{metaText(0, 0x03, "Song")},
             {metaText(0, 0x03, "Words"), metaText(0, 0x05, "Hel-"), metaText(480, 0x05, "lo")},
             {program(0, 1, 33), on(0, 1, 40), off(960, 1, 40)},
             {program(0, 2, 73), on(0, 2, 72), off(480, 2, 72), on(480, 2, 74), off(960, 2, 74)}}));
    const auto imported = importMidi(data);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const Song& song = imported->song;
    REQUIRE(song.trackCount() == 2);
    CHECK(lyricsOf(song.track(0).staff(0).measure(0).voices[0]).front().empty());
    const auto melody = lyricsOf(song.track(1).staff(0).measure(0).voices[0]);
    REQUIRE(melody.size() >= 2);
    CHECK(melody[0] == "Hel-");
    CHECK(melody[1] == "lo");
}

TEST_CASE("MIDI export sings each pass of a repeat with its verse", "[io][midi][lyrics]") {
    // ADR-0084: a Lyric event per syllable on its note, with a hyphen when the
    // word goes on and a space when it ends. MIDI has one line of lyrics: the
    // second pass through a repeat sings the second verse.
    using Verses = std::vector<Syllable>;
    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    auto& first = staff.measure(0).voices[0].beats;
    first = {noteBeat(Duration(NoteValue::Half), 60), noteBeat(Duration(NoteValue::Half), 62)};
    first[0].lyrics = ghostnote::core::SharedOptional(Verses{{.text = "one"}, {.text = "two"}});
    auto& second = staff.measure(1).voices[0].beats;
    second = {noteBeat(Duration(NoteValue::Half), 64), noteBeat(Duration(NoteValue::Half), 65)};
    second[0].lyrics = ghostnote::core::SharedOptional(Verses{{.text = "end", .hyphen = true}});
    second[1].lyrics =
        ghostnote::core::SharedOptional(Verses{{.text = "ing", .extend = true}, {.text = "x"}});
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;

    const auto result = exportMidi(song);
    CHECK(ghostnote::core::toStrings(result.warnings) ==
          std::vector<std::string>{"repeats and jumps written as played",
                                   "Piano: verses no repeat sings dropped (measure 2)",
                                   "Piano: lyric extenders dropped"});
    const auto lyric = [](const std::string& text) {
        return bytes({0xFF, 0x05, static_cast<int>(text.size())}) + text;
    };
    // Right before the note it starts with.
    CHECK(result.data.find(lyric("one ") + bytes({0, 0x90, 60})) != std::string::npos);
    CHECK(result.data.find(lyric("end-")) != std::string::npos);
    CHECK(result.data.find(lyric("ing ")) != std::string::npos);

    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const auto& played = imported->song.track(0).staff(0);
    REQUIRE(played.measureCount() == 3);
    CHECK(lyricsOf(played.measure(0).voices[0]) == std::vector<std::string>{"one", ""});
    CHECK(lyricsOf(played.measure(1).voices[0]) == std::vector<std::string>{"two", ""});
    CHECK(lyricsOf(played.measure(2).voices[0]) == std::vector<std::string>{"end-", "ing"});
}

TEST_CASE("MIDI export: lyrics of an overfull measure keep their beats", "[io][midi][lyrics]") {
    // Its last beats run into the next measure, whose syllables come first.
    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    const auto sing = [&](std::size_t measure, std::initializer_list<const char*> words) {
        auto& beats = staff.measure(measure).voices[0].beats;
        beats.clear();
        for (const char* word : words) {
            Beat& beat = beats.emplace_back(noteBeat(Duration(NoteValue::Quarter), 60));
            beat.lyrics = ghostnote::core::SharedOptional(std::vector<Syllable>{{.text = word}});
        }
    };
    sing(0, {"a", "b", "c", "d", "e", "f"});
    sing(1, {"g", "h", "i", "j"});
    const std::string data = exportMidi(song).data;
    const auto at = [&](char word) {
        return data.find(bytes({0xFF, 0x05, 2}) + std::string{word, ' '});
    };
    REQUIRE(at('g') != std::string::npos);
    CHECK(at('d') < at('g'));
    CHECK(at('g') < at('f'));
}

TEST_CASE("MIDI import reads words parted by spaces instead of hyphens", "[io][midi][lyrics]") {
    // Many files end a word with a space and leave the syllables of a word
    // bare: "Twin" "kle " joins "Twin" to "kle".
    const std::vector<Event> events{
        metaText(0, 0x05, "Twin"),      on(0, 0, 60),    off(480, 0, 60),
        metaText(480, 0x05, "kle "),    on(480, 0, 60),  off(960, 0, 60),
        metaText(960, 0x05, "lit"),     on(960, 0, 67),  off(1440, 0, 67),
        metaText(1440, 0x05, "tle"),    on(1440, 0, 67), off(1920, 0, 67),
        metaText(1920, 0x05, "\rstar"), on(1920, 0, 69), off(3840, 0, 69),
    };
    const auto imported = importMidi(bytesOf(smf(1, 480, {events})));
    REQUIRE(imported.has_value());
    const auto& staff = imported->song.track(0).staff(0);
    CHECK(lyricsOf(staff.measure(0).voices[0]) ==
          std::vector<std::string>{"Twin-", "kle", "lit-", "tle"});
    CHECK(lyricsOf(staff.measure(1).voices[0]).front() == "star");
    // The new line before "star" ends the one before it (ADR-0480).
    const auto& beats = staff.measure(0).voices[0].beats;
    CHECK_FALSE((*beats[2].lyrics)[0].lineEnd);
    CHECK((*beats[3].lyrics)[0].lineEnd);
}

TEST_CASE("Lines of lyrics survive MIDI", "[io][midi][lyrics]") {
    // ADR-0480: a carriage return after the last syllable of a line.
    using Verses = std::vector<Syllable>;
    Song song = pianoSong(1);
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {noteBeat(Duration(NoteValue::Half), 60), noteBeat(Duration(NoteValue::Half), 62)};
    beats[0].lyrics = ghostnote::core::SharedOptional(Verses{{.text = "ven", .lineEnd = true}});
    beats[1].lyrics = ghostnote::core::SharedOptional(Verses{{.text = "ya"}});
    const auto result = exportMidi(song);
    CHECK(result.data.find("ven\r") != std::string::npos);
    const auto imported = importMidi(bytesOf(result.data));
    REQUIRE(imported.has_value());
    const auto& back = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    CHECK(*back[0].lyrics == *beats[0].lyrics);
    CHECK(*back[1].lyrics == *beats[1].lyrics);
}

TEST_CASE("MIDI import reads a karaoke file's words, title and artist", "[io][midi][lyrics]") {
    // A .kar file (a MIDI file marked "@KMIDI KARAOKE FILE") keeps its words in
    // text events: "@" lines are its header, "@T" lines its title and artist,
    // "\" starts a paragraph and "/" a line.
    std::vector<Event> melody{program(0, 0, 73)};
    for (int i = 0; i < 7; ++i) {
        melody.push_back(on(480 * i, 0, 60 + i));
        melody.push_back(off(480 * (i + 1), 0, 60 + i));
    }
    const auto data = bytesOf(
        smf(1, 480,
            {{metaText(0, 0x01, "@KMIDI KARAOKE FILE")},
             {metaText(0, 0x03, "Words"), metaText(0, 0x01, "@V0100"), metaText(0, 0x01, "@LENGL"),
              metaText(0, 0x01, "@TTwinkle"), metaText(0, 0x01, "@TTraditional"),
              metaText(0, 0x01, "\\Twin"), metaText(480, 0x01, "kle "), metaText(960, 0x01, "twin"),
              metaText(1440, 0x01, "kle"), metaText(1920, 0x01, "/lit"),
              metaText(2400, 0x01, "tle "), metaText(2880, 0x01, "star")},
             melody}));
    const auto imported = importMidi(data);
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());
    const Song& song = imported->song;
    CHECK(song.info().title == "Twinkle");
    CHECK(song.info().artist == "Traditional");
    REQUIRE(song.trackCount() == 1);
    const auto& staff = song.track(0).staff(0);
    CHECK(lyricsOf(staff.measure(0).voices[0]) ==
          std::vector<std::string>{"Twin-", "kle", "twin-", "kle"});
    CHECK(lyricsOf(staff.measure(1).voices[0]) ==
          std::vector<std::string>{"lit-", "tle", "star", ""});
}

TEST_CASE("MIDI import leaves the text events of other files alone", "[io][midi][lyrics]") {
    const std::vector<Event> events{metaText(0, 0x01, "Created by a sequencer"), on(0, 0, 60),
                                    off(1920, 0, 60)};
    const auto imported = importMidi(bytesOf(smf(1, 480, {events})));
    REQUIRE(imported.has_value());
    CHECK(lyricsOf(imported->song.track(0).staff(0).measure(0).voices[0]).front().empty());
}

TEST_CASE("MIDI export names stored system and page breaks as left out", "[io][midi]") {
    // ADR-0152: only the native format keeps the layout adjustments.
    using ghostnote::core::LayoutScope;
    using ghostnote::core::MeasureLayouts;
    ghostnote::core::Song song;
    song.appendMeasures(4);
    song.addTrack(ghostnote::core::Track::fromPreset(
        *ghostnote::core::findInstrumentPreset("electric-guitar")));
    std::vector<ghostnote::core::MeasureLayout> layouts(4);
    layouts[0].breakBefore =
        ghostnote::core::Break::Page; // before the first measure: means nothing
    layouts[2].breakBefore = ghostnote::core::Break::System;
    song.setMeasureLayouts(ghostnote::core::LayoutScope::song(),
                           ghostnote::core::MeasureLayouts(layouts));
    layouts = std::vector<ghostnote::core::MeasureLayout>(4);
    layouts[1].breakBefore = ghostnote::core::Break::Page;
    layouts[3].breakBefore = ghostnote::core::Break::Keep;
    song.setMeasureLayouts(ghostnote::core::LayoutScope::ofTrack(0),
                           ghostnote::core::MeasureLayouts(layouts));
    const std::vector<std::string> warnings = ghostnote::core::toStrings(exportMidi(song).warnings);
    CHECK(std::ranges::count(warnings, std::string("system and page breaks dropped (measure 3)")) ==
          1);
    CHECK(std::ranges::count(warnings, std::string("Electric Guitar: system and page breaks "
                                                   "dropped (2 times, first in measure 2)")) == 1);
    // Without them, nothing is said.
    song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts());
    song.setMeasureLayouts(LayoutScope::ofTrack(0), MeasureLayouts());
    for (const std::string& warning : ghostnote::core::toStrings(exportMidi(song).warnings)) {
        CHECK(warning.find("breaks") == std::string::npos);
    }
}

TEST_CASE("MIDI import keeps per-note velocity beside dynamics, accents, and ties",
          "[io][midi][velocity]") {
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::VelocityMode;

    // Measure 1 (played, mf=80, median 79): 75 -> Value(75), 78 -> Value(78), 80 -> Dynamic,
    // 100 -> Accent (80+16=96 != 100 -> Value(100)).
    // Measure 2 (played, mf=80, median 81): 48 -> ghost (80-32 == 48 -> Dynamic),
    // 80 -> Dynamic, 82 -> Value(82), 120 -> Marcato (80+32=112 != 120 -> Value(120)).
    // Measure 3 (played, mf=80, median 80): 50 -> ghost (80-32=48 != 50 -> Value(50)).
    // Measure 4 (played, pp=32, median 31): 1 -> ghost (clamp(32-32)=1 -> Dynamic).
    const auto imported = importMidi(bytesOf(smf(
        0, 96, {quartersAt({75, 78, 80, 100, 48, 80, 82, 120, 80, 80, 50, 80, 30, 32, 34, 1})})));
    REQUIRE(imported.has_value());
    const auto& staff = imported->song.track(0).staff(0);
    const auto& m1 = staff.measure(0).voices[0].beats;
    REQUIRE(m1.size() == 4);
    CHECK(m1[0].notes[0].effects.dynamic == Dynamic::MF);
    CHECK(m1[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 75});
    CHECK(m1[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 78});
    CHECK(m1[2].notes[0].effects.velocity == NoteVelocity{});
    CHECK(m1[3].notes[0].effects.accent == Accent::Accent);
    CHECK(m1[3].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 100});

    const auto& m2 = staff.measure(1).voices[0].beats;
    REQUIRE(m2.size() == 4);
    CHECK(m2[0].notes[0].effects.dynamic == Dynamic::MF);
    CHECK(m2[0].notes[0].effects.ghost);
    CHECK(m2[0].notes[0].effects.velocity == NoteVelocity{});
    CHECK(m2[1].notes[0].effects.velocity == NoteVelocity{});
    CHECK(m2[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 82});
    CHECK(m2[3].notes[0].effects.accent == Accent::Marcato);
    CHECK(m2[3].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 120});

    const auto& m3 = staff.measure(2).voices[0].beats;
    REQUIRE(m3.size() == 4);
    CHECK(m3[2].notes[0].effects.ghost);
    CHECK(m3[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 50});

    const auto& m4 = staff.measure(3).voices[0].beats;
    REQUIRE(m4.size() == 4);
    CHECK(m4[3].notes[0].effects.dynamic == Dynamic::PP);
    CHECK(m4[3].notes[0].effects.ghost);
    CHECK(m4[3].notes[0].effects.velocity == NoteVelocity{});

    // A note held over a barline carries the struck velocity on both struck and tied notes.
    const std::vector<Event> tiedEvents{
        program(0, 0, 73), on(0, 0, 71, 60),   off(96, 0, 71),  on(96, 0, 71, 62),
        off(192, 0, 71),   on(192, 0, 71, 58), off(288, 0, 71), on(288, 0, 71, 100),
        off(480, 0, 71),   on(480, 0, 71, 98), off(576, 0, 71), on(576, 0, 71, 102),
        off(672, 0, 71),   on(672, 0, 71, 99), off(768, 0, 71)};
    const auto held = importMidi(bytesOf(smf(0, 96, {tiedEvents})));
    REQUIRE(held.has_value());
    const auto& heldStaff = held->song.track(0).staff(0);
    const NoteVelocity expectedHeld{.mode = VelocityMode::Value, .value = 100};
    CHECK(heldStaff.measure(0).voices[0].beats[3].notes[0].effects.velocity == expectedHeld);
    CHECK(heldStaff.measure(1).voices[0].beats[0].notes[0].effects.tiedFromPrevious);
    CHECK(heldStaff.measure(1).voices[0].beats[0].notes[0].effects.velocity == expectedHeld);
}

TEST_CASE("MIDI export and re-import preserve per-note velocity values and offsets",
          "[io][midi][velocity]") {
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::VelocityMode;

    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    // Measure 1: default Dynamic (80), Value(81) (subtle within-2 override), Offset(+15 -> 95),
    // Offset(-100 -> clamped 1).
    Beat b0 = noteBeat(Duration(NoteValue::Quarter), 60);
    Beat b1 = noteBeat(Duration(NoteValue::Quarter), 62);
    b1.notes[0].effects.velocity = {.mode = VelocityMode::Value, .value = 81};
    Beat b2 = noteBeat(Duration(NoteValue::Quarter), 64);
    b2.notes[0].effects.velocity = {.mode = VelocityMode::Offset, .value = 15};
    Beat b3 = noteBeat(Duration(NoteValue::Quarter), 65);
    b3.notes[0].effects.velocity = {.mode = VelocityMode::Offset, .value = -100};
    // Measure 2: grace note with Value(111) leading into a beat with Value(45), plus a fretted
    // string-channel track with Offset and Value.
    Beat m2b0 = noteBeat(Duration(NoteValue::Whole), 67);
    m2b0.notes[0].effects.velocity = {.mode = VelocityMode::Value, .value = 45};
    Note grace{.pitch = Pitch::fromMidi(66)};
    grace.effects.velocity = {.mode = VelocityMode::Value, .value = 111};
    m2b0.graces = {
        ghostnote::core::Grace{.duration = Duration(NoteValue::Eighth), .notes = {grace}}};

    staff.measure(0).voices[0].beats = {b0, b1, b2, b3};
    staff.measure(1).voices[0].beats = {m2b0};

    const std::size_t g = song.addTrack(presetTrack("electric-guitar"));
    auto& guitar = song.track(g).staff(0);
    Note g0 = guitar.frettedNote(1, 5);
    g0.effects.dynamic = Dynamic::P;                                   // 48
    g0.effects.velocity = {.mode = VelocityMode::Offset, .value = 20}; // -> 68
    Note g1 = guitar.frettedNote(2, 3);
    g1.effects.velocity = {.mode = VelocityMode::Value, .value = 123};
    g1.effects.bend = ghostnote::core::BendCurve::bend(100);
    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {g0}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {g1}},
    };

    // Single-channel export and per-string channel export both emit exact NoteOn velocities.
    const ExportResult plain = exportMidi(song);
    CHECK(std::ranges::contains(ghostnote::core::toStrings(plain.warnings),
                                "Electric Guitar: bends dropped (measure 1)"));
    const std::vector<Message> plainMessages = messagesOf(plain.data);
    std::vector<std::pair<int, int>> pianoVels;
    for (const Message& m : plainMessages) {
        if (m.track == 1 && m.isNoteOn()) {
            pianoVels.emplace_back(m.a, m.b);
        }
    }
    CHECK(pianoVels == std::vector<std::pair<int, int>>{
                           {60, 80}, {62, 81}, {64, 95}, {65, 1}, {66, 111}, {67, 45}});

    const ExportResult strung = exportMidi(song, kStringChannels);
    CHECK(strung.warnings.empty());
    const std::vector<Message> strungMessages = messagesOf(strung.data);
    std::vector<std::pair<int, int>> guitarVels;
    for (const Message& m : strungMessages) {
        if (m.track == 2 && m.isNoteOn()) {
            guitarVels.emplace_back(m.a, m.b);
        }
    }
    CHECK(guitarVels == std::vector<std::pair<int, int>>{{69, 68}, {62, 123}});

    // Re-importing preserves every subtle and custom velocity including Value(81).
    const auto back = importMidi(bytesOf(strung.data));
    REQUIRE(back.has_value());
    const auto& backPiano0 = back->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(backPiano0.size() == 4);
    CHECK(backPiano0[0].notes[0].effects.velocity == NoteVelocity{});
    CHECK(backPiano0[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 81});
    CHECK(backPiano0[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});
    CHECK(backPiano0[3].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 1});

    const auto& backGuitar0 = back->song.track(1).staff(0).measure(0).voices[0].beats;
    REQUIRE(backGuitar0.size() == 2);
    CHECK(backGuitar0[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 68});
    CHECK(backGuitar0[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 123});

    // Repeated measures (MeasureRepeat and repeatTimes) preserve custom velocities on export.
    guitar.measure(1).repeat = ghostnote::core::MeasureRepeat::One;
    song.measureHeader(1).repeatTimes = 2;
    song.measureHeader(0).repeatStart = true;
    const ExportResult repeated = exportMidi(song);
    std::vector<int> repeatedGuitarVels;
    for (const Message& m : messagesOf(repeated.data)) {
        if (m.track == 2 && m.isNoteOn()) {
            repeatedGuitarVels.push_back(m.b);
        }
    }
    CHECK(repeatedGuitarVels == std::vector<int>{68, 123, 68, 123, 68, 123, 68, 123});
}

TEST_CASE("MIDI keeps the empty measures after the last note", "[io][midi]") {
    Song song = pianoSong(12);
    song.track(0).staff(0).measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 60)};
    const auto imported = importMidi(bytesOf(exportMidi(song).data));
    REQUIRE(imported.has_value());
    CHECK(imported->song.measureCount() == 12);
}
