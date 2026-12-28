// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include "../common/song_edits.hpp"
#include "shared_pages.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Syllable;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::Track;
using ghostnote::notation::DisplayList;
using ghostnote::notation::layoutPages;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::selectTracks;
using ghostnote::notation::SharedPages;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::TrackView;
using ghostnote::notation::test::values;
using ghostnote::test::bravura;
using ghostnote::test::edit;

namespace {

// A corpus file played through until it has at least `measures` measures, so
// that its pages hold enough systems to reuse.
std::shared_ptr<const Song> open(const std::string& name, std::size_t measures) {
    auto opened = ghostnote::io::openFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / name);
    REQUIRE(opened.has_value());
    Song song = std::move(opened->song);
    const std::size_t written = song.measureCount();
    REQUIRE(written > 0);
    while (song.measureCount() < measures) {
        const std::size_t m = song.measureCount();
        song.appendMeasures(1);
        song.measureHeader(m) = song.measureHeader(m % written);
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
                auto& staff = song.track(t).staff(s);
                staff.measure(m) = staff.measure(m % written);
            }
        }
    }
    return std::make_shared<const Song>(std::move(song));
}

// One track of `measures` measures of four quarter notes, C4 up.
Song quarters(std::size_t measures) {
    Song song;
    song.addTrack(Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        auto& voice = song.track(0).staff(0).measure(m).voices[0];
        for (int beat = 0; beat < 4; ++beat) {
            voice.beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                                       .notes = {Note{.pitch = Pitch::fromMidi(60 + beat)}}});
        }
    }
    return song;
}

std::vector<StaffSelection> everyStaff(const Song& song) {
    std::vector<std::size_t> tracks(song.trackCount());
    std::iota(tracks.begin(), tracks.end(), std::size_t{0});
    return selectTracks(song, tracks, TrackView::Both);
}

} // namespace

TEST_CASE("Laying out again after an edit gives the pages a full layout gives",
          "[notation][pages][incremental]") {
    const PageLayoutOptions options;
    std::size_t systems = 0;
    std::size_t laidOut = 0;
    for (const char* name : {"gp/band.gp", "gp/guitar-techniques.gp", "gp/techniques.gp5",
                             "gp/dal-segno.gp5", "gp/quartet.gp4", "musicxml/piano-voices.musicxml",
                             "musicxml/guitar-tab.musicxml", "musicxml/drums.musicxml"}) {
        CAPTURE(name);
        std::shared_ptr<const Song> song = open(name, 40);
        const std::vector<StaffSelection> staves = everyStaff(*song);
        PageLayoutCache cache;
        REQUIRE(values(cache.layout(song, staves, bravura(), options)) ==
                layoutPages(*song, staves, bravura(), options));
        std::mt19937 random(7);
        for (int step = 0; step < 60; ++step) {
            CAPTURE(step);
            Song next = *song;
            edit(next, random);
            song = std::make_shared<const Song>(std::move(next));
            const std::vector<DisplayList> again =
                values(cache.layout(song, staves, bravura(), options));
            REQUIRE(again == layoutPages(*song, staves, bravura(), options));
            systems += cache.lastReuse().systems;
            laidOut += cache.lastReuse().laidOut;
        }
    }
    // Most systems were reused, so the comparisons above checked reuse.
    CHECK(laidOut * 2 < systems);
}

TEST_CASE("Laying out the standard staves alone again after an edit gives what a full layout gives",
          "[notation][pages][incremental]") {
    // Without the tablature under it, a fretted track's standard staff still
    // reads what the tablature reads of other measures (its tuning changes).
    const PageLayoutOptions options;
    for (const char* name :
         {"gp/band.gp", "gp/guitar-techniques.gp", "musicxml/guitar-tab.musicxml"}) {
        CAPTURE(name);
        std::shared_ptr<const Song> song = open(name, 40);
        std::vector<std::size_t> tracks(song->trackCount());
        std::iota(tracks.begin(), tracks.end(), std::size_t{0});
        const std::vector<StaffSelection> staves = selectTracks(*song, tracks, TrackView::Standard);
        PageLayoutCache cache;
        REQUIRE(values(cache.layout(song, staves, bravura(), options)) ==
                layoutPages(*song, staves, bravura(), options));
        std::mt19937 random(13);
        for (int step = 0; step < 40; ++step) {
            CAPTURE(step);
            Song next = *song;
            const std::string what = edit(next, random);
            CAPTURE(what);
            song = std::make_shared<const Song>(std::move(next));
            REQUIRE(values(cache.layout(song, staves, bravura(), options)) ==
                    layoutPages(*song, staves, bravura(), options));
        }
    }
}

