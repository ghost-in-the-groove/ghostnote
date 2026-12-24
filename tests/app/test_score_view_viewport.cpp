// SPDX-License-Identifier: AGPL-3.0-or-later
// The score view's viewport rules, tested through ScoreView itself (ADR-0463):
// when the caret parks playback and hides the cursor, and when the view
// follows the cursor. The smoke test keeps only what needs the real window:
// the keys, the wheel and the click (ADR-0181).
#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QList>
#include <QMetaObject>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;

namespace {

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

// Stands in for the audio controller: a seek the view asks for moves the
// cursor at once, while the view is parking (what Main.qml's seek does).
class Transport : public QObject {
    Q_OBJECT
public:
    explicit Transport(QQuickItem* view) : view_(view) {}
    [[nodiscard]] int requests() const { return requests_; }
public slots:
    void seek(double seconds) {
        ++requests_;
        view_->setProperty("cursorSeconds", seconds);
    }

private:
    QQuickItem* view_;
    int requests_ = 0;
};

// Counts a signal of an item QML declares.
class Count : public QObject {
    Q_OBJECT
public:
    [[nodiscard]] int times() const { return times_; }
public slots:
    void add() { ++times_; }

private:
    int times_ = 0;
};

void shown(QQuickItem* item, const char* name, QList<QQuickItem*>& found) {
    if (item == nullptr || !item->isVisible()) {
        return;
    }
    if (item->objectName() == QLatin1StringView(name)) {
        found.append(item);
    }
    for (QQuickItem* child : item->childItems()) {
        shown(child, name, found);
    }
}

// One of a page's own items, shown or not: they are no children of the view for
// findChild().
QQuickItem* named(QQuickItem* item, const char* name) {
    if (item->objectName() == QLatin1StringView(name)) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = named(child, name)) {
            return found;
        }
    }
    return nullptr;
}

// A ScoreView of its own in a window that is never shown.
class Viewport {
public:
    explicit Viewport(const QSizeF& size, int measures = 0) {
        editor.setDocument(&document);
        document.newSong(QStringLiteral("electric-guitar"));
        if (measures > 0) {
            document.setMeasureCount(measures);
        }
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
        window.resize(size.toSize());
        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", "ScoreView");
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        object.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&document)},
             {QStringLiteral("editor"), QVariant::fromValue(&editor)},
             {QStringLiteral("fit"), QString()}}));
        view = qobject_cast<QQuickItem*>(object.get());
        REQUIRE(view);
        view->setParentItem(window.contentItem());
        view->setSize(size);
        QCoreApplication::processEvents(); // the song is put in its place once the events turn
        REQUIRE(settle([&] { return !document.busy() && !settling(); }));
        pages = view->findChild<QQuickItem*>(QStringLiteral("pages"));
        REQUIRE(pages);
        transport = std::make_unique<Transport>(view);
        QObject::connect(view, SIGNAL(seekRequested(double)), transport.get(), SLOT(seek(double)));
    }

    [[nodiscard]] bool flag(const char* name) const { return view->property(name).toBool(); }
    [[nodiscard]] bool settling() const { return flag("settling"); }
    [[nodiscard]] double cursorSeconds() const { return view->property("cursorSeconds").toReal(); }
    [[nodiscard]] double scroll() const { return pages->property("contentY").toReal(); }

    // Playback moved by something else than the caret, as the transport does.
    void moveTransport(double seconds) { view->setProperty("cursorSeconds", seconds); }
    void touch() { QMetaObject::invokeMethod(view, "touched"); }
    void scrolledByHand() { QMetaObject::invokeMethod(view, "scrolledByHand"); }
    void scrollTo(double y) { pages->setProperty("contentY", y); }

    // Where the caret puts playback: the middle of its box, in seconds.
    [[nodiscard]] double caretSeconds() const {
        const QRectF caret = document.caretRect();
        return document.secondsAt(document.caretPage(), caret.center().x(), caret.center().y());
    }
    // The shade drawn on the pages: its box, or an empty one when none shows
    // or several do.
    [[nodiscard]] QRectF shade() const {
        QList<QQuickItem*> shades;
        shown(view, "measureShade", shades);
        return shades.size() == 1 ? shades.front()->property("box").toRectF() : QRectF();
    }
    [[nodiscard]] QRectF caretMeasureBox() const {
        return document.measureBox(document.caretPage(), document.caretMeasure());
    }
    // Where the playback cursor is in the view's pixels; empty when hidden.
    [[nodiscard]] QRectF cursor() const {
        auto* playhead = view->findChild<QQuickItem*>(QStringLiteral("playhead"));
        if (playhead == nullptr || !playhead->isVisible()) {
            return {};
        }
        return playhead->mapRectToItem(view,
                                       QRectF(0.0, 0.0, playhead->width(), playhead->height()));
    }
    [[nodiscard]] bool inView() const {
        const QRectF at = cursor();
        return !at.isEmpty() && at.top() >= 0.0 && at.bottom() <= view->height();
    }
    // The first measure of system `system` of page `page`; -1 when none.
    [[nodiscard]] int measureOf(int page, std::size_t system) const {
        const auto list = document.page(page);
        return list && list->systems.size() > system
                   ? static_cast<int>(list->systems[system].firstMeasure)
                   : -1;
    }
    [[nodiscard]] double startOf(int page, std::size_t system) const {
        return document.measureStart(measureOf(page, system));
    }
    // Playback that plays moves the cursor at every tick: here to `seconds`,
    // and the view's scrolling to it is waited for.
    bool playTo(double seconds) {
        moveTransport(seconds);
        return settle([&] { return !settling(); });
    }

    ScoreDocument document;
    CaretEditor editor;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> object;
    QQuickItem* view = nullptr;
    QQuickItem* pages = nullptr;
    std::unique_ptr<Transport> transport;
};

} // namespace

