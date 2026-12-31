// SPDX-License-Identifier: AGPL-3.0-or-later
// The export as it sounds (ADR-0440): the notes of the file are the notes
// playback plays, so that the two cannot drift apart.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>

#include "smf.hpp"
#include "warnings.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;
using core::Beat;
using core::Duration;
using core::Instrument;
using core::InstrumentKind;
using core::Note;
using core::NoteValue;
using core::Pitch;
using core::Song;
using core::Staff;
using core::Track;
using ghostnote::audio::EventKind;
using ghostnote::audio::Sequence;

constexpr double kTolerance = 0.003; // seconds: a few ticks at the slowest tempo here

struct HeardNote {
    bool on = false;
    int key = 0;
    int velocity = 0;
    double seconds = 0.0;
};

detail::MidiFile parse(const std::string& data) {
    detail::Warnings warnings;
    const std::vector<std::uint8_t> bytes(data.begin(), data.end());
    auto parsed = detail::readSmf(bytes, warnings);
    REQUIRE(parsed.has_value());
    return *std::move(parsed);
}

// The seconds of a tick, by the tempo events of the file's first track.
class FileClock {
public:
    explicit FileClock(const detail::MidiFile& file) : division_(file.division) {
        std::vector<std::pair<std::int64_t, long long>> tempos;
        for (const detail::MidiEvent& event : file.tracks.at(0).events) {
            if (event.status == detail::kMetaEvent && event.type == detail::kMetaTempo &&
                event.payload.size() >= 3) {
                const auto byte = [&](std::size_t i) {
                    return static_cast<long long>(static_cast<std::uint8_t>(event.payload[i]));
                };
                tempos.emplace_back(event.tick, (byte(0) << 16) | (byte(1) << 8) | byte(2));
            }
        }
        std::ranges::stable_sort(tempos, {}, &std::pair<std::int64_t, long long>::first);
        double seconds = 0.0;
        std::int64_t at = 0;
        long long micros = 500000;
        for (const auto& [tick, value] : tempos) {
            seconds +=
                static_cast<double>(tick - at) * static_cast<double>(micros) / 1e6 / division_;
            marks_.push_back({tick, seconds, value});
            at = tick;
            micros = value;
        }
    }

    [[nodiscard]] double seconds(std::int64_t tick) const {
        std::int64_t at = 0;
        double seconds = 0.0;
        long long micros = 500000;
        for (const Mark& mark : marks_) {
            if (mark.tick > tick) {
                break;
            }
            at = mark.tick;
            seconds = mark.seconds;
            micros = mark.micros;
        }
        return seconds +
               static_cast<double>(tick - at) * static_cast<double>(micros) / 1e6 / division_;
    }

private:
    struct Mark {
        std::int64_t tick;
        double seconds;
        long long micros;
    };
    int division_;
    std::vector<Mark> marks_;
};

std::vector<HeardNote> heard(const detail::MidiFile& file, const FileClock& times,
                             std::size_t track) {
    std::vector<HeardNote> notes;
    for (const detail::MidiEvent& event : file.tracks.at(track).events) {
        if (!event.isChannelMessage()) {
            continue;
        }
        const int kind = event.kind();
        if (kind != detail::kNoteOn && kind != detail::kNoteOff) {
            continue;
        }
        const bool on = kind == detail::kNoteOn && event.data[1] > 0;
        notes.push_back({.on = on,
                         .key = event.data[0],
                         .velocity = on ? event.data[1] : 0,
                         .seconds = times.seconds(event.tick)});
    }
    return notes;
}

