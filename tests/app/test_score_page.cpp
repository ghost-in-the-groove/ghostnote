// SPDX-License-Identifier: AGPL-3.0-or-later
#include "caret_editor.hpp"
#include "notes_in_view.hpp"
#include "score_document.hpp"
#include "score_page.hpp"
#include "settle.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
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
using ghostnote::app::testing::settle;

namespace {

// QML repeaters and loaders may own the objects separately from the visual
// tree. Look for the staff actually attached to the view.
ScorePage* firstBand(QQuickItem* item) {
    if (auto* page = qobject_cast<ScorePage*>(item);
        page && page->index() == 0 && page->band() == 0) {
        return page;
    }
    for (auto* child : item->childItems()) {
        if (auto* page = firstBand(child)) {
            return page;
        }
    }
    return nullptr;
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

TEST_CASE("Score page: the visible staff survives changes to the layout", "[app]") {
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

    SECTION("a transient invalid viewport during panel layout keeps its staff") {
        const QPointer<ScorePage> first = firstBand(view);
        REQUIRE(first);
        REQUIRE(first->painted());
        view->setHeight(-80);
        view->setHeight(200);
        REQUIRE(first);
        CHECK(firstBand(view) == first.data());
        CHECK(ScorePage::paintCount() == paints);
    }
    SECTION("page breaks keep the first painted band in the scene") {
        const QPointer<ScorePage> first = firstBand(view);
        REQUIRE(first);
        REQUIRE(first->painted());
        REQUIRE(document.pageCount() == 1);
        document.caretToMeasure(1);
        document.setCaretBreak(static_cast<int>(ScoreDocument::Break::Page));
        REQUIRE(settle(ready));
        REQUIRE(document.pageCount() == 2);
        REQUIRE(first);
        CHECK(firstBand(view) == first.data());
        document.undo();
        REQUIRE(settle(ready));
        REQUIRE(document.pageCount() == 1);
        REQUIRE(first);
        CHECK(firstBand(view) == first.data());
    }
    SECTION("a break waits for the destination staff before scrolling to its page") {
        auto* list = view->findChild<QQuickItem*>(QStringLiteral("pages"));
        REQUIRE(list);
        view->setProperty("fit", QString());
        view->setHeight(540);
        document.caretToMeasure(1);
        document.setCaretBreak(static_cast<int>(ScoreDocument::Break::System));
        REQUIRE(settle(ready));
        REQUIRE(settle([&] { return !view->property("settling").toBool(); }));
        list->setProperty("contentY", -24.0);
        const auto before = list->property("contentY").toReal();
        bool crossed = false;
        const auto connection =
            QObject::connect(&document, &ScoreDocument::caretHeld, view, [&](double, int pages) {
                if (pages == 1) {
                    crossed = true;
                    CHECK(list->property("contentY").toReal() == before);
                }
            });
        document.setCaretBreak(static_cast<int>(ScoreDocument::Break::Page));
        REQUIRE(settle(ready));
        REQUIRE(crossed);
        CHECK(document.caretPage() == 1);
        CHECK(list->property("contentY").toReal() > before + 540);
        QObject::disconnect(connection);

        // Removing the last page clamps the scroll offset before caretHeld.
        // Return directly to a painted system, even across a long empty margin.
        const QPointer<ScorePage> previous = firstBand(view);
        REQUIRE(previous);
        document.setCaretBreak(static_cast<int>(ScoreDocument::Break::Auto));
        REQUIRE(settle(ready));
        CHECK(document.caretPage() == 0);
        REQUIRE(previous);
        CHECK(firstBand(view) == previous.data());
        CHECK(list->property("contentY").toReal() < 150);
    }
    SECTION("metadata keeps the rendered staff lines visible") {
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

TEST_CASE("Score page: the voices have a colour each only while all show and it is asked for",
          "[app][voices]") {
    ghostnote::app::testing::ViewWithSettings fx;
    const auto inks = [&fx] {
        return fx.view->property("voiceInks").toList().size();
    };
    CHECK(inks() == 0); // the others are dimmed
    fx.view->setProperty("dimInactiveVoices", false);
    CHECK(inks() == 3);
    fx.view->setProperty("voiceColours", false);
    CHECK(inks() == 0);
    CHECK(fx.warnings.isEmpty());
}