TEST_CASE("Laying out again after an edit gives the strips a whole layout gives",
          "[notation][strips][incremental]") {
    PageLayoutOptions options;
    options.stripHeight = options.height;
    options.height = 0.0;
    std::size_t strips = 0;
    std::size_t kept = 0;
    for (const char* name : {"gp/band.gp", "gp/guitar-techniques.gp", "gp/techniques.gp5",
                             "gp/dal-segno.gp5", "musicxml/piano-voices.musicxml"}) {
        CAPTURE(name);
        std::shared_ptr<const Song> song = open(name, 40);
        const std::vector<StaffSelection> staves = everyStaff(*song);
        PageLayoutCache cache;
        REQUIRE(values(cache.layout(song, staves, bravura(), options)) ==
                layoutPages(*song, staves, bravura(), options));
        std::mt19937 random(11);
        for (int step = 0; step < 40; ++step) {
            CAPTURE(step);
            Song next = *song;
            edit(next, random);
            song = std::make_shared<const Song>(std::move(next));
            const std::vector<DisplayList> again =
                values(cache.layout(song, staves, bravura(), options));
            REQUIRE(again == layoutPages(*song, staves, bravura(), options));
            strips += cache.lastReuse().pages;
            kept += cache.lastReuse().kept;
        }
    }
    // Most strips came back as they were, so the comparisons above checked
    // them.
    CHECK(kept * 2 > strips);
}

TEST_CASE("An edit hands back the strips it left alone, and those after a taller system",
          "[notation][strips][incremental]") {
    PageLayoutOptions options;
    options.stripHeight = options.height;
    options.height = 0.0;
    const std::vector<StaffSelection> staves = everyStaff(quarters(1));
    auto song = std::make_shared<const Song>(quarters(400));
    PageLayoutCache cache;
    const SharedPages strips = cache.layout(song, staves, bravura(), options);
    REQUIRE(strips.size() > 4);
    REQUIRE(strips[2]->systems.size() > 2);
    // Inside the first system of the third strip, so that the system before
    // it does not read it.
    const ghostnote::notation::SystemBox& opening = strips[2]->systems.front();
    REQUIRE(opening.measureCount > 2);
    const std::size_t measure = opening.firstMeasure + 1;

    const auto raised = [&](int midi) {
        Song next = *song;
        next.track(0).staff(0).measure(measure).voices[0].beats[2].notes.front().pitch =
            Pitch::fromMidi(midi);
        return std::make_shared<const Song>(std::move(next));
    };
    // A note a step up: the one strip it is on is filled again.
    const SharedPages step = cache.layout(raised(64), staves, bravura(), options);
    REQUIRE(step.size() == strips.size());
    for (std::size_t s = 0; s < strips.size(); ++s) {
        CAPTURE(s);
        CHECK((step[s] == strips[s]) == (s != 2));
    }
    CHECK(cache.lastReuse().kept == strips.size() - 1);
    CHECK(values(step) == layoutPages(*raised(64), staves, bravura(), options));

    // A note far above the staff makes its system taller: the strips before
    // it come back as they were, and the strips are those a whole layout
    // gives.
    const SharedPages high = cache.layout(raised(100), staves, bravura(), options);
    CHECK(high[0] == strips[0]);
    CHECK(high[1] == strips[1]);
    CHECK(high[2] != strips[2]);
    CHECK(values(high) == layoutPages(*raised(100), staves, bravura(), options));
}

