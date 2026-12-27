// SPDX-License-Identifier: AGPL-3.0-or-later
// The staff size that lets the staves shown fit a page (ADR-0171).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>

#include "restacked.hpp"
#include "shared_pages.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::LayoutSettings;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::FittedPages;
using ghostnote::notation::fittedStaffSpace;
using ghostnote::notation::Flow;
using ghostnote::notation::kA4;
using ghostnote::notation::kLeastStaffShare;
using ghostnote::notation::kLeastStaffSpace;
using ghostnote::notation::kLetter;
using ghostnote::notation::layoutFitted;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutView;
using ghostnote::notation::narrowedStaffSpace;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::pageOptions;
using ghostnote::notation::PaperFit;
using ghostnote::notation::paperFit;
using ghostnote::notation::selectTracks;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::TrackView;
using ghostnote::notation::typicalSystemHeight;
using ghostnote::notation::ViewLayout;
using ghostnote::notation::ViewOptions;
using ghostnote::notation::ViewPages;
using ghostnote::notation::WidthOverflow;
using ghostnote::notation::widthOverflow;
using ghostnote::notation::test::restacked;
using ghostnote::notation::test::snappedTo;
using ghostnote::notation::test::values;

namespace {

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

// `guitars` guitar tracks of `measures` measures, each playing four quarter
// notes a measure across the strings.
Song guitars(std::size_t guitars, std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    for (std::size_t t = 0; t < guitars; ++t) {
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .writtenOffset = 12},
                            {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
        for (std::size_t m = 0; m < measures; ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            for (int string = 1; string <= 4; ++string) {
                const auto fret = static_cast<std::int8_t>((m + t) % 5);
                beats.push_back(Beat{
                    .duration = Duration(NoteValue::Quarter),
                    .notes = {Note{
                        .pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                        .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                                 .fret = fret}}}});
            }
        }
    }
    return song;
}

std::vector<std::size_t> all(const Song& song) {
    std::vector<std::size_t> tracks;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        tracks.push_back(t);
    }
    return tracks;
}

std::vector<StaffSelection> both(const Song& song) {
    const auto tracks = all(song);
    return selectTracks(song, tracks, TrackView::Both);
}

// A guitar playing three measures, the second of `sixteenths` sixteenth notes
// with two-digit frets in a time signature as long: wider than an A4 page at
// 1.75 mm from about forty of them.
Song wideMeasure(int sixteenths) {
    Song song = guitars(1, 3);
    song.measureHeader(1).timeSignature = TimeSignature(sixteenths / 4, 4);
    auto& beats = song.track(0).staff(0).measure(1).voices[0].beats;
    beats.clear();
    for (int b = 0; b < sixteenths; ++b) {
        const auto fret = static_cast<std::int8_t>(10 + b % 5);
        beats.push_back(
            Beat{.duration = Duration(NoteValue::Sixteenth),
                 .notes = {Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(1, fret)),
                                .position = FretPosition{.string = 1, .fret = fret}}}});
    }
    return song;
}

} // namespace

TEST_CASE("Staff size: one track keeps the staff space asked for", "[notation]") {
    const Song song = guitars(1, 4);
    CHECK(fittedStaffSpace(song, both(song), kA4) == 1.75);
    CHECK(fittedStaffSpace(song, both(song), kA4, 1.2) == 1.2);
}

TEST_CASE("Staff size: more tracks shown at once get smaller staves, never larger ones",
          "[notation]") {
    double before = 1.75;
    double eight = 0.0;
    for (std::size_t count = 1; count <= 10; ++count) {
        const Song song = guitars(count, 1);
        const double space = fittedStaffSpace(song, both(song), kA4);
        INFO(count << " guitars: " << space << " mm");
        CHECK(space <= before);
        CHECK(space >= kLeastStaffShare * 1.75 - 1e-9);
        before = space;
        if (count == 8) {
            eight = space;
        }
    }
    CHECK(eight < 1.75);
    // Notation alone is lower than notation over tablature: it keeps more.
    const Song song = guitars(8, 1);
    const auto tracks = all(song);
    CHECK(fittedStaffSpace(song, selectTracks(song, tracks, TrackView::Standard), kA4) > eight);
}

