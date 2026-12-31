// SPDX-License-Identifier: AGPL-3.0-or-later
// The export as it sounds writes palm mutes, dead notes, harmonics, tapping,
// slap and pop as the keyswitches and controllers of the library a track plays
// through, or as General MIDI's programs (ADR-0445): what each note of the file
// carries is what playback says it is touched with.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include "smf.hpp"
#include "warnings.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;
using core::BassTechnique;
using core::Beat;
using core::Duration;
using core::Note;
using core::NoteValue;
using core::Song;
using core::Technique;
using ghostnote::audio::Sequence;

constexpr int kPlainKey = 24;
constexpr int kPalmKey = 25;
constexpr int kDeadKey = 26;
constexpr int kHarmonicKey = 27;
constexpr int kTapKey = 28;
constexpr int kSlapKey = 29;
constexpr int kPopKey = 30;
constexpr int kMutingController = 70;

detail::MidiFile parse(const std::string& data) {
    detail::Warnings warnings;
    const std::vector<std::uint8_t> bytes(data.begin(), data.end());
    auto parsed = detail::readSmf(bytes, warnings);
    REQUIRE(parsed.has_value());
    return *std::move(parsed);
}

// A library with a keyswitch for each technique, and the one for plain notes.
core::TrackTechniques fullLibrary() {
    core::TrackTechniques table;
    table.of(Technique::Plain) = {.keyswitch = kPlainKey};
    table.of(Technique::PalmMute) = {.keyswitch = kPalmKey};
    table.of(Technique::Dead) = {.keyswitch = kDeadKey};
    table.of(Technique::Harmonic) = {.keyswitch = kHarmonicKey};
    table.of(Technique::Tap) = {.keyswitch = kTapKey};
    table.of(Technique::Slap) = {.keyswitch = kSlapKey};
    table.of(Technique::Pop) = {.keyswitch = kPopKey};
    return table;
}

// What a note of the file is, with what was written before it.
struct Heard {
    std::int64_t tick = 0;
    int channel = 0;
    int key = 0;
    Technique technique = Technique::Plain;
};

struct Decoded {
    std::vector<Heard> notes;
    std::size_t switches = 0;      // keyswitch notes and controller changes
    std::size_t programs = 0;      // program changes after the first of each channel
    bool switchRightBefore = true; // each keyswitch is followed by a note at its tick
    std::set<int> keys;            // the keys struck
};

// The notes of `track` as a sampler with `table` would read them (a keyswitch is
// not a note: it chooses the technique of the notes after it on its channel), or,
// without a table, as a General MIDI player would (a program is a technique).
Decoded decode(const detail::MidiFile& file, std::size_t track,
               const core::TrackTechniques* table) {
    Decoded decoded;
    std::map<int, Technique> byKey;
    if (table != nullptr) {
        for (std::size_t i = 0; i < core::kTechniqueCount; ++i) {
            if (table->controls[i].keyswitch >= 0) {
                byKey[table->controls[i].keyswitch] = static_cast<Technique>(i);
            }
        }
    }
    const std::map<int, Technique> byProgram{{28, Technique::PalmMute},
                                             {31, Technique::Harmonic},
                                             {36, Technique::Slap},
                                             {37, Technique::Pop}};
    std::map<int, Technique> channelTechnique; // keyswitch state, by channel
    std::map<int, int> cc;                     // muting controller's level, by channel
    std::map<int, int> program;
    std::map<int, bool> seenProgram;
    std::int64_t openSwitch = -1;
    for (const detail::MidiEvent& event : file.tracks.at(track).events) {
        if (!event.isChannelMessage()) {
            continue;
        }
        const int channel = event.channel();
        if (event.kind() == detail::kProgramChange) {
            program[channel] = event.data[0];
            if (seenProgram[channel]) {
                ++decoded.programs;
            }
            seenProgram[channel] = true;
            continue;
        }
        if (event.kind() == detail::kController && event.data[0] == kMutingController) {
            cc[channel] = event.data[1];
            ++decoded.switches;
            continue;
        }
        if (event.kind() != detail::kNoteOn || event.data[1] == 0) {
            continue;
        }
        const int key = event.data[0];
        if (table != nullptr && byKey.contains(key)) {
            channelTechnique[channel] = byKey.at(key);
            ++decoded.switches;
            openSwitch = event.tick;
            continue;
        }
        if (openSwitch >= 0 && openSwitch != event.tick) {
            decoded.switchRightBefore = false;
        }
        openSwitch = -1;
        Technique technique = Technique::Plain;
        if (table != nullptr) {
            technique = channelTechnique.contains(channel) ? channelTechnique.at(channel)
                                                           : Technique::Plain;
            if (technique == Technique::Plain && cc[channel] > 0) {
                technique = Technique::PalmMute;
            }
        } else if (byProgram.contains(program[channel])) {
            technique = byProgram.at(program[channel]);
        }
        decoded.notes.push_back({event.tick, channel, key, technique});
        decoded.keys.insert(key);
    }
    return decoded;
}