TEST_CASE("An edit lays out again only the measures and systems around it",
          "[notation][pages][incremental]") {
    Song song;
    song.addTrack(Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(96);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        auto& voice = song.track(0).staff(0).measure(m).voices[0];
        for (int beat = 0; beat < 4; ++beat) {
            voice.beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                                       .notes = {Note{.pitch = Pitch::fromMidi(60 + beat)}}});
        }
    }
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;

    auto first = std::make_shared<const Song>(song);
    const auto pages = cache.layout(first, staves, bravura(), options);
    const PageLayoutCache::Reuse full = cache.lastReuse();
    CHECK(full.measured == 96);
    CHECK(full.laidOut == full.systems);
    REQUIRE(full.systems > 10);

    // The same song again lays out nothing and hands back the very pages.
    CHECK(cache.layout(first, staves, bravura(), options) == pages);
    CHECK(cache.lastReuse().measured == 0);
    CHECK(cache.lastReuse().laidOut == 0);
    CHECK(cache.lastReuse().kept == pages.size());

    // One note of measure 50, D4 to E4, which keeps its width and so the line
    // breaks: that measure and the one after it are measured again (it may
    // change how the next one starts), and only the systems that read it are
    // laid out again. (A note that gains or loses an accidental changes the
    // width, and the breaks may move over several systems.)
    song.track(0).staff(0).measure(50).voices[0].beats[2].notes.front().pitch = Pitch::fromMidi(64);
    auto edited = std::make_shared<const Song>(song);
    CHECK(values(cache.layout(edited, staves, bravura(), options)) ==
          layoutPages(*edited, staves, bravura(), options));
    const PageLayoutCache::Reuse reuse = cache.lastReuse();
    CHECK(reuse.measured == 2);
    CHECK(reuse.laidOut >= 1);
    CHECK(reuse.laidOut <= 3);
    CHECK(reuse.systems == full.systems);

    // Another number of measures starts again.
    song.appendMeasures(1);
    auto longer = std::make_shared<const Song>(song);
    CHECK(values(cache.layout(longer, staves, bravura(), options)) ==
          layoutPages(*longer, staves, bravura(), options));
    CHECK(cache.lastReuse().measured == 97);
}

TEST_CASE("The cache says how many bytes it keeps, a page it shares counted once",
          "[notation][pages][incremental]") {
    using ghostnote::notation::heldBytes;
    const std::vector<StaffSelection> staves = everyStaff(quarters(48));
    PageLayoutOptions options;
    PageLayoutCache cache;
    CHECK(cache.heldBytes() == 0);

    // It keeps the pages it gives (ADR-0244), and besides them only where
    // its systems are and the measures' widths.
    const auto song = std::make_shared<const Song>(quarters(48));
    const SharedPages pages = cache.layout(song, staves, bravura(), options);
    const std::size_t pageBytes = heldBytes(std::span(pages));
    CHECK(cache.heldBytes() > pageBytes);
    CHECK(cache.heldBytes() < pageBytes + pageBytes / 2);

    // The pages shown are those it keeps, so they count once; another page
    // shown counts besides.
    CHECK(cache.heldBytes(pages) == cache.heldBytes());
    const SharedPages copy{std::make_shared<const DisplayList>(*pages.front())};
    CHECK(cache.heldBytes(copy) == cache.heldBytes() + heldBytes(*copy.front()));

    // A layout that fails keeps nothing: the pages shown are all there is.
    options.firstMeasure = 48;
    CHECK_THROWS(cache.layout(song, staves, bravura(), options));
    CHECK(cache.heldBytes() == 0);
    CHECK(cache.heldBytes(pages) == pageBytes);
}