// Every note of every track of `song` heard in the file and played by the
// sequence agree: the same strikes and releases of the same keys at the same
// times and velocities.
std::size_t checkAgainstPlayback(const Song& song, const char* what) {
    std::size_t compared = 0; // notes whose strikes and releases were compared
    INFO(what);
    const Sequence sequence(song);
    const std::vector<core::PerformedNote> performance = sequence.performance();
    REQUIRE(performance.size() == sequence.notes().size());
    const auto result = ghostnote::io::exportMidiAsPlayed(song, performance, {.threads = 1});
    const detail::MidiFile file = parse(result.data);
    REQUIRE(file.tracks.size() == song.trackCount() + 1);
    const FileClock fileClock(file);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        INFO("track " << t);
        // Notes played without a new attack (hammer-ons, pull-offs) have no
        // events of their own in playback and are struck again in the file:
        // there, the strikes are compared, and the file has those more.
        const auto unstruck = static_cast<std::size_t>(
            std::ranges::count_if(performance, [&](const core::PerformedNote& note) {
                return note.track == t && !note.struck();
            }));
        compared += sequence.trackEvents(t).size();
        using Key = std::pair<bool, int>;
        std::map<Key, std::vector<HeardNote>> inFile;
        std::map<Key, std::vector<HeardNote>> played;
        for (const HeardNote& note : heard(file, fileClock, t + 1)) {
            inFile[{note.on, note.key}].push_back(note);
        }
        for (const auto& event : sequence.trackEvents(t)) {
            if (event.kind == EventKind::NoteOn || event.kind == EventKind::NoteOff) {
                const bool on = event.kind == EventKind::NoteOn;
                played[{on, event.note.key}].push_back({.on = on,
                                                        .key = event.note.key,
                                                        .velocity = on ? event.note.velocity : 0,
                                                        .seconds = event.time});
            }
        }
        const auto earlier = [](const HeardNote& a, const HeardNote& b) {
            return a.seconds < b.seconds;
        };
        if (unstruck > 0) {
            std::size_t strikes = 0;
            std::size_t struckInFile = 0;
            for (auto& [key, expected] : played) {
                if (!key.first) {
                    continue;
                }
                INFO("on " << key.second);
                strikes += expected.size();
                auto& got = inFile[key];
                std::ranges::stable_sort(got, earlier);
                std::ranges::stable_sort(expected, earlier);
                std::size_t g = 0;
                for (const HeardNote& want : expected) {
                    while (g < got.size() && got[g].seconds < want.seconds - kTolerance) {
                        ++g;
                    }
                    REQUIRE(g < got.size());
                    CHECK(std::abs(got[g].seconds - want.seconds) <= kTolerance);
                    CHECK(got[g].velocity == want.velocity);
                    ++g;
                }
            }
            for (const auto& [key, notes] : inFile) {
                struckInFile += key.first ? notes.size() : 0;
            }
            CHECK(struckInFile == strikes + unstruck);
            continue;
        }
        REQUIRE(inFile.size() == played.size());
        for (auto& [key, expected] : played) {
            INFO((key.first ? "on " : "off ") << key.second);
            auto& got = inFile[key];
            REQUIRE(got.size() == expected.size());
            std::ranges::stable_sort(got, earlier);
            std::ranges::stable_sort(expected, earlier);
            for (std::size_t i = 0; i < expected.size(); ++i) {
                CHECK(std::abs(got[i].seconds - expected[i].seconds) <= kTolerance);
                CHECK(got[i].velocity == expected[i].velocity);
            }
        }
    }
    return compared;
}

Song loadGuitarPro(const char* name) {
    auto result = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                     "gp" / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(result->song);
}

