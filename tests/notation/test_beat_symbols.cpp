// SPDX-License-Identifier: AGPL-3.0-or-later
// How the marks of a beat are drawn (ADR-0478): fades, golpes, pick scrapes,
// stresses, plucked and bowed strings, buzz rolls and the hands of a drummer.
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using ghostnote::notation::BoundingBox;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;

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

// A quarter note at `fret` of the second string of a guitar.
Beat fretted(int fret, BeatEffects effects) {
    Beat beat{.duration = Duration(NoteValue::Quarter),
              .notes = {Note{
                  .pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(2, fret)),
                  .position = FretPosition{.string = 2, .fret = static_cast<std::int8_t>(fret)}}}};
    beat.effects = effects;
    return beat;
}

Beat pitched(int midi, BeatEffects effects, Sticking hand = Sticking::None) {
    Beat beat{.duration = Duration(NoteValue::Quarter),
              .notes = {Note{.pitch = Pitch::fromMidi(midi)}}};
    beat.notes.front().effects.sticking = hand;
    beat.effects = effects;
    return beat;
}

DisplayList drawn(Instrument instrument, Staff staff, std::vector<Beat> beats, StaffView view) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track(instrument.name, instrument, {std::move(staff)}));
    song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    const StaffSelection selection{.view = view};
    return layoutSystem(song, std::span(&selection, 1), bravura());
}

DisplayList guitar(std::vector<Beat> beats, StaffView view = StaffView::Tablature) {
    return drawn(
        {.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25, .writtenOffset = 12},
        Staff(Clef::Treble8vb, Tuning::standardGuitar()), std::move(beats), view);
}

DisplayList violin(std::vector<Beat> beats) {
    return drawn({.name = "Violin", .kind = InstrumentKind::Pitched, .midiProgram = 40},
                 Staff(Clef::Treble), std::move(beats), StaffView::Standard);
}

DisplayList drums(std::vector<Beat> beats) {
    return drawn({.name = "Drums", .kind = InstrumentKind::Percussion}, Staff(Clef::Percussion),
                 std::move(beats), StaffView::Standard);
}

std::vector<GlyphItem> each(const DisplayList& list, Glyph glyph) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found),
                         [glyph](const GlyphItem& item) { return item.glyph == glyph; });
    return found;
}

std::vector<TextItem> saying(const DisplayList& list, const std::string& text) {
    std::vector<TextItem> found;
    std::ranges::copy_if(list.texts, std::back_inserter(found),
                         [&text](const TextItem& item) { return item.text == text; });
    return found;
}

struct Box {
    double left = 0.0;
    double right = 0.0;
    double top = 0.0;
    double bottom = 0.0;
};

Box boxOf(const GlyphItem& item) {
    const BoundingBox& box = bravura().metrics(item.glyph).box;
    return {.left = item.origin.x + box.southWest.x * item.scale,
            .right = item.origin.x + box.northEast.x * item.scale,
            .top = item.origin.y - box.northEast.y * item.scale,
            .bottom = item.origin.y - box.southWest.y * item.scale};
}

bool touch(const Box& a, const Box& b) {
    constexpr double kTolerance = 0.01;
    return a.left < b.right - kTolerance && b.left < a.right - kTolerance &&
           a.top < b.bottom - kTolerance && b.top < a.bottom - kTolerance;
}

} // namespace

TEST_CASE("Beat symbols: fades, golpes and left-hand taps have their sign over the staff",
          "[notation][symbols]") {
    for (const StaffView view : {StaffView::Tablature, StaffView::Standard}) {
        const DisplayList list = guitar(
            {fretted(5, {.fade = Fade::In}), fretted(5, {.fade = Fade::Swell}),
             fretted(5, {.golpe = true}), fretted(5, {.bassTechnique = BassTechnique::LeftTap})},
            view);
        for (const Glyph sign : {Glyph::GuitarFadeIn, Glyph::GuitarVolumeSwell, Glyph::GuitarGolpe,
                                 Glyph::LeftHandTapping}) {
            const auto found = each(list, sign);
            REQUIRE(found.size() == 1);
            CHECK(boxOf(found.front()).bottom < 0.0); // the staff's top line is at 0
        }
        CHECK(each(list, Glyph::GuitarFadeOut).empty());
    }
}

TEST_CASE("Beat symbols: a golpe on a rest is drawn too", "[notation][symbols]") {
    for (const StaffView view : {StaffView::Tablature, StaffView::Standard}) {
        const Beat rest{.duration = Duration(NoteValue::Quarter), .effects = {.golpe = true}};
        const DisplayList list = guitar({fretted(5, {.golpe = true}), rest}, view);
        const auto found = each(list, Glyph::GuitarGolpe);
        REQUIRE(found.size() == 2);
        CHECK(found[0].origin.x < found[1].origin.x);
    }
}