TEST_CASE("An edit hands back the pages it left alone as the very pages they were",
          "[notation][pages][incremental]") {
    // Four quarter notes a measure, C4 up: an E4 for the D4 of a measure keeps
    // its width and its system as high as it was, so no system moves.
    Song song = quarters(400);
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    const auto first = std::make_shared<const Song>(song);
    const SharedPages pages = cache.layout(first, staves, bravura(), options);
    REQUIRE(pages.size() > 3);
    CHECK(cache.lastReuse().pages == pages.size());
    CHECK(cache.lastReuse().kept == 0);

    // A measure in the middle of the third page.
    const auto& boxes = pages[2]->measures;
    const std::size_t measure = boxes[boxes.size() / 2].index;
    song.track(0).staff(0).measure(measure).voices[0].beats[2].notes.front().pitch =
        Pitch::fromMidi(64);
    const auto edited = std::make_shared<const Song>(song);
    const SharedPages again = cache.layout(edited, staves, bravura(), options);
    CHECK(values(again) == layoutPages(*edited, staves, bravura(), options));
    REQUIRE(again.size() == pages.size());
    for (std::size_t p = 0; p < pages.size(); ++p) {
        CAPTURE(p);
        CHECK((again[p] == pages[p]) == (p != 2));
    }
    CHECK(cache.lastReuse().pages == pages.size());
    CHECK(cache.lastReuse().kept == pages.size() - 1);
    // The other systems of the third page are copied from it, not laid out.
    CHECK(cache.lastReuse().laidOut <= 2);
    CHECK(cache.lastReuse().moved == 0);
}

TEST_CASE("A system an edit moves is laid out again where it lands",
          "[notation][pages][incremental]") {
    // A C7 makes its system taller: it and the systems under it on its page
    // move. Their items are laid out again where they land, not moved, so the
    // pages are those of a whole layout (ADR-0244).
    Song song = quarters(400);
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    const auto first = std::make_shared<const Song>(song);
    const SharedPages pages = cache.layout(first, staves, bravura(), options);
    REQUIRE(pages.size() > 3);
    REQUIRE(pages[2]->systems.size() > 3);

    // Inside the first system of the third page, so that the system before
    // it, the last of the second page, does not read it.
    const ghostnote::notation::SystemBox& opening = pages[2]->systems.front();
    REQUIRE(opening.measureCount > 2);
    const std::size_t measure = opening.firstMeasure + 1;
    song.track(0).staff(0).measure(measure).voices[0].beats[2].notes.front().pitch =
        Pitch::fromMidi(96);
    const auto edited = std::make_shared<const Song>(song);
    const SharedPages again = cache.layout(edited, staves, bravura(), options);
    CHECK(values(again) == layoutPages(*edited, staves, bravura(), options));
    CHECK(again[0] == pages[0]);
    CHECK(again[1] == pages[1]);
    CHECK(again[2] != pages[2]);
    CHECK(cache.lastReuse().moved > 0);

    // And back as it was.
    CHECK(values(cache.layout(first, staves, bravura(), options)) ==
          layoutPages(*first, staves, bravura(), options));
}

TEST_CASE("A repeat start after a double barline measures the measure before it again",
          "[notation][pages][incremental]") {
    // The double barline closing measure 49 gives way to the repeat start
    // opening measure 50, so the width of 49 depends on it.
    Song song = quarters(96);
    song.measureHeader(49).doubleBar = true;
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    (void)cache.layout(std::make_shared<const Song>(song), staves, bravura(), options);

    for (const bool start : {true, false}) {
        song.measureHeader(50).repeatStart = start;
        auto edited = std::make_shared<const Song>(song);
        CHECK(values(cache.layout(edited, staves, bravura(), options)) ==
              layoutPages(*edited, staves, bravura(), options));
        CHECK(cache.lastReuse().measured == 3); // 49, 50 and 51
    }
}

