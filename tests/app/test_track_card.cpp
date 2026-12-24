// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's card in the song panel (ADR-0413, PR 11): the curve of its
// equalisers is core's own response added up, worked out again only when an
// equaliser's value changes (a knob held included) and never while the card is
// out of sight; its gain reduction is read through the hub only while it shows;
// its doors name the effect they open and its sends are one undo step.
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "channel_mix.hpp"
#include "effect_chain_editor.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "track_card.hpp"
#include "track_card_items.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::ChainReductionItem;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::MeterLevels;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TrackCard;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::EqBand;
using ghostnote::core::EqShape;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

// A new song whose first track's card is in sight.
struct CardRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    TrackCard card;

    CardRig() {
        chain.setDocument(&score);
        card.setDocument(&score);
        card.setTrack(0);
        card.setActive(true);
    }

    // Adds an equaliser with a bell at `frequency` of `gain` dB; its index.
    int addEqualiser(double frequency, double gain) {
        REQUIRE(chain.add(QStringLiteral("eq")));
        const int at = chain.count() - 1;
        auto change = ghostnote::core::addEqBand(
            *score.song(), ChainPlace::ofTrack(0), static_cast<std::size_t>(at),
            EqBand{.shape = EqShape::Bell, .frequency = frequency, .gain = gain, .q = 1.0});
        REQUIRE(change != nullptr);
        REQUIRE(score.executeEdit(std::move(change)));
        return at;
    }
    [[nodiscard]] const std::vector<ghostnote::core::Effect>& effects() const {
        return score.song()->effects(ChainPlace::ofTrack(0));
    }
    // What core makes of equalisers `at`, added up.
    [[nodiscard]] std::vector<float> expected(const std::vector<int>& at) const {
        std::vector<float> sum(card.frequencies().size(), 0.0f);
        for (const int index : at) {
            ghostnote::core::EqCurve curve(TrackCard::kSampleRate, card.frequencies());
            curve.take(effects()[static_cast<std::size_t>(index)].values);
            for (std::size_t i = 0; i < sum.size(); ++i) {
                sum[i] += curve.bands()[i];
            }
        }
        return sum;
    }
    [[nodiscard]] bool curveIs(const std::vector<float>& want) const {
        const auto got = card.curve();
        if (got.size() != want.size()) {
            return false;
        }
        for (std::size_t i = 0; i < want.size(); ++i) {
            if (got[i] != Approx(want[i]).margin(1e-5)) {
                return false;
            }
        }
        return true;
    }
};

} // namespace

TEST_CASE("Track card: a track with nothing to show shows nothing", "[app][effects][card]") {
    CardRig rig;
    CHECK_FALSE(rig.card.shows());
    CHECK_FALSE(rig.card.hasCurve());
    CHECK_FALSE(rig.card.hasDynamics());
    CHECK(rig.card.curve().empty());
    CHECK(rig.card.reductionPoint().isEmpty());
    CHECK(rig.card.curveWords().isEmpty());
}

TEST_CASE("Track card: the curve of one equaliser is core's response", "[app][effects][card]") {
    CardRig rig;
    const int eq = rig.addEqualiser(3000.0, 6.0);
    REQUIRE(rig.card.hasCurve());
    CHECK(rig.card.shows());
    CHECK(rig.card.equaliserId() == static_cast<int>(rig.effects()[0].id));
    CHECK(rig.curveIs(rig.expected({eq})));
    CHECK(rig.card.curve().size() == TrackCard::kPoints);
    // The bell's top is near 3 kHz and the words say so.
    const auto top = std::ranges::max_element(rig.card.curve());
    CHECK(*top > 5.0f);
    CHECK(rig.card.frequencies()[static_cast<std::size_t>(top - rig.card.curve().begin())] ==
          Approx(3000.0).epsilon(0.2));
    CHECK(rig.card.curveWords().contains(QStringLiteral("kHz")));
    CHECK(rig.card.curveWords().contains(QStringLiteral("dB")));
    CHECK(rig.card.range() == Approx(12.0));
}

