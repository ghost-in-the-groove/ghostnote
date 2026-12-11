// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include "smf.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteTiming;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::io::exportMidi;
using ghostnote::io::ExportResult;
using ghostnote::io::importMidi;
using ghostnote::io::ImportResult;
using ghostnote::io::MidiOptions;
using ghostnote::io::detail::MidiEvent;
using ghostnote::io::detail::MidiFile;
using ghostnote::io::detail::MidiTrack;
using ghostnote::io::detail::Warnings;

struct NoteSpan {
    std::int64_t start = 0;
    std::int64_t end = 0;
    int channel = 0;
    int key = 0;

    friend bool operator==(const NoteSpan&, const NoteSpan&) = default;
};

std::vector<std::uint8_t> bytesOf(const std::string& data) {
    return {data.begin(), data.end()};
}

MidiFile parseSmf(const std::string& data) {
    Warnings warnings;
    const auto parsed = ghostnote::io::detail::readSmf(bytesOf(data), warnings);
    REQUIRE(parsed.has_value());
    return *parsed;
}

std::string encodeSingleTrack(int division, std::vector<MidiEvent> events,
                              std::int64_t endTick = 0) {
    std::ranges::stable_sort(events, [](const MidiEvent& a, const MidiEvent& b) {
        if (a.tick != b.tick) {
            return a.tick < b.tick;
        }
        return a.kind() < b.kind();
    });
    const std::int64_t lastEvent = events.empty() ? 0 : events.back().tick;
    MidiFile file{
        .format = 0,
        .division = division,
        .tracks = {MidiTrack{.events = std::move(events), .end = std::max(endTick, lastEvent)}}};
    return ghostnote::io::detail::writeSmf(file);
}

MidiEvent noteOn(std::int64_t tick, int channel, int key, int velocity = 80) {
    return MidiEvent{.tick = tick,
                     .status = static_cast<std::uint8_t>(ghostnote::io::detail::kNoteOn | channel),
                     .data = {static_cast<std::uint8_t>(key), static_cast<std::uint8_t>(velocity)}};
}

MidiEvent noteOff(std::int64_t tick, int channel, int key) {
    return MidiEvent{.tick = tick,
                     .status = static_cast<std::uint8_t>(ghostnote::io::detail::kNoteOff | channel),
                     .data = {static_cast<std::uint8_t>(key), 64}};
}

MidiEvent programChange(std::int64_t tick, int channel, int program) {
    return MidiEvent{.tick = tick,
                     .status =
                         static_cast<std::uint8_t>(ghostnote::io::detail::kProgramChange | channel),
                     .data = {static_cast<std::uint8_t>(program), 0}};
}

std::vector<NoteSpan> noteSpansOf(const MidiTrack& track) {
    std::vector<NoteSpan> active;
    std::vector<NoteSpan> done;
    for (const MidiEvent& event : track.events) {
        if (!event.isChannelMessage()) {
            continue;
        }
        const int kind = event.kind();
        const int ch = event.channel();
        const int key = event.data[0];
        if (kind == ghostnote::io::detail::kNoteOn && event.data[1] > 0) {
            active.push_back({.start = event.tick, .end = 0, .channel = ch, .key = key});
        } else if (kind == ghostnote::io::detail::kNoteOff ||
                   kind == ghostnote::io::detail::kNoteOn) {
            const auto it = std::ranges::find_if(active, [&](const NoteSpan& span) {
                return span.channel == ch && span.key == key;
            });
            REQUIRE(it != active.end());
            it->end = event.tick;
            done.push_back(*it);
            active.erase(it);
        }
    }
    REQUIRE(active.empty());
    return done;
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

} // namespace

TEST_CASE("On-grid MIDI imports default NoteTiming and exports byte-for-byte identically",
          "[io][midi][timing]") {
    std::vector<MidiEvent> events{programChange(0, 0, 0), noteOn(0, 0, 60),    noteOff(480, 0, 60),
                                  noteOn(480, 0, 64),     noteOff(960, 0, 64), noteOn(960, 0, 67),
                                  noteOff(1920, 0, 67)};
    const std::string input = encodeSingleTrack(480, std::move(events), 1920);
    const auto imported = importMidi(bytesOf(input));
    REQUIRE(imported.has_value());
    CHECK(imported->warnings.empty());

    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 3);
    for (const Beat& beat : beats) {
        REQUIRE(beat.notes.size() == 1);
        CHECK(beat.notes[0].effects.timing == NoteTiming{});
    }

    const ExportResult firstExport = exportMidi(imported->song);
    const auto secondImport = importMidi(bytesOf(firstExport.data));
    REQUIRE(secondImport.has_value());
    CHECK(secondImport->song == imported->song);
    CHECK(exportMidi(secondImport->song).data == firstExport.data);
}