// The techniques playback gives the notes of track `t`, by time then key, as the
// file carries them: a technique `carried` says is not written is played plain.
std::vector<std::pair<int, Technique>> performed(const Sequence& sequence, std::uint32_t t,
                                                 const std::vector<Technique>& carried) {
    std::vector<core::PerformedNote> notes = sequence.performance();
    std::erase_if(notes, [t](const core::PerformedNote& note) { return note.track != t; });
    std::ranges::stable_sort(notes, [](const core::PerformedNote& a, const core::PerformedNote& b) {
        return a.start < b.start || (a.start == b.start && a.key < b.key);
    });
    std::vector<std::pair<int, Technique>> result;
    for (const core::PerformedNote& note : notes) {
        const bool written = std::ranges::find(carried, note.touch()) != carried.end();
        result.emplace_back(note.key, written ? note.touch() : Technique::Plain);
    }
    return result;
}

const std::vector<Technique> kAll{Technique::PalmMute, Technique::Dead, Technique::Harmonic,
                                  Technique::Tap,      Technique::Slap, Technique::Pop};

Beat beatOf(NoteValue value, std::vector<Note> notes) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

// A track of `preset` on a song of one measure (4/4, quarter = 120), its notes
// with the techniques the tests ask for.
struct Played {
    Song song;
    std::size_t track = 0;

    explicit Played(const char* preset = "electric-guitar", std::size_t measures = 1) {
        song.appendMeasures(measures);
        track = song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset(preset)));
    }

    core::Staff& staff() { return song.track(track).staff(0); }

    Note note(int string, int fret) { return staff().frettedNote(string, fret); }

    Note muted(int string, int fret) {
        Note result = note(string, fret);
        result.effects.palmMute = true;
        return result;
    }

    Note dead(int string, int fret) {
        Note result = note(string, fret);
        result.effects.deadNote = true;
        return result;
    }

    Note harmonic(int string) {
        Note result = note(string, 12);
        result.effects.harmonic = {.kind = core::HarmonicKind::Natural, .fretTenths = 120};
        return result;
    }

    void beats(std::size_t measure, std::vector<Beat> list) {
        staff().measure(measure).voices[0].beats = std::move(list);
    }
};

Beat bassBeat(NoteValue value, std::vector<Note> notes, BassTechnique technique) {
    Beat result = beatOf(value, std::move(notes));
    result.effects.bassTechnique = technique;
    return result;
}

// A measure of eighth notes that has every technique, and plain notes between: a
// chord with a muted note above a plain one and below another, a harmonic after
// a mute, a dead note on a string whose neighbour rings, a tap.
void fillWithTechniques(Played& guitar) {
    Note ringing = guitar.note(3, 0);
    ringing.effects.letRing = true;
    guitar.beats(0, {beatOf(NoteValue::Eighth, {guitar.note(6, 0), guitar.muted(5, 2)}),
                     beatOf(NoteValue::Eighth, {guitar.muted(6, 2), guitar.note(5, 0)}),
                     beatOf(NoteValue::Eighth, {guitar.harmonic(4)}),
                     beatOf(NoteValue::Eighth, {ringing}),
                     beatOf(NoteValue::Eighth, {guitar.dead(2, 0)}),
                     beatOf(NoteValue::Eighth, {guitar.muted(3, 2)}),
                     beatOf(NoteValue::Eighth, {guitar.note(3, 2)}),
                     bassBeat(NoteValue::Eighth, {guitar.note(2, 3)}, BassTechnique::Tap)});
}