TEST_CASE("Track card: two equalisers add up and an off one is skipped", "[app][effects][card]") {
    CardRig rig;
    const int first = rig.addEqualiser(200.0, 4.0);
    const int second = rig.addEqualiser(5000.0, -5.0);
    CHECK(rig.curveIs(rig.expected({first, second})));
    // The door opens the first equaliser that is on.
    CHECK(rig.card.equaliserId() == static_cast<int>(rig.effects()[0].id));

    rig.chain.setBypassed(first, true);
    CHECK(rig.curveIs(rig.expected({second})));
    CHECK(rig.card.equaliserId() == static_cast<int>(rig.effects()[1].id));

    rig.chain.setBypassed(second, true);
    CHECK_FALSE(rig.card.hasCurve());
    CHECK(rig.card.curve().empty());
    rig.chain.setBypassed(first, false);
    rig.chain.setBypassed(second, false);
    CHECK(rig.curveIs(rig.expected({first, second})));
}

TEST_CASE("Track card: nothing is worked out for an edit that touches no equaliser",
          "[app][effects][card]") {
    CardRig rig;
    static_cast<void>(rig.addEqualiser(1000.0, 3.0));
    const auto works = rig.card.works();
    const auto sums = rig.card.sums();
    const auto version = rig.card.version();

    // Another effect added, a note typed: the song changes, the curve does not.
    REQUIRE(rig.chain.add(QStringLiteral("compressor")));
    rig.score.typeDigit(5);
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(rig.card.works() == works);
    CHECK(rig.card.sums() == sums);
    CHECK(rig.card.version() == version);
    CHECK(rig.card.hasDynamics());
    CHECK(rig.card.reductionPoint() == QStringLiteral("track:0"));
    CHECK(rig.card.dynamicsId() == static_cast<int>(rig.effects()[1].id));
}

TEST_CASE("Track card: a knob held moves the curve before the song, and letting go adds no work",
          "[app][effects][card]") {
    CardRig rig;
    const int eq = rig.addEqualiser(1000.0, 3.0);
    const auto& effect = rig.effects()[static_cast<std::size_t>(eq)];
    // The gain of the band the bell took: the one value that differs.
    std::size_t gain = 0;
    const auto before = effect.values;
    const auto held = rig.card.curve().size();
    REQUIRE(held == TrackCard::kPoints);
    const std::vector<float> was(rig.card.curve().begin(), rig.card.curve().end());
    for (std::size_t p = 0; p < before.size(); ++p) {
        if (before[p] == 3.0) {
            gain = p;
        }
    }
    REQUIRE(before[gain] == Approx(3.0));

    const auto works = rig.card.works();
    rig.score.previewEffect(
        {.place = ChainPlace::ofTrack(0), .id = effect.id, .parameter = gain, .value = 9.0});
    CHECK(rig.card.works() == works + 1);
    CHECK(rig.card.curve()[rig.card.curve().size() / 2] != Approx(was[was.size() / 2]));
    // The song still holds 3 dB; the curve is of 9.
    CHECK(rig.effects()[static_cast<std::size_t>(eq)].values[gain] == Approx(3.0));

    // The same value again works nothing out.
    rig.score.previewEffect(
        {.place = ChainPlace::ofTrack(0), .id = effect.id, .parameter = gain, .value = 9.0});
    CHECK(rig.card.works() == works + 1);

    // A value of another effect's, or another track's, is none of its business.
    rig.score.previewEffect(
        {.place = ChainPlace::ofTrack(0), .id = effect.id + 100, .parameter = 0, .value = 1.0});
    rig.score.previewEffect({.place = ChainPlace::ofBus(ghostnote::core::Bus::Reverb),
                             .id = effect.id,
                             .parameter = gain,
                             .value = 1.0});
    CHECK(rig.card.works() == works + 1);
}

TEST_CASE("Track card: out of sight it reads nothing and catches up when it shows",
          "[app][effects][card]") {
    CardRig rig;
    static_cast<void>(rig.addEqualiser(1000.0, 3.0));
    rig.card.setActive(false);
    const auto reads = rig.card.reads();
    const auto works = rig.card.works();

    const int second = rig.addEqualiser(400.0, 5.0);
    rig.score.typeDigit(5);
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(rig.card.reads() == reads);
    CHECK(rig.card.works() == works);

    rig.card.setActive(true);
    CHECK(rig.card.reads() == reads + 1);
    CHECK(rig.curveIs(rig.expected({0, second})));

    // Showing again with nothing changed reads nothing.
    rig.card.setActive(false);
    rig.card.setActive(true);
    CHECK(rig.card.reads() == reads + 1);
}

