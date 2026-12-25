// SPDX-License-Identifier: AGPL-3.0-or-later
// An equaliser's own view (ADR-0424): a band added by a press on the curve,
// dragged, turned and taken out, each one undo step, heard while it moves and
// never in the song until let go; a node held heard alone through playback
// only; the curve drawn being core's response with the output and the auto
// gain over it.
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "eq_editor.hpp"
#include "eq_geometry.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLocale>
#include <QObject>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::EqAxes;
using ghostnote::app::EqEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::EqBand;
using ghostnote::core::EqShape;
using EqP = ghostnote::core::EqParameter;

// A new song whose first track's chain holds an equaliser, open in the view.
struct EqRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    EqEditor eq;
    int previewed = 0;

    EqRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("eq")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        eq.setEditor(&chain);
        QObject::connect(&score, &ScoreDocument::effectPreviewed, [this] { ++previewed; });
    }

    [[nodiscard]] const std::vector<double>& values() const {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    }
    [[nodiscard]] EqBand band(std::size_t b) const { return ghostnote::core::eqBand(values(), b); }
};

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

// The display's point nearest `frequency`.
std::size_t pointAt(const EqEditor& eq, double frequency) {
    const std::span<const double> f = eq.frequencies();
    const auto it = std::ranges::lower_bound(f, frequency);
    return static_cast<std::size_t>(
        std::min<std::ptrdiff_t>(it - f.begin(), static_cast<std::ptrdiff_t>(f.size()) - 1));
}

} // namespace

TEST_CASE("EQ view: a band added, dragged, turned and removed, one undo step each",
          "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    ScoreDocument& score = rig.score;
    CHECK(eq.active());
    CHECK(eq.count() == 0);
    CHECK(eq.room());
    const QString before = score.undoName();
    const EqAxes axes{.width = 1.0, .height = 1.0, .range = eq.range()};

    // Pressed in the middle, a quarter down: a bell of +6 dB at the
    // middle's frequency, heard and drawn but not in the song yet, in the
    // first band past the macros'.
    const int added = eq.press(0.5, 0.25);
    REQUIRE(added == static_cast<int>(EqP::kMacroBands));
    const auto b = static_cast<std::size_t>(added);
    CHECK(eq.count() == 1);
    CHECK(eq.selected() == added);
    CHECK(rig.previewed > 0);
    CHECK(rig.band(b).shape == EqShape::None);
    CHECK(score.undoName() == before);
    CHECK(eq.bandValue(added).shape == EqShape::Bell);
    CHECK(eq.bandValue(added).gain == Approx(6.0).margin(1e-9));

    // Dragged, then let go: one "Add band" where it was let go.
    eq.move(added, 0.6, 0.25);
    eq.release(added);
    CHECK(score.undoName() == ScoreDocument::tr("Add band"));
    CHECK(rig.band(b).shape == EqShape::Bell);
    CHECK(rig.band(b).frequency == Approx(axes.frequencyAt(0.6)));
    CHECK(rig.band(b).gain == Approx(6.0));
    CHECK(eq.count() == 1);
    const QModelIndex row = eq.index(0);
    CHECK(eq.data(row, EqEditor::BandRole).toInt() == added);
    CHECK(eq.data(row, EqEditor::XRole).toDouble() == Approx(0.6));
    CHECK(eq.data(row, EqEditor::YRole).toDouble() == Approx(0.25));
    // What a screen reader hears names the width's letter once.
    CHECK(eq.data(row, EqEditor::TextRole).toString().count(QStringLiteral("Q ")) == 1);

    // Its node dragged down: one "Change band", which one undo takes back.
    rig.previewed = 0;
    eq.grab(added, false);
    eq.move(added, 0.6, 0.75);
    CHECK(rig.previewed > 0);
    CHECK(rig.band(b).gain == Approx(6.0));
    eq.release(added);
    CHECK(score.undoName() == ScoreDocument::tr("Change band"));
    CHECK(rig.band(b).gain == Approx(-6.0));
    score.undo();
    CHECK(rig.band(b).gain == Approx(6.0));
    CHECK(eq.bandValue(added).gain == Approx(6.0));
    CHECK(score.undoName() == ScoreDocument::tr("Add band"));

    // Grabbed and let go where it was: no step.
    eq.grab(added, false);
    eq.release(added);
    CHECK(score.undoName() == ScoreDocument::tr("Add band"));

    // The wheel: its Q, heard at once, one step once the wheel rests.
    const double q = rig.band(b).q;
    eq.turn(added, 2.0, false);
    eq.turn(added, 2.0, false);
    CHECK(rig.band(b).q == Approx(q));
    REQUIRE(settle([&score] { return score.undoName() == ScoreDocument::tr("Change band"); }));
    // Four notches of an eighth of an octave each.
    CHECK(rig.band(b).q == Approx(q * std::sqrt(2.0)).epsilon(1e-6));
    score.undo();
    CHECK(rig.band(b).q == Approx(q));

    // The arrows: a semitone up, half a decibel up, one step.
    const double frequency = rig.band(b).frequency;
    eq.nudge(added, 1, 1, false);
    REQUIRE(settle([&score] { return score.undoName() == ScoreDocument::tr("Change band"); }));
    CHECK(rig.band(b).frequency == Approx(frequency * std::pow(2.0, 1.0 / 12.0)));
    CHECK(rig.band(b).gain == Approx(6.5));

    // Taken out: "Remove band", and its node goes.
    eq.remove(added);
    CHECK(score.undoName() == ScoreDocument::tr("Remove band"));
    CHECK(rig.band(b).shape == EqShape::None);
    CHECK(eq.count() == 0);
    CHECK(eq.selected() == -1);
    score.undo();
    CHECK(eq.count() == 1);
}