TEST_CASE("MIDI import preserves early and late start offsets on a snapped written grid",
          "[io][midi][timing]") {
    // At division=960 (2x 480-ppqn), offsets convert to 480-ppqn ticks:
    // beat 1: raw 24 -> written 0, startOffset = +12
    // beat 2: raw 930 (960 - 30) -> written 1/4, startOffset = -15
    // beat 3: raw 1920, length 960 -> exact on grid, startOffset = 0, playedLength = 0
    // beat 4: raw 2891 (2880 + 11) -> written 3/4, startOffset = llround(11 * 480 / 960) = +6
    std::vector<MidiEvent> events{
        programChange(0, 0, 0), noteOn(24, 0, 60),    noteOff(984, 0, 60),
        noteOn(930, 0, 62),     noteOff(1890, 0, 62), noteOn(1920, 0, 64),
        noteOff(2880, 0, 64),   noteOn(2891, 0, 65),  noteOff(3840, 0, 65)};
    const auto imported = importMidi(bytesOf(encodeSingleTrack(960, std::move(events), 3840)));
    REQUIRE(imported.has_value());
    const auto& beats = imported->song.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 4);
    for (const Beat& beat : beats) {
        CHECK(beat.duration == Duration(NoteValue::Quarter));
    }
    CHECK(beats[0].notes[0].effects.timing == NoteTiming{.startOffset = 12, .playedLength = 0});
    CHECK(beats[1].notes[0].effects.timing == NoteTiming{.startOffset = -15, .playedLength = 0});
    CHECK(beats[2].notes[0].effects.timing == NoteTiming{});
    // beat 4 length is 3840 - 2891 = 949 ticks at 960 ppqn -> 475 ticks at 480 ppqn (!= 480).
    CHECK(beats[3].notes[0].effects.timing == NoteTiming{.startOffset = 6, .playedLength = 475});
}

TEST_CASE("MIDI import preserves playedLength for non-percussion and clamps bounds",
          "[io][midi][timing]") {
    SECTION("staccato, overlapped, and zero-length notes") {
        // Division 480:
        // beat 1: C4 0..100 (short staccato inside quarter grid -> playedLength = 100)
        // beat 2: D4 480..1010 (overlapped across beat 3 -> snapped 480..960, playedLength = 530)
        // beat 3: E4 960..960 (zero length -> playedLength = 0)
        // beat 4: F4 1440..1920 (exact quarter -> playedLength = 0)
        std::vector<MidiEvent> events{
            programChange(0, 0, 0), noteOn(0, 0, 60),     noteOff(100, 0, 60),
            noteOn(480, 0, 62),     noteOff(1010, 0, 62), noteOn(960, 0, 64),
            noteOff(960, 0, 64),    noteOn(1440, 0, 65),  noteOff(1920, 0, 65)};
        const auto imported = importMidi(bytesOf(encodeSingleTrack(480, std::move(events), 1920)));
        REQUIRE(imported.has_value());
        // Find each note by pitch across voices.
        auto findTiming = [&](int midi) -> NoteTiming {
            for (const auto& voice : imported->song.track(0).staff(0).measure(0).voices) {
                for (const Beat& beat : voice.beats) {
                    for (const Note& note : beat.notes) {
                        if (note.pitch.midiNumber() == midi) {
                            return note.effects.timing;
                        }
                    }
                }
            }
            return NoteTiming{.startOffset = -1, .playedLength = 1};
        };
        CHECK(findTiming(60) == NoteTiming{.startOffset = 0, .playedLength = 100});
        CHECK(findTiming(62) == NoteTiming{.startOffset = 0, .playedLength = 530});
        CHECK(findTiming(64) == NoteTiming{.startOffset = 0, .playedLength = 0});
        CHECK(findTiming(65) == NoteTiming{.startOffset = 0, .playedLength = 0});
    }

    SECTION("clamps playedLength above NoteTiming::kMaxLength") {
        // Four separate-length voices starting at 0 (72 is the earliest to end at 33 measures),
        // plus a 5th note at beat 2, force assignVoices() to cut 72 short to 1/4 while its raw
        // MIDI length (33 * 1920 = 63360) clamps to kMaxLength (61440).
        constexpr std::int64_t kThirtyThreeMeasures = 33 * 1920;
        std::vector<MidiEvent> events{programChange(0, 0, 0)};
        events.push_back(noteOn(0, 0, 72));
        events.push_back(noteOff(kThirtyThreeMeasures, 0, 72));
        for (int i = 0; i < 3; ++i) {
            events.push_back(noteOn(0, 0, 60 + i));
            events.push_back(noteOff(kThirtyThreeMeasures + (i + 1) * 480, 0, 60 + i));
        }
        events.push_back(noteOn(480, 0, 74));
        events.push_back(noteOff(960, 0, 74));

        const auto imported = importMidi(
            bytesOf(encodeSingleTrack(480, std::move(events), kThirtyThreeMeasures + 1440)));
        REQUIRE(imported.has_value());
        const Beat& first = imported->song.track(0).staff(0).measure(0).voices[0].beats[0];
        const auto it = std::ranges::find_if(
            first.notes, [](const Note& note) { return note.pitch.midiNumber() == 72; });
        REQUIRE(it != first.notes.end());
        CHECK(it->effects.timing.playedLength == NoteTiming::kMaxLength);
    }
}