TEST_CASE("Score view: voice gap bars clear the tempo and the next system", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 1400.0), 32);
    auto& score = v.document;
    score.setView(ScoreDocument::View::Both);
    for (int voice = 1; voice <= 4; ++voice) {
        score.setCaretVoice(voice);
        score.setInputValue(8);
        score.typeDigit(voice);
        score.moveCaret(ScoreDocument::CaretMove::StringDown);
    }
    REQUIRE(settle([&] { return !score.busy() && !v.settling(); }));
    const auto page = score.page(0);
    REQUIRE(page);
    REQUIRE(page->systems.size() >= 2);
    const auto tempo = std::ranges::find(page->texts, ghostnote::notation::Role::Tempo,
                                         &ghostnote::notation::TextItem::role);
    REQUIRE(tempo != page->texts.end());
    // The digits of "= 120" are shorter than the metronome note beside them.
    const double digits = ghostnote::notation::capHeight(tempo->size);
    const QRectF ink(tempo->origin.x, tempo->origin.y - digits,
                     ghostnote::notation::textWidth(*tempo), digits);
    for (double zoom : {1.0, 0.5, 2.0}) {
        v.view->setProperty("zoom", zoom);
        REQUIRE(settle([&] { return !v.settling(); }));
        const double scale = v.view->property("unit").toDouble() * zoom;
        QList<QQuickItem*> lines;
        shown(v.view, "gapLine", lines);
        REQUIRE(lines.size() == 4);
        for (auto* line : lines) {
            const auto* gap = line->parentItem();
            const double diameter = gap->property("badgeSize").toDouble();
            const double height = std::max(diameter, line->height());
            const double centre = gap->y() + line->y() + line->height() / 2;
            const QRectF marker(gap->x() / scale, (centre - height / 2) / scale,
                                gap->width() / scale, height / scale);
            CAPTURE(zoom, marker.top(), marker.bottom(), ink.top(), ink.bottom());
            CHECK_FALSE(marker.intersects(ink));
            CHECK(marker.top() >= page->top);
            CHECK(marker.bottom() < page->systems[1].y);
            CHECK(diameter <= gap->width());
            if (zoom == 0.5) {
                CHECK(diameter == 0.0);
            }
        }
    }
}