TEST_CASE("EQ view: what the wheel turned stays on its track when another one shows",
          "[app][effects][eq]") {
    EqRig rig;
    ScoreDocument& score = rig.score;
    const int band = rig.eq.press(0.5, 0.25);
    REQUIRE(band >= 0);
    rig.eq.release(band);
    // The same effect of another track, its band elsewhere.
    score.addTrack(QStringLiteral("electric-guitar"));
    score.setCaretTrack(1);
    REQUIRE(rig.chain.add(QStringLiteral("eq")));
    rig.chain.setOpenId(rig.chain.currentId());
    REQUIRE(rig.eq.press(0.8, 0.75) == band);
    rig.eq.release(band);
    const auto on = [&](std::size_t track) {
        return ghostnote::core::eqBand(score.song()->effects(ChainPlace::ofTrack(track))[0].values,
                                       static_cast<std::size_t>(band));
    };
    const EqBand first = on(0);
    const EqBand second = on(1);
    REQUIRE_FALSE(first == second);
    // Longer than the wheel takes to rest.
    const auto rest = [] {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 700) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    };

    SECTION("pinned") {
        rig.chain.setPinnedTrack(0);
        rig.eq.nudge(band, 1, 1, false);
        rig.chain.setPinnedTrack(1);
    }
    SECTION("with the caret") {
        score.setCaretTrack(0);
        rig.eq.nudge(band, 1, 1, false);
        score.setCaretTrack(1);
    }
    SECTION("removed meanwhile") {
        score.setCaretTrack(0);
        rig.eq.nudge(band, 1, 1, false);
        score.removeTrack(0);
        rest();
        REQUIRE(score.song()->trackCount() == 1);
        CHECK(on(0) == second);
        CHECK(rig.eq.bandValue(band) == second);
        CHECK(score.undoName() != ScoreDocument::tr("Change band"));
        return;
    }
    CHECK(on(0).gain == Approx(first.gain + 0.5));
    CHECK(score.undoName() == ScoreDocument::tr("Change band"));
    rest();
    CHECK(on(1) == second);
    CHECK(rig.eq.bandValue(band) == second);
    score.undo();
    CHECK(on(0) == first);
    CHECK(on(1) == second);
}

TEST_CASE("EQ view: an add given up leaves the song, and a cut dragged inward is a shelf",
          "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    const QString before = rig.score.undoName();

    // Given up: nothing in the song, the song's band heard again.
    const int band = eq.press(0.5, 0.5);
    REQUIRE(band >= 0);
    eq.cancel(band);
    CHECK(eq.count() == 0);
    CHECK(rig.score.undoName() == before);
    CHECK(rig.score.effectPreview().value ==
          rig.values()[EqP::of(static_cast<std::size_t>(band), EqP::kBypass)]);

    // At the low end a cut; dragged inward, a shelf with the gain of where
    // it is.
    const int cut = eq.press(0.0, 0.5);
    REQUIRE(cut >= 0);
    CHECK(eq.bandValue(cut).shape == EqShape::LowCut);
    eq.move(cut, 0.01, 0.5);
    CHECK(eq.bandValue(cut).shape == EqShape::LowCut);
    eq.move(cut, 0.2, 0.25);
    CHECK(eq.bandValue(cut).shape == EqShape::LowShelf);
    eq.release(cut);
    CHECK(rig.band(static_cast<std::size_t>(cut)).shape == EqShape::LowShelf);
    CHECK(rig.band(static_cast<std::size_t>(cut)).gain == Approx(6.0));

    // At the high end a cut.
    const int high = eq.press(1.0, 0.1);
    CHECK(eq.bandValue(high).shape == EqShape::HighCut);
    CHECK(eq.bandValue(high).gain == 0.0);
    eq.release(high);
    CHECK(rig.band(static_cast<std::size_t>(high)).shape == EqShape::HighCut);
}

