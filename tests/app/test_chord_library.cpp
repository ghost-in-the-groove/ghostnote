// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include "chord_library_model.hpp"
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using namespace ghostnote;

} // namespace

TEST_CASE("Chord library app model persists favourites across restarts and recalls across tunings",
          "[app][chord][library]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString storePath = dir.filePath(QStringLiteral("chords.json"));

    QString savedId;
    {
        app::ChordLibraryModel model;
        model.setFilePath(storePath);
        model.setRemember(true);

        const QVariantMap saved = model.saveItem(
            QStringLiteral("Campfire C"), QStringLiteral("C"), QStringLiteral("x32010"),
            {QStringLiteral("Acoustic"), QStringLiteral("Open")}, QStringLiteral("guitar"), 0,
            true);
        REQUIRE(saved.value(QStringLiteral("ok")).toBool());
        savedId = saved.value(QStringLiteral("id")).toString();
        CHECK(model.toggleFavourite(QStringLiteral("builtin:am-open")));
    }

    // Simulated restart into a new model instance pointing at the same file.
    app::ChordLibraryModel restarted;
    restarted.setFilePath(storePath);
    restarted.setRemember(true);
    CHECK(restarted.lastError().isEmpty());

    restarted.setFavouritesOnly(true);
    restarted.setPersonalOnly(true);
    restarted.setTagFilter(QStringLiteral("acoustic"));
    const QVariantList filtered = restarted.items();
    REQUIRE(filtered.size() == 1);
    CHECK(filtered.front().toMap().value(QStringLiteral("id")).toString() == savedId);
    CHECK(filtered.front().toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Campfire C"));

    // Recall on Open G guitar tuning: physical-shape vs sounding-harmony behave differently.
    const QVariantMap openGPhysical = restarted.recallForTuning(
        savedId, QStringLiteral("guitar-open-g"), 0, 24, QStringLiteral("physical-shape"));
    CHECK(openGPhysical.value(QStringLiteral("status")).toString() ==
          QStringLiteral("revalidated-physical"));
    CHECK(openGPhysical.value(QStringLiteral("recalledShape")).toString() ==
          QStringLiteral("x32010"));
    CHECK_FALSE(openGPhysical.value(QStringLiteral("alternatives")).toList().isEmpty());

    const QVariantMap openGHarmony = restarted.recallForTuning(
        savedId, QStringLiteral("guitar-open-g"), 0, 24, QStringLiteral("sounding-harmony"));
    CHECK(openGHarmony.value(QStringLiteral("status")).toString() ==
          QStringLiteral("harmony-matched"));
    CHECK(openGHarmony.value(QStringLiteral("validForTarget")).toBool());
    CHECK(openGHarmony.value(QStringLiteral("recalledShape")).toString() !=
          QStringLiteral("x32010"));

    // Recall onto another instrument (ukulele): physical fails -> suggests alternatives;
    // harmony mode supplies a valid 4-string voicing.
    const QVariantMap ukePhysical = restarted.recallForInstrument(
        savedId, QStringLiteral("ukulele"), QString(), 0, QStringLiteral("physical-shape"));
    CHECK(ukePhysical.value(QStringLiteral("status")).toString() ==
          QStringLiteral("needs-alternative"));
    CHECK_FALSE(ukePhysical.value(QStringLiteral("validForTarget")).toBool());
    CHECK_FALSE(ukePhysical.value(QStringLiteral("alternatives")).toList().isEmpty());

    const QVariantMap ukeHarmony = restarted.recallForInstrument(
        savedId, QStringLiteral("ukulele"), QString(), 0, QStringLiteral("sounding-harmony"));
    CHECK(ukeHarmony.value(QStringLiteral("status")).toString() ==
          QStringLiteral("harmony-matched"));
    CHECK(ukeHarmony.value(QStringLiteral("validForTarget")).toBool());
    CHECK(ukeHarmony.value(QStringLiteral("relativeFrets")).toList().size() == 4);

    // Built-in presets remain read-only until duplicated; deleting personal copy leaves score data
    // untouched.
    CHECK_FALSE(restarted.removeItem(QStringLiteral("builtin:c-open"))
                    .value(QStringLiteral("ok"))
                    .toBool());

    const core::InstrumentPreset* guitarPreset = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitarPreset != nullptr);
    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitarPreset));
    song.appendMeasures(1);
    core::Beat beat;
    beat.chord = core::SharedOptional<core::ChordSymbol>(core::ChordSymbol{
        .name = "C",
        .diagram = core::ChordDiagram::ofFrets({-1, 3, 2, 0, 1, 0}),
    });
    beat.notes.push_back(core::Note{.pitch = core::Pitch(core::Step::C, 0, 3),
                                    .position = core::FretPosition{5, 3}});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(beat);

    REQUIRE(restarted.removeItem(savedId).value(QStringLiteral("ok")).toBool());
    CHECK(song.track(0).staff(0).measure(0).voices[0].beats.front().chord->name == "C");
}
