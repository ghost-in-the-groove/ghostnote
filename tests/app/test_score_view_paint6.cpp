// SPDX-License-Identifier: AGPL-3.0-or-later
#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

struct SheetSlot {
    int index = -1;
    QQuickItem* sheet = nullptr;
    QQuickItem* loader = nullptr;
};

std::vector<SheetSlot> collectSheetSlots(QQuickItem* list) {
    std::vector<SheetSlot> result;
    if (list == nullptr) {
        return result;
    }
    auto* contentItem = qvariant_cast<QQuickItem*>(list->property("contentItem"));
    if (contentItem == nullptr) {
        return result;
    }
    for (QQuickItem* child : contentItem->childItems()) {
        const QVariant idx = child->property("index");
        if (!idx.isValid() || child->childItems().isEmpty()) {
            continue;
        }
        QQuickItem* loader = child->childItems().front();
        if (loader != nullptr && loader->property("active").isValid()) {
            result.push_back(SheetSlot{.index = idx.toInt(), .sheet = child, .loader = loader});
        }
    }
    std::ranges::sort(result, {}, &SheetSlot::index);
    return result;
}

std::vector<int> expectedActivePages(const ScoreDocument& document, QQuickItem* scoreView,
                                     QQuickItem* list) {
    const QList<qreal> tops = document.pageTops();
    const int count = static_cast<int>(tops.size()) - 1;
    std::vector<int> active;
    if (count <= 0) {
        return active;
    }
    const double unit = scoreView->property("unit").toDouble();
    const double shownZoom = scoreView->property("shownZoom").toDouble();
    const double gap = document.showsStrips() ? 0.0 : 24.0;
    const double contentY = list->property("contentY").toDouble();
    const double viewportHeight = list->property("viewportHeight").toDouble();
    const double buffer = list->property("buffer").toDouble();
    const double minY = contentY - buffer;
    const double maxY = contentY + viewportHeight + buffer;
    const double scale = unit * shownZoom;
    for (int i = 0; i < count; ++i) {
        const double y = tops[i] * scale + static_cast<double>(i) * gap;
        const double extent = (tops[i + 1] - tops[i]) * scale;
        if (y + extent >= minY && y <= maxY) {
            active.push_back(i);
        }
    }
    return active;
}

std::vector<int> actualActivePages(const std::vector<SheetSlot>& sheetSlots) {
    std::vector<int> active;
    for (const SheetSlot& slot : sheetSlots) {
        if (slot.loader->property("active").toBool()) {
            active.push_back(slot.index);
        }
    }
    return active;
}

struct ScoreViewHarness {
    ScoreDocument document;
    CaretEditor editor;
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QObject> hostObj;
    QQuickItem* scoreView = nullptr;
    QQuickItem* list = nullptr;

    explicit ScoreViewHarness(int measureCount, int tracks = 2) {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& listErrs) {
                for (const QQmlError& error : listErrs) {
                    const QString msg = error.toString();
                    if (!msg.contains(QStringLiteral("does not support customization"))) {
                        warnings.append(msg);
                    }
                }
            });

        editor.setDocument(&document);
        if (measureCount > 0) {
            document.newSong(QStringLiteral("electric-guitar"));
            REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
            for (int t = 1; t < tracks; ++t) {
                document.addTrack(QStringLiteral("electric-bass"));
                REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
            }
            document.setTrack(ScoreDocument::kAllTracks);
            document.setView(ScoreDocument::View::Both);
            document.setMeasureCount(measureCount);
            REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }, 60000));
        }

        window.resize(1100, 900);
        window.show();
        QCoreApplication::processEvents();

        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Ghostnote.App

            Item {
                id: host
                required property ScoreDocument document
                required property CaretEditor editor

                width: 1100
                height: 900

                ScoreView {
                    id: scoreView
                    objectName: "scoreView"
                    anchors.fill: parent
                    document: host.document
                    editor: host.editor
                    fit: ""
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());

        hostObj.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&document)},
             {QStringLiteral("editor"), QVariant::fromValue(&editor)}}));
        auto* host = qobject_cast<QQuickItem*>(hostObj.get());
        REQUIRE(host != nullptr);
        host->setParentItem(window.contentItem());
        scoreView = findItem(host, QStringLiteral("scoreView"));
        REQUIRE(scoreView != nullptr);
        list = findItem(scoreView, QStringLiteral("pages"));
        REQUIRE(list != nullptr);

        REQUIRE(settle([&] {
            return !scoreView->property("settling").toBool() &&
                   list->property("viewportHeight").toDouble() > 0.0;
        }));
    }

    ~ScoreViewHarness() {
        hostObj.reset();
        QCoreApplication::processEvents();
    }
};

