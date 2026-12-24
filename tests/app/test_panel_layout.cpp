// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QRect>
#include <QSize>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <panel_layout.hpp>

#include <initializer_list>
#include <memory>
#include <utility>

using ghostnote::app::PanelEntry;
using ghostnote::app::PanelLayout;
using ghostnote::app::PanelPlace;

namespace {

// Counts the times `signal` of `sender` is emitted.
template <typename Sender, typename Signal>
std::shared_ptr<int> counter(Sender* sender, Signal signal) {
    auto count = std::make_shared<int>(0);
    QObject::connect(sender, signal, [count] { ++*count; });
    return count;
}

QStringList list(std::initializer_list<const char*> names) {
    QStringList out;
    for (const char* name : names) {
        out.append(QString::fromLatin1(name));
    }
    return out;
}

} // namespace

TEST_CASE("Panel layout: each panel starts at its edge", "[app][panels]") {
    const PanelLayout layout;
    CHECK(layout.left()->panels() == list({"note-effects", "sight"}));
    CHECK(layout.right()->panels() == list({"song", "track", "tuner", "chat"}));
    CHECK(layout.bottom()->panels() ==
          list({"tracks", "piano-roll", "instrument", "rig", "effects"}));
    // The note effects show; the right and the bottom are closed, ready to
    // show the song panel and the piano roll.
    CHECK(layout.left()->shown() == QStringLiteral("note-effects"));
    CHECK(layout.noteEffects()->open());
    CHECK(layout.noteEffects()->docked());
    CHECK_FALSE(layout.right()->open());
    CHECK(layout.right()->chosen() == QStringLiteral("song"));
    CHECK(layout.bottom()->chosen() == QStringLiteral("piano-roll"));
    CHECK(layout.detachedPanels().isEmpty());
    CHECK(layout.panel(QStringLiteral("tuner")) == layout.tuner());
    CHECK(layout.panel(QStringLiteral("nothing")) == nullptr);
    CHECK(layout.place(QStringLiteral("bottom")) == layout.bottom());
}

TEST_CASE("Panel layout: an edge shows one panel at a time", "[app][panels]") {
    PanelLayout layout;
    layout.show(QStringLiteral("song"));
    CHECK(layout.right()->shown() == QStringLiteral("song"));
    CHECK(layout.song()->open());

    layout.tuner()->setOpen(true);
    CHECK(layout.right()->shown() == QStringLiteral("tuner"));
    CHECK(layout.tuner()->open());
    CHECK_FALSE(layout.song()->open());

    layout.toggle(QStringLiteral("tuner"));
    CHECK_FALSE(layout.right()->open());
    // The edge opens again on the panel it showed last.
    layout.right()->setOpen(true);
    CHECK(layout.right()->shown() == QStringLiteral("tuner"));

    // Chosen while closed, a panel shows once the edge opens.
    layout.bottom()->setChosen(QStringLiteral("tracks"));
    CHECK_FALSE(layout.tracks()->open());
    layout.bottom()->setOpen(true);
    CHECK(layout.tracks()->open());
    // A panel of another edge is not chosen.
    layout.bottom()->setChosen(QStringLiteral("song"));
    CHECK(layout.bottom()->chosen() == QStringLiteral("tracks"));
}

TEST_CASE("Panel layout: a narrow window shows one side", "[app][panels]") {
    PanelLayout layout;
    layout.show(QStringLiteral("song"));
    CHECK(layout.noteEffects()->open());
    CHECK(layout.song()->open());

    // Narrowed, the window keeps the right.
    layout.setRoomy(false);
    CHECK_FALSE(layout.noteEffects()->open());
    CHECK(layout.song()->open());

    // Opening one side closes the other; the bottom is left alone.
    layout.show(QStringLiteral("piano-roll"));
    layout.show(QStringLiteral("note-effects"));
    CHECK(layout.noteEffects()->open());
    CHECK_FALSE(layout.song()->open());
    CHECK(layout.pianoRoll()->open());
    layout.show(QStringLiteral("tuner"));
    CHECK_FALSE(layout.noteEffects()->open());
    CHECK(layout.pianoRoll()->open());
}

