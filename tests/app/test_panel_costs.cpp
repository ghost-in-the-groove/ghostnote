// SPDX-License-Identifier: AGPL-3.0-or-later
// What dragging a side panel's edge and going from one lower tab to another
// may not do again: paint and lay out what is out of sight or unchanged, and
// make a pane that was made already.
#include "dynamics_lane_item.hpp"
#include "effect_chain_editor.hpp"
#include "lower_panel.hpp"
#include "meter_hub.hpp"
#include "notes_lane_item.hpp"
#include "painted_item.hpp"
#include "panel_sample.hpp"
#include "roll_guide_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <tuple>
#include <vector>

using ghostnote::app::DynamicsLaneView;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::LowerLanes;
using ghostnote::app::MeterHub;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PaintedItem;
using ghostnote::app::PanelSampleItem;
using ghostnote::app::RollGuideView;
using ghostnote::app::ScoreDocument;
using ghostnote::app::SymbolPanel;
using ghostnote::app::TimeAxis;
using ghostnote::app::testing::SongToEdit;

namespace {

bool settle(const std::function<bool()>& done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

class CountedItem : public PaintedItem {
public:
    using PaintedItem::PaintedItem;
    void paint(QPainter* /*painter*/) override { ++paints; }
    int paints = 0;
};

/// Every item shown under `item` that `wanted` takes, in their order.
void collect(QQuickItem* item, const std::function<bool(QQuickItem*)>& wanted,
             std::vector<QQuickItem*>& found) {
    if (wanted(item)) {
        found.push_back(item);
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        collect(child, wanted, found);
    }
}

std::vector<QQuickItem*> under(QQuickItem* item, const std::function<bool(QQuickItem*)>& wanted) {
    std::vector<QQuickItem*> found;
    collect(item, wanted, found);
    return found;
}

} // namespace

TEST_CASE("panel costs: an item out of sight is painted once it shows, not before",
          "[app][performance]") {
    QQuickWindow window;
    window.resize(400, 300);
    window.show();
    CountedItem item;
    item.setParentItem(window.contentItem());
    item.setSize({100, 20});
    REQUIRE_FALSE(window.grabWindow().isNull());
    REQUIRE(item.paints == 1);

    item.setVisible(false);
    for (int width = 101; width < 111; ++width) {
        item.setWidth(width);
        item.update();
        REQUIRE_FALSE(window.grabWindow().isNull());
    }
    CHECK(item.paints == 1);
    item.setVisible(true);
    REQUIRE_FALSE(window.grabWindow().isNull());
    CHECK(item.paints == 2);

    // Hidden and shown again unchanged, it keeps what it painted.
    item.setVisible(false);
    REQUIRE_FALSE(window.grabWindow().isNull());
    item.setVisible(true);
    REQUIRE_FALSE(window.grabWindow().isNull());
    CHECK(item.paints == 2);
}

TEST_CASE("panel costs: only the groups of symbols in sight follow the panel's edge",
          "[app][symbols][performance]") {
    SongToEdit song("new");
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(600, 700);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "EffectsPalette");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("editor"), QVariant::fromValue(&song.editor)},
         {QStringLiteral("width"), 332},
         {QStringLiteral("height"), 700}}));
    auto* palette = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(palette != nullptr);
    window.show();

    std::vector<QQuickItem*> sections;
    const auto laid = [](const QQuickItem* section) {
        return section->property("laidWidth").toReal() == section->width();
    };
    const auto allLaid = [&] {
        sections = under(
            palette, [](const QQuickItem* item) { return item->property("laidWidth").isValid(); });
        return sections.size() > 4 && std::ranges::all_of(sections, [&](const QQuickItem* section) {
                   return laid(section) &&
                          section->property("drawnFor").toReal() == section->width();
               });
    };
    const auto pictures = [&](QQuickItem* section) {
        return under(section, [](QQuickItem* item) {
            return qobject_cast<PanelSampleItem*>(item) != nullptr && item->isVisible();
        });
    };
    // Once they are placed, some are in sight and some made out of it.
    const auto anyMade = [&](bool inSight) {
        return std::ranges::any_of(sections, [&](QQuickItem* section) {
            return section->property("inSight").toBool() == inSight && !pictures(section).empty();
        });
    };
    REQUIRE(settle([&] { return allLaid() && anyMade(true) && anyMade(false); }));

    // Wider, with as many cards on a line.
    palette->setWidth(340);
    int followed = 0;
    int waiting = 0;
    int scaled = 0;
    for (QQuickItem* section : sections) {
        if (!section->property("made").toBool()) {
            continue;
        }
        if (!laid(section)) {
            ++waiting;
            continue;
        }
        ++followed;
        // Not painted again: a picture keeps its size and is scaled.
        for (const QQuickItem* picture : pictures(section)) {
            const double wide = picture->parentItem()->width();
            CHECK(picture->width() < wide);
            CHECK(std::abs(picture->width() * picture->scale() - wide) < 0.01);
            ++scaled;
        }
    }
    CHECK(followed > 0);
    CHECK(waiting > 0);
    CHECK(scaled > 0);
    // The rest once the edge rests.
    CHECK(settle(allLaid));
    for (QQuickItem* section : sections) {
        for (const QQuickItem* picture : pictures(section)) {
            CHECK(picture->scale() == 1.0);
        }
    }
}