TEST_CASE("Staff size: at the size given, two systems fit a page", "[notation]") {
    for (const std::size_t count : {4U, 6U, 8U}) {
        const Song song = guitars(count, 24);
        const auto staves = both(song);
        const double space = fittedStaffSpace(song, staves, kA4);
        if (space <= kLeastStaffShare * 1.75 + 0.01) {
            continue; // the least share: two systems are no longer promised
        }
        auto options = pageOptions(kA4, space);
        options.credits = false;
        const auto pages = layoutPages(song, staves, bravura(), options);
        REQUIRE(pages.size() >= 2);
        INFO(count << " guitars at " << space << " mm");
        CHECK(pages.front().systems.size() >= 2);
    }
}

TEST_CASE("Staff size: very many staves get one system a page, as small as it needs",
          "[notation]") {
    const Song song = guitars(40, 1);
    const auto staves = both(song);
    const double space = fittedStaffSpace(song, staves, kA4);
    CHECK(space < kLeastStaffShare * 1.75);
    CHECK(space >= kLeastStaffSpace);
    const double room = kA4.height - 2.0 * 15.0;
    CHECK((typicalSystemHeight(song, staves) * space <= room + 1e-9 || space == kLeastStaffSpace));
}

TEST_CASE("Staff size: it depends on the staves shown, not on the music", "[notation]") {
    const Song busy = guitars(6, 8);
    const Song quiet = guitars(6, 1);
    CHECK(fittedStaffSpace(busy, both(busy), kA4) == fittedStaffSpace(quiet, both(quiet), kA4));
}

TEST_CASE("Staff size: margins that leave no room are refused", "[notation]") {
    const Song song = guitars(2, 1);
    CHECK_THROWS_AS(fittedStaffSpace(song, both(song), kA4, 1.75, 150.0), std::invalid_argument);
    CHECK_THROWS_AS(fittedStaffSpace(song, both(song), kA4, 0.0), std::invalid_argument);
}

TEST_CASE("Staff size: a measure wider than the page fits it at the narrowed staff space",
          "[notation]") {
    const Song song = wideMeasure(48);
    const auto staves = both(song);
    const auto options = pageOptions(kA4, 1.75);
    const WidthOverflow over =
        widthOverflow(layoutPages(song, staves, bravura(), options), options);
    REQUIRE(over.amount > 1.0);
    CHECK(over.measure == 1);

    const double space = narrowedStaffSpace(kA4, 1.75, 1.75, over.amount);
    INFO(over.amount << " staff spaces past the margin: " << space << " mm");
    CHECK(space < 1.75);
    CHECK(space >= kLeastStaffShare * 1.75 - 1e-9);
    // There the measure ends inside the margin; a little larger and it would not.
    const auto narrowed = pageOptions(kA4, space);
    CHECK(widthOverflow(layoutPages(song, staves, bravura(), narrowed), narrowed).amount == 0.0);
    const auto larger = pageOptions(kA4, space + 0.02);
    CHECK(widthOverflow(layoutPages(song, staves, bravura(), larger), larger).amount > 0.0);
}

TEST_CASE("Staff size: pages whose systems end inside the margin are left alone", "[notation]") {
    const Song song = guitars(1, 12);
    const auto staves = both(song);
    const auto options = pageOptions(kA4, 1.75);
    const WidthOverflow over =
        widthOverflow(layoutPages(song, staves, bravura(), options), options);
    CHECK(over.amount == 0.0);
    CHECK(narrowedStaffSpace(kA4, 1.75, 1.75, over.amount) == 1.75);
    CHECK(narrowedStaffSpace(kA4, 1.75, 1.4, -3.0) == 1.4);
}

TEST_CASE("Staff size: narrowing stops at the least share of a part's staff", "[notation]") {
    const double least = kLeastStaffShare * 1.75;
    // A system twice as wide as the page: as small as it goes, and still too wide.
    const double page = (kA4.width - 2.0 * 15.0) / 1.75;
    CHECK(std::abs(narrowedStaffSpace(kA4, 1.75, 1.75, page) - least) < 1e-9);
    // Staves smaller than that already, as every track at once has them, stay.
    CHECK(narrowedStaffSpace(kA4, 1.75, 0.8, 10.0) == 0.8);
    // A view narrowed once is narrowed further from where it is.
    const double further = narrowedStaffSpace(kA4, 1.75, 1.5, 5.0);
    CHECK(further < 1.5);
    CHECK(further >= least - 1e-9);
    // Hundredths of a millimetre, rounded down.
    CHECK(std::abs(further * 100.0 - std::round(further * 100.0)) < 1e-6);

    CHECK_THROWS_AS(narrowedStaffSpace(kA4, 1.75, 1.75, 5.0, 150.0), std::invalid_argument);
    CHECK_THROWS_AS(narrowedStaffSpace(kA4, 0.0, 1.75, 5.0), std::invalid_argument);
    CHECK_THROWS_AS(narrowedStaffSpace(kA4, 1.75, 0.0, 5.0), std::invalid_argument);
}