TEST_CASE("A sound change lays out again only the measures around it",
          "[notation][pages][incremental]") {
    // ADR-0208: drawn above the staff, it is not in the measure's notes.
    Song song = quarters(96);
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    (void)cache.layout(std::make_shared<const Song>(song), staves, bravura(), options);
    const std::size_t systems = cache.lastReuse().systems;

    const auto change = [](int program) {
        return MixChange{.measure = 50,
                         .offset = Fraction(1, 4),
                         .parameter = MixParameter::Program,
                         .value = static_cast<double>(program)};
    };
    const MixChange volume{.measure = 20, .parameter = MixParameter::Volume, .value = 0.5};
    for (const std::vector<MixChange>& changes :
         {std::vector<MixChange>{change(29)}, std::vector<MixChange>{change(30)},
          std::vector<MixChange>{volume, change(30)}, std::vector<MixChange>{volume}}) {
        CAPTURE(changes.size());
        song.setMixChanges(0, changes);
        auto edited = std::make_shared<const Song>(song);
        CHECK(values(cache.layout(edited, staves, bravura(), options)) ==
              layoutPages(*edited, staves, bravura(), options));
        const PageLayoutCache::Reuse reuse = cache.lastReuse();
        if (changes.size() == 2) {
            CHECK(reuse.measured == 0); // a volume change is not drawn
            CHECK(reuse.laidOut == 0);
        } else {
            CHECK(reuse.measured == 2); // 50 and 51
            CHECK(reuse.laidOut >= 1);
            CHECK(reuse.laidOut <= 3);
        }
        CHECK(reuse.systems == systems);
    }
}

TEST_CASE("An edit to the tempo a gradual change goes to lays out the ramp's systems again",
          "[notation][pages][incremental]") {
    // ADR-0082: "rit." at measure 2 runs to the change at measure 40, many
    // systems later; that change decides the word and where the line ends.
    Song song;
    song.addTrack(Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(48);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        auto& voice = song.track(0).staff(0).measure(m).voices[0];
        for (int beat = 0; beat < 4; ++beat) {
            voice.beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                                       .notes = {Note{.pitch = Pitch::fromMidi(60 + beat)}}});
        }
    }
    song.measureHeader(2).tempoChanges = {
        TempoChange{.offset = {}, .tempo = Tempo(120.0), .gradual = true}};
    song.measureHeader(40).tempoChanges = {TempoChange{.offset = {}, .tempo = Tempo(60.0)}};
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    (void)cache.layout(std::make_shared<const Song>(song), staves, bravura(), options);

    // Faster: "accel."; gone: no ramp at all; back: "rit." again.
    for (const std::optional<double> bpm :
         {std::optional(180.0), std::optional<double>(), std::optional(60.0)}) {
        CAPTURE(bpm.value_or(0.0));
        song.measureHeader(40).tempoChanges.clear();
        if (bpm) {
            song.measureHeader(40).tempoChanges = {TempoChange{.offset = {}, .tempo = Tempo(*bpm)}};
        }
        const auto edited = std::make_shared<const Song>(song);
        CHECK(values(cache.layout(edited, staves, bravura(), options)) ==
              layoutPages(*edited, staves, bravura(), options));
    }
}

TEST_CASE("An edit to a syllable held into later systems lays those systems out again",
          "[notation][pages][incremental]") {
    // ADR-0084: a syllable held over notes draws its line on into the systems
    // after it, up to 16 measures on, so those read measures well before
    // their first.
    Song song;
    song.addTrack(Track("Lead", {}, {ghostnote::core::Staff{}}));
    song.appendMeasures(24);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        auto& voice = song.track(0).staff(0).measure(m).voices[0];
        for (int beat = 0; beat < 4; ++beat) {
            voice.beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                                       .notes = {Note{.pitch = Pitch::fromMidi(60 + beat)}}});
        }
    }
    const auto sing = [&song](std::size_t m, std::optional<Syllable> syllable) {
        auto& beat = song.track(0).staff(0).measure(m).voices[0].beats[0];
        beat.lyrics = syllable ? SharedOptional(std::vector<Syllable>{*syllable})
                               : SharedOptional<std::vector<Syllable>>();
    };
    sing(0, Syllable{.text = "Ah", .extend = true}); // held to measure 16
    const std::vector<StaffSelection> staves = everyStaff(song);
    const PageLayoutOptions options;
    PageLayoutCache cache;
    auto first = std::make_shared<const Song>(song);
    REQUIRE(values(cache.layout(first, staves, bravura(), options)) ==
            layoutPages(*first, staves, bravura(), options));
    REQUIRE(cache.lastReuse().systems >= 3);

    // A syllable at measure 2 ends the hold there; taken away, it is held on
    // again; then the first syllable is no longer held.
    for (const int step : {0, 1, 2}) {
        CAPTURE(step);
        if (step == 0) {
            sing(2, Syllable{.text = "la"});
        } else if (step == 1) {
            sing(2, std::nullopt);
        } else {
            sing(0, Syllable{.text = "Ah"});
        }
        const auto edited = std::make_shared<const Song>(song);
        CHECK(values(cache.layout(edited, staves, bravura(), options)) ==
              layoutPages(*edited, staves, bravura(), options));
        CHECK(cache.lastReuse().laidOut < cache.lastReuse().systems);
    }
}

