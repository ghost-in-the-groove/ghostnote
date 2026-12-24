// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include "score_document.hpp"
#include "score_page.hpp"
#include "score_painter.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <thread>
#include <vector>

using ghostnote::app::ScoreColours;
using ghostnote::app::ScoreDocument;
using ghostnote::app::ScoreFonts;
using ghostnote::app::ScorePage;
using ghostnote::app::ScorePainter;
using ghostnote::notation::BeamItem;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::LineItem;
using ghostnote::notation::PolygonItem;
using ghostnote::notation::Role;
using ghostnote::notation::TextAlign;
using ghostnote::notation::TextFace;
using ghostnote::notation::TextItem;

namespace {

const std::filesystem::path kFonts = GHOSTNOTE_FONT_DIR;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

const ScorePainter& testPainter() {
    static const ScorePainter painter(
        ScoreFonts::fromDirectory(QString::fromStdU16String(kFonts.generic_u16string())));
    return painter;
}

DisplayList heavyDisplayList(int copies) {
    DisplayList list;
    list.width = 120.0;
    list.top = 0.0;
    list.bottom = 160.0;
    list.lines.reserve(static_cast<std::size_t>(copies) * 5);
    list.beams.reserve(static_cast<std::size_t>(copies));
    list.glyphs.reserve(static_cast<std::size_t>(copies) * 2);
    list.texts.reserve(static_cast<std::size_t>(copies));
    list.curves.reserve(static_cast<std::size_t>(copies));
    list.polygons.reserve(static_cast<std::size_t>(copies));
    for (int i = 0; i < copies; ++i) {
        const int cell = i % 1600;
        const double x = 4.0 + static_cast<double>(cell % 40) * 2.5;
        const double y = 6.0 + static_cast<double>(cell / 40) * 3.0;
        list.lines.push_back(LineItem{
            .from = {x, y}, .to = {x + 2.0, y}, .thickness = 0.12, .role = Role::StaffLine});
        list.beams.push_back(
            BeamItem{.left = {x, y - 1.0}, .right = {x + 1.8, y - 0.8}, .thickness = 0.4});
        list.glyphs.push_back(GlyphItem{.origin = {x, y}, .glyph = Glyph::NoteheadBlack});
        list.glyphs.push_back(GlyphItem{.origin = {x + 0.8, y}, .glyph = Glyph::GClef});
        list.texts.push_back(TextItem{.text = "12",
                                      .origin = {x, y - 1.5},
                                      .size = 1.6,
                                      .align = TextAlign::Left,
                                      .face = TextFace::Regular,
                                      .knockout = false});
        list.curves.push_back(CurveItem{.from = {x, y},
                                        .control1 = {x + 0.5, y - 1.0},
                                        .control2 = {x + 1.5, y - 1.0},
                                        .to = {x + 2.0, y},
                                        .thickness = 0.2,
                                        .endThickness = 0.08});
        list.polygons.push_back(PolygonItem{.points = {{x, y}, {x + 0.5, y + 0.5}, {x + 1.0, y}}});
    }
    return list;
}

} // namespace

TEST_CASE(
    "paint4_settle: rapid invalidations coalesce to at most one running and one waiting paint",
    "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));

    QQuickWindow window;
    ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    page.setBand(0);

    const int paintsBefore = ScorePage::paintCount();
    page.setSize(QSizeF(600.0, 200.0));
    REQUIRE(ScorePage::paintingCount() == 1);
    CHECK(ScorePage::activePaintCount() <= 1);

    const std::vector<QColor> inks = {
        QColor(Qt::blue),     QColor(Qt::red),        QColor(Qt::darkGreen),   QColor(Qt::magenta),
        QColor(Qt::darkCyan), QColor(Qt::darkYellow), QColor(Qt::darkBlue),    QColor(Qt::darkRed),
        QColor(Qt::gray),     QColor(Qt::darkGray),   QColor(Qt::darkMagenta), QColor(Qt::black),
    };
    for (const QColor& ink : inks) {
        page.setInk(ink);
        CHECK(ScorePage::activePaintCount() <= 1);
        CHECK(ScorePage::paintingCount() == 2);
    }

    REQUIRE(settle(
        [&] { return ScorePage::paintingCount() == 0 && ScorePage::activePaintCount() == 0; }));
    CHECK(page.painted());
    CHECK(ScorePage::paintCount() == paintsBefore + 1);

    const int keptBefore = ScorePage::keptCount();
    emit document.layoutChanged();
    CHECK(ScorePage::keptCount() == keptBefore + 1);
    CHECK(ScorePage::paintingCount() == 0);
}