void checkLoadedRangeAndGeometry(const ScoreViewHarness& fx,
                                 const std::vector<SheetSlot>& sheetSlots) {
    const std::vector<int> expected = expectedActivePages(fx.document, fx.scoreView, fx.list);
    const std::vector<int> actual = actualActivePages(sheetSlots);
    CHECK(actual == expected);

    const int first = fx.list->property("firstLoadedPage").toInt();
    const int last = fx.list->property("lastLoadedPage").toInt();
    if (expected.empty()) {
        CHECK(first > last);
    } else {
        CHECK(first == expected.front());
        CHECK(last == expected.back());
    }

    const QList<qreal> tops = fx.document.pageTops();
    const double scale =
        fx.scoreView->property("unit").toDouble() * fx.scoreView->property("shownZoom").toDouble();
    const double gap = fx.document.showsStrips() ? 0.0 : 24.0;
    const double contentWidth = fx.list->property("contentWidth").toDouble();
    for (const int idx : actual) {
        const SheetSlot& slot = sheetSlots[static_cast<std::size_t>(idx)];
        const double expectedY = tops[idx] * scale + static_cast<double>(idx) * gap;
        const double expectedH = (tops[idx + 1] - tops[idx]) * scale;
        CHECK(slot.sheet->y() == Approx(expectedY).margin(0.01));
        CHECK(slot.sheet->height() == Approx(expectedH).margin(0.01));
        CHECK(slot.sheet->width() == Approx(contentWidth).margin(0.01));
    }
}

} // namespace