// How many times the technique of a note differs from the one before it, from
// plain: the keyswitches a table needs.
std::size_t changes(const std::vector<std::pair<int, Technique>>& notes) {
    Technique now = Technique::Plain;
    std::size_t count = 0;
    for (const auto& [key, technique] : notes) {
        count += technique != now ? 1 : 0;
        now = technique;
    }
    return count;
}

bool said(const std::vector<std::string>& warnings, const std::string& part) {
    return std::ranges::any_of(warnings, [&part](const std::string& line) {
        return line.find(part) != std::string::npos;
    });
}

struct Exported {
    Sequence sequence;
    ghostnote::io::ExportResult result;
    detail::MidiFile file;
};

Exported exportOf(const Song& song, const ghostnote::io::MidiOptions& options) {
    Exported out{.sequence = Sequence(song, {.keepPitch = options.stringChannels}),
                 .result = {},
                 .file = {}};
    const auto notes = out.sequence.performance();
    out.result =
        options.stringChannels
            ? ghostnote::io::exportMidiAsPlayed(song, notes, out.sequence.performedPitch(), options)
            : ghostnote::io::exportMidiAsPlayed(song, notes, options);
    out.file = parse(out.result.data);
    return out;
}

} // namespace

TEST_CASE("Export as it sounds with keyswitches: each note carries the technique playback gives it",
          "[io][midi][played][techniques]") {
    Played guitar;
    fillWithTechniques(guitar);
    const core::TrackTechniques library = fullLibrary();
    const Exported with = exportOf(guitar.song, {.threads = 1, .techniques = {library}});
    const Decoded heard = decode(with.file, 1, &library);
    const auto expected = performed(with.sequence, 0, kAll);
    REQUIRE(heard.notes.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        INFO("note " << i);
        CHECK(heard.notes[i].key == expected[i].first);
        CHECK(heard.notes[i].technique == expected[i].second);
    }
    // Every technique of the song is there (not vacuous), each switch written
    // when the technique changes and no more, right before its note, and no
    // switch is struck as a note.
    const std::set<Technique> seen = [&] {
        std::set<Technique> techniques;
        for (const Heard& note : heard.notes) {
            techniques.insert(note.technique);
        }
        return techniques;
    }();
    CHECK(seen == std::set<Technique>{Technique::Plain, Technique::PalmMute, Technique::Dead,
                                      Technique::Harmonic, Technique::Tap});
    CHECK(heard.switches == changes(expected));
    CHECK(heard.switchRightBefore);
    CHECK(*heard.keys.begin() >= 40);
    // Nothing is said to be left out.
    CHECK_FALSE(said(ghostnote::core::toStrings(with.result.warnings), "palm mutes dropped"));
    CHECK_FALSE(said(ghostnote::core::toStrings(with.result.warnings), "dead notes dropped"));
    CHECK_FALSE(said(ghostnote::core::toStrings(with.result.warnings), "harmonics dropped"));
    CHECK_FALSE(said(ghostnote::core::toStrings(with.result.warnings), "bass techniques"));
}