TEST_CASE("paint4_settle: rapid note edits coalesce without starting a paint per key", "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));

    QQuickWindow window;
    ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    page.setSize(QSizeF(1400.0, 1980.0));
    REQUIRE(settle([&] {
        return page.painted() && ScorePage::paintingCount() == 0 &&
               ScorePage::activePaintCount() == 0;
    }));

    const int paintsBefore = ScorePage::paintCount();
    int maxActive = 0;
    int maxPainting = 0;
    for (int i = 0; i < 8; ++i) {
        document.typeDigit(1 + (i % 9));
        document.moveCaret(ScoreDocument::CaretMove::NextBeat);
        REQUIRE(settle([&] { return !document.busy(); }));
        maxActive = std::max(maxActive, ScorePage::activePaintCount());
        maxPainting = std::max(maxPainting, ScorePage::paintingCount());
    }
    CHECK(maxActive <= 1);
    CHECK(maxPainting <= 2);

    REQUIRE(settle(
        [&] { return ScorePage::paintingCount() == 0 && ScorePage::activePaintCount() == 0; }));
    CHECK(ScorePage::paintCount() > paintsBefore);

    const int keptBefore = ScorePage::keptCount();
    emit document.layoutChanged();
    CHECK(ScorePage::keptCount() == keptBefore + 1);
    CHECK(ScorePage::paintingCount() == 0);
}

TEST_CASE("paint4_settle: ScorePainter render exits early when ticket is cancelled", "[app]") {
    REQUIRE(testPainter().isValid());
    const DisplayList small = heavyDisplayList(10);
    const std::atomic<std::uint64_t> validTicket{7};
    const QImage expected = testPainter().render(small, 6.6, 1.0);
    const QImage withValidTicket =
        testPainter().render(small, 6.6, 1.0, ScoreColours{}, {}, validTicket, 7);
    CHECK_FALSE(expected.isNull());
    CHECK(withValidTicket == expected);

    const std::atomic<std::uint64_t> staleTicket{8};
    const QImage preCancelled =
        testPainter().render(small, 6.6, 1.0, ScoreColours{}, {}, staleTicket, 7);
    CHECK(preCancelled.isNull());

    const DisplayList dense = heavyDisplayList(3000);
    std::atomic<std::uint64_t> liveTicket{1};
    QImage cancelledResult;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        liveTicket.store(2, std::memory_order_release);
    });
    cancelledResult = testPainter().render(dense, 13.2, 2.0, ScoreColours{}, {}, liveTicket, 1);
    canceller.join();
    CHECK(cancelledResult.isNull());
}

TEST_CASE("paint4_settle: destroying a ScorePage cancels its running and pending paints", "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));

    QQuickWindow window;
    {
        ScorePage page(window.contentItem());
        page.setDocument(&document);
        page.setIndex(0);
        page.setSize(QSizeF(1200.0, 1700.0));
        REQUIRE(ScorePage::paintingCount() == 1);
        CHECK(ScorePage::activePaintCount() <= 1);
        page.setInk(Qt::blue);
        REQUIRE(ScorePage::paintingCount() == 2);
        CHECK(ScorePage::activePaintCount() <= 1);
    }
    CHECK(ScorePage::paintingCount() == 0);
    REQUIRE(settle([] { return ScorePage::activePaintCount() == 0; }));
}