TEST_CASE("Score view: the mark of a short voice stays while an edit leaves one gap",
          "[app][viewport][gap]") {
    Viewport v(QSizeF(1050.0, 1400.0));
    auto& score = v.document;
    const auto marks = [&v] {
        QList<QQuickItem*> found;
        shown(v.view, "gapMark", found);
        return found;
    };
    const auto settled = [&] {
        return !score.busy() && !v.settling();
    };
    score.setInputValue(4);
    score.typeDigit(5);
    REQUIRE(settle([&] { return settled() && marks().size() == 1; }));
    const QPointer<QQuickItem> mark = marks().front();
    const auto left = [&mark] {
        return mark->property("mark").toMap().value(QStringLiteral("remaining")).toString();
    };
    CHECK(left() == QStringLiteral("3/4"));

    // A beat more: the same item, over the gap of now.
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    score.typeDigit(7);
    REQUIRE(settle(settled));
    REQUIRE(marks().size() == 1);
    CHECK(marks().front() == mark.data());
    REQUIRE(mark);
    CHECK(left() == QStringLiteral("1/2"));

    // A second short measure adds its own; with both filled there is none, and
    // undo brings them back.
    score.caretToMeasure(1);
    score.typeDigit(5);
    REQUIRE(settle([&] { return settled() && marks().size() == 2; }));
    score.caretToMeasure(0);
    score.extendSelection(1);
    score.fillWithRests();
    REQUIRE(settle([&] { return settled() && marks().isEmpty(); }));
    score.undo();
    REQUIRE(settle([&] { return settled() && marks().size() == 2; }));
}

TEST_CASE("Score view: the measure numbers of a page an edit left alone are not read again",
          "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 1400.0), 160);
    auto& score = v.document;
    score.typeDigit(5);
    REQUIRE(settle([&] { return !score.busy() && !v.settling(); }));
    REQUIRE(score.pageCount() >= 2);
    const auto rows = [&v] {
        QList<QQuickItem*> found;
        shown(v.view, "measureNumberRow", found);
        return found;
    };
    const auto firstOf = [](const QQuickItem* row) {
        const QVariantList places = row->property("places").toList();
        return places.isEmpty() ? -1
                                : places.front().toMap().value(QStringLiteral("measure")).toInt();
    };
    const auto rowFrom = [&](int measure) -> QQuickItem* {
        for (QQuickItem* row : rows()) {
            if (firstOf(row) == measure) {
                return row;
            }
        }
        return nullptr;
    };
    REQUIRE(settle([&] { return rowFrom(v.measureOf(0, 0)) && rowFrom(v.measureOf(1, 0)); }));
    QQuickItem* first = rowFrom(v.measureOf(0, 0));
    QQuickItem* second = rowFrom(v.measureOf(1, 0));
    Count ofFirst;
    Count ofSecond;
    QObject::connect(first, SIGNAL(placesChanged()), &ofFirst, SLOT(add()));
    QObject::connect(second, SIGNAL(placesChanged()), &ofSecond, SLOT(add()));

    // Another fret in the place of the first: no measure moves.
    const auto page = score.page(1);
    const QList<int> before = score.pageRevisions();
    score.endTyping();
    score.typeDigit(7);
    REQUIRE(settle([&] { return !score.busy() && !v.settling(); }));
    REQUIRE(score.page(1) == page); // handed back as it was
    CHECK(score.pageRevisions().at(0) != before.at(0));
    CHECK(score.pageRevisions().at(1) == before.at(1));
    CHECK(ofFirst.times() >= 1);
    CHECK(ofSecond.times() == 0);

    // A page that changes tells its numbers of now, and of undo.
    score.insertMeasure(false);
    REQUIRE(settle([&] { return !score.busy() && !v.settling(); }));
    CHECK(firstOf(second) == v.measureOf(1, 0));
    score.undo();
    REQUIRE(settle([&] { return !score.busy() && !v.settling(); }));
    CHECK(firstOf(second) == v.measureOf(1, 0));

    // No page of another document has the number of one of this.
    ScoreDocument other;
    other.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !other.busy() && other.pageCount() > 0; }));
    for (const int revision : other.pageRevisions()) {
        CHECK_FALSE(score.pageRevisions().contains(revision));
    }
}