TEST_CASE("Fitted pages: the staves' staff space, narrowed once for a measure wider than the page",
          "[notation]") {
    const Song song = wideMeasure(48);
    const auto staves = both(song);
    const auto asked = pageOptions(kA4, 1.75);
    const double narrowed = narrowedStaffSpace(
        kA4, 1.75, 1.75, widthOverflow(layoutPages(song, staves, bravura(), asked), asked).amount);
    REQUIRE(narrowed < 1.75);

    const FittedPages fitted = layoutFitted(song, staves, bravura(), PaperFit{});
    CHECK(fitted.staffSpace == narrowed);
    CHECK(fitted.options == pageOptions(kA4, narrowed));
    CHECK(fitted.pages == layoutPages(song, staves, bravura(), pageOptions(kA4, narrowed)));

    // Not fitted: the staff space asked for, the measure past the margin.
    PaperFit unfitted;
    unfitted.fit = false;
    const FittedPages asIs = layoutFitted(song, staves, bravura(), unfitted);
    CHECK(asIs.staffSpace == 1.75);
    CHECK(asIs.pages == layoutPages(song, staves, bravura(), asked));

    // Music that fits keeps the staves' staff space.
    const Song fits = guitars(1, 12);
    CHECK(layoutFitted(fits, both(fits), bravura(), PaperFit{}).staffSpace == 1.75);
}

TEST_CASE("Fitted pages: the size comes from the paper, the other options are kept", "[notation]") {
    const Song song = wideMeasure(48);
    const auto staves = both(song);
    PageLayoutOptions rest;
    rest.credits = false;
    rest.measuresPerSystem = 2;
    rest.width = 50.0; // the paper's instead
    rest.height = 0.0; // one endless page
    const PaperFit fit{.paper = kA4, .staffSpace = 1.5, .margin = 10.0, .fit = true};
    const FittedPages fitted = layoutFitted(song, staves, bravura(), fit, rest);
    REQUIRE(fitted.staffSpace < 1.5);
    PageLayoutOptions expected = pageOptions(kA4, fitted.staffSpace, 10.0);
    expected.credits = false;
    expected.measuresPerSystem = 2;
    expected.height = 0.0;
    CHECK(fitted.options == expected);
    CHECK(fitted.pages.size() == 1);
}

TEST_CASE("Fitted pages: the paper of the song's layout settings", "[notation]") {
    CHECK(paperFit(ghostnote::core::LayoutSettings{}) == PaperFit{});
    ghostnote::core::LayoutSettings letter;
    letter.paperWidth = kLetter.width;
    letter.paperHeight = kLetter.height;
    letter.staffSpace = 2.0;
    letter.margin = 12.0;
    letter.density = 120; // the other settings are page options
    CHECK(paperFit(letter) ==
          PaperFit{.paper = kLetter, .staffSpace = 2.0, .margin = 12.0, .fit = true});
}

TEST_CASE("View layout: an edit elsewhere keeps the narrowed staff space and lays out once",
          "[notation]") {
    const auto wide = std::make_shared<const Song>(wideMeasure(48));
    const auto staves = both(*wide);
    ViewLayout view;
    const ViewPages first = view.layout(wide, staves, bravura(), LayoutSettings{});
    const double narrowed = layoutFitted(*wide, staves, bravura(), PaperFit{}).staffSpace;
    CHECK(first.staffSpace == narrowed);
    CHECK(view.lastReuse().measured == 0);

    // Another fret in the last measure: the same size, and only what changed
    // measured again, in one layout at the narrowed size.
    auto edited = std::make_shared<Song>(*wide);
    Note& note = edited->track(0).staff(0).measure(2).voices[0].beats[0].notes[0];
    note.position->fret = 7;
    note.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(note.position->string, 7));
    const ViewPages second =
        view.layout(std::shared_ptr<const Song>(edited), staves, bravura(), LayoutSettings{});
    CHECK(second.staffSpace == narrowed);
    CHECK(values(second.pages) ==
          layoutPages(*edited, staves, bravura(), pageOptions({.staffSpace = narrowed})));
    CHECK(view.lastReuse().measured < view.lastReuse().measures);

    // The wide measure made short: back to the staves' staff space.
    auto shorter = std::make_shared<Song>(*edited);
    shorter->measureHeader(1).timeSignature = TimeSignature(4, 4);
    auto& beats = shorter->track(0).staff(0).measure(1).voices[0].beats;
    beats.resize(16);
    const ViewPages third =
        view.layout(std::shared_ptr<const Song>(shorter), staves, bravura(), LayoutSettings{});
    CHECK(third.staffSpace == 1.75);
}