TEST_CASE("Export as it sounds: how much of the palm is on goes out and comes back",
          "[io][midi][played][techniques]") {
    const std::vector<int> palms{100, 70, 25, 0};
    Played guitar;
    std::vector<Beat> beats;
    for (const int percent : palms) {
        Note note = guitar.note(6, 0);
        note.effects.palmMute = core::PalmMute::of(percent);
        beats.push_back(beatOf(NoteValue::Quarter, {note}));
    }
    guitar.beats(0, beats);
    const auto levels = [](const detail::MidiFile& file, int controller) {
        std::vector<int> found;
        for (const detail::MidiEvent& event : file.tracks.at(1).events) {
            if (event.isChannelMessage() && event.kind() == detail::kController &&
                event.data[0] == controller) {
                found.push_back(event.data[1]);
            }
        }
        return found;
    };
    const Exported out = exportOf(guitar.song, {.threads = 1});
    CHECK(levels(out.file, detail::kPalmController) == std::vector{127, 89, 32, 0});
    const std::vector<std::uint8_t> bytes(out.result.data.begin(), out.result.data.end());
    const auto back = ghostnote::io::importMidi(bytes);
    REQUIRE(back.has_value());
    std::vector<int> read;
    for (const Beat& beat : back->song.track(0).staff(0).measure(0).voices[0].beats) {
        for (const Note& note : beat.notes) {
            read.push_back(note.effects.palmMute.percent);
        }
    }
    CHECK(read == palms);

    // A library with a controller of its own for a palm mute has it there, and no other.
    core::TrackTechniques library;
    library.of(Technique::PalmMute) = {.cc = kMutingController};
    const Exported own = exportOf(guitar.song, {.threads = 1, .techniques = {library}});
    CHECK(levels(own.file, kMutingController) == std::vector{127, 89, 32, 0});
    CHECK(levels(own.file, detail::kPalmController).empty());

    // A song whose palm mutes are all whole is written as it always was.
    for (Beat& beat : guitar.staff().measure(0).voices[0].beats) {
        beat.notes[0].effects.palmMute = true;
    }
    CHECK(levels(exportOf(guitar.song, {.threads = 1}).file, detail::kPalmController).empty());
}

TEST_CASE("Export as it sounds with keyswitches: the notes keep their order, and the file's "
          "notes are those without them",
          "[io][midi][played][techniques]") {
    Played guitar;
    fillWithTechniques(guitar);
    const core::TrackTechniques library = fullLibrary();
    // The chord with a muted note below and one above its plain note: the keys
    // and the ticks of the notes are the same as without any library, for the
    // programs only add program changes.
    const Exported with = exportOf(guitar.song, {.threads = 1, .techniques = {library}});
    const Exported without = exportOf(guitar.song, {.threads = 1});
    const Decoded a = decode(with.file, 1, &library);
    const Decoded b = decode(without.file, 1, nullptr);
    REQUIRE(a.notes.size() == b.notes.size());
    for (std::size_t i = 0; i < a.notes.size(); ++i) {
        CHECK(a.notes[i].tick == b.notes[i].tick);
        CHECK(a.notes[i].key == b.notes[i].key);
    }
    // At the tick of the first chord a plain note, then the muted note: in the
    // order of their keys, the switch between them.
    REQUIRE(a.notes.size() > 2);
    CHECK(a.notes[0].tick == a.notes[1].tick);
    CHECK(a.notes[0].technique == Technique::Plain);
    CHECK(a.notes[1].technique == Technique::PalmMute);
    // The second: muted first, then plain.
    CHECK(a.notes[2].technique == Technique::PalmMute);
    CHECK(a.notes[3].technique == Technique::Plain);
}

TEST_CASE("Export as it sounds with keyswitches, a channel a string: each string's channel carries "
          "its notes' techniques",
          "[io][midi][played][techniques]") {
    Played guitar;
    fillWithTechniques(guitar);
    const core::TrackTechniques library = fullLibrary();
    const Exported with =
        exportOf(guitar.song, {.threads = 1, .stringChannels = true, .techniques = {library}});
    const Decoded heard = decode(with.file, 1, &library);
    const auto expected = performed(with.sequence, 0, kAll);
    REQUIRE(heard.notes.size() == expected.size());
    // Notes in the file's order are by tick, then by string: compare as sets of
    // (key, technique) per tick.
    std::multiset<std::pair<int, Technique>> want(expected.begin(), expected.end());
    std::multiset<std::pair<int, Technique>> got;
    for (const Heard& note : heard.notes) {
        got.emplace(note.key, note.technique);
    }
    CHECK(got == want);
    CHECK(heard.switchRightBefore);
    CHECK(*heard.keys.begin() >= 40);
    // The strings sound on their own channels.
    std::set<int> channels;
    for (const Heard& note : heard.notes) {
        channels.insert(note.channel);
    }
    CHECK(channels.size() > 3);
    // A note is struck once, on the channel of its string, whatever it is.
    const Exported plain = exportOf(guitar.song, {.threads = 1, .stringChannels = true});
    CHECK(decode(plain.file, 1, nullptr).notes.size() == heard.notes.size());
}