TEST_CASE("Score view: a touch parks playback at the caret and hides the cursor",
          "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 1400.0));
    v.moveTransport(v.document.duration() / 2.0);
    REQUIRE(v.flag("cursorShown"));
    REQUIRE_FALSE(v.flag("cursorParked"));

    SECTION("playback goes to the caret's beat and its measure is shaded") {
        v.touch();
        CHECK(v.transport->requests() == 1);
        CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("parking"));
        CHECK_FALSE(v.flag("cursorShown"));
        const QRectF expected = v.caretMeasureBox();
        REQUIRE_FALSE(expected.isEmpty());
        CHECK(v.shade() == expected);
    }
    SECTION("a caret that moves takes playback and the shade with it") {
        v.touch();
        const double first = v.cursorSeconds();
        const QRectF firstShade = v.shade();
        v.document.moveCaret(ScoreDocument::CaretMove::NextMeasure);
        v.touch();
        CHECK(v.cursorSeconds() > first);
        CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
        CHECK(v.shade() == v.caretMeasureBox());
        CHECK(v.shade() != firstShade);
        CHECK_FALSE(v.flag("cursorShown"));
        // Down a string is the same beat: playback stays, the cursor stays hidden.
        const double beat = v.cursorSeconds();
        v.document.moveCaret(ScoreDocument::CaretMove::StringDown);
        v.touch();
        CHECK(std::abs(v.cursorSeconds() - beat) < 1e-6);
        CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
        CHECK_FALSE(v.flag("cursorShown"));
    }
    SECTION("parkAtCaret is a touch without waiting for a layout") {
        QMetaObject::invokeMethod(v.view, "parkAtCaret");
        CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("parkPending"));
    }
    SECTION("the caret's cell frames what it marks and never covers it (ADR-0173)") {
        v.touch();
        QList<QQuickItem*> cells;
        shown(v.view, "caretCell", cells);
        REQUIRE(cells.size() == 1);
        const QColor fill = cells.front()->property("color").value<QColor>();
        const auto* border = cells.front()->property("border").value<QObject*>();
        REQUIRE(border != nullptr);
        const double line = border->property("width").toDouble();
        CHECK(fill.alpha() == 0);
        CHECK(line >= 1.0);
        CHECK(line <= 2.0);
    }
    SECTION("playback that plays is left alone") {
        v.view->setProperty("playing", true);
        const double playing = v.cursorSeconds();
        v.touch();
        QMetaObject::invokeMethod(v.view, "parkAtCaret");
        CHECK(v.transport->requests() == 0);
        CHECK(v.cursorSeconds() == playing);
        CHECK_FALSE(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("parkPending"));
        CHECK(v.flag("cursorShown"));
    }
}

TEST_CASE("Score view: playback moved by something else shows the cursor again",
          "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 1400.0));
    v.moveTransport(v.document.duration() / 2.0);
    v.touch();
    REQUIRE(v.flag("cursorParked"));
    REQUIRE_FALSE(v.flag("cursorShown"));
    const double parked = v.cursorSeconds();

    SECTION("by the transport") {
        v.moveTransport(parked + 1.0);
        CHECK_FALSE(v.flag("cursorParked"));
        CHECK(v.flag("cursorShown"));
    }
    SECTION("but not by a device that opens and tells the same place to within a frame") {
        v.moveTransport(parked + 0.0005);
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("cursorShown"));
    }
    SECTION("by playback that starts") {
        v.view->setProperty("playing", true);
        CHECK_FALSE(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("parkPending"));
        CHECK(v.flag("cursorShown"));
    }
}