TEST_CASE("Panel layout: a panel moves to another edge", "[app][panels]") {
    PanelLayout layout;
    layout.show(QStringLiteral("piano-roll"));
    const auto rightPanels = counter(layout.right(), &PanelPlace::panelsChanged);
    const auto placeOf = counter(layout.pianoRoll(), &PanelEntry::placeChanged);

    // Shown, it shows at its new edge; its old edge closes.
    layout.moveTo(QStringLiteral("piano-roll"), QStringLiteral("right"), 0);
    CHECK(layout.right()->panels() == list({"piano-roll", "song", "track", "tuner", "chat"}));
    CHECK(layout.bottom()->panels() == list({"tracks", "instrument", "rig", "effects"}));
    CHECK(layout.pianoRoll()->place() == QStringLiteral("right"));
    CHECK(layout.right()->shown() == QStringLiteral("piano-roll"));
    CHECK_FALSE(layout.bottom()->open());
    CHECK(layout.bottom()->chosen() == QStringLiteral("tracks"));
    CHECK(*rightPanels == 1);
    CHECK(*placeOf == 1);

    // Hidden, it only goes there.
    layout.moveTo(QStringLiteral("instrument"), QStringLiteral("left"));
    CHECK(layout.left()->panels() == list({"note-effects", "sight", "instrument"}));
    CHECK_FALSE(layout.instrument()->open());
    CHECK(layout.left()->shown() == QStringLiteral("note-effects"));

    // Within its edge, it changes place in the order; past the end is the end.
    layout.moveTo(QStringLiteral("tuner"), QStringLiteral("right"), 0);
    CHECK(layout.right()->panels() == list({"tuner", "piano-roll", "song", "track", "chat"}));
    layout.moveTo(QStringLiteral("tuner"), QStringLiteral("right"), 99);
    CHECK(layout.right()->panels() == list({"piano-roll", "song", "track", "chat", "tuner"}));

    // Nothing moves to an edge not known, nor does a panel not known.
    layout.moveTo(QStringLiteral("tuner"), QStringLiteral("top"));
    layout.moveTo(QStringLiteral("nothing"), QStringLiteral("left"));
    CHECK(layout.tuner()->place() == QStringLiteral("right"));
}

TEST_CASE("Panel layout: an edge left empty closes", "[app][panels]") {
    PanelLayout layout;
    layout.moveTo(QStringLiteral("sight"), QStringLiteral("right"));
    layout.moveTo(QStringLiteral("note-effects"), QStringLiteral("right"));
    CHECK(layout.left()->panels().isEmpty());
    CHECK_FALSE(layout.left()->open());
    CHECK(layout.left()->chosen().isEmpty());
    // An empty edge does not open.
    layout.left()->setOpen(true);
    CHECK_FALSE(layout.left()->open());
    // The note effects showed: they show at the right now.
    CHECK(layout.right()->shown() == QStringLiteral("note-effects"));
}

TEST_CASE("Panel layout: a panel in a window of its own", "[app][panels]") {
    PanelLayout layout;
    layout.show(QStringLiteral("piano-roll"));
    const auto windows = counter(&layout, &PanelLayout::detachedPanelsChanged);

    layout.detach(QStringLiteral("piano-roll"));
    CHECK(layout.detachedPanels() == list({"piano-roll"}));
    CHECK(*windows == 1);
    CHECK(layout.pianoRoll()->detached());
    CHECK(layout.pianoRoll()->open());
    CHECK_FALSE(layout.pianoRoll()->docked());
    // Its edge closes, and keeps it as where it goes back to.
    CHECK_FALSE(layout.bottom()->open());
    CHECK(layout.bottom()->panels().contains(QStringLiteral("piano-roll")));
    CHECK(layout.bottom()->chosen() == QStringLiteral("tracks"));

    // The edge shows its other panels meanwhile.
    layout.show(QStringLiteral("tracks"));
    CHECK(layout.tracks()->docked());
    CHECK(layout.pianoRoll()->open());

    // Hidden (its window closed), it goes back to its edge, hidden.
    layout.hide(QStringLiteral("piano-roll"));
    CHECK(layout.detachedPanels().isEmpty());
    CHECK_FALSE(layout.pianoRoll()->detached());
    CHECK_FALSE(layout.pianoRoll()->open());
    CHECK(layout.bottom()->shown() == QStringLiteral("tracks"));

    // Put back from its window, it shows at its edge.
    layout.detach(QStringLiteral("tuner"));
    layout.detach(QStringLiteral("song"));
    CHECK(layout.detachedPanels() == list({"tuner", "song"}));
    CHECK_FALSE(layout.right()->open());
    CHECK(layout.right()->chosen() == QStringLiteral("track"));
    CHECK_FALSE(layout.chat()->open());
    layout.dock(QStringLiteral("tuner"));
    CHECK(layout.right()->shown() == QStringLiteral("tuner"));
    CHECK(layout.detachedPanels() == list({"song"}));
    CHECK(layout.song()->open());

    // Moved while in its window, it stays in it and goes back to its new edge.
    layout.moveTo(QStringLiteral("song"), QStringLiteral("bottom"));
    CHECK(layout.song()->detached());
    CHECK(layout.song()->place() == QStringLiteral("bottom"));
    CHECK(layout.bottom()->shown() == QStringLiteral("tracks"));
    layout.song()->setOpen(false);
    CHECK(layout.bottom()->panels().contains(QStringLiteral("song")));
    CHECK(layout.bottom()->shown() == QStringLiteral("tracks"));
}