TEST_CASE("paint6: ScoreView loaded range matches viewport buffer across scroll, zoom, continuous "
          "view and edge states",
          "[app]") {
    SECTION("empty document has an empty loaded range") {
        ScoreViewHarness fx(0, 1);
        CHECK(fx.document.pageCount() == 0);
        CHECK(fx.list->property("firstLoadedPage").toInt() >
              fx.list->property("lastLoadedPage").toInt());
        CHECK(collectSheetSlots(fx.list).empty());
        CHECK(fx.warnings.isEmpty());
    }

    ScoreViewHarness fx(240, 4);
    const int pageCount = fx.document.pageCount();
    REQUIRE(pageCount >= 8);
    const auto sheetSlots = collectSheetSlots(fx.list);
    REQUIRE(static_cast<int>(sheetSlots.size()) == pageCount);

    SECTION("start, middle, end vertical scroll and horizontal zoom scroll") {
        const double span = fx.list->property("span").toDouble();
        for (const double frac : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            fx.list->setProperty("contentY", span * frac);
            checkLoadedRangeAndGeometry(fx, sheetSlots);
        }

        // Scroll horizontally while zoomed in: loaded page range stays exact.
        QMetaObject::invokeMethod(fx.scoreView, "putZoom", Q_ARG(double, 2.2));
        const double maxX = std::max(0.0, fx.list->property("contentWidth").toDouble() -
                                              fx.list->property("width").toDouble());
        REQUIRE(maxX > 10.0);
        for (const double frac : {0.0, 0.5, 1.0}) {
            fx.list->setProperty("contentX", maxX * frac);
            checkLoadedRangeAndGeometry(fx, sheetSlots);
        }
    }

    SECTION("zoom sweep covering pageHeight <= viewportHeight and pageHeight > viewportHeight") {
        const double span = fx.list->property("span").toDouble();
        fx.list->setProperty("contentY", span * 0.45);
        for (const double z : {0.35, 0.65, 1.0, 1.5, 2.4, 3.5}) {
            QMetaObject::invokeMethod(fx.scoreView, "putZoom", Q_ARG(double, z));
            checkLoadedRangeAndGeometry(fx, sheetSlots);
        }
    }

    SECTION("within-range scroll preserves loaded set without churning boundaries") {
        const double span = fx.list->property("span").toDouble();
        const double midY = span * 0.5;
        fx.list->setProperty("contentY", midY);
        const int firstBefore = fx.list->property("firstLoadedPage").toInt();
        const int lastBefore = fx.list->property("lastLoadedPage").toInt();
        const std::vector<int> initial = actualActivePages(sheetSlots);

        for (int step = 1; step <= 10; ++step) {
            fx.list->setProperty("contentY", midY + static_cast<double>(step) * 2.0);
            CHECK(fx.list->property("firstLoadedPage").toInt() == firstBefore);
            CHECK(fx.list->property("lastLoadedPage").toInt() == lastBefore);
            CHECK(actualActivePages(sheetSlots) == initial);
        }
    }

    SECTION("continuous view keeps exact loaded strips with zero gap") {
        fx.document.setContinuous(true);
        REQUIRE(settle([&] { return !fx.document.busy() && fx.document.showsStrips(); }));
        const auto stripSlots = collectSheetSlots(fx.list);
        REQUIRE(static_cast<int>(stripSlots.size()) == fx.document.pageCount());
        const double span = fx.list->property("span").toDouble();
        for (const double frac : {0.0, 0.5, 1.0}) {
            fx.list->setProperty("contentY", span * frac);
            checkLoadedRangeAndGeometry(fx, stripSlots);
        }
    }

    SECTION("transient invalid viewport height and pendingHold keep expected pages active") {
        fx.list->setProperty("contentY", 0.0);
        const std::vector<int> before = actualActivePages(sheetSlots);
        fx.scoreView->setHeight(-80.0);
        CHECK(actualActivePages(sheetSlots) == before);
        fx.scoreView->setHeight(200.0);
        checkLoadedRangeAndGeometry(fx, sheetSlots);

        // pendingHold targeting the last page loads it even when scrolled to the top.
        fx.list->setProperty("contentY", 0.0);
        const int targetPage = pageCount - 1;
        QVariantMap hold;
        hold.insert(QStringLiteral("page"), targetPage);
        hold.insert(QStringLiteral("y"), 0.0);
        hold.insert(QStringLiteral("staffY"), 10.0);
        fx.scoreView->setProperty("pendingHold", hold);
        CHECK(sheetSlots[static_cast<std::size_t>(targetPage)].loader->property("active").toBool());
        CHECK(sheetSlots[static_cast<std::size_t>(targetPage)].sheet->height() > 0.0);
        fx.scoreView->setProperty("pendingHold", QVariant());
        checkLoadedRangeAndGeometry(fx, sheetSlots);
    }

    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("paint6: ScoreView delegate loading matches viewport buffer and measures scroll/zoom",
          "[app]") {
    for (const int measures : {2500, 10000}) {
        ScoreViewHarness fx(measures, 10);
        const int pageCount = fx.document.pageCount();
        REQUIRE(pageCount >= 120);
        const auto sheetSlots = collectSheetSlots(fx.list);
        REQUIRE(static_cast<int>(sheetSlots.size()) == pageCount);

        CHECK(actualActivePages(sheetSlots) ==
              expectedActivePages(fx.document, fx.scoreView, fx.list));

        const double span = fx.list->property("span").toDouble();
        const double midY = std::max(0.0, span * 0.5);
        fx.list->setProperty("contentY", midY);
        QCoreApplication::processEvents();
        CHECK(actualActivePages(sheetSlots) ==
              expectedActivePages(fx.document, fx.scoreView, fx.list));

        constexpr int kScrollSteps = 200;
        QElapsedTimer smallScrollClock;
        smallScrollClock.start();
        for (int i = 0; i < kScrollSteps; ++i) {
            fx.list->setProperty("contentY", midY + static_cast<double>(i % 40) * 2.0);
        }
        const qint64 smallScrollNs = smallScrollClock.nsecsElapsed();
        CHECK(actualActivePages(sheetSlots) ==
              expectedActivePages(fx.document, fx.scoreView, fx.list));

        QElapsedTimer sweepScrollClock;
        sweepScrollClock.start();
        for (int i = 0; i < kScrollSteps; ++i) {
            const double y = span * static_cast<double>(i) / static_cast<double>(kScrollSteps);
            fx.list->setProperty("contentY", y);
        }
        const qint64 sweepScrollNs = sweepScrollClock.nsecsElapsed();
        CHECK(actualActivePages(sheetSlots) ==
              expectedActivePages(fx.document, fx.scoreView, fx.list));

        fx.list->setProperty("contentY", midY);
        constexpr int kZoomSteps = 60;
        QElapsedTimer zoomClock;
        zoomClock.start();
        for (int i = 0; i < kZoomSteps; ++i) {
            const double z = 0.5 + 1.5 * static_cast<double>(i % 30) / 29.0;
            QMetaObject::invokeMethod(fx.scoreView, "putZoom", Q_ARG(double, z));
        }
        const qint64 zoomNs = zoomClock.nsecsElapsed();
        CHECK(actualActivePages(sheetSlots) ==
              expectedActivePages(fx.document, fx.scoreView, fx.list));

        const int activeCount = static_cast<int>(actualActivePages(sheetSlots).size());
        CHECK(activeCount <= 4);

        std::printf("\n[PAINT-6] measures=%d pages=%d activeCount=%d "
                    "smallScroll=%.2f us/step sweepScroll=%.2f us/step zoom=%.2f us/step\n",
                    measures, pageCount, activeCount,
                    static_cast<double>(smallScrollNs) / (1e3 * kScrollSteps),
                    static_cast<double>(sweepScrollNs) / (1e3 * kScrollSteps),
                    static_cast<double>(zoomNs) / (1e3 * kZoomSteps));
        CHECK(fx.warnings.isEmpty());
    }
}