TEST_CASE("Score view: an edit hides the cursor and leaves playback where it is",
          "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 1400.0));
    const double at = v.document.duration() / 2.0;
    v.moveTransport(at);
    REQUIRE(v.flag("cursorShown"));

    SECTION("from a panel") {
        v.document.typeDigit(5);
        REQUIRE(settle([&] { return !v.document.busy(); }));
        CHECK(v.transport->requests() == 0);
        CHECK(v.cursorSeconds() == at);
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("cursorShown"));
        CHECK(v.shade() == v.caretMeasureBox());
    }
    SECTION("by an undo or a redo") {
        v.document.typeDigit(5);
        REQUIRE(settle([&] { return !v.document.busy(); }));
        v.moveTransport(at + 1.0);
        REQUIRE(v.flag("cursorShown"));
        v.document.undo();
        REQUIRE(settle([&] { return !v.document.busy(); }));
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("cursorShown"));
        v.moveTransport(at + 2.0);
        REQUIRE(v.flag("cursorShown"));
        v.document.redo();
        REQUIRE(settle([&] { return !v.document.busy(); }));
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("cursorShown"));
        CHECK(v.cursorSeconds() == at + 2.0);
        CHECK(v.transport->requests() == 0);
    }
    SECTION("while playing it changes nothing") {
        v.view->setProperty("playing", true);
        v.document.typeDigit(5);
        REQUIRE(settle([&] { return !v.document.busy(); }));
        CHECK_FALSE(v.flag("cursorParked"));
        CHECK(v.flag("cursorShown"));
    }
    SECTION("a touch made while the edit is laid out goes to the caret once it is") {
        v.document.typeDigit(5);
        REQUIRE(v.document.busy());
        v.touch();
        CHECK(v.flag("parkPending"));
        REQUIRE(settle([&] { return !v.document.busy(); }));
        CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
        CHECK(v.flag("cursorParked"));
        CHECK_FALSE(v.flag("cursorShown"));
    }
}

TEST_CASE("Score view: a drag of the mouse chooses notes and never scrolls", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 400.0));
    const auto drag = [&v](double from, double to) {
        const auto send = [&v](QEvent::Type type, double y, Qt::MouseButton button,
                               Qt::MouseButtons buttons) {
            const QPointF at(500.0, y);
            QMouseEvent event(type, at, at, button, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(&v.window, &event);
        };
        send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        for (int step = 1; step <= 20; ++step) {
            send(QEvent::MouseMove, from + (to - from) * step / 20.0, Qt::NoButton, Qt::LeftButton);
        }
        const double scrolled = v.scroll();
        send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        return scrolled;
    };
    v.scrollTo(0.0); // the drag starts on blank paper, clear of the grips
    const double before = v.scroll();
    CHECK(drag(350.0, 100.0) == before);

    // With the layout's grips out no note is moved, and it scrolls as before.
    v.view->setProperty("layoutMarks", true);
    CHECK(drag(350.0, 100.0) > before);
}

TEST_CASE("Score view: a measure's number pressed is where playback starts", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 900.0), 12);
    auto* row = named(v.view, "measureNumberRow");
    REQUIRE(row);
    const QVariantList places = row->property("places").toList();
    REQUIRE(places.size() > 2);
    const QVariantMap third = places.at(2).toMap();
    REQUIRE(third.value(QStringLiteral("measure")).toInt() == 2);
    const QPointF at = row->parentItem()->mapToScene(
        third.value(QStringLiteral("area")).toRectF().center() * row->property("scale").toReal());
    REQUIRE(v.cursorSeconds() <= 0.0);
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, at, at, at, Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&v.window, &event);
    }
    CHECK(v.document.caretMeasure() == 2);
    CHECK(settle([&] { return v.cursorSeconds() > 0.0; }));
    CHECK(std::abs(v.cursorSeconds() - v.caretSeconds()) < 1e-6);
}