TEST_CASE("A tuning change invalidates later automatic tablature frets",
          "[notation][pages][incremental][integrity]") {
    using namespace ghostnote::core;
    Song song;
    song.addTrack(Track("Guitar", {}, {Staff(Clef::Treble, Tuning::standardGuitar())}));
    song.appendMeasures(10);
    song.track(0).staff(0).measure(7).voices[0].beats.push_back(Beat{
        .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(40)}}});
    Document doc(std::move(song));
    const std::size_t track = 0;
    const auto staves = selectTracks(doc.song(), std::span(&track, 1), TrackView::Tablature);
    const PageLayoutOptions options{.measuresPerSystem = 1, .credits = false};
    PageLayoutCache cache;
    const auto check = [&] {
        CHECK(values(cache.layout(std::make_shared<const Song>(doc.song()), staves, bravura(),
                                  options)) == layoutPages(doc.song(), staves, bravura(), options));
    };
    check();
    doc.execute(makeTuningChange(doc.song(), {.track = 0,
                                              .measure = 1,
                                              .tuning = Tuning::preset("guitar-drop-d"),
                                              .keep = Retune::Frets}));
    check();
    CHECK(cache.lastReuse().measured < doc.song().measureCount());
    doc.undo();
    check();
    doc.redo();
    check();
}

TEST_CASE("A meter edit invalidates the second half of a two-measure simile",
          "[notation][pages][incremental][integrity]") {
    using namespace ghostnote::core;
    Song song = quarters(10);
    song.measureHeader(2).timeSignature = TimeSignature(2, 2);
    Staff& staff = song.track(0).staff(0);
    staff.measure(2) = Measure{.repeat = MeasureRepeat::TwoFirst};
    staff.measure(3) = Measure{.repeat = MeasureRepeat::TwoSecond};
    Document doc(std::move(song));
    const auto staves = everyStaff(doc.song());
    const PageLayoutOptions options{.measuresPerSystem = 1, .credits = false};
    PageLayoutCache cache;
    const auto check = [&] {
        CHECK(values(cache.layout(std::make_shared<const Song>(doc.song()), staves, bravura(),
                                  options)) == layoutPages(doc.song(), staves, bravura(), options));
    };
    check();
    doc.execute(changeTimeSignature(doc.song(), 1, TimeSignature(3, 4)));
    check();
    CHECK(cache.lastReuse().measured < doc.song().measureCount());
    doc.undo();
    check();
}

TEST_CASE("An edit of the music a run of measure repeats plays lays out the tie after them again",
          "[notation][pages][incremental]") {
    using namespace ghostnote::core;
    Song song = quarters(12);
    Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 2; m < 8; ++m) {
        staff.measure(m) = Measure{.repeat = MeasureRepeat::One};
    }
    Note& tied = staff.measure(8).voices[0].beats.front().notes.front();
    tied.pitch = Pitch::fromMidi(63); // the last note of measure 1
    tied.effects.tiedFromPrevious = true;
    const auto staves = everyStaff(song);
    const PageLayoutOptions options{.measuresPerSystem = 1, .credits = false};
    PageLayoutCache cache;
    for (const int played : {63, 65, 63}) {
        CAPTURE(played);
        staff.measure(1).voices[0].beats.back().notes.front().pitch = Pitch::fromMidi(played);
        CHECK(values(cache.layout(std::make_shared<const Song>(song), staves, bravura(),
                                  options)) == layoutPages(song, staves, bravura(), options));
    }
    CHECK(cache.lastReuse().measured < song.measureCount());
}