TEST_CASE("panel costs: going back to Tracks or Effects finds the pane as it was left",
          "[app][lower-panel][performance]") {
    SongToEdit song("band.gp");
    SongToEdit other("new");
    LowerLanes lanes;
    lanes.syncWithDocument(&song.score);
    MeterHub meters;
    EffectChainEditor chain;
    chain.setDocument(&song.score);

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1000, 400);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("activeTab"), QStringLiteral("piano-roll")},
         {QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("effects"), QVariant::fromValue(&chain)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 1000},
         {QStringLiteral("height"), 400}}));
    REQUIRE(made != nullptr);
    window.show();
    QCoreApplication::processEvents();

    const auto pane = [&](const char* loader) {
        return made->findChild<QObject*>(QString::fromLatin1(loader))
            ->property("item")
            .value<QObject*>();
    };
    const auto show = [&](const char* tab) {
        made->setProperty("activeTab", QString::fromLatin1(tab));
        QCoreApplication::processEvents();
    };
    // Nothing is made before it is asked for.
    CHECK(pane("tracksPaneLoader") == nullptr);
    CHECK(pane("effectsPaneLoader") == nullptr);

    show("effects");
    // What the piano roll paints as wide as the panel waits while it is hidden.
    const std::vector<QQuickItem*> eager =
        under(qobject_cast<QQuickItem*>(made.get()), [](QQuickItem* item) {
            return qobject_cast<QQuickPaintedItem*>(item) != nullptr &&
                   qobject_cast<PaintedItem*>(item) == nullptr && !item->isVisible() &&
                   item->width() > 500 && item->height() > 0;
        });
    for (const QQuickItem* item : eager) {
        FAIL_CHECK(item->metaObject()->className());
    }
    const QObject* effects = pane("effectsPaneLoader");
    REQUIRE(effects != nullptr);
    const auto sendsShown = [&] {
        return under(qobject_cast<QQuickItem*>(pane("effectsPaneLoader")), [](QQuickItem* item) {
            return item->objectName().startsWith(QStringLiteral("consoleSend0_"));
        });
    };
    const std::vector<QQuickItem*> sends = sendsShown();
    REQUIRE_FALSE(sends.empty());
    show("tracks");
    const QObject* tracks = pane("tracksPaneLoader");
    REQUIRE(tracks != nullptr);
    CHECK_FALSE(pane("effectsPaneLoader")->property("visible").toBool());
    // Out of sight it asks for no levels.
    show("piano-roll");
    CHECK(meters.asked() == 0);
    show("effects");
    CHECK(pane("effectsPaneLoader") == effects);
    CHECK(sendsShown() == sends);
    show("tracks");
    CHECK(pane("tracksPaneLoader") == tracks);
    // Out of sight the console reads nothing, and as it shows, what changed.
    const auto volume = [&] {
        const std::vector<QQuickItem*> strips =
            under(qobject_cast<QQuickItem*>(pane("effectsPaneLoader")), [](QQuickItem* item) {
                return item->objectName() == QStringLiteral("consoleChannel0");
            });
        REQUIRE(strips.size() == 1);
        return strips.front()->property("mix").toMap()[QStringLiteral("volume")].toDouble();
    };
    const double before = volume();
    song.score.setTrackMix(0, 0.125, 0.0, false, false);
    QCoreApplication::processEvents();
    CHECK(volume() == before);
    show("effects");
    CHECK(volume() == 0.125);
    show("tracks");

    // Another song finds both, though the panel hides while it is read.
    const auto become = [&](ScoreDocument& score) {
        REQUIRE(QMetaObject::invokeMethod(made.get(), "letHiddenGo"));
        made->setProperty("document", QVariant::fromValue(&score));
        QCoreApplication::processEvents();
    };
    become(other.score);
    made->setProperty("visible", false);
    QCoreApplication::processEvents();
    made->setProperty("visible", true);
    CHECK(pane("tracksPaneLoader") == tracks);
    CHECK(pane("effectsPaneLoader") == effects);

    // Made ahead, it is not shown, and shown it is whole at once.
    auto* loader = made->findChild<QObject*>(QStringLiteral("effectsPaneLoader"));
    loader->setProperty("active", false);
    QCoreApplication::processEvents();
    REQUIRE(pane("effectsPaneLoader") == nullptr);
    REQUIRE(QMetaObject::invokeMethod(
        made.get(), "makePane", Q_ARG(QString, QStringLiteral("effects")), Q_ARG(bool, true)));
    CHECK(loader->property("active").toBool());
    CHECK_FALSE(loader->property("visible").toBool());
    made->setProperty("activeTab", QStringLiteral("effects"));
    CHECK(pane("effectsPaneLoader") != nullptr);
    CHECK(loader->property("visible").toBool());

    // Closed, it lets the rows of the tracks go for another song.
    effects = pane("effectsPaneLoader");
    show("tracks");
    made->setProperty("visible", false);
    become(song.score);
    CHECK(pane("tracksPaneLoader") == nullptr);
    CHECK(pane("effectsPaneLoader") == effects);
    made->setProperty("visible", true);
    CHECK(pane("tracksPaneLoader") != nullptr);

    // Docked elsewhere, the console is made there, and this one goes: each
    // would write how it shows the song over the other.
    made->setProperty("tabs", QStringList{QStringLiteral("tracks"), QStringLiteral("piano-roll")});
    CHECK(pane("effectsPaneLoader") == nullptr);
    CHECK(pane("tracksPaneLoader") != nullptr);
}