TEST_CASE("Score view: the caret's voice is said clear of its staff", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 900.0));
    v.document.setCaretVoice(2);
    REQUIRE(settle([&] { return !v.document.busy() && !v.settling(); }));
    auto* badge = named(v.view, "caretVoiceBadge");
    auto* band = named(v.view, "caretBand");
    REQUIRE(badge);
    REQUIRE(band);
    REQUIRE(badge->isVisible());
    // The numbers of the strings next to the caret's are on the band.
    CHECK((badge->y() + badge->height() <= band->y() || badge->y() >= band->y() + band->height()));
}

TEST_CASE("Score view: the barline taken hold of goes with its measure", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 900.0), 12);
    const QRectF area = v.document.measureBox(0, 0);
    REQUIRE_FALSE(area.isEmpty());
    auto* bar = named(v.view, "scoreBarline");
    REQUIRE(bar);
    REQUIRE(QMetaObject::invokeMethod(bar, "locate", Q_ARG(double, area.right()),
                                      Q_ARG(double, area.center().y())));
    REQUIRE(bar->property("measure").toInt() == 0);
    REQUIRE(bar->property("box").toRectF() == area);
    v.document.previewSpacingAt(0, 180);
    REQUIRE(settle([&] {
        return !v.document.busy() && v.document.measureBox(0, 0).right() > area.right() + 1.0;
    }));
    CHECK(bar->property("box").toRectF() == v.document.measureBox(0, 0));
    v.document.cancelPreview();
    REQUIRE(settle([&] { return !v.document.busy() && v.document.measureBox(0, 0) == area; }));
    CHECK(bar->property("box").toRectF() == area);
}

TEST_CASE("Score view: horizontal reading moves pages without editing paper", "[app][viewport]") {
    Viewport v(QSizeF(760.0, 480.0), 300);
    REQUIRE(v.document.pageCount() >= 3);
    const auto paper = v.document.layoutSettings();
    const auto first = v.document.page(0);
    const auto undo = v.document.undoName();
    const int last = v.document.pageCount() - 1;
    v.document.caretToMeasure(v.measureOf(last, 0));
    REQUIRE(v.document.caretPage() == last);
    REQUIRE(v.view->setProperty("horizontal", true));
    const auto x = [&] {
        return v.pages->property("contentX").toDouble();
    };
    REQUIRE(settle([&] { return x() > v.view->width() && !v.settling(); }));
    const auto checkCaret = [&] {
        QPointF point;
        REQUIRE(QMetaObject::invokeMethod(v.view, "caretPoint", Q_RETURN_ARG(QPointF, point)));
        CHECK(QRectF(QPointF(), v.view->size()).contains(point));
    };
    checkCaret();
    REQUIRE(QMetaObject::invokeMethod(v.view, "fitWidth"));
    REQUIRE(settle([&] { return !v.settling(); }));
    checkCaret();
    REQUIRE(QMetaObject::invokeMethod(v.view, "zoomIn"));
    REQUIRE(settle([&] { return !v.settling(); }));
    checkCaret();
    REQUIRE(QMetaObject::invokeMethod(v.view, "turnPage", Q_ARG(int, -10000)));
    REQUIRE(settle([&] { return !v.settling(); }));
    CHECK(x() < v.view->width());
    v.view->setProperty("followCursor", true);
    v.view->setProperty("playing", true);
    REQUIRE(v.playTo(v.startOf(last, 0)));
    CHECK(v.inView());
    CHECK(v.cursor().left() >= 0);
    CHECK(v.cursor().right() <= v.view->width());
    REQUIRE(v.playTo(0.0));
    CHECK(x() < v.view->width());
    v.view->setProperty("playing", false);
    v.view->setProperty("horizontal", false);
    REQUIRE(settle([&] { return !v.settling() && v.scroll() > v.view->height(); }));
    checkCaret();
    CHECK(v.document.layoutSettings() == paper);
    CHECK(v.document.page(0) == first);
    CHECK(v.document.undoName() == undo);

    v.document.setContinuous(true);
    REQUIRE(settle([&] { return !v.document.busy() && v.document.showsStrips(); }));
    REQUIRE(v.document.pageCount() > 1);
    v.view->setProperty("horizontal", true);
    REQUIRE(settle([&] { return x() > v.view->width() && !v.settling(); }));
    checkCaret();
    CHECK(v.document.layoutSettings() == paper);
    CHECK(v.document.undoName() == undo);
}