TEST_CASE("Panel layout: widths and windows are kept within bounds", "[app][panels]") {
    PanelLayout layout;
    layout.pianoRoll()->setWidth(50);
    CHECK(layout.pianoRoll()->width() == PanelLayout::kNarrowest);
    layout.pianoRoll()->setWidth(99999);
    CHECK(layout.pianoRoll()->width() == PanelLayout::kWidest);
    layout.pianoRoll()->setWidth(0);
    CHECK(layout.pianoRoll()->width() == 0);

    layout.tuner()->setWindowGeometry(QRect(10, 20, 400, 300));
    CHECK(layout.tuner()->windowGeometry() == QRect(10, 20, 400, 300));
    layout.tuner()->setWindowGeometry(QRect(10, 20, 0, 300));
    CHECK_FALSE(layout.tuner()->windowGeometry().isValid());
}

TEST_CASE("Panel layout: the whole layout comes back from its state", "[app][panels]") {
    PanelLayout layout;
    layout.moveTo(QStringLiteral("piano-roll"), QStringLiteral("left"), 0);
    layout.show(QStringLiteral("piano-roll"));
    layout.noteEffects()->setWidth(285);
    layout.song()->setWidth(395);
    layout.pianoRoll()->setWidth(480);
    layout.detach(QStringLiteral("tuner"));
    layout.tuner()->setWindowGeometry(QRect(30, 40, 500, 600));
    layout.show(QStringLiteral("effects"));
    const QString state = layout.state();

    PanelLayout next;
    const auto changes = counter(&next, &PanelLayout::stateChanged);
    next.setState(state);
    CHECK(*changes == 1);
    CHECK(next.state() == state);
    CHECK(next.left()->panels() == list({"piano-roll", "note-effects", "sight"}));
    CHECK(next.left()->shown() == QStringLiteral("piano-roll"));
    CHECK(next.noteEffects()->width() == 285);
    CHECK(next.song()->width() == 395);
    CHECK(next.pianoRoll()->width() == 480);
    CHECK(next.detachedPanels() == list({"tuner"}));
    CHECK(next.tuner()->windowGeometry() == QRect(30, 40, 500, 600));
    CHECK(next.bottom()->shown() == QStringLiteral("effects"));
    CHECK_FALSE(next.right()->open());
}

TEST_CASE("Panel layout: a state read back keeps only what it knows", "[app][panels]") {
    PanelLayout layout;
    // Not a state: the layout it starts with.
    layout.setState(QStringLiteral("not json"));
    CHECK(layout.state() == PanelLayout().state());

    // A panel named twice docks at the first edge; one not known is left
    // out; one not named docks where it starts; an edge's choice of a panel
    // that is not there is not kept.
    layout.setState(QStringLiteral(
        R"({"places":{"left":{"panels":["tuner","nothing","note-effects"],"open":true,)"
        R"("chosen":"song"},"right":{"panels":["tuner","song"],"open":false}},)"
        R"("windows":["nothing","effects","effects"],)"
        R"("panels":{"tracks":{"width":5,"geometry":[1,2,0,4]}}})"));
    CHECK(layout.left()->panels() == list({"tuner", "note-effects", "sight"}));
    CHECK(layout.right()->panels() == list({"song", "track", "chat"}));
    CHECK(layout.bottom()->panels() ==
          list({"tracks", "piano-roll", "instrument", "rig", "effects"}));
    CHECK(layout.left()->shown() == QStringLiteral("tuner"));
    CHECK(layout.detachedPanels() == list({"effects"}));
    CHECK(layout.tracks()->width() == PanelLayout::kNarrowest);
    CHECK_FALSE(layout.tracks()->windowGeometry().isValid());
}