TEST_CASE("View layout: the narrowed staff space grows back when the widest measure narrows",
          "[notation]") {
    // ADR-0176: the size a view was narrowed to is kept only while the
    // measure that needed it lays out as wide as it did. Its spacing, the
    // density and the clef the next measure changes to all set its width
    // without changing the measure itself.
    // Quarter notes are as wide as their spacing makes them, sixteenths with
    // two-digit frets as wide as their ink.
    Song quarters = guitars(1, 3);
    quarters.measureHeader(1).timeSignature = TimeSignature(32, 4);
    auto& beats = quarters.track(0).staff(0).measure(1).voices[0].beats;
    beats.resize(32, beats.front());
    for (const int what : {0, 1, 2}) {
        CAPTURE(what);
        const Song wide = what < 2 ? quarters : wideMeasure(48);
        const auto staves = both(wide);
        Song song = wide;
        LayoutSettings settings;
        if (what == 0) {
            settings.density = 200;
        } else if (what == 1) {
            std::vector<ghostnote::core::MeasureLayout> layouts(song.measureCount());
            layouts[1].spacing = 200;
            song.setMeasureLayouts(ghostnote::notation::layoutScope(staves),
                                   ghostnote::core::MeasureLayouts(std::move(layouts)));
        } else {
            song.track(0).staff(0).measure(2).clef = Clef::Bass;
        }
        const auto before = std::make_shared<const Song>(song);
        ViewLayout view;
        const ViewPages first = view.layout(before, staves, bravura(), settings);
        CHECK(first.staffSpace < 1.75); // narrowed
        Song edited = wide;             // the measure as narrow as it lays out
        const LayoutSettings now;
        const auto after = std::make_shared<const Song>(std::move(edited));
        const FittedPages fresh = layoutView(*after, staves, bravura(), now, {});
        CHECK(fresh.staffSpace > first.staffSpace); // the case shows what it should
        const ViewPages again = view.layout(after, staves, bravura(), now);
        CHECK(again.staffSpace == fresh.staffSpace);
        CHECK(values(again.pages) == fresh.pages);
    }
}

// One entry lays out a view (ADR-0243): the paper, the options, the fitting,
// the endless page and the strips worked out from the song's layout settings.
TEST_CASE("A view on pages: the paper and options of the settings, the staff space fitted",
          "[notation]") {
    // Twelve guitars at once are laid out at a smaller staff space (ADR-0171).
    const Song song = guitars(12, 24);
    const auto staves = both(song);
    LayoutSettings settings;
    settings.density = 120;
    settings.margin = 12.0;
    const FittedPages view = layoutView(song, staves, bravura(), settings);
    const FittedPages fitted =
        layoutFitted(song, staves, bravura(), paperFit(settings), pageOptions(settings));
    REQUIRE(view.staffSpace < settings.staffSpace);
    CHECK(view.staffSpace == fitted.staffSpace);
    CHECK(view.options == fitted.options);
    CHECK(view.pages == fitted.pages);

    // Not fitted: at the staff space the settings ask for.
    const FittedPages asked = layoutView(song, staves, bravura(), settings, {.fit = false});
    CHECK(asked.staffSpace == settings.staffSpace);
    CHECK(asked.options == pageOptions(settings));
    CHECK(asked.pages == layoutPages(song, staves, bravura(), pageOptions(settings)));
}