TEST_CASE("EQ view: an undo under a held node gives it up and keeps the redo",
          "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    const std::vector<double> empty = rig.values();
    const int added = eq.press(0.5, 0.25);
    REQUIRE(added >= 0);
    eq.release(added);
    const std::vector<double> one = rig.values();
    REQUIRE(one != empty);

    eq.grab(added, false);
    eq.move(added, 0.25, 0.75);
    rig.score.undo();
    CHECK(rig.values() == empty);
    CHECK(eq.count() == 0);
    eq.move(added, 0.75, 0.5);
    eq.release(added);
    CHECK(rig.values() == empty);
    CHECK(rig.score.canRedo());
    rig.score.redo();
    CHECK(rig.values() == one);

    // A band being added under the hand is given up with it.
    const int second = eq.press(0.8, 0.25);
    REQUIRE(second >= 0);
    rig.score.undo();
    eq.release(second);
    CHECK(rig.values() == empty);
    CHECK(eq.count() == 0);
    CHECK(rig.score.canRedo());
}

TEST_CASE("EQ view: a node held alone is heard alone, never in the song", "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    const int band = eq.press(0.5, 0.25);
    eq.release(band);
    const QString before = rig.score.undoName();
    const std::vector<double> values = rig.values();
    int soloed = 0;
    QObject::connect(&rig.score, &ScoreDocument::effectSoloed, [&soloed] { ++soloed; });

    eq.grab(band, true);
    CHECK(eq.soloed() == band);
    CHECK(soloed == 1);
    const ScoreDocument::EffectSolo& solo = rig.score.effectSolo();
    CHECK(solo.place == ChainPlace::ofTrack(0));
    CHECK(solo.id == static_cast<ghostnote::core::EffectId>(rig.chain.openId()));
    CHECK(solo.part == std::optional<std::size_t>(static_cast<std::size_t>(band)));

    // Let go: heard together again; the song and its history untouched.
    eq.release(band);
    CHECK(eq.soloed() == -1);
    CHECK(soloed == 2);
    CHECK_FALSE(rig.score.effectSolo().part.has_value());
    CHECK(rig.values() == values);
    CHECK(rig.score.undoName() == before);

    // Given up while alone: heard together again too.
    eq.grab(band, true);
    eq.cancel(band);
    CHECK_FALSE(rig.score.effectSolo().part.has_value());
}

TEST_CASE("EQ view: the curve is core's response, with the output and auto gain over it",
          "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    REQUIRE(eq.curve().size() == EqEditor::kPoints);
    CHECK(std::ranges::all_of(eq.curve(), [](float db) { return db == 0.0f; }));

    const int band = eq.press(0.5, 0.25);
    eq.release(band);
    const std::size_t middle = pointAt(eq, rig.band(static_cast<std::size_t>(band)).frequency);
    std::vector<float> expected(eq.frequencies().size());
    ghostnote::core::eqBandResponse(rig.band(static_cast<std::size_t>(band)), EqEditor::kSampleRate,
                                    eq.frequencies(), expected);
    CHECK(eq.curve()[middle] == Approx(expected[middle]).margin(1e-4));
    CHECK(eq.curve()[middle] == Approx(6.0).margin(0.1));
    CHECK(eq.bandCurve(band)[middle] == Approx(expected[middle]).margin(1e-4));

    // The output lifts the whole curve.
    rig.chain.setValue(0, QStringLiteral("output"), -3.0);
    CHECK(eq.output() == -3.0);
    CHECK(eq.curve()[middle] == Approx(expected[middle] - 3.0f).margin(1e-4));
    CHECK(eq.curve()[0] == Approx(-3.0).margin(0.2));

    // The auto gain: core's estimate, which the processor adds too.
    CHECK_FALSE(eq.autoGainOn());
    rig.chain.setValue(0, QStringLiteral("auto-gain"), 1.0);
    CHECK(eq.autoGainOn());
    const double estimate = ghostnote::core::eqAutoGain(rig.values(), EqEditor::kSampleRate);
    CHECK(estimate < 0.0);
    CHECK(eq.autoGain() == Approx(estimate));
    CHECK(eq.curve()[0] == Approx(-3.0 + estimate).margin(0.2));

    // A band of +20 dB: the display shows 24 either side.
    CHECK(eq.range() == 12.0);
    eq.grab(band, false);
    eq.move(band, 0.5, 0.0);
    CHECK(eq.range() == 24.0);
    eq.move(band, 0.5, 1.0 / 12.0);
    eq.release(band);
    CHECK(eq.range() >= 12.0);
}