TEST_CASE("Panel layout: putting the panels back", "[app][panels]") {
    PanelLayout layout;
    layout.moveTo(QStringLiteral("piano-roll"), QStringLiteral("right"));
    layout.moveTo(QStringLiteral("note-effects"), QStringLiteral("bottom"), 0);
    layout.pianoRoll()->setWidth(500);
    layout.detach(QStringLiteral("tuner"));
    layout.tuner()->setWindowGeometry(QRect(1, 2, 300, 400));
    layout.show(QStringLiteral("song"));
    layout.show(QStringLiteral("tracks"));

    layout.reset();
    CHECK(layout.left()->panels() == list({"note-effects", "sight"}));
    CHECK(layout.right()->panels() == list({"song", "track", "tuner", "chat"}));
    CHECK(layout.bottom()->panels() ==
          list({"tracks", "piano-roll", "instrument", "rig", "effects"}));
    CHECK(layout.detachedPanels().isEmpty());
    CHECK(layout.pianoRoll()->width() == 0);
    // Where its window was is kept for the next time it has one.
    CHECK(layout.tuner()->windowGeometry() == QRect(1, 2, 300, 400));
    // Which edges show stays, on the panels they showed where still there.
    CHECK(layout.right()->shown() == QStringLiteral("song"));
    CHECK(layout.bottom()->shown() == QStringLiteral("tracks"));
    CHECK_FALSE(layout.left()->open());
}

TEST_CASE("Panel layout: changes are announced once the layout is whole", "[app][panels]") {
    PanelLayout layout;
    layout.show(QStringLiteral("song"));
    // What the edge's change wakes already reads the panels' new state.
    bool tunerOpenSeen = false;
    QObject::connect(layout.right(), &PanelPlace::shownChanged,
                     [&] { tunerOpenSeen = layout.tuner()->open() && !layout.song()->open(); });
    layout.show(QStringLiteral("tuner"));
    CHECK(tunerOpenSeen);

    // Nothing changed, nothing is announced.
    const auto state = counter(&layout, &PanelLayout::stateChanged);
    const auto open = counter(layout.tuner(), &PanelEntry::openChanged);
    layout.show(QStringLiteral("tuner"));
    CHECK(*state == 0);
    CHECK(*open == 0);
}

TEST_CASE("Panel layout: chat starts closed and follows its detached window", "[app][panels]") {
    PanelLayout layout;
    CHECK_FALSE(layout.chat()->open());
    layout.show(QStringLiteral("chat"));
    CHECK(layout.right()->shown() == QStringLiteral("chat"));
    layout.detach(QStringLiteral("chat"));
    CHECK(layout.chat()->detached());
    layout.moveTo(QStringLiteral("chat"), QStringLiteral("left"));
    CHECK(layout.chat()->place() == QStringLiteral("left"));
}

TEST_CASE("Panel layout: a legacy inspector keeps its place and gains one neighbour",
          "[app][panels]") {
    PanelLayout layout;
    layout.setState(QStringLiteral(
        R"({"places":{"left":{"panels":["song","note-effects"],"chosen":"song","open":true}},)"
        R"("panels":{"song":{"width":368}}})"));
    CHECK(layout.left()->panels() == list({"song", "track", "note-effects", "sight"}));
    CHECK(layout.left()->shown() == QStringLiteral("song"));
    layout.show(QStringLiteral("track"));
    CHECK_FALSE(layout.song()->open());
    CHECK(layout.panel(QStringLiteral("track"))->width() == 368);
    layout.moveTo(QStringLiteral("track"), QStringLiteral("right"));
    layout.detach(QStringLiteral("track"));
    PanelLayout restored;
    restored.setState(layout.state());
    CHECK(restored.state() == layout.state());
    CHECK(restored.detachedPanels() == list({"track"}));
}

TEST_CASE("Panel layout: a side is as wide as the panel it shows, or showed last",
          "[app][panels]") {
    PanelLayout layout;
    layout.setViewWidth(1280);
    layout.setHasSong(true);
    CHECK(layout.left()->heldPanel() == QStringLiteral("note-effects"));
    CHECK(layout.left()->width() == 332);
    CHECK(layout.right()->heldPanel().isEmpty());
    CHECK(layout.right()->width() == 0);

    layout.show(QStringLiteral("song"));
    CHECK(layout.right()->visiblePanel() == QStringLiteral("song"));
    CHECK(layout.right()->width() == 320);
    layout.song()->setWidth(400);
    CHECK(layout.right()->width() == 400);
    layout.song()->setWidth(200); // under the song panel's least
    CHECK(layout.right()->width() == 280);

    layout.hide(QStringLiteral("song"));
    CHECK(layout.right()->visiblePanel().isEmpty());
    CHECK(layout.right()->heldPanel() == QStringLiteral("song"));
    CHECK(layout.right()->width() == 280);
}