TEST_CASE("An edit to a tuning change relabels the next one on every view",
          "[notation][pages][incremental]") {
    // ADR-0201: a tuning change is labelled with the strings it tunes to other
    // notes than the tuning in force before it, which a change many measures
    // back sets. The standard staff draws the label as the tablature does.
    using namespace ghostnote::core;
    Song song;
    song.addTrack(Track("Guitar", {}, {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.appendMeasures(12);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {Beat{
            .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = *Pitch::parse("G3")}}}};
    }
    song.track(0).staff(0).measure(2).tuning =
        SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    song.track(0).staff(0).measure(8).tuning = SharedOptional<Tuning>(Tuning::standardGuitar());
    Song retuned = song;
    retuned.track(0).staff(0).measure(2).tuning =
        SharedOptional<Tuning>(*Tuning::preset("guitar-open-g"));
    const auto before = std::make_shared<const Song>(std::move(song));
    const auto after = std::make_shared<const Song>(std::move(retuned));
    const std::size_t track = 0;
    const PageLayoutOptions options{.measuresPerSystem = 2, .credits = false};
    for (const TrackView view : {TrackView::Standard, TrackView::Tablature, TrackView::Both}) {
        CAPTURE(static_cast<int>(view));
        const auto staves = selectTracks(*before, std::span(&track, 1), view);
        PageLayoutCache cache;
        (void)cache.layout(before, staves, bravura(), options);
        CHECK(values(cache.layout(after, staves, bravura(), options)) ==
              layoutPages(*after, staves, bravura(), options));
        CHECK(cache.lastReuse().laidOut < cache.lastReuse().systems);
    }
}

TEST_CASE("What the staves read of their track besides its measures lays them out again",
          "[notation][pages][incremental]") {
    // Each part the drawing of a staff reads (sameTracks()): one left out of
    // what the cache compares would hand back the pages of the track as it was.
    namespace core = ghostnote::core;
    Song song = *open("gp/band.gp", 24);
    std::size_t guitar = 0;
    while (!song.track(guitar).staff(0).isFretted()) {
        ++guitar;
    }
    // A note with no string of its own is drawn where the capo leaves it, and
    // a track is named beside another.
    for (Beat& beat : song.track(guitar).staff(0).measure(0).voices[0].beats) {
        for (Note& note : beat.notes) {
            note.position.reset();
        }
    }
    const std::size_t tracks[] = {guitar, guitar == 0 ? std::size_t{1} : 0};
    const auto before = std::make_shared<const Song>(std::move(song));
    const PageLayoutOptions options{.width = 120.0, .height = 90.0};
    const std::pair<const char*, std::function<void(Track&)>> changes[] = {
        {"name", [](Track& track) { track.setName("Another name"); }},
        {"instrument",
         [](Track& track) {
             core::Instrument instrument = track.instrument();
             instrument.writtenOffset += 2;
             track = Track(track.name(), std::move(instrument),
                           std::vector<core::Staff>{track.staff(0)});
         }},
        {"playing style",
         [](Track& track) { track.setPlayingStyle(core::PlayingStyle::PickDown); }},
        {"clef",
         [](Track& track) {
             track.staff(0).setClef(track.staff(0).clef() == core::Clef::Bass ? core::Clef::Treble
                                                                              : core::Clef::Bass);
         }},
        {"tuning",
         [](Track& track) { track.staff(0).setTuning(*core::Tuning::preset("guitar-drop-d")); }},
        {"capo",
         [](Track& track) {
             track.staff(0).setTuning(track.staff(0).tuning(), track.staff(0).capo() + 1);
         }},
    };
    std::map<std::string, bool> shown;
    for (const TrackView view : {TrackView::Standard, TrackView::Tablature}) {
        auto staves = selectTracks(*before, tracks, view);
        for (StaffSelection& staff : staves) {
            staff.drawings.playedStrokes = true;
        }
        for (const auto& [what, change] : changes) {
            CAPTURE(what, static_cast<int>(view));
            Song edited = *before;
            change(edited.track(guitar));
            const auto after = std::make_shared<const Song>(std::move(edited));
            PageLayoutCache cache;
            (void)cache.layout(before, staves, bravura(), options);
            const auto pages = layoutPages(*after, staves, bravura(), options);
            CHECK(values(cache.layout(after, staves, bravura(), options)) == pages);
            // The change is one the drawing shows, on one of the two views.
            shown[what] = shown[what] || pages != layoutPages(*before, staves, bravura(), options);
        }
    }
    for (const auto& [what, seen] : shown) {
        INFO(what);
        CHECK(seen);
    }
}