TEST_CASE("MIDI import keeps percussion playedLength at zero while preserving startOffset",
          "[io][midi][timing]") {
    constexpr int kDrumChannel = 9;
    std::vector<MidiEvent> events{
        noteOn(18, kDrumChannel, 36, 100), noteOff(42, kDrumChannel, 36),
        noteOn(465, kDrumChannel, 38, 95), noteOff(489, kDrumChannel, 38),
        noteOn(960, kDrumChannel, 42, 80), noteOff(984, kDrumChannel, 42)};
    const auto imported = importMidi(bytesOf(encodeSingleTrack(480, std::move(events), 1920)));
    REQUIRE(imported.has_value());

    const auto& staff = imported->song.track(0).staff(0);
    const auto& hands = staff.measure(0).voices[0].beats;
    const auto& pedal = staff.measure(0).voices[1].beats;
    REQUIRE(pedal.size() >= 1);
    CHECK(pedal[0].notes[0].pitch.midiNumber() == 36);
    CHECK(pedal[0].notes[0].effects.timing == NoteTiming{.startOffset = 18, .playedLength = 0});

    REQUIRE(hands.size() >= 3);
    CHECK(hands[1].notes[0].pitch.midiNumber() == 38);
    CHECK(hands[1].notes[0].effects.timing == NoteTiming{.startOffset = -15, .playedLength = 0});
    CHECK(hands[2].notes[0].pitch.midiNumber() == 42);
    CHECK(hands[2].notes[0].effects.timing == NoteTiming{});
}

TEST_CASE("MIDI import attaches NoteTiming only to the attack note of a tied chain",
          "[io][midi][timing]") {
    // Beat 1-3: C4 (0..1440), Beat 4 through next measure beat 2: D4 (1458..2855)
    // Snapped written grid for D4: [3/4, 3/2), spelled as quarter in measure 1 + half in measure 2.
    std::vector<MidiEvent> events{programChange(0, 0, 0), noteOn(0, 0, 60), noteOff(1440, 0, 60),
                                  noteOn(1458, 0, 62), noteOff(2855, 0, 62)};
    const auto imported = importMidi(bytesOf(encodeSingleTrack(480, std::move(events), 3840)));
    REQUIRE(imported.has_value());
    const auto& staff = imported->song.track(0).staff(0);
    REQUIRE(staff.measureCount() == 2);

    const auto& m0 = staff.measure(0).voices[0].beats;
    const auto& m1 = staff.measure(1).voices[0].beats;
    REQUIRE(m0.size() == 2);
    REQUIRE(m1.size() >= 1);

    const Note& attack = m0[1].notes[0];
    CHECK_FALSE(attack.effects.tiedFromPrevious);
    CHECK(attack.effects.timing == NoteTiming{.startOffset = 18, .playedLength = 1397});

    const Note& continuation = m1[0].notes[0];
    CHECK(continuation.effects.tiedFromPrevious);
    CHECK(continuation.effects.timing == NoteTiming{});
}