TEST_CASE("Panel layout: a panel keeps its width while its edge shows another", "[app][panels]") {
    PanelLayout layout;
    layout.setHasSong(true);
    layout.setViewWidth(1600);
    PanelEntry* effects = layout.noteEffects();
    PanelEntry* sight = layout.sight();
    CHECK(effects->sideWidth() == 332);
    CHECK(sight->sideWidth() == 296); // before it has shown
    CHECK(layout.tracks()->sideWidth() == 0);

    int changed = 0;
    for (const PanelEntry* entry : {effects, sight, layout.song(), layout.track()}) {
        QObject::connect(entry, &PanelEntry::sideWidthChanged, &layout, [&changed] { ++changed; });
    }
    for (const auto& [name, width] : {std::pair{QStringLiteral("sight"), 296},
                                      std::pair{QStringLiteral("note-effects"), 332}}) {
        layout.show(name);
        CHECK(layout.left()->width() == width);
    }
    CHECK(changed == 0); // nothing laid out again for the other's width
    sight->setWidth(360);
    CHECK(sight->sideWidth() == 360);
    CHECK(changed == 1);
    CHECK(layout.left()->width() == 332);

    // Squeezed by what the other side shows, as the edge itself.
    layout.show(QStringLiteral("song"));
    layout.setViewWidth(1000);
    CHECK(effects->sideWidth() == layout.left()->width());
    CHECK(effects->sideWidth() < 332);
    CHECK(layout.song()->sideWidth() == layout.right()->width());
    layout.moveTo(QStringLiteral("sight"), QStringLiteral("bottom"));
    CHECK(sight->sideWidth() == 0);
}

TEST_CASE("Panel layout: only the tuner shows without a song", "[app][panels]") {
    PanelLayout layout;
    layout.setViewWidth(1280);
    CHECK(layout.left()->visiblePanel().isEmpty());
    layout.show(QStringLiteral("song"));
    CHECK(layout.right()->visiblePanel().isEmpty());
    layout.show(QStringLiteral("tuner"));
    CHECK(layout.right()->visiblePanel() == QStringLiteral("tuner"));
    // It follows the window's width: 320 up to 1280, 440 from 1600.
    CHECK(layout.right()->width() == 320);
    layout.setViewWidth(1440);
    CHECK(layout.right()->width() == 380);
    layout.setViewWidth(1900);
    CHECK(layout.right()->width() == 440);
}

TEST_CASE("Panel layout: a narrow window squeezes both sides alike", "[app][panels]") {
    PanelLayout layout;
    layout.setHasSong(true);
    layout.noteEffects()->setNarrowestOpen(236);
    layout.song()->setWidth(600);
    layout.noteEffects()->setWidth(524);
    layout.show(QStringLiteral("song"));
    layout.setViewWidth(1600);
    CHECK(layout.sideBudget() == 1200);
    CHECK(layout.left()->width() == 524);
    CHECK(layout.right()->width() == 600);

    // 800 to share: what each asks over its least, in proportion.
    layout.setViewWidth(1200);
    CHECK(layout.left()->width() == 48 + (476 * 472 / 796));
    CHECK(layout.right()->width() == 280 + (320 * 472 / 796));
    CHECK(layout.noteEffects()->width() == 524); // the chosen widths are kept

    // Squeezed below their first stop, the note effects close to their strip.
    layout.setViewWidth(900);
    CHECK(layout.left()->width() == 48);
}

TEST_CASE("Panel layout: a panel asked for says so, shown already or not", "[app][panels]") {
    PanelLayout layout;
    QStringList asked;
    QObject::connect(&layout, &PanelLayout::asked, &layout,
                     [&](const QString& name) { asked << name; });
    layout.show(QStringLiteral("rig"));
    CHECK(asked == QStringList{QStringLiteral("rig")});
    // Folded to its tabs it is open all the same, and has to unfold.
    layout.show(QStringLiteral("rig"));
    CHECK(asked.size() == 2);
    // Closing one asks for nothing.
    layout.hide(QStringLiteral("rig"));
    CHECK(asked.size() == 2);
}

TEST_CASE("Panel layout: each window's first size", "[app][panels]") {
    PanelLayout layout;
    CHECK(layout.firstSize(QStringLiteral("piano-roll")) == QSize(760, 400));
    CHECK(layout.firstSize(QStringLiteral("song")) == QSize(340, 680));
    CHECK(layout.firstSize(QStringLiteral("tuner")) == QSize(440, 600));
    layout.noteEffects()->setOwnWidth(400);
    CHECK(layout.firstSize(QStringLiteral("note-effects")) == QSize(420, 640));
}
