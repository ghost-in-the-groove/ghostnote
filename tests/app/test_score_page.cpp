// SPDX-License-Identifier: AGPL-3.0-or-later
#include "caret_editor.hpp"
#include "score_document.hpp"
#include "score_page.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using ghostnote::app::ScoreDocument;
using ghostnote::app::ScorePage;

namespace {

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("Score page: a duplicate request keeps a pending paint and a change replaces it",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    QQuickWindow window;
    ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    page.setBand(0);
    const int paints = ScorePage::paintCount();
    page.setSize(QSizeF(600.0, 200.0));
    REQUIRE(ScorePage::paintingCount() == 1);
    page.setInk(Qt::blue);
    REQUIRE(ScorePage::paintingCount() == 2);
    emit document.layoutChanged();
    CHECK(ScorePage::paintingCount() == 2);
    REQUIRE(settle([&] { return ScorePage::paintingCount() == 0; }));
    CHECK(page.painted());
    CHECK(ScorePage::paintCount() == paints + 1);
}

TEST_CASE("Score page: metadata keeps the rendered staff lines visible", "[app]") {
    ScoreDocument document;
    ghostnote::app::CaretEditor editor;
    editor.setDocument(&document);
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1050, 1400);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ScoreView");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    // A view that fits its zoom to the width it is given zooms from its
    // first zoom to the fitted one over a few frames, and each page paints
    // again once the zoom has settled (a timer, which paintingCount() does not
    // see), after the baseline below. The test is about the bands, not the
    // zoom: the view keeps the zoom it is made with.
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&document)},
         {QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("fit"), QString()}}));
    auto* view = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(view);
    view->setParentItem(window.contentItem());
    view->setSize(window.size());
    const auto ready = [&] {
        return !document.busy() && ScorePage::paintingCount() == 0;
    };
    REQUIRE(settle(ready));
    REQUIRE_FALSE(view->property("settling").toBool());
    const auto original = document.bands(0);
    REQUIRE(original);
    REQUIRE_FALSE(original->bands.empty());
    const auto& music = original->bands.front().list;
    REQUIRE_FALSE(music->lines.empty());
    const int paints = ScorePage::paintCount();
    REQUIRE(paints > 0);

    // ScoreView creates another slot on layoutChanged. Its first paint has
    // to arrive, while the existing music keeps its texture in the same slot.
    document.setSongTitle(QStringLiteral("Title"));
    REQUIRE(settle(ready));
    const auto titled = document.bands(0);
    REQUIRE(titled);
    REQUIRE(titled->bands.size() == original->bands.size() + 1);
    CHECK(*titled->bands.front().list == *music);
    CHECK_FALSE(titled->bands.back().list->texts.empty());
    CHECK(ScorePage::paintCount() == paints + 1);

    document.undo();
    REQUIRE(settle(ready));
    CHECK(ScorePage::paintCount() == paints + 1);
}

// The view zooms over a few frames: a page whose size changes while its
// first paint is on its way keeps that paint, shows it when it comes and
// ends painted at the size it settled at, instead of starting a paint each
// frame and throwing each away for the next.
TEST_CASE("Score page: a size changing during its first paint waits for it to settle", "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    QQuickWindow window;
    ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    const int paints = ScorePage::paintCount();
    page.setSize(QSizeF(400.0, 566.0));
    REQUIRE(ScorePage::paintingCount() == 1);
    for (int frame = 1; frame <= 5; ++frame) {
        const double width = 400.0 + (80.0 * frame);
        page.setSize(QSizeF(width, width * 1.415));
    }
    CHECK(ScorePage::paintingCount() == 1);
    QElapsedTimer still;
    still.start();

    // The first paint that comes is shown.
    REQUIRE(settle([&] { return page.painted(); }));
    CHECK(ScorePage::paintCount() == paints + 1);

    // Once the size has been still for longer than the page waits, nothing is
    // left on its way: the events are run past that wait before looking. A
    // first paint slower than the wait is overtaken by the one at the settled
    // size, so one paint or two are shown, never one per frame.
    bool quiet = false;
    while (!quiet && still.elapsed() < 5000) {
        const bool waited = still.elapsed() > 300;
        QCoreApplication::processEvents();
        quiet = waited && ScorePage::paintingCount() == 0;
    }
    REQUIRE(quiet);
    CHECK(ScorePage::paintCount() - paints <= 2);

    // The texture shown is the one for the settled size: painting the page
    // again keeps it.
    const int kept = ScorePage::keptCount();
    emit document.layoutChanged();
    CHECK(ScorePage::keptCount() == kept + 1);
    CHECK(ScorePage::paintingCount() == 0);
}

TEST_CASE(
    "Score page: activeVoice skips repaint on single-voice pages and repaints polyphonic ones",
    "[app][voices]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    document.typeDigit(5);
    REQUIRE(settle([&] { return !document.busy(); }));

    QQuickWindow window;
    ScorePage page(window.contentItem());
    page.setDocument(&document);
    page.setIndex(0);
    page.setActiveVoice(1);
    page.setSize(QSizeF(500.0, 707.5));
    REQUIRE(settle([&] { return page.painted() && ScorePage::paintingCount() == 0; }));

    // Single-voice page: toggling between full ink (0) and its sole voice (1)
    // keeps the cached texture without repainting.
    const int keptBefore = ScorePage::keptCount();
    const int paintsBefore = ScorePage::paintCount();
    page.setActiveVoice(0);
    CHECK(ScorePage::paintingCount() == 0);
    CHECK(ScorePage::keptCount() == keptBefore + 1);
    CHECK(ScorePage::paintCount() == paintsBefore);
    page.setActiveVoice(1);
    CHECK(ScorePage::paintingCount() == 0);
    CHECK(ScorePage::keptCount() == keptBefore + 2);
    CHECK(ScorePage::paintCount() == paintsBefore);
    // Nor do the voices' inks: voice 1 alone has nothing to colour.
    page.setActiveVoice(0);
    page.setVoiceInks({QColor(Qt::green), QColor(Qt::red), QColor(Qt::blue)});
    CHECK(page.voiceInks().size() == 3);
    CHECK(ScorePage::paintingCount() == 0);
    CHECK(ScorePage::paintCount() == paintsBefore);
    page.setVoiceInks({});
    page.setActiveVoice(1);

    // Switching to another voice dims voice 1 -> repaints; in a polyphonic
    // measure, switching between voices repaints too.
    document.setCaretVoice(2);
    document.moveCaret(ghostnote::app::ScoreDocument::CaretMove::StringDown);
    document.typeDigit(3);
    REQUIRE(settle([&] { return !document.busy() && ScorePage::paintingCount() == 0; }));
    page.setActiveVoice(1);
    REQUIRE(settle([&] { return ScorePage::paintingCount() == 0; }));
    const int paintsMulti = ScorePage::paintCount();
    page.setActiveVoice(2);
    REQUIRE(settle([&] { return ScorePage::paintingCount() == 0; }));
    CHECK(ScorePage::paintCount() > paintsMulti);
}