TEST_CASE("Score view: it follows the cursor, unless it is held", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 480.0), 300);
    REQUIRE(v.document.pageCount() >= 3);
    REQUIRE(v.measureOf(1, 2) >= 0);
    v.view->setProperty("followCursor", true);
    v.view->setProperty("playing", true);
    v.moveTransport(0.0);
    REQUIRE(settle([&] { return !v.settling(); }));
    REQUIRE(v.inView());
    const double far = v.startOf(1, 1);

    SECTION("playback going far away brings its system into view, shaded") {
        REQUIRE(v.playTo(far));
        CHECK(v.inView());
        // Every tick it goes on moves the cursor a little: it stays in view.
        for (int tick = 1; tick <= 40; ++tick) {
            v.moveTransport(far + tick * 0.01);
            QCoreApplication::processEvents();
        }
        REQUIRE(settle([&] { return !v.settling(); }));
        CHECK(v.inView());
        const double position = v.cursorSeconds();
        const int playing = v.document.measureAt(position);
        const int page = v.document.cursorAt(position).value(QStringLiteral("page")).toInt();
        const QRectF expected = v.document.measureBox(page, playing);
        REQUIRE_FALSE(expected.isEmpty());
        CHECK(v.shade() == expected);
    }
    SECTION("with following off the view stays where it is, and goes to the cursor once on") {
        v.view->setProperty("followCursor", false);
        const double scrolled = v.scroll();
        REQUIRE(v.playTo(v.startOf(v.document.pageCount() - 1, 0)));
        CHECK(std::abs(v.scroll() - scrolled) < 0.5);
        CHECK_FALSE(v.inView());
        v.view->setProperty("followCursor", true);
        REQUIRE(settle([&] { return !v.settling(); }));
        CHECK(v.inView());
    }
    SECTION("a scroll by hand holds it in the cursor's system and for the pause") {
        REQUIRE(v.playTo(far));
        REQUIRE(v.inView());
        v.scrolledByHand();
        v.scrollTo(v.pages->property("originY").toDouble() -
                   v.pages->property("topMargin").toDouble());
        REQUIRE_FALSE(v.inView());
        const double held = v.scroll();
        CHECK(v.flag("heldByHand"));

        // The same system: the view stays, in the pause and after it.
        REQUIRE(v.playTo(far + 0.05));
        CHECK(v.scroll() == held);
        // Another system within the pause: the view still stays.
        REQUIRE(v.playTo(v.startOf(1, 2)));
        CHECK(v.scroll() == held);
        // The pause is over (the time of the scroll put back by it), and
        // playback is in that system still: the view stays.
        v.view->setProperty("scrolledByHandAt", 0);
        REQUIRE(v.playTo(v.startOf(1, 2) + 0.05));
        CHECK(v.scroll() == held);
        // Into another system: the view comes back to it.
        REQUIRE(v.playTo(v.startOf(1, 1)));
        CHECK(v.inView());
        CHECK_FALSE(v.flag("heldByHand"));
    }
    SECTION("playback that starts goes to the cursor whatever was scrolled by hand") {
        REQUIRE(v.playTo(far));
        v.view->setProperty("playing", false);
        v.scrolledByHand();
        v.scrollTo(v.pages->property("originY").toDouble() -
                   v.pages->property("topMargin").toDouble());
        REQUIRE_FALSE(v.inView());
        v.view->setProperty("playing", true);
        REQUIRE(settle([&] { return !v.settling(); }));
        CHECK(v.inView());
        CHECK_FALSE(v.flag("heldByHand"));
    }
}

