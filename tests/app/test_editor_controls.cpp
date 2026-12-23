// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using ghostnote::app::ScoreDocument;

TEST_CASE("editor controls: tuning families follow the instrument and preserve custom setups") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("guitar"));
    score.newSong(QStringLiteral("electric-bass"));
    score.setTrackTuning(0, QStringLiteral("bass-6"), 0, true);
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("bass"));
    score.setTrackTuning(0, QStringLiteral("D1 G1 C2 F2 A2 D3"), 0, true);
    CHECK(score.caretTuning().value(QStringLiteral("family")).toString() == QStringLiteral("bass"));
    score.newSong(QStringLiteral("ukulele"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("ukulele"));
    score.newSong(QStringLiteral("piano"));
    CHECK_FALSE(score.trackTuning(0).value(QStringLiteral("fretted")).toBool());
}

TEST_CASE("editor controls: preview counts changed notes without applying a retuning") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    score.typeDigit(0);
    const auto original = score.trackTuning(0);
    const auto lower = QStringLiteral("guitar-half-step-down");
    CHECK(score.setTrackTuning(0, lower, 0, true, true) == 1);
    CHECK(score.setCaretTuning(lower, false, true) == 1);
    CHECK(score.trackTuning(0) == original);
    score.setTrackTuning(0, lower, 0, true);
    CHECK(score.trackTuning(0) != original);
    score.undo();
    CHECK(score.trackTuning(0) == original);
}

TEST_CASE("editor controls: a refused retuning says why in the window's own words") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    for (int string = 1; string < 6; ++string) {
        score.moveCaret(ScoreDocument::CaretMove::StringDown);
    }
    score.typeDigit(0);
    QString said;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&said](const QString& why) { said = why; });
    // Nothing plays the open low E over a capo.
    CHECK(score.setTrackTuning(0, QStringLiteral("guitar"), 1, false) == -1);
    CHECK(said.contains(QStringLiteral(". Measure 1: no free string can play E2. Tuning")));
    CHECK_FALSE(said.contains(QStringLiteral(" - ")));
}

TEST_CASE("editor controls: six-string bass only offers guitar presets on demand") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TuningPicker");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> picker(component.createWithInitialProperties(
        {{QStringLiteral("presets"), ScoreDocument::tuningPresets()},
         {QStringLiteral("family"), QStringLiteral("bass")},
         {QStringLiteral("notes"), QStringLiteral("B0 E1 A1 D2 G2 C3")},
         {QStringLiteral("preset"), QStringLiteral("bass-6")}}));
    REQUIRE(picker);
    CHECK(picker->property("currentIndex").toInt() == 0);
    // Bass, custom entry and the expander.
    CHECK(picker->property("count").toInt() == 3);
    picker->setProperty("expanded", true);
    const int all = picker->property("count").toInt();
    CHECK(all > 3);
    picker->setProperty("fixedStrings", true);
    CHECK(picker->property("count").toInt() < all);
    CHECK(picker->property("count").toInt() > 3);
}