TEST_CASE("Track card: a door names the effect it opens", "[app][effects][card]") {
    CardRig rig;
    REQUIRE(rig.chain.add(QStringLiteral("compressor")));
    static_cast<void>(rig.addEqualiser(1000.0, 3.0));
    const int equaliser = rig.card.equaliserId();
    const int dynamics = rig.card.dynamicsId();
    REQUIRE(equaliser != 0);
    REQUIRE(dynamics != 0);
    CHECK(equaliser != dynamics);
    // The window's `view` is "<chain>:<identifier>": what the doors set.
    rig.chain.setView(QStringLiteral("track:%1").arg(equaliser));
    REQUIRE(rig.chain.open() >= 0);
    CHECK(rig.chain.openId() == equaliser);
    rig.chain.setView(QStringLiteral("track:%1").arg(dynamics));
    CHECK(rig.chain.openId() == dynamics);
}

TEST_CASE("Track card: sends show once there are some and are one undo step",
          "[app][effects][card]") {
    CardRig rig;
    CHECK(rig.card.reverbSend() == 0.0);
    CHECK_FALSE(rig.card.shows());
    const QString before = rig.score.undoName();
    ghostnote::app::ChannelMix send;
    send.setDocument(&rig.score);
    send.setChannel(0);
    send.commit(QStringLiteral("reverb"), 0.35);
    CHECK(rig.card.reverbSend() == Approx(0.35));
    CHECK(rig.card.delaySend() == 0.0);
    CHECK(rig.card.shows());
    CHECK(rig.score.undoName() != before);
    CHECK(rig.score.song()->track(0).sends().reverb == Approx(0.35));
    send.commit(QStringLiteral("delay"), 2.0); // held to 1
    CHECK(rig.card.delaySend() == Approx(1.0));
    send.commit(QStringLiteral("chorus"), 0.5); // no such bus
    CHECK(rig.score.song()->track(0).sends().reverb == Approx(0.35));
    rig.score.undo();
    CHECK(rig.card.delaySend() == 0.0);
    CHECK(rig.card.reverbSend() == Approx(0.35));
}

TEST_CASE("Track card: the reduction is the chain's together and its lead holds its place",
          "[app][effects][card][meters]") {
    struct Probe : ChainReductionItem {
        using ChainReductionItem::take;
    };
    Probe item;
    const auto reading = [](float first, float second) {
        MeterLevels levels;
        levels.live = true;
        levels.reading.effects = 2;
        levels.reading.gainReduction[0] = first;
        levels.reading.gainReduction[1] = second;
        levels.ids[0] = 1;
        levels.ids[1] = 2;
        return levels;
    };
    MeterLevels levels = reading(3.0f, 5.0f);
    item.take(&levels, true);
    CHECK(item.reduction() == Approx(8.0));
    CHECK(item.lead() == 2);
    // Another comes within half a decibel: the lead stays.
    levels = reading(5.2f, 5.0f);
    item.take(&levels, true);
    CHECK(item.lead() == 2);
    levels = reading(6.0f, 5.0f);
    item.take(&levels, true);
    CHECK(item.lead() == 1);
    // None reduces: it falls, the lead stays for the door.
    levels = reading(0.0f, 0.0f);
    for (int i = 0; i < 60; ++i) {
        item.take(&levels, true);
    }
    CHECK(item.reduction() == Approx(0.0));
    CHECK(item.lead() == 1);
    item.take(nullptr, true);
    CHECK(item.reduction() == Approx(0.0));
}

TEST_CASE("Track card: its meter asks the hub only while it shows and lets the point go",
          "[app][effects][card][meters]") {
    MeterHub hub;
    QQuickWindow window;
    window.resize(200, 200);
    QQuickItem panel(window.contentItem());
    ChainReductionItem item(&panel);
    item.setSize({120, 8});
    item.setHub(&hub);
    item.setPoint(QStringLiteral("track:0"));
    CHECK(hub.asked() == 0);
    window.show();
    REQUIRE(settle([&window] { return window.isExposed() || window.isVisible(); }));
    CHECK(hub.asked() == 1);

    // Its panel hidden, folded, or a track with no dynamics: nothing asked.
    panel.setVisible(false);
    CHECK(hub.asked() == 0);
    panel.setVisible(true);
    CHECK(hub.asked() == 1);
    item.setActive(false);
    CHECK(hub.asked() == 0);
    item.setActive(true);
    item.setPoint(QString());
    CHECK(hub.asked() == 0);
}