TEST_CASE("EQ view: nothing to show without an equaliser open", "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    const int band = eq.press(0.5, 0.25);
    eq.release(band);
    REQUIRE(eq.count() == 1);
    REQUIRE(rig.chain.add(QStringLiteral("utility")));
    rig.chain.setOpenId(rig.chain.currentId());
    CHECK_FALSE(eq.active());
    CHECK(eq.count() == 0);
    CHECK(eq.press(0.5, 0.5) == -1);
    CHECK(std::ranges::all_of(eq.curve(), [](float db) { return db == 0.0f; }));
}

TEST_CASE("EQ view: every band taken, no more is added", "[app][effects][eq]") {
    EqRig rig;
    EqEditor& eq = rig.eq;
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        const int band = eq.press(0.1 + (0.8 * static_cast<double>(b) / EqP::kBands), 0.4);
        REQUIRE(band >= 0);
        eq.release(band);
    }
    CHECK(eq.count() == static_cast<int>(EqP::kBands));
    CHECK_FALSE(eq.room());
    CHECK(eq.press(0.5, 0.5) == -1);
}

TEST_CASE("EQ view: a frequency typed as Hz, kHz or a note, and the note named",
          "[app][effects][eq]") {
    CHECK(EqEditor::frequencyOf(QStringLiteral("250")) == Approx(250.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("2k")) == Approx(2000.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("2.5 kHz")) == Approx(2500.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("80hz")) == Approx(80.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("A4")) == Approx(440.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("a3")) == Approx(220.0));
    CHECK(EqEditor::frequencyOf(QStringLiteral("C#3")) ==
          Approx(EqEditor::frequencyOf(QStringLiteral("Db3"))));
    CHECK(EqEditor::frequencyOf(QStringLiteral("E2")) == Approx(82.4069).epsilon(1e-4));
    CHECK(std::isnan(EqEditor::frequencyOf(QStringLiteral(""))));
    CHECK(std::isnan(EqEditor::frequencyOf(QStringLiteral("loud"))));
    CHECK(std::isnan(EqEditor::frequencyOf(QStringLiteral("H4"))));
    CHECK(std::isnan(EqEditor::frequencyOf(QStringLiteral("-3"))));

    CHECK(EqEditor::noteText(440.0) == QStringLiteral("A4"));
    CHECK(EqEditor::noteText(82.41) == QStringLiteral("E2"));
    CHECK(EqEditor::noteText(277.18) == QStringLiteral("C\u266F4"));
    CHECK(EqEditor::frequencyText(2500.0) == QLocale().toString(2.5) + QStringLiteral("k"));
    CHECK(EqEditor::frequencyText(50.0) == QStringLiteral("50"));

    EqRig rig;
    EqEditor& eq = rig.eq;
    const int band = eq.press(0.5, 0.25);
    eq.release(band);
    CHECK(eq.typeFrequency(band, QStringLiteral("A4")));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change band"));
    CHECK(rig.band(static_cast<std::size_t>(band)).frequency == Approx(440.0));
    CHECK(rig.band(static_cast<std::size_t>(band)).gain == Approx(6.0));
    CHECK_FALSE(eq.typeFrequency(band, QStringLiteral("30k")));
    CHECK_FALSE(eq.typeFrequency(band, QStringLiteral("high")));
    CHECK_FALSE(eq.typeFrequency(band + 1, QStringLiteral("1k")));
    CHECK(rig.band(static_cast<std::size_t>(band)).frequency == Approx(440.0));
}