TEST_CASE("panel costs: the piano roll is painted once while an edge moves, and once it rests",
          "[app][lower-panel][performance]") {
    SongToEdit song("band.gp");
    LowerLanes lanes;
    lanes.syncWithDocument(&song.score);

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1200, 500);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("activeTab"), QStringLiteral("piano-roll")},
         {QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("width"), 1000},
         {QStringLiteral("height"), 500}}));
    REQUIRE(made != nullptr);
    window.show();

    const auto number = [&](const char* name) {
        return made->property(name).toDouble();
    };
    const QObject* moves = made->findChild<QObject*>(QStringLiteral("edgeMoves"));
    REQUIRE(moves != nullptr);
    const auto rests = [&] {
        return settle([&] { return !moves->property("running").toBool(); });
    };
    const auto paints = [&] {
        REQUIRE_FALSE(window.grabWindow().isNull());
        return std::vector{NotesLaneView::paints(), DynamicsLaneView::paints(),
                           RollGuideView::paints()};
    };
    REQUIRE(rests());
    paints();

    // One new width is drawn as it comes.
    made->setProperty("width", 990);
    CHECK(number("timeWidth") == number("timeRoom"));
    const std::vector<int> before = paints();
    // With no events between them, the steps of a drag never rest.
    for (int step = 1; step <= 60; ++step) {
        made->setProperty("width", step <= 30 ? 990 - 4 * step : 750 + 4 * step);
        paints();
        CHECK(number("timeWidth") >= number("timeRoom"));
    }
    // Once wider than its room, and again where the header or the strip takes
    // another row and the notes change height.
    const std::vector<int> moved = paints();
    for (std::size_t i = 0; i < before.size(); ++i) {
        INFO(i);
        CHECK(moved[i] > before[i]);
        CHECK(moved[i] <= before[i] + 4);
    }
    // What is drawn past its room is cut off there, not over the scales.
    const auto shown = [&](const char* name) {
        return under(qobject_cast<QQuickItem*>(made.get()), [&](QQuickItem* item) {
            return item->objectName() == QLatin1StringView(name) && item->isVisible();
        });
    };
    CHECK(shown("timeCut").size() >= 3);

    REQUIRE(rests());
    CHECK(number("timeWidth") == number("timeRoom"));
    CHECK(shown("timeCut").empty());
    const std::vector<QQuickItem*> notes = shown("notesLane");
    REQUIRE(notes.size() == 1);
    CHECK(notes.front()->width() == number("timeRoom"));
    const std::vector<int> rested = paints();
    for (std::size_t i = 0; i < moved.size(); ++i) {
        INFO(i);
        CHECK(rested[i] > moved[i]);
    }

    // The rows shown, the notes counted out of sight and the song in little's
    // window are those of the room, whatever is drawn past it.
    auto* const lane = qobject_cast<NotesLaneView*>(notes.front());
    auto* const axis = made->findChild<TimeAxis*>(QStringLiteral("lowerAxis"));
    REQUIRE(lane != nullptr);
    REQUIRE(axis != nullptr);
    const auto seen = [&] {
        paints();
        return std::tuple(lane->scrollY(), lane->hiddenAbove(), lane->hiddenBelow(),
                          shown("songMapWindow").at(0)->width());
    };
    axis->zoomAround(6.0, 0.0); // notes past the room,
    lane->setHeight(20.0);      // and rows out of sight
    lane->fitRows();
    int moving = 0;
    for (int place = 0; place < 12; ++place) {
        INFO(place);
        axis->scrollTo(axis->duration() * place / 12.0);
        const auto exact = seen();
        made->setProperty("timeHeld", number("timeRoom") + 256.0);
        CHECK(seen() == exact);
        lane->setProperty("room", 0.0); // all that is drawn, were it counted
        moving += seen() == exact ? 0 : 1;
        lane->setProperty("room", number("timeRoom"));
        made->setProperty("timeHeld", 0.0);
        CHECK(seen() == exact);
    }
    CHECK(moving > 0);
}