TEST_CASE("Beat symbols: every mark of a beat at once, and none on another",
          "[notation][symbols]") {
    const BeatEffects all{.pickStroke = PickStroke::Down,
                          .bassTechnique = BassTechnique::LeftTap,
                          .fermata = Fermata::Normal,
                          .wah = Wah::Open,
                          .fade = Fade::Swell,
                          .stress = Stress::Sforzato,
                          .golpe = true};
    for (const StaffView view : {StaffView::Tablature, StaffView::Standard}) {
        const DisplayList list = guitar({fretted(5, all), fretted(7, all), fretted(5, all)}, view);
        std::vector<GlyphItem> signs;
        for (const GlyphItem& item : list.glyphs) {
            if (item.role != Role::Clef && item.role != Role::TimeSignature &&
                item.role != Role::Notehead && item.role != Role::Accidental) {
                signs.push_back(item);
            }
        }
        REQUIRE(signs.size() >= 3 * 5);
        for (std::size_t i = 0; i < signs.size(); ++i) {
            for (std::size_t j = i + 1; j < signs.size(); ++j) {
                INFO(static_cast<int>(signs[i].glyph)
                     << " and " << static_cast<int>(signs[j].glyph));
                CHECK_FALSE(touch(boxOf(signs[i]), boxOf(signs[j])));
            }
        }
    }
}

TEST_CASE("Beat symbols: a stress stands with the dynamics, under its note",
          "[notation][symbols]") {
    const DisplayList list = guitar({fretted(5, {.stress = Stress::Sforzando}), fretted(5, {}),
                                     fretted(5, {.stress = Stress::Fortepiano})},
                                    StaffView::Standard);
    const auto sf = each(list, Glyph::DynamicSforzando1);
    const auto fp = each(list, Glyph::DynamicFortePiano);
    REQUIRE(sf.size() == 1);
    REQUIRE(fp.size() == 1);
    CHECK(sf.front().role == Role::Dynamic);
    CHECK(boxOf(sf.front()).top > 4.0);
    CHECK(fp.front().origin.x > sf.front().origin.x);
}

TEST_CASE("Beat symbols: a pick scrape is a wave along its string", "[notation][symbols][tab]") {
    const auto waves = [](PickScrape way) {
        const DisplayList list = guitar({fretted(5, {.pickScrape = way}), fretted(5, {})});
        std::vector<ghostnote::notation::CurveItem> found;
        std::ranges::copy_if(list.curves, std::back_inserter(found),
                             [](const auto& item) { return item.role == Role::Technique; });
        return found;
    };
    const auto down = waves(PickScrape::Down);
    const auto up = waves(PickScrape::Up);
    REQUIRE(down.size() >= 2);
    REQUIRE(up.size() >= 2);
    // Towards the low strings, or away from them.
    CHECK(down.back().to.y > down.front().from.y);
    CHECK(up.back().to.y < up.front().from.y);
    CHECK(waves(PickScrape::None).empty());

    // Where the string has a vibrato, the scrape is named over the staff.
    Beat shaken = fretted(5, {.pickScrape = PickScrape::Down});
    shaken.notes.front().effects.vibrato = ghostnote::core::Vibrato::Slight;
    const DisplayList list = guitar({shaken, fretted(5, {})});
    CHECK(saying(list, "p.s.").size() == 1);
    CHECK(std::ranges::none_of(list.curves,
                               [](const auto& item) { return item.role == Role::Technique; }));
}

TEST_CASE("Beat symbols: a bowed string says when it is plucked and when it is not",
          "[notation][symbols]") {
    const DisplayList list = violin({pitched(69, {.pizzicato = Pizzicato::Pizzicato}),
                                     pitched(71, {}), pitched(69, {.pizzicato = Pizzicato::Arco})});
    REQUIRE(saying(list, "pizz.").size() == 1);
    REQUIRE(saying(list, "arco").size() == 1);
    CHECK(saying(list, "pizz.").front().origin.x < saying(list, "arco").front().origin.x);
    CHECK(saying(list, "arco").front().origin.y < 0.0);
}