TEST_CASE("MIDI export shifts NoteOn, overrides NoteOff, clamps at zero, and extends EndOfTrack",
          "[io][midi][timing]") {
    SECTION("single-channel track") {
        Song song = pianoSong(1);
        auto& staff = song.track(0).staff(0);

        // Beat 1: startOffset -240 clamps to tick 0; playedLength 120 overrides staccato & letRing.
        Beat b0 = noteBeat(Duration(NoteValue::Half), 60);
        b0.notes[0].effects.staccato = true;
        b0.notes[0].effects.letRing = true;
        b0.notes[0].effects.timing = {.startOffset = -240, .playedLength = 120};

        // Beat 3: startOffset +120, playedLength 0 (follows written half = 4/4 -> past measure
        // end!).
        Beat b1 = noteBeat(Duration(NoteValue::Half), 64);
        b1.notes[0].effects.timing = {.startOffset = 120, .playedLength = 0};

        staff.measure(0).voices[0].beats = {b0, b1};

        const ExportResult exported = exportMidi(song);
        const MidiFile smf = parseSmf(exported.data);
        REQUIRE(smf.division == 960);
        REQUIRE(smf.tracks.size() == 2);
        const MidiTrack& piano = smf.tracks[1];

        // At 960 ppqn (2x 480):
        // b0: start = max(0, 0 - 480) = 0, end = 0 + 240 = 240
        // b1: written start = 1920, start = 1920 + 240 = 2160, end = 2160 + 1920 = 4080 (> 3840!)
        CHECK(noteSpansOf(piano) ==
              std::vector<NoteSpan>{{.start = 0, .end = 240, .channel = 0, .key = 60},
                                    {.start = 2160, .end = 4080, .channel = 0, .key = 64}});
        CHECK(piano.end >= 4080);

        // Max startOffset bounds (+7680 shifts +4 whole notes).
        Song bounded = pianoSong(1);
        Beat maxShift = noteBeat(Duration(NoteValue::Whole), 67);
        maxShift.notes[0].effects.timing = {.startOffset = NoteTiming::kMaxStartOffset,
                                            .playedLength = 240};
        bounded.track(0).staff(0).measure(0).voices[0].beats = {maxShift};
        const MidiFile boundedSmf = parseSmf(exportMidi(bounded).data);
        REQUIRE(boundedSmf.tracks.size() == 2);
        CHECK(noteSpansOf(boundedSmf.tracks[1]) ==
              std::vector<NoteSpan>{{.start = 15360, .end = 15840, .channel = 0, .key = 67}});
        CHECK(boundedSmf.tracks[1].end >= 15840);
    }

    SECTION("string-per-channel track") {
        Song song;
        song.appendMeasures(1);
        song.addTrack(presetTrack("electric-guitar"));
        auto& guitar = song.track(0).staff(0);

        Note s1 = guitar.frettedNote(1, 0);
        s1.effects.timing = {.startOffset = 60, .playedLength = 300};
        s1.effects.bend = ghostnote::core::BendCurve::bend(100);

        Note s2 = guitar.frettedNote(2, 0);
        s2.effects.timing = {.startOffset = 240, .playedLength = 480};

        guitar.measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Half), .notes = {s1}},
            Beat{.duration = Duration(NoteValue::Half), .notes = {s2}},
        };

        const ExportResult exported = exportMidi(song, MidiOptions{.stringChannels = true});
        CHECK(exported.warnings.empty());
        const MidiFile smf = parseSmf(exported.data);
        REQUIRE(smf.division == 960);
        REQUIRE(smf.tracks.size() == 2);
        const MidiTrack& track = smf.tracks[1];

        // s1 (string 1 -> ch 0, E4=64): start 0 + 120 = 120, end 120 + 600 = 720
        // s2 (string 2 -> ch 1, B3=59): written 1920 + 480 = 2400, end 2400 + 960 = 3360
        CHECK(noteSpansOf(track) ==
              std::vector<NoteSpan>{{.start = 120, .end = 720, .channel = 0, .key = 64},
                                    {.start = 2400, .end = 3360, .channel = 1, .key = 59}});

        // Extend past measure end to verify EndOfTrack extension on string-per-channel tracks.
        guitar.measure(0).voices[0].beats[1].notes[0].effects.timing = {.startOffset = 1920,
                                                                        .playedLength = 960};
        const MidiFile extended =
            parseSmf(exportMidi(song, MidiOptions{.stringChannels = true}).data);
        REQUIRE(extended.tracks.size() == 2);
        // s2: written 1920 + 3840 = 5760, end = 5760 + 1920 = 7680
        CHECK(extended.tracks[1].end >= 7680);
    }
}