TEST_CASE("Score view: a song left at its top comes back to it in a lower view",
          "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 900.0), 100);
    ScoreDocument other;
    other.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !other.busy() && other.pageCount() > 0; }));
    const auto top = [&v] {
        return v.pages->property("originY").toDouble() - v.pages->property("topMargin").toDouble();
    };
    const auto show = [&v](ScoreDocument& song) {
        v.view->setProperty("document", QVariant::fromValue(&song));
        QCoreApplication::processEvents(); // the place is put back once the events turn
        return settle([&] { return !v.settling(); });
    };
    v.scrollTo(top());
    REQUIRE(settle([&] { return !v.settling(); }));
    REQUIRE(show(other));
    v.view->setHeight(500.0);
    REQUIRE(show(v.document));
    CHECK(std::abs(v.scroll() - top()) <= 1.0);

    // One left further down keeps its middle (ADR-0160).
    v.scrollTo(top() + 700.0);
    const double middle = v.view->property("centre").toDouble();
    REQUIRE(show(other));
    v.view->setHeight(800.0);
    REQUIRE(show(v.document));
    CHECK(std::abs(v.view->property("centre").toDouble() - middle) < 0.02);
}

TEST_CASE("Score view: the place playback had in one song moves no other", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 300.0), 100);
    ScoreDocument other;
    other.newSong(QStringLiteral("electric-guitar"));
    other.setMeasureCount(100);
    REQUIRE(settle([&] { return !other.busy() && other.pageCount() > 1; }));
    v.view->setProperty("followCursor", true);
    v.view->setProperty("playing", true);
    const double far = v.startOf(1, 1);
    REQUIRE(v.playTo(far));
    v.view->setProperty("playing", false);
    const double middle = v.view->property("centre").toDouble();

    // The view has the new song before the transport leaves the one before.
    const auto show = [&v](ScoreDocument& song, double seconds) {
        v.view->setProperty("document", QVariant::fromValue(&song));
        v.moveTransport(seconds);
        QCoreApplication::processEvents(); // the place is put back once the events turn
        return settle([&] { return !v.settling(); });
    };
    REQUIRE(show(other, -1.0));
    const auto top =
        v.pages->property("originY").toDouble() - v.pages->property("topMargin").toDouble();
    CHECK(std::abs(v.scroll() - top) <= 1.0);

    // Where playback starts from in the first one is not where it was left.
    REQUIRE(show(v.document, 0.01));
    CHECK(std::abs(v.view->property("centre").toDouble() - middle) < 0.02);
    // Playing it goes to the cursor.
    v.view->setProperty("playing", true);
    REQUIRE(settle([&] { return !v.settling(); }));
    CHECK(v.inView());
}

TEST_CASE("Score view: a page turn from the very top shows the next page", "[app][viewport]") {
    Viewport v(QSizeF(1050.0, 700.0), 300);
    REQUIRE(v.document.pageCount() > 1);
    v.scrollTo(v.pages->property("originY").toDouble() - v.pages->property("topMargin").toDouble());
    REQUIRE(settle([&] { return !v.settling(); }));
    REQUIRE(v.view->property("currentPage").toInt() == 1);
    REQUIRE(QMetaObject::invokeMethod(v.view, "turnPage", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return !v.settling(); }));
    CHECK(v.view->property("currentPage").toInt() == 2);
}

#include "test_score_view_viewport.moc"