TEST_CASE("Beat symbols: the hands of drum strokes stand in one row under the staff",
          "[notation][symbols]") {
    const DisplayList list =
        drums({pitched(38, {.buzzRoll = true}, Sticking::Right), pitched(49, {}, Sticking::Left),
               pitched(36, {}), pitched(38, {}, Sticking::Right)});
    const auto right = saying(list, "R");
    const auto left = saying(list, "L");
    REQUIRE(right.size() == 2);
    REQUIRE(left.size() == 1);
    CHECK(right.front().origin.y == left.front().origin.y);
    CHECK(right.front().origin.y > 4.0);
    CHECK(right.front().origin.x < left.front().origin.x);
    CHECK(each(list, Glyph::BuzzRoll).size() == 1);
}

TEST_CASE("Beat symbols: what joins two notes stops at the line of a strum between them",
          "[notation][symbols][tab]") {
    using ghostnote::core::NoteEffects;
    const auto chord = [](BeatEffects beat, NoteEffects note) {
        Beat made = fretted(5, beat);
        made.notes.push_back(Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(3, 5)),
                                  .position = FretPosition{.string = 3, .fret = 5}});
        for (Note& each : made.notes) {
            each.effects = note;
        }
        return made;
    };
    const BeatEffects strummed{.strum = Strum::Down};
    const struct {
        BeatEffects beat{};
        NoteEffects first{};
        NoteEffects second{};
    } cases[] = {
        {.first = {.vibrato = ghostnote::core::Vibrato::Wide}},
        {.first = {.letRing = true}},
        {.first = {.slideOut = ghostnote::core::SlideOut::Legato}},
        {.second = {.legatoFromPrevious = true}},
        {.second = {.tiedFromPrevious = true}},
        {.beat = {.pickScrape = PickScrape::Down}},
    };
    for (const auto& at : cases) {
        INFO("case " << &at - cases);
        Beat held = chord(at.beat, at.first); // with room for a wave on its strings
        held.duration = Duration(NoteValue::Half);
        const DisplayList list = guitar({held, chord(strummed, at.second)});
        const auto strum = std::ranges::find(list.polygons, Role::Arpeggio,
                                             &ghostnote::notation::PolygonItem::role);
        REQUIRE(strum != list.polygons.end());
        double edge = strum->points.front().x;
        for (const auto& point : strum->points) {
            edge = std::min(edge, point.x);
        }
        for (const auto& curve : list.curves) {
            INFO(ghostnote::notation::roleName(curve.role)
                 << " from " << curve.from.x << " to " << curve.to.x << ", the line at " << edge);
            CHECK((curve.role == Role::Arpeggio || curve.to.x <= edge));
        }
        for (const auto& line : list.lines) {
            CHECK((line.role != Role::Slide || line.to.x <= edge));
        }
    }
}

TEST_CASE("Beat symbols: a mark goes over the one of the note before when they would meet",
          "[notation][symbols][tab]") {
    const auto four = [](BeatEffects effects) {
        std::vector<Beat> beats(4, fretted(5, effects));
        for (Beat& beat : beats) {
            beat.duration = Duration(NoteValue::SixtyFourth);
        }
        return guitar(std::move(beats));
    };
    const DisplayList list = four({.fermata = ghostnote::core::Fermata::Normal});
    const auto held = each(list, Glyph::FermataAbove);
    REQUIRE(held.size() == 4);
    // Two rows of them, turn and turn about.
    const BoundingBox& box = bravura().metrics(Glyph::FermataAbove).box;
    CHECK(held[1].origin.y <= held[0].origin.y - box.height());
    CHECK(held[2].origin.y == held[0].origin.y);
    CHECK(held[3].origin.y == held[1].origin.y);
    // So do words.
    const DisplayList plucked = four({.pizzicato = Pizzicato::Arco});
    const auto words = saying(plucked, "arco");
    REQUIRE(words.size() == 4);
    CHECK(words[1].origin.y < words[0].origin.y);
}

TEST_CASE("Beat symbols: a rasgueado is written with its name", "[notation][symbols]") {
    Beat chord = fretted(5, {.strum = Strum::Down, .strumStyle = StrumStyle::Rasgueado});
    chord.notes.push_back(Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(3, 5)),
                               .position = FretPosition{.string = 3, .fret = 5}});
    for (const StaffView view : {StaffView::Tablature, StaffView::Standard}) {
        const DisplayList list = guitar({chord}, view);
        CHECK(saying(list, "rasg.").size() == 1);
        CHECK(std::ranges::none_of(list.polygons,
                                   [](const auto& item) { return item.role == Role::Arpeggio; }));
        chord.effects.golpe = true;
        const DisplayList both = guitar({chord}, view);
        REQUIRE(each(both, Glyph::GuitarGolpe).size() == 1);
        // Over the tap on the body, not across it.
        CHECK(saying(both, "rasg.").front().origin.y <
              boxOf(each(both, Glyph::GuitarGolpe).front()).top);
        chord.effects.golpe = false;
    }
}
