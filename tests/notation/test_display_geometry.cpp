// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/score_style.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/svg.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <string>
#include <utility>

using Catch::Matchers::WithinAbs;
namespace n = ghostnote::notation;

namespace {

const n::EngravingFont& bravura() {
    static const n::EngravingFont font = [] {
        auto loaded = n::EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                         "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

const n::FontOutlines& outlines() {
    static const n::FontOutlines font = [] {
        auto loaded =
            n::FontOutlines::fromFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

n::DisplayList fullSample() {
    n::DisplayList list;
    list.width = 40.0;
    list.top = -2.0;
    list.bottom = 6.0;
    list.voiceMask = 0b0010U;
    list.systems.push_back(n::SystemBox{.firstMeasure = 0,
                                        .measureCount = 1,
                                        .x = 1.0,
                                        .y = 0.0,
                                        .width = 20.0,
                                        .height = 4.0,
                                        .top = -1.5,
                                        .bottom = 5.5});
    list.staves.push_back(n::StaffBox{.track = 0,
                                      .staff = 0,
                                      .view = n::StaffView::Standard,
                                      .x = 1.0,
                                      .y = 0.0,
                                      .width = 20.0,
                                      .height = 4.0,
                                      .lines = 5});
    list.measures.push_back(n::MeasureBox{
        .index = 0, .x = 1.0, .width = 10.0, .y = 0.0, .height = 4.0, .onsets = {{0.0, 2.5}}});
    list.columns.push_back(n::ColumnBox{.measure = 0, .start = {}, .x = 2.5});
    list.glyphs.push_back(n::GlyphItem{.origin = {3.0, 2.0}, .glyph = n::Glyph::NoteheadBlack});
    list.lines.push_back(n::LineItem{.from = {1.0, 0.0}, .to = {21.0, 0.0}, .thickness = 0.13});
    list.beams.push_back(
        n::BeamItem{.left = {3.0, -1.0}, .right = {9.0, 0.0}, .thickness = 0.5, .voice = 2});
    list.texts.push_back(n::TextItem{.text = "12", .origin = {5.0, 2.0}, .size = 1.2});
    list.curves.push_back(n::CurveItem{.from = {2.0, 2.0},
                                       .control1 = {4.0, 0.5},
                                       .control2 = {8.0, 0.5},
                                       .to = {10.0, 2.0},
                                       .thickness = 0.3,
                                       .endThickness = 0.05});
    list.polygons.push_back(n::PolygonItem{.points = {{12.0, 1.0}, {14.0, 1.0}, {13.0, 3.0}}});
    return list;
}

} // namespace

TEST_CASE("Display geometry: beam quads, lens curves and knockout boxes",
          "[notation][display_geometry]") {
    const n::BeamItem beam{.left = {2.0, 3.0}, .right = {8.0, 1.0}, .thickness = 0.5};
    const n::BeamQuad quad = n::beamQuad(beam);
    CHECK(quad.corners[0] == n::Point{2.0, 2.75});
    CHECK(quad.corners[1] == n::Point{8.0, 0.75});
    CHECK(quad.corners[2] == n::Point{8.0, 1.25});
    CHECK(quad.corners[3] == n::Point{2.0, 3.25});

    const n::BeamQuad thick = n::beamQuad(beam, 0.8);
    CHECK_THAT(thick.corners[0].y, WithinAbs(2.6, 1e-12));
    CHECK_THAT(thick.corners[3].y, WithinAbs(3.4, 1e-12));

    const n::CurveItem plain{.from = {2.0, 2.0},
                             .control1 = {4.0, 0.5},
                             .control2 = {10.0, 0.5},
                             .to = {12.0, 2.0},
                             .thickness = 0.16,
                             .endThickness = 0.16};
    CHECK_FALSE(n::curveLens(plain).has_value());

    const n::CurveItem lensCurve{.from = {2.0, 2.0},
                                 .control1 = {4.0, 0.5},
                                 .control2 = {10.0, 0.5},
                                 .to = {12.0, 2.0},
                                 .thickness = 0.35,
                                 .endThickness = 0.05};
    const auto lens = n::curveLens(lensCurve);
    REQUIRE(lens.has_value());
    CHECK_THAT(lens->upper1.y, WithinAbs(0.4, 1e-12));
    CHECK_THAT(lens->upper2.y, WithinAbs(0.4, 1e-12));
    CHECK_THAT(lens->lower1.y, WithinAbs(0.6, 1e-12));
    CHECK_THAT(lens->lower2.y, WithinAbs(0.6, 1e-12));

    CHECK(n::textLeft(10.0, 4.0, n::TextAlign::Left) == 10.0);
    CHECK(n::textLeft(10.0, 4.0, n::TextAlign::Centre) == 8.0);
    CHECK(n::textLeft(10.0, 4.0, n::TextAlign::Right) == 6.0);

    CHECK(n::capsOnly("0"));
    CHECK(n::capsOnly("<12>"));
    CHECK(n::capsOnly("X"));
    CHECK_FALSE(n::capsOnly("(5)"));
    CHECK_FALSE(n::capsOnly("let ring"));

    const n::TextItem fret{.text = "0",
                           .origin = {10.0, 3.0},
                           .size = 1.5,
                           .align = n::TextAlign::Centre,
                           .knockout = true,
                           .role = n::Role::FretNumber};
    const n::Rect box = n::textKnockoutBox(fret);
    const double pad = n::kKnockoutPad * 1.5;
    const double width = n::textWidth(fret);
    const double cap = n::capHeight(1.5);
    CHECK_THAT(box.x, WithinAbs(10.0 - (width / 2.0) - pad, 1e-12));
    CHECK_THAT(box.y, WithinAbs(3.0 - cap - pad, 1e-12));
    CHECK_THAT(box.width, WithinAbs(width + (2.0 * pad), 1e-12));
    CHECK_THAT(box.height, WithinAbs(cap + (2.0 * pad), 1e-12));
}

TEST_CASE("Display geometry: itemInk and itemYRange cover every item kind",
          "[notation][display_geometry]") {
    const n::GlyphItem glyph{.origin = {5.0, 2.0}, .scale = 0.5, .glyph = n::Glyph::NoteheadBlack};
    const n::BoundingBox& box = bravura().metrics(glyph.glyph).box;
    const n::Rect gInk = n::itemInk(glyph, bravura());
    const n::YRange gRange = n::itemYRange(glyph, bravura());
    CHECK_THAT(gInk.x, WithinAbs(5.0 + (box.southWest.x * 0.5), 1e-12));
    CHECK_THAT(gInk.y, WithinAbs(gRange.top, 1e-12));
    CHECK_THAT(gInk.y + gInk.height, WithinAbs(gRange.bottom, 1e-12));

    const n::LineItem line{.from = {1.0, 4.0}, .to = {5.0, 2.0}, .thickness = 0.2};
    const n::Rect lInk = n::itemInk(line);
    CHECK_THAT(lInk.x, WithinAbs(0.9, 1e-12));
    CHECK_THAT(lInk.y, WithinAbs(1.9, 1e-12));
    CHECK_THAT(lInk.width, WithinAbs(4.2, 1e-12));
    CHECK_THAT(lInk.height, WithinAbs(2.2, 1e-12));
    CHECK(n::itemYRange(line) == n::YRange{1.9, 4.1});

    const n::BeamItem beam{.left = {2.0, 3.0}, .right = {8.0, 1.0}, .thickness = 0.5};
    const n::Rect bInk = n::itemInk(beam);
    CHECK_THAT(bInk.x, WithinAbs(2.0, 1e-12));
    CHECK_THAT(bInk.width, WithinAbs(6.0, 1e-12));
    CHECK_THAT(bInk.y, WithinAbs(0.75, 1e-12));
    CHECK_THAT(bInk.height, WithinAbs(2.5, 1e-12));
    CHECK(n::itemYRange(beam) == n::YRange{0.75, 3.25});

    // Caps-only fret numbers trim textInk to capHeight, while itemYRange keeps full room.
    const n::TextItem digits{.text = "12", .origin = {4.0, 2.0}, .size = 2.0};
    const n::Rect dInk = n::itemInk(digits);
    CHECK_THAT(dInk.y, WithinAbs(2.0 - n::capHeight(2.0), 1e-12));
    CHECK_THAT(dInk.y + dInk.height, WithinAbs(2.0, 1e-12));
    const n::YRange dRange = n::itemYRange(digits);
    CHECK_THAT(dRange.top, WithinAbs(2.0 - (n::kTextAscent * 2.0), 1e-12));
    CHECK_THAT(dRange.bottom, WithinAbs(2.0 + (n::kTextDescent * 2.0), 1e-12));

    const n::CurveItem lensCurve{.from = {2.0, 2.0},
                                 .control1 = {4.0, 0.5},
                                 .control2 = {10.0, 0.5},
                                 .to = {12.0, 2.0},
                                 .thickness = 0.35,
                                 .endThickness = 0.05};
    const n::Rect cInk = n::itemInk(lensCurve);
    const n::YRange cRange = n::itemYRange(lensCurve);
    CHECK_THAT(cInk.x, WithinAbs(1.975, 1e-12));
    CHECK_THAT(cInk.y, WithinAbs(0.375, 1e-12));
    CHECK_THAT(cInk.width, WithinAbs(10.05, 1e-12));
    CHECK_THAT(cInk.height, WithinAbs(1.65, 1e-12));
    CHECK_THAT(cRange.top, WithinAbs(0.375, 1e-12));
    CHECK_THAT(cRange.bottom, WithinAbs(2.025, 1e-12));

    const n::CurveItem strokeCurve{.from = {2.0, 2.0},
                                   .control1 = {4.0, 0.5},
                                   .control2 = {10.0, 0.5},
                                   .to = {12.0, 2.0},
                                   .thickness = 0.1,
                                   .endThickness = 0.3};
    const n::YRange sRange = n::itemYRange(strokeCurve);
    CHECK_THAT(sRange.top, WithinAbs(0.45, 1e-12));
    CHECK_THAT(sRange.bottom, WithinAbs(2.05, 1e-12));

    CHECK_FALSE(n::itemInk(n::PolygonItem{}).has_value());
    CHECK_FALSE(n::itemYRange(n::PolygonItem{}).has_value());
    const n::PolygonItem poly{.points = {{1.0, 2.0}, {4.0, 5.0}, {2.0, 0.0}}};
    CHECK(n::itemInk(poly) == n::Rect{1.0, 0.0, 3.0, 5.0});
    CHECK(n::itemYRange(poly) == n::YRange{0.0, 5.0});
}

TEST_CASE("Display geometry: shiftDisplayList and appendShiftedDisplayList match",
          "[notation][display_geometry]") {
    const n::DisplayList original = fullSample();

    n::DisplayList shifted = original;
    n::shiftDisplayList(shifted, 0.0, 0.0);
    CHECK(shifted == original);

    n::shiftDisplayList(shifted, 3.5, -2.25);
    CHECK(shifted.glyphs.front().origin == n::Point{6.5, -0.25});
    CHECK(shifted.lines.front().from == n::Point{4.5, -2.25});
    CHECK(shifted.beams.front().right == n::Point{12.5, -2.25});
    CHECK(shifted.texts.front().origin == n::Point{8.5, -0.25});
    CHECK(shifted.curves.front().control1 == n::Point{7.5, -1.75});
    CHECK(shifted.polygons.front().points[2] == n::Point{16.5, 0.75});
    CHECK(shifted.systems.front().x == 4.5);
    CHECK(shifted.systems.front().y == -2.25);
    CHECK(shifted.systems.front().top == -3.75);
    CHECK(shifted.systems.front().bottom == 3.25);
    CHECK(shifted.staves.front().x == 4.5);
    CHECK(shifted.staves.front().y == -2.25);
    CHECK(shifted.measures.front().x == 4.5);
    CHECK(shifted.measures.front().onsets.front().x == 6.0);
    CHECK(shifted.columns.front().x == 6.0);
    CHECK(shifted.top == -4.25);
    CHECK(shifted.bottom == 3.75);

    n::DisplayList appended;
    appended.top = 0.0;
    appended.bottom = 100.0;
    n::appendShiftedDisplayList(appended, original, 3.5, -2.25);
    CHECK(appended.top == 0.0);
    CHECK(appended.bottom == 100.0);
    CHECK(appended.voiceMask == original.voiceMask);
    CHECK(appended.systems == shifted.systems);
    CHECK(appended.staves == shifted.staves);
    CHECK(appended.measures == shifted.measures);
    CHECK(appended.columns == shifted.columns);
    CHECK(appended.glyphs == shifted.glyphs);
    CHECK(appended.lines == shifted.lines);
    CHECK(appended.beams == shifted.beams);
    CHECK(appended.texts == shifted.texts);
    CHECK(appended.curves == shifted.curves);
    CHECK(appended.polygons == shifted.polygons);

    n::LineItem line{.from = {1.1234567, 2.9876543}, .to = {3.0, 4.0}};
    n::transformItemPoints(line, [](n::Point& p) { p.y = std::round((p.y - 1.0) * 1e6) / 1e6; });
    CHECK_THAT(line.from.y, WithinAbs(1.987654, 1e-12));
    CHECK_THAT(line.to.y, WithinAbs(3.0, 1e-12));
}

TEST_CASE("Score style: light-paper staff-line thinning is owned by ScoreStyle",
          "[notation][display_geometry][style]") {
    const n::ScoreStyle defaultStyle{};
    const n::LineItem staffLine{
        .from = {}, .to = {}, .thickness = 0.13, .role = n::Role::StaffLine};
    const n::LineItem customStaff{
        .from = {}, .to = {}, .thickness = 0.2, .role = n::Role::StaffLine};
    const n::LineItem ledger{.from = {}, .to = {}, .thickness = 0.13, .role = n::Role::LedgerLine};

    CHECK_THAT(defaultStyle.width(staffLine, false), WithinAbs(0.13, 1e-12));
    CHECK_THAT(defaultStyle.width(staffLine, true), WithinAbs(0.11, 1e-12));
    CHECK_THAT(defaultStyle.width(customStaff, true), WithinAbs(0.2, 1e-12));
    CHECK_THAT(defaultStyle.width(ledger, true), WithinAbs(0.13, 1e-12));

    const n::ScoreStyle fineStyle{n::ScoreFace::Bravura, n::StaffStroke::Fine};
    CHECK_THAT(fineStyle.width(staffLine, true), WithinAbs(fineStyle.width(staffLine), 1e-12));
    const n::ScoreStyle leland{n::ScoreFace::Leland};
    CHECK_THAT(leland.width(staffLine, true), WithinAbs(leland.width(staffLine), 1e-12));
}

TEST_CASE("Display geometry: SVG and PDF emit matching beam, lens and knockout coordinates",
          "[notation][display_geometry]") {
    n::DisplayList page;
    page.width = 20.0;
    page.top = 0.0;
    page.bottom = 10.0;
    page.beams.push_back(n::BeamItem{.left = {2.0, 3.0}, .right = {8.0, 1.0}, .thickness = 0.5});
    page.curves.push_back(n::CurveItem{.from = {2.0, 6.0},
                                       .control1 = {4.0, 4.5},
                                       .control2 = {10.0, 4.5},
                                       .to = {12.0, 6.0},
                                       .thickness = 0.35,
                                       .endThickness = 0.05,
                                       .role = n::Role::Tie});
    page.texts.push_back(n::TextItem{.text = "5",
                                     .origin = {6.0, 8.0},
                                     .size = 1.5,
                                     .align = n::TextAlign::Centre,
                                     .knockout = true,
                                     .role = n::Role::FretNumber});

    const std::string svg = n::toSvg(page);
    CHECK(svg.find("points=\"2,2.75 8,0.75 8,1.25 2,3.25\"") != std::string::npos);
    CHECK(svg.find("d=\"M2,6 C4,4.4 10,4.4 12,6 C10,4.6 4,4.6 2,6Z\"") != std::string::npos);

    const std::array pages{page};
    const std::string pdf = n::toPdf(pages, outlines());
    CHECK(pdf.find("2 2.75 m 8 0.75 l 8 1.25 l 2 3.25 l h f\n") != std::string::npos);
    CHECK(pdf.find("2 6 m 4 4.4 10 4.4 12 6 c 10 4.6 4 4.6 2 6 c h B\n") != std::string::npos);
    CHECK(svg.find(R"(<rect class="knockout" x=")") != std::string::npos);
    CHECK(pdf.find("1 g ") != std::string::npos);
}

TEST_CASE("Score SVG: a control character in a text is left out, as XML allows none",
          "[notation][geometry]") {
    n::DisplayList page;
    page.width = 20.0;
    page.bottom = 10.0;
    page.texts.push_back(n::TextItem{.text = "A\x01"
                                             "B\tC",
                                     .origin = {6.0, 8.0}});
    const std::string svg = n::toSvg(page);
    CHECK(svg.find("AB\tC") != std::string::npos);
    CHECK(svg.find('\x01') == std::string::npos);
}
