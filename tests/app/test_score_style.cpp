// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_page.hpp"
#include "score_painter.hpp"
#include "score_style.hpp"
#include "score_style_settings.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQuickWindow>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

namespace app = ghostnote::app;
namespace notation = ghostnote::notation;

TEST_CASE("Score style: every alternative paints from its own reusable outlines", "[app][style]") {
    const app::ScorePainter painter(app::ScoreFonts::fromDirectory(QStringLiteral(":/fonts")));
    REQUIRE(painter.isValid());
    notation::DisplayList page;
    page.width = 14;
    page.bottom = 12;
    page.glyphs.push_back(
        {.origin = {1, 7}, .glyph = notation::Glyph::GClef, .role = notation::Role::Clef});
    page.glyphs.push_back({.origin = {5, 4},
                           .glyph = notation::Glyph::AccidentalSharp,
                           .role = notation::Role::KeySignature});
    page.glyphs.push_back({.origin = {7, 5},
                           .glyph = notation::Glyph::TimeSig3,
                           .role = notation::Role::TimeSignature});
    page.glyphs.push_back({.origin = {11, 6},
                           .glyph = notation::Glyph::NoteheadBlack,
                           .role = notation::Role::Notehead});
    const auto original = page;
    const auto base = painter.render(page, 12);
    for (std::size_t i = 1; i < notation::kScoreFaces.size(); ++i) {
        const auto face = static_cast<notation::ScoreFace>(i);
        const notation::ScoreStyle style{face};
        CAPTURE(style.spec().name);
        const auto* art = app::ScoreArtwork::forFace(face);
        REQUIRE(art);
        CHECK(art == app::ScoreArtwork::forFace(face));
        for (const auto& item : page.glyphs) {
            CHECK_FALSE(art->symbols[static_cast<std::size_t>(item.glyph)].isEmpty());
        }
        CHECK(art->chords.has_value() == !style.spec().chords.empty());
        const auto image = painter.render(page, 12, 1, {}, style);
        CHECK(image.size() == base.size());
        CHECK(image != base);
        CHECK(image == painter.render(page, 12, 1, {}, style));
    }
    CHECK(page == original);
    page.glyphs = {{{2, 5}, 1, 0, 0, notation::Glyph::FretboardX, notation::Role::Chord}};
    CHECK(painter.render(page, 12) ==
          painter.render(page, 12, 1, {}, {notation::ScoreFace::Petaluma}));
    page.glyphs.clear();
    page.lines.push_back(
        {.from = {1, 5}, .to = {13, 5}, .thickness = .13, .role = notation::Role::StaffLine});
    const auto plain = painter.render(page, 12);
    CHECK(plain != painter.render(page, 12, 1, {}, {notation::ScoreFace::Petaluma}));
    CHECK(plain ==
          painter.render(page, 12, 1, {},
                         {notation::ScoreFace::Petaluma, notation::StaffStroke::Straight}));
}

TEST_CASE("Score style: window changes publish once, independent of other windows",
          "[app][style]") {
    QWindow window;
    QWindow other;
    app::WindowState state;
    state.setAppWindow(&window);
    auto* settings = app::ScoreStyleSettings::forWindow(&window);
    int updates = 0;
    QObject::connect(settings, &app::ScoreStyleSettings::changed, &state, [&] { ++updates; });
    state.setScoreStyle(QStringLiteral("Petaluma"));
    state.setScoreStyle(QStringLiteral("Petaluma"));
    state.setScoreStyle(QStringLiteral("unknown"));
    CHECK(updates == 1);
    state.setStaffStroke(QStringLiteral("heavy"));
    CHECK(updates == 2);
    CHECK(settings->style().face == notation::ScoreFace::Petaluma);
    CHECK(settings->style().stroke == notation::StaffStroke::Heavy);
    CHECK(app::ScoreStyleSettings::forWindow(&other)->style() == notation::ScoreStyle{});
}

TEST_CASE("Score style: a page can leave a window and die before its settings", "[app][style]") {
    QQuickWindow first;
    QQuickWindow second;
    QPointer<app::ScoreStyleSettings> settings = app::ScoreStyleSettings::forWindow(&second);
    {
        app::ScorePage page(first.contentItem());
        page.setParentItem(nullptr);
        page.setParentItem(second.contentItem());
        REQUIRE(page.window() == &second);
    }
    REQUIRE(settings);
    settings->setStyle({notation::ScoreFace::Petaluma});
    CHECK(settings->style().face == notation::ScoreFace::Petaluma);
}

TEST_CASE("Score style: a change replaces a pending paint and keeps the laid out band",
          "[app][style]") {
    const auto settle = [](auto ready) {
        QElapsedTimer clock;
        clock.start();
        while (!ready() && clock.elapsed() < 15000) {
            QCoreApplication::processEvents();
        }
        return ready();
    };
    app::ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    QQuickWindow window;
    app::ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    page.setBand(0);
    const auto count = app::ScorePage::paintCount();
    page.setSize(QSizeF(600, 200));
    const auto bands = document.bands(0);
    REQUIRE(app::ScorePage::paintingCount() == 1);
    auto* service = app::ScoreStyleSettings::forWindow(&window);
    service->setStyle({notation::ScoreFace::Petaluma});
    REQUIRE(app::ScorePage::paintingCount() == 2);
    service->setStyle({notation::ScoreFace::Petaluma});
    emit document.layoutChanged();
    CHECK(app::ScorePage::paintingCount() == 2);
    REQUIRE(settle([] { return app::ScorePage::paintingCount() == 0; }));
    CHECK(app::ScorePage::paintCount() == count + 1);
    CHECK(document.bands(0) == bands);
}