TEST_CASE("Export as it sounds with keyswitches: a track whose notes have no technique is the file "
          "it was without a library",
          "[io][midi][played][techniques]") {
    Played guitar;
    guitar.beats(0, {beatOf(NoteValue::Quarter, {guitar.note(6, 0)}),
                     beatOf(NoteValue::Quarter, {guitar.note(5, 2), guitar.note(4, 2)}),
                     beatOf(NoteValue::Half, {guitar.note(3, 0)})});
    const core::TrackTechniques library = fullLibrary();
    for (const bool strings : {false, true}) {
        const Exported with = exportOf(
            guitar.song, {.threads = 1, .stringChannels = strings, .techniques = {library}});
        const Exported without = exportOf(guitar.song, {.threads = 1, .stringChannels = strings});
        CHECK(with.result.data == without.result.data);
    }
}

TEST_CASE("Export as it sounds with keyswitches: two tracks with two libraries, each its own keys",
          "[io][midi][played][techniques]") {
    Played guitar;
    fillWithTechniques(guitar);
    const std::size_t bass =
        guitar.song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-bass")));
    Note palm = guitar.song.track(bass).staff(0).frettedNote(4, 3);
    palm.effects.palmMute = true;
    guitar.song.track(bass).staff(0).measure(0).voices[0].beats = {
        bassBeat(NoteValue::Eighth, {guitar.song.track(bass).staff(0).frettedNote(4, 0)},
                 BassTechnique::Slap),
        bassBeat(NoteValue::Eighth, {guitar.song.track(bass).staff(0).frettedNote(4, 2)},
                 BassTechnique::Pop),
        beatOf(NoteValue::Eighth, {guitar.song.track(bass).staff(0).frettedNote(3, 2)}),
        beatOf(NoteValue::Eighth, {palm}),
        bassBeat(NoteValue::Eighth, {guitar.song.track(bass).staff(0).frettedNote(3, 0)},
                 BassTechnique::Slap)};
    // The bass's library: keys of its own, with a slap and a pop but no palm mute.
    core::TrackTechniques bassLibrary;
    bassLibrary.of(Technique::Plain) = {.keyswitch = 11};
    bassLibrary.of(Technique::Slap) = {.keyswitch = 12};
    bassLibrary.of(Technique::Pop) = {.keyswitch = 13};
    const core::TrackTechniques guitarLibrary = fullLibrary();
    const Exported out =
        exportOf(guitar.song, {.threads = 1, .techniques = {guitarLibrary, bassLibrary}});
    const Decoded guitarHeard = decode(out.file, 1, &guitarLibrary);
    const Decoded bassHeard = decode(out.file, 2, &bassLibrary);
    const auto guitarWant = performed(out.sequence, 0, kAll);
    const auto bassWant = performed(out.sequence, 1, {Technique::Slap, Technique::Pop});
    REQUIRE(guitarHeard.notes.size() == guitarWant.size());
    REQUIRE(bassHeard.notes.size() == bassWant.size());
    for (std::size_t i = 0; i < guitarWant.size(); ++i) {
        CHECK(guitarHeard.notes[i].technique == guitarWant[i].second);
    }
    for (std::size_t i = 0; i < bassWant.size(); ++i) {
        INFO("bass note " << i);
        CHECK(bassHeard.notes[i].key == bassWant[i].first);
        CHECK(bassHeard.notes[i].technique == bassWant[i].second);
    }
    CHECK(bassHeard.switches == 4); // slap, pop, plain, slap
    CHECK(bassHeard.switchRightBefore);
    // What the bass's library lacks is said, and only that.
    CHECK(
        said(ghostnote::core::toStrings(out.result.warnings), "Electric Bass: palm mutes dropped"));
    CHECK_FALSE(
        said(ghostnote::core::toStrings(out.result.warnings), "Electric Bass: bass techniques"));
    CHECK_FALSE(said(ghostnote::core::toStrings(out.result.warnings),
                     "Electric Guitar: palm mutes dropped"));
}