// One measure of 4/4 at the song's default tempo (quarter = 120: 960 ticks a
// quarter note at the export's base division, half a second).
Song oneMeasure(std::vector<Beat> beats) {
    Song song;
    song.addTrack(
        Track("Keys", Instrument{.name = "Keys", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    return song;
}

Beat quarter(int midi) {
    return Beat{.duration = Duration(NoteValue::Quarter),
                .notes = {Note{.pitch = Pitch::fromMidi(midi)}}};
}

struct Span {
    std::int64_t start;
    std::int64_t end;
    int key;
    int velocity;
};

// The notes of the one track of the file as they are written, in order.
std::vector<Span> spansOf(const Song& song) {
    const Sequence sequence(song);
    const auto result =
        ghostnote::io::exportMidiAsPlayed(song, sequence.performance(), {.threads = 1});
    const detail::MidiFile file = parse(result.data);
    REQUIRE(file.division == 960);
    std::vector<Span> spans;
    std::vector<Span> open;
    for (const detail::MidiEvent& event : file.tracks.at(1).events) {
        if (!event.isChannelMessage()) {
            continue;
        }
        const int kind = event.kind();
        if (kind == detail::kNoteOn && event.data[1] > 0) {
            open.push_back({event.tick, 0, event.data[0], event.data[1]});
        } else if (kind == detail::kNoteOff || kind == detail::kNoteOn) {
            const auto it = std::ranges::find_if(
                open, [&](const Span& span) { return span.key == event.data[0]; });
            REQUIRE(it != open.end());
            it->end = event.tick;
            spans.push_back(*it);
            open.erase(it);
        }
    }
    REQUIRE(open.empty());
    std::ranges::stable_sort(spans, {}, &Span::start);
    return spans;
}

} // namespace

TEST_CASE("Export as it sounds: the notes are the notes playback plays, on songs that use "
          "every effect",
          "[io][midi][played]") {
    // Strums, tremolo picking, trills, mordents and turns, let ring, staccato,
    // tenuto, accents, ghost notes, hairpins, played timing and per-note
    // velocity; repeats, jumps, fermatas and triplet feel; drums.
    std::size_t compared = 0;
    std::size_t files = 0;
    for (const char* name :
         {"band.gp", "guitar-techniques.gp", "techniques.gp5", "rasgueado.gp", "fermatas.gp",
          "dal-segno.gp5", "double-coda.gp", "swell.gp5", "simile.gp", "slurs.gp", "piano.gp5",
          "quartet.gp4", "whammy-bar.gp"}) {
        const std::size_t here = checkAgainstPlayback(loadGuitarPro(name), name);
        CHECK(here > 0);
        compared += here;
        ++files;
    }
    CHECK(files == 13);
    // Not vacuous: hundreds of events, in every file (the corpus songs are short).
    CHECK(compared > 500);
}

TEST_CASE("Export as it sounds: staccato, tenuto and let ring are in the lengths",
          "[io][midi][played]") {
    Beat plain = quarter(60);
    Beat staccato = quarter(62);
    staccato.notes[0].effects.staccato = true;
    Beat portato = quarter(64);
    portato.notes[0].effects.staccato = true;
    portato.notes[0].effects.tenuto = true;
    Beat wedge = quarter(65);
    wedge.notes[0].effects.staccatissimo = true;
    const Song song = oneMeasure({plain, staccato, portato, wedge});
    const std::vector<Span> spans = spansOf(song);
    REQUIRE(spans.size() == 4);
    CHECK(spans[0].end - spans[0].start == 960);
    CHECK(spans[1].end - spans[1].start == 480);
    CHECK(spans[2].end - spans[2].start == 720);
    CHECK(spans[3].end - spans[3].start == 240);
    CHECK(spans[3].start == 3 * 960);
}

TEST_CASE("Export as it sounds: accents, ghost notes, hairpins and each note's velocity are "
          "in the velocities",
          "[io][midi][played]") {
    Beat accent = quarter(60);
    accent.notes[0].effects.accent = core::Accent::Accent;
    Beat marcato = quarter(62);
    marcato.notes[0].effects.accent = core::Accent::Marcato;
    Beat ghost = quarter(64);
    ghost.notes[0].effects.ghost = true;
    Beat chosen = quarter(65);
    chosen.notes[0].effects.velocity = {.mode = core::VelocityMode::Value, .value = 101};
    const Song song = oneMeasure({accent, marcato, ghost, chosen});
    const std::vector<Span> spans = spansOf(song);
    REQUIRE(spans.size() == 4);
    CHECK(spans[0].velocity == 96);  // mf 80, an accent 16 louder
    CHECK(spans[1].velocity == 112); // a marcato 32 louder
    CHECK(spans[2].velocity == 48);  // a ghost note 32 softer
    CHECK(spans[3].velocity == 101);

    SECTION("a crescendo grows") {
        Beat first = quarter(60);
        first.effects.hairpin = core::Hairpin::Crescendo;
        Beat second = quarter(62);
        second.effects.hairpin = core::Hairpin::Crescendo;
        Beat third = quarter(64);
        third.effects.hairpin = core::Hairpin::Crescendo;
        const std::vector<Span> swell = spansOf(oneMeasure({first, second, third, quarter(65)}));
        REQUIRE(swell.size() == 4);
        CHECK(swell[0].velocity < swell[1].velocity);
        CHECK(swell[1].velocity < swell[2].velocity);
    }
}

TEST_CASE("Export as it sounds: each note keeps its played start and length",
          "[io][midi][played]") {
    Beat early = quarter(60);
    early.notes[0].effects.timing = {.startOffset = 0, .playedLength = 240}; // a quarter tick
    Beat late = quarter(62);
    late.notes[0].effects.timing = {.startOffset = 48, .playedLength = 0};
    const Song song = oneMeasure({early, late, quarter(64), quarter(65)});
    const std::vector<Span> spans = spansOf(song);
    REQUIRE(spans.size() == 4);
    // 480 ticks a quarter note in the model, 960 in the file.
    CHECK(spans[0].end - spans[0].start == 480);
    CHECK(spans[1].start == 960 + 96);
    CHECK(spans[1].end - spans[1].start == 960);
}

TEST_CASE("Export as it sounds: tremolo picking, trills, mordents and strums are the notes "
          "they make",
          "[io][midi][played]") {
    SECTION("tremolo picking") {
        Beat tremolo = quarter(60);
        tremolo.effects.tremoloPicking = NoteValue::Eighth;
        const std::vector<Span> spans = spansOf(oneMeasure({tremolo, quarter(62)}));
        // A quarter of eighths: two attacks, each half the note; the note
        // struck again at the end of the first.
        REQUIRE(spans.size() == 3);
        CHECK(spans[0].key == 60);
        CHECK(spans[1].key == 60);
        CHECK(spans[1].start == 480);
    }
    SECTION("a trill alternates with its other note") {
        Beat trill = quarter(60);
        trill.notes[0].effects.trill = {.semitones = 2, .speed = NoteValue::Eighth};
        const std::vector<Span> spans = spansOf(oneMeasure({trill}));
        REQUIRE(spans.size() == 2);
        CHECK(spans[0].key == 60);
        CHECK(spans[1].key == 62);
    }
    SECTION("a mordent has its quick notes") {
        Beat mordent = quarter(60);
        mordent.notes[0].effects.ornament = core::Ornament::Mordent;
        const std::vector<Span> spans = spansOf(oneMeasure({mordent}));
        CHECK(spans.size() > 1);
    }
    SECTION("a strum strikes the strings one after another") {
        Beat chord{.duration = Duration(NoteValue::Quarter),
                   .notes = {Note{.pitch = Pitch::fromMidi(48)}, Note{.pitch = Pitch::fromMidi(55)},
                             Note{.pitch = Pitch::fromMidi(64)}}};
        chord.effects.strum = core::Strum::Down;
        const std::vector<Span> spans = spansOf(oneMeasure({chord}));
        REQUIRE(spans.size() == 3);
        // Down from the lowest; ten milliseconds, 19 ticks at the first
        // quarter = 120, between them.
        CHECK(spans[0].key == 48);
        CHECK(spans[1].key == 55);
        CHECK(spans[2].key == 64);
        CHECK(spans[0].start == 0);
        CHECK(spans[1].start - spans[0].start == 19);
        CHECK(spans[2].start - spans[1].start == 19);
    }
}

TEST_CASE("Export as it sounds: repeats are written as they play, and say so",
          "[io][midi][played]") {
    const Song song = loadGuitarPro("dal-segno.gp5");
    const Sequence sequence(song);
    const auto played = ghostnote::io::exportMidiAsPlayed(song, sequence.performance());
    const auto written = ghostnote::io::exportMidi(song);
    CHECK(std::ranges::contains(ghostnote::core::toStrings(played.warnings),
                                "repeats and jumps written as played"));
    // The jumps unrolled make a longer file than the score as written.
    CHECK(parse(played.data).tracks.at(1).end >= parse(written.data).tracks.at(1).end);
}

TEST_CASE("Export as it sounds: what it applies is not reported as dropped", "[io][midi][played]") {
    Beat staccato = quarter(60);
    staccato.notes[0].effects.staccato = true;
    Beat strummed = quarter(62);
    strummed.effects.strum = core::Strum::Up;
    strummed.notes[0].effects.ghost = true;
    Beat hammered = quarter(64);
    hammered.notes[0].effects.legatoFromPrevious = true;
    Beat bent = quarter(65);
    bent.notes[0].effects.palmMute = true;
    Song song = oneMeasure({staccato, strummed, hammered, bent});
    song.track(0).setHumanTouch(true);
    const Sequence sequence(song);
    const auto played = ghostnote::io::exportMidiAsPlayed(song, sequence.performance());
    const auto written = ghostnote::io::exportMidi(song);
    const auto has = [](const ghostnote::io::ExportResult& result, const std::string& text) {
        return std::ranges::any_of(
            ghostnote::core::toStrings(result.warnings),
            [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    CHECK(has(written, "staccato dropped"));
    CHECK(has(written, "strums dropped"));
    CHECK(has(written, "ghost notes dropped"));
    CHECK_FALSE(has(played, "staccato dropped"));
    CHECK_FALSE(has(played, "strums dropped"));
    CHECK_FALSE(has(played, "ghost notes dropped"));
    CHECK(has(written, "playing styles dropped"));
    CHECK_FALSE(has(played, "playing styles dropped"));
    // What it does not carry yet it still says.
    CHECK(has(played, "hammer-ons and pull-offs struck again"));
    CHECK(has(played, "palm mutes dropped"));
}

TEST_CASE("Export as it sounds: a channel a string without the pitch events has no bends and "
          "says hammer-ons are struck again",
          "[io][midi][played]") {
    const Song song = loadGuitarPro("guitar-techniques.gp");
    const Sequence sequence(song);
    const std::vector<core::PerformedNote> performance = sequence.performance();
    REQUIRE(std::ranges::any_of(performance,
                                [](const core::PerformedNote& note) { return !note.struck(); }));
    const auto result =
        ghostnote::io::exportMidiAsPlayed(song, performance, {.stringChannels = true});
    CHECK(std::ranges::contains(ghostnote::core::toStrings(result.warnings),
                                "hammer-ons and pull-offs struck again: no pitch events given"));
    CHECK(result.data != ghostnote::io::exportMidiAsPlayed(song, performance).data);
}

TEST_CASE("Export as it sounds: the same bytes whatever the threads", "[io][midi][played]") {
    const Song song = loadGuitarPro("band.gp");
    const Sequence sequence(song);
    const std::vector<core::PerformedNote> performance = sequence.performance();
    CHECK(ghostnote::io::exportMidiAsPlayed(song, performance, {.threads = 1}).data ==
          ghostnote::io::exportMidiAsPlayed(song, performance, {.threads = 4}).data);
}

TEST_CASE("Export as it sounds: how far open each hi-hat is, on controller 4",
          "[io][midi][drums]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*core::findInstrumentPreset("drum-kit")));
    core::Note half = core::drumNote(42);
    core::setHatPedal(half, {70});
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {half}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {core::drumNote(42)}}};
    const auto file = ghostnote::io::exportMidiAsPlayed(song, Sequence(song).performance());
    CHECK(file.data.contains(std::string("\xB9\x04\x46\x00\x99\x2A", 6)));
    CHECK(file.data.contains(std::string("\xB9\x04\x60\x00\x99\x2A", 6))); // the plain one's
    CHECK_FALSE(file.data.contains(std::string("\xB9\x04\x47", 3)));
    // One that opens while it rings (ADR-0511).
    core::setHatPedal(song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0],
                      {.value = 70, .to = 60});
    const auto opens = ghostnote::io::exportMidiAsPlayed(song, Sequence(song).performance());
    CHECK(opens.data.contains(std::string("\xB9\x04\x45", 3)));
    CHECK(opens.data.contains(std::string("\x04\x3C\x00\x89\x2A", 5)));
}