TEST_CASE("MIDI export and re-import round-trip played timing across tracks and tied notes",
          "[io][midi][timing]") {
    Song song = pianoSong(2);
    auto& piano = song.track(0).staff(0);
    Beat p0 = noteBeat(Duration(NoteValue::Quarter), 60);
    p0.notes[0].effects.timing = {.startOffset = 20, .playedLength = 300};
    Beat p1 = noteBeat(Duration(NoteValue::Quarter), 62);
    p1.notes[0].effects.timing = {.startOffset = -15, .playedLength = 420};
    Beat p2 = noteBeat(Duration(NoteValue::Half), 64);
    p2.notes[0].effects.timing = {.startOffset = 10, .playedLength = 1860};
    Beat p3 = noteBeat(Duration(NoteValue::Half), 64);
    p3.notes[0].effects.tiedFromPrevious = true;
    Beat p4 = noteBeat(Duration(NoteValue::Half), 65);
    p4.notes[0].effects.timing = {.startOffset = 0, .playedLength = 960};
    piano.measure(0).voices[0].beats = {p0, p1, p2};
    piano.measure(1).voices[0].beats = {p3, p4};

    const std::size_t drumIndex = song.addTrack(presetTrack("drum-kit"));
    auto& drums = song.track(drumIndex).staff(0);
    Beat d0 = noteBeat(Duration(NoteValue::Quarter), 38);
    d0.notes[0].effects.timing = {.startOffset = 12, .playedLength = 0};
    Beat d1 = noteBeat(Duration(NoteValue::Quarter), 42);
    d1.notes[0].effects.timing = {.startOffset = -8, .playedLength = 0};
    Beat d2 = noteBeat(Duration(NoteValue::Half), 42);
    drums.measure(0).voices[0].beats = {d0, d1, d2};
    drums.measure(1).voices[0].beats = {noteBeat(Duration(NoteValue::Whole), 42)};

    const std::size_t guitarIndex = song.addTrack(presetTrack("electric-guitar"));
    auto& guitar = song.track(guitarIndex).staff(0);
    Note g0 = guitar.frettedNote(1, 5);
    g0.effects.timing = {.startOffset = 15, .playedLength = 880};
    Note g1 = guitar.frettedNote(2, 3);
    g1.effects.timing = {.startOffset = -12, .playedLength = 900};
    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {g0}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {g1}},
    };
    guitar.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {guitar.frettedNote(3, 2)}},
    };

    const ExportResult exported = exportMidi(song, MidiOptions{.stringChannels = true});
    const auto reimported = importMidi(bytesOf(exported.data));
    REQUIRE(reimported.has_value());

    const auto& backPiano = reimported->song.track(0).staff(0);
    REQUIRE(backPiano.measureCount() == 2);
    const auto& bm0 = backPiano.measure(0).voices[0].beats;
    const auto& bm1 = backPiano.measure(1).voices[0].beats;
    REQUIRE(bm0.size() == 3);
    REQUIRE(bm1.size() >= 2);
    CHECK(bm0[0].notes[0].effects.timing == NoteTiming{.startOffset = 20, .playedLength = 300});
    CHECK(bm0[1].notes[0].effects.timing == NoteTiming{.startOffset = -15, .playedLength = 420});
    CHECK(bm0[2].notes[0].effects.timing == NoteTiming{.startOffset = 10, .playedLength = 1860});
    CHECK(bm1[0].notes[0].effects.tiedFromPrevious);
    CHECK(bm1[0].notes[0].effects.timing == NoteTiming{});
    CHECK(bm1[1].notes[0].effects.timing == NoteTiming{});

    const auto& backDrums = reimported->song.track(1).staff(0).measure(0).voices[0].beats;
    REQUIRE(backDrums.size() >= 3);
    CHECK(backDrums[0].notes[0].effects.timing == NoteTiming{.startOffset = 12, .playedLength = 0});
    CHECK(backDrums[1].notes[0].effects.timing == NoteTiming{.startOffset = -8, .playedLength = 0});
    CHECK(backDrums[2].notes[0].effects.timing == NoteTiming{});

    const auto& backGuitar = reimported->song.track(2).staff(0).measure(0).voices[0].beats;
    REQUIRE(backGuitar.size() == 2);
    CHECK(backGuitar[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 15, .playedLength = 880});
    CHECK(backGuitar[1].notes[0].effects.timing ==
          NoteTiming{.startOffset = -12, .playedLength = 900});
}