TEST_CASE("Export as it sounds with keyswitches: a controller is turned up for the muted notes and "
          "down for the others",
          "[io][midi][played][techniques]") {
    Played guitar;
    guitar.beats(0, {beatOf(NoteValue::Quarter, {guitar.note(6, 0)}),
                     beatOf(NoteValue::Quarter, {guitar.muted(6, 2)}),
                     beatOf(NoteValue::Quarter, {guitar.muted(6, 3)}),
                     beatOf(NoteValue::Quarter, {guitar.note(6, 5)})});
    core::TrackTechniques library;
    library.of(Technique::PalmMute) = {.cc = kMutingController};
    const Exported out = exportOf(guitar.song, {.threads = 1, .techniques = {library}});
    const Decoded heard = decode(out.file, 1, &library);
    REQUIRE(heard.notes.size() == 4);
    CHECK(heard.notes[0].technique == Technique::Plain);
    CHECK(heard.notes[1].technique == Technique::PalmMute);
    CHECK(heard.notes[2].technique == Technique::PalmMute);
    CHECK(heard.notes[3].technique == Technique::Plain);
    CHECK(heard.switches == 2); // up once, down once
    CHECK_FALSE(said(ghostnote::core::toStrings(out.result.warnings), "palm mutes dropped"));
}

TEST_CASE("Export as it sounds with keyswitches: keyswitches that cannot return to plain notes are "
          "not written, and said",
          "[io][midi][played][techniques]") {
    Played guitar;
    guitar.beats(0, {beatOf(NoteValue::Quarter, {guitar.note(6, 0)}),
                     beatOf(NoteValue::Quarter, {guitar.muted(6, 2)}),
                     beatOf(NoteValue::Quarter, {guitar.note(6, 5)})});
    core::TrackTechniques library;
    library.of(Technique::PalmMute) = {.keyswitch = kPalmKey};
    const Exported out = exportOf(guitar.song, {.threads = 1, .techniques = {library}});
    const Decoded heard = decode(out.file, 1, &library);
    CHECK(heard.switches == 0);
    CHECK(said(ghostnote::core::toStrings(out.result.warnings),
               "Electric Guitar: library keyswitches not written"));
    // The programs say it instead.
    const Decoded programs = decode(out.file, 1, nullptr);
    REQUIRE(programs.notes.size() == 3);
    CHECK(programs.notes[1].technique == Technique::PalmMute);
}

TEST_CASE(
    "Export as it sounds with no library: General MIDI's muted guitar and harmonics programs, "
    "taken back after the note",
    "[io][midi][played][techniques]") {
    Played guitar;
    fillWithTechniques(guitar);
    for (const bool strings : {false, true}) {
        INFO((strings ? "a channel a string" : "one channel"));
        const Exported out = exportOf(guitar.song, {.threads = 1, .stringChannels = strings});
        const Decoded heard = decode(out.file, 1, nullptr);
        // A dead note and a tap have no program: they play as plain notes.
        const auto expected =
            performed(out.sequence, 0, {Technique::PalmMute, Technique::Harmonic});
        std::multiset<std::pair<int, Technique>> want(expected.begin(), expected.end());
        std::multiset<std::pair<int, Technique>> got;
        for (const Heard& note : heard.notes) {
            got.emplace(note.key, note.technique);
        }
        CHECK(got == want);
        CHECK(heard.programs > 0);
        CHECK(said(ghostnote::core::toStrings(out.result.warnings), "dead notes dropped"));
        CHECK(said(ghostnote::core::toStrings(out.result.warnings),
                   "bass techniques (tap, slap, pop) dropped"));
        CHECK_FALSE(said(ghostnote::core::toStrings(out.result.warnings), "palm mutes dropped"));
        CHECK_FALSE(said(ghostnote::core::toStrings(out.result.warnings), "harmonics dropped"));
    }
    // On one channel the notes of a chord take the program in force as they come: the
    // first of the chord (plain) before the program of the muted one.
    const Exported out = exportOf(guitar.song, {.threads = 1});
    const Decoded heard = decode(out.file, 1, nullptr);
    REQUIRE(heard.notes.size() > 3);
    CHECK(heard.notes[0].technique == Technique::Plain);
    CHECK(heard.notes[1].technique == Technique::PalmMute);
    CHECK(heard.notes[2].technique == Technique::PalmMute);
    CHECK(heard.notes[3].technique == Technique::Plain);
}