TEST_CASE("A view in strips: stacked straight, as high as a page at its staff space",
          "[notation]") {
    const Song song = guitars(12, 24);
    const auto staves = both(song);
    const LayoutSettings settings;
    PageLayoutOptions endless = pageOptions(settings);
    endless.height = 0.0;
    const FittedPages page = layoutFitted(song, staves, bravura(), paperFit(settings), endless);
    REQUIRE(page.pages.size() == 1);

    const FittedPages strips =
        layoutView(song, staves, bravura(), settings, {.flow = Flow::Strips});
    CHECK(strips.staffSpace == page.staffSpace);
    PageLayoutOptions cut = page.options;
    cut.stripHeight = pageOptions(kA4, page.staffSpace, settings.margin).height;
    CHECK(strips.options == cut);
    CHECK(strips.pages == layoutPages(song, staves, bravura(), cut));
    CHECK(strips.pages.size() > 1);
    // The endless page, to the rounding of the sums.
    CHECK(snappedTo(restacked(strips.pages), page.pages.front()) == page.pages.front());

    // As high as asked.
    const FittedPages low =
        layoutView(song, staves, bravura(), settings, {.flow = Flow::Strips, .stripHeight = 40.0});
    cut.stripHeight = 40.0;
    CHECK(low.options == cut);
    CHECK(low.pages == layoutPages(song, staves, bravura(), cut));
}

TEST_CASE("A view as a scroll: one endless page, as wide as asked", "[notation]") {
    const Song song = guitars(1, 24);
    const auto staves = both(song);
    const LayoutSettings settings;
    PageLayoutOptions endless = pageOptions(settings);
    endless.height = 0.0;
    CHECK(layoutView(song, staves, bravura(), settings, {.flow = Flow::Scroll}).pages ==
          layoutFitted(song, staves, bravura(), paperFit(settings), endless).pages);

    // 200 staff spaces wide at the staff space asked for: paper that wide.
    const FittedPages scroll =
        layoutView(song, staves, bravura(), settings, {.flow = Flow::Scroll, .width = 200.0});
    PaperFit wide = paperFit(settings);
    wide.paper.width = 200.0 * settings.staffSpace;
    const FittedPages expected = layoutFitted(song, staves, bravura(), wide, endless);
    REQUIRE(scroll.pages.size() == 1);
    CHECK(scroll.staffSpace == settings.staffSpace);
    CHECK(std::abs(scroll.options.width - 200.0) < 1e-9);
    CHECK(scroll.options == expected.options);
    CHECK(scroll.pages == expected.pages);
}

TEST_CASE("A view: the measures, systems, credits and threads asked for reach the layout",
          "[notation]") {
    const Song song = guitars(1, 24);
    const auto staves = both(song);
    const LayoutSettings settings;
    const FittedPages view = layoutView(song, staves, bravura(), settings,
                                        {.firstMeasure = 4,
                                         .measureCount = 8,
                                         .measuresPerSystem = 2,
                                         .credits = false,
                                         .threads = 1});
    PageLayoutOptions expected = pageOptions(settings);
    expected.firstMeasure = 4;
    expected.measureCount = 8;
    expected.measuresPerSystem = 2;
    expected.credits = false;
    expected.threads = 1;
    CHECK(view.options == expected);
    CHECK(view.pages == layoutPages(song, staves, bravura(), expected));
}

TEST_CASE("View layout: a layout is the view's, on pages and in strips, also after an edit",
          "[notation]") {
    const auto song = std::make_shared<const Song>(guitars(12, 24));
    const auto staves = both(*song);
    const LayoutSettings settings;
    for (const Flow flow : {Flow::Pages, Flow::Strips}) {
        ViewLayout view;
        const ViewOptions options{.flow = flow};
        const ViewPages first = view.layout(song, staves, bravura(), settings, options);
        const FittedPages whole = layoutView(*song, staves, bravura(), settings, options);
        CHECK(values(first.pages) == whole.pages);
        CHECK(first.staffSpace == whole.staffSpace);
        CHECK(first.options == whole.options);

        // The song laid out last, again: the very pages or strips it gave
        // (ADR-0244, ADR-0245).
        const ViewPages same = view.layout(song, staves, bravura(), settings, options);
        CHECK(values(same.pages) == whole.pages);
        CHECK(same.pages == first.pages);

        // Another fret in one measure: only what it changed laid out again.
        auto edited = std::make_shared<Song>(*song);
        Note& note = edited->track(3).staff(0).measure(10).voices[0].beats[0].notes[0];
        note.position->fret = 7;
        note.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(note.position->string, 7));
        const ViewPages again =
            view.layout(std::shared_ptr<const Song>(edited), staves, bravura(), settings, options);
        CHECK(values(again.pages) ==
              layoutView(*edited, staves, bravura(), settings, options).pages);
        CHECK(view.lastReuse().laidOut < view.lastReuse().systems);
    }
}