TEST_CASE("MIDI import preserves an attack that snaps to the final barline", "[io][midi][timing]") {
    const std::vector<MidiEvent> events{noteOn(0, 0, 60), noteOff(480, 0, 60), noteOn(1910, 0, 67),
                                        noteOff(1920, 0, 67)};
    const auto imported = importMidi(bytesOf(encodeSingleTrack(480, events, 1920)));
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.measureCount() == 1);

    const MidiFile exported = parseSmf(exportMidi(imported->song).data);
    REQUIRE(exported.tracks.size() == 2);
    const auto spans = noteSpansOf(exported.tracks[1]);
    REQUIRE(spans.size() == 2);
    CHECK(spans[1].key == 67);
    CHECK(spans[1].start * 480 == 1910 * exported.division);
    CHECK(spans[1].end * 480 == 1920 * exported.division);
}

TEST_CASE("MIDI string channels reset bends when played timing changes note order",
          "[io][midi][timing]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(presetTrack("electric-guitar"));
    Staff& guitar = song.track(0).staff(0);
    Note plain = guitar.frettedNote(3, 5);
    plain.effects.timing = {.startOffset = 960, .playedLength = 120};
    Note bent = guitar.frettedNote(3, 7);
    bent.effects.bend = ghostnote::core::BendCurve::preBend(200);

    guitar.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {plain}},
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {bent}},
    };
    const MidiFile exported = parseSmf(exportMidi(song, MidiOptions{.stringChannels = true}).data);
    REQUIRE(exported.tracks.size() == 2);

    int bend = 8192;
    bool heardBent = false;
    bool heardPlain = false;
    for (const MidiEvent& event : exported.tracks[1].events) {
        if (event.channel() != 2 || !event.isChannelMessage()) {
            continue;
        }
        if (event.kind() == ghostnote::io::detail::kPitchBend) {
            bend = event.data[0] + 128 * event.data[1];
        }
        if (event.kind() == ghostnote::io::detail::kNoteOn && event.data[1] > 0) {
            if (event.data[0] == 62) {
                heardBent = true;
                CHECK(bend == 8875);
            } else if (event.data[0] == 60) {
                heardPlain = true;
                CHECK(heardBent);
                CHECK(bend == 8192);
            }
        }
    }
    CHECK(heardBent);
    CHECK(heardPlain);
}

TEST_CASE("MIDI exports swing after applying the written note's played timing",
          "[io][midi][timing]") {
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    Staff& piano = song.track(0).staff(0);
    Beat second = noteBeat(Duration(NoteValue::Eighth), 62);
    second.notes[0].effects.timing.startOffset = 120;
    piano.measure(0).voices[0].beats = {noteBeat(Duration(NoteValue::Eighth), 60), second};

    const MidiFile exported = parseSmf(exportMidi(song).data);
    REQUIRE(exported.tracks.size() == 2);
    const auto spans = noteSpansOf(exported.tracks[1]);
    REQUIRE(spans.size() == 2);
    CHECK(spans[1].key == 62);
    // Written 240 + 120 is 360. Swing places 360 at 400 and the end at 640.
    CHECK(spans[1].start * 480 == 400 * exported.division);
    CHECK(spans[1].end * 480 == 640 * exported.division);
}

TEST_CASE("MIDI played timing crosses into the preceding played measure at a repeat",
          "[io][midi][timing]") {
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    song.measureHeader(1).repeatTimes = 2;
    Beat attack = noteBeat(Duration(NoteValue::Quarter), 60);
    attack.notes[0].effects.timing = {.startOffset = -120, .playedLength = 360};
    song.track(0).staff(0).measure(0).voices[0].beats = {attack};

    const MidiFile exported = parseSmf(exportMidi(song).data);
    REQUIRE(exported.tracks.size() == 2);
    const auto spans = noteSpansOf(exported.tracks[1]);
    REQUIRE(spans.size() == 2);
    // The first pass clamps at the beginning. On repeat, the attack starts
    // 120 ticks before the jump, in the preceding straight measure.
    CHECK(spans[0].start == 0);
    CHECK(spans[0].end * 480 == 400 * exported.division);
    CHECK(spans[1].start * 480 == 3720 * exported.division);
    CHECK(spans[1].end * 480 == 4160 * exported.division);
}