TEST_CASE(
    "Export as it sounds with no library: a bass slaps and pops on General MIDI's slap basses, "
    "and goes back to its own program",
    "[io][midi][played][techniques]") {
    Played bass("electric-bass");
    bass.beats(0, {bassBeat(NoteValue::Quarter, {bass.note(4, 0)}, BassTechnique::Slap),
                   bassBeat(NoteValue::Quarter, {bass.note(4, 2)}, BassTechnique::Pop),
                   beatOf(NoteValue::Quarter, {bass.note(3, 2)}),
                   bassBeat(NoteValue::Quarter, {bass.note(3, 0)}, BassTechnique::Slap)});
    const Exported out = exportOf(bass.song, {.threads = 1});
    const Decoded heard = decode(out.file, 1, nullptr);
    REQUIRE(heard.notes.size() == 4);
    CHECK(heard.notes[0].technique == Technique::Slap);
    CHECK(heard.notes[1].technique == Technique::Pop);
    CHECK(heard.notes[2].technique == Technique::Plain);
    CHECK(heard.notes[3].technique == Technique::Slap);
    CHECK_FALSE(said(ghostnote::core::toStrings(out.result.warnings), "bass techniques"));
    // A tap has none, and a bass has no muted program either.
    Played tapped("electric-bass");
    Note muted = tapped.muted(4, 2);
    tapped.beats(0, {bassBeat(NoteValue::Quarter, {tapped.note(4, 0)}, BassTechnique::Tap),
                     beatOf(NoteValue::Quarter, {muted})});
    const Exported told = exportOf(tapped.song, {.threads = 1});
    CHECK(said(ghostnote::core::toStrings(told.result.warnings),
               "bass techniques (tap, slap, pop) dropped"));
    CHECK(said(ghostnote::core::toStrings(told.result.warnings), "palm mutes dropped"));
    CHECK(decode(told.file, 1, nullptr).programs == 0);
}

TEST_CASE("Export as it sounds with no library: the program a sound change put in force is the one "
          "the notes after a mute return to",
          "[io][midi][played][techniques]") {
    Played guitar("electric-guitar", 2);
    guitar.beats(0, {beatOf(NoteValue::Whole, {guitar.note(6, 0)})});
    guitar.beats(1, {beatOf(NoteValue::Half, {guitar.muted(6, 2)}),
                     beatOf(NoteValue::Half, {guitar.note(6, 3)})});
    guitar.song.setMixChanges(
        guitar.track, {{.measure = 1, .parameter = core::MixParameter::Program, .value = 29}});
    const Exported out = exportOf(guitar.song, {.threads = 1});
    std::vector<int> programs;
    for (const detail::MidiEvent& event : out.file.tracks.at(1).events) {
        if (event.isChannelMessage() && event.kind() == detail::kProgramChange) {
            programs.push_back(event.data[0]);
        }
    }
    // The instrument's, the sound change, the muted program for the muted note,
    // and the program in force again for the next.
    CHECK(programs == std::vector<int>{27, 29, 28, 29});
}

TEST_CASE("Export as it sounds with no library: a song with no technique is written as before",
          "[io][midi][played][techniques]") {
    Played guitar;
    guitar.beats(0, {beatOf(NoteValue::Quarter, {guitar.note(6, 0)}),
                     beatOf(NoteValue::Quarter, {guitar.note(5, 2)}),
                     beatOf(NoteValue::Half, {guitar.note(4, 2), guitar.note(3, 0)})});
    const Exported out = exportOf(guitar.song, {.threads = 1});
    CHECK(decode(out.file, 1, nullptr).programs == 0);
    // Only what the file has never held (fret positions) is said; no technique.
    for (const std::string& warning : ghostnote::core::toStrings(out.result.warnings)) {
        CHECK(warning.find("palm") == std::string::npos);
        CHECK(warning.find("dead") == std::string::npos);
        CHECK(warning.find("harmonic") == std::string::npos);
        CHECK(warning.find("keyswitch") == std::string::npos);
    }
}