TEST_CASE("A change of page geometry keeps measured widths and matches a full layout",
          "[notation][pages][strips][incremental]") {
    using ghostnote::notation::kA4;
    using ghostnote::notation::kLetter;
    using ghostnote::notation::pageOptions;

    const std::shared_ptr<const Song> song = open("gp/band.gp", 40);
    const std::vector<StaffSelection> staves = everyStaff(*song);
    const PageLayoutOptions initial = pageOptions(kA4, 1.75, 15.0);
    PageLayoutCache cache;
    REQUIRE(values(cache.layout(song, staves, bravura(), initial)) ==
            layoutPages(*song, staves, bravura(), initial));
    CHECK(cache.lastReuse().measured == song->measureCount());

    const auto checkReuse = [&](const std::shared_ptr<const Song>& current,
                                const PageLayoutOptions& next, std::size_t expectedMeasured) {
        const std::vector<DisplayList> pages =
            values(cache.layout(current, staves, bravura(), next));
        CHECK(cache.lastReuse().measured == expectedMeasured);
        CHECK(cache.lastReuse().laidOut == cache.lastReuse().systems);
        CHECK(cache.lastReuse().kept == 0);
        CHECK(pages == layoutPages(*current, staves, bravura(), next));
    };

    // Another page width, margins, staff size, and strip flow keep all widths.
    PageLayoutOptions wider = initial;
    wider.width = 145.0;
    checkReuse(song, wider, 0);

    PageLayoutOptions margins = wider;
    margins.margin = 12.0;
    checkReuse(song, margins, 0);

    const PageLayoutOptions smallerStaff = pageOptions(kLetter, 1.4, 12.0);
    checkReuse(song, smallerStaff, 0);

    PageLayoutOptions strips = smallerStaff;
    strips.stripHeight = strips.height;
    strips.height = 0.0;
    checkReuse(song, strips, 0);

    PageLayoutOptions narrowerStrips = strips;
    narrowerStrips.width = 110.0;
    checkReuse(song, narrowerStrips, 0);

    // Changing width and editing one measure in the same step measures only the
    // stale measures (20 and 21).
    Song edited = *song;
    auto& note = edited.track(0).staff(0).measure(20).voices[0].beats[0].notes.front();
    note.pitch = Pitch::fromMidi(note.pitch.midiNumber() + 1);
    const auto editedSong = std::make_shared<const Song>(std::move(edited));
    PageLayoutOptions backToPages = initial;
    backToPages.width = 132.0;
    checkReuse(editedSong, backToPages, 2);

    // Changing density or the laid-out span measures again.
    PageLayoutOptions denser = backToPages;
    denser.density = 1.2;
    checkReuse(editedSong, denser, editedSong->measureCount());

    PageLayoutOptions slice = denser;
    slice.firstMeasure = 4;
    slice.measureCount = 16;
    checkReuse(editedSong, slice, 16);
}
