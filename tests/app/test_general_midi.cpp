// SPDX-License-Identifier: AGPL-3.0-or-later
// The General MIDI sounds as the interface names them (ADR-0206).
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/tuning.hpp>

#include "general_midi.hpp"
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::generalMidiSounds;
using ghostnote::app::instrumentIcon;
using ghostnote::app::soundFamily;
using ghostnote::app::soundName;

namespace {

QString latin1(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

TEST_CASE("general MIDI: the interface names every program as the core does") {
    // Without a translation the names are the core's, so the two tables agree.
    for (int program = 0; program < 128; ++program) {
        INFO(program);
        CHECK(soundName(program) == latin1(ghostnote::core::generalMidiName(program)));
        CHECK(soundFamily(program) == latin1(ghostnote::core::generalMidiFamily(program)));
    }
    CHECK(soundName(-1).isEmpty());
    CHECK(soundName(128).isEmpty());
    CHECK(soundFamily(128).isEmpty());
}

TEST_CASE("general MIDI: the menus list 16 families of 8 in order") {
    const QVariantList families = generalMidiSounds();
    REQUIRE(families.size() == 16);
    int expected = 0;
    for (const QVariant& family : families) {
        const QVariantMap map = family.toMap();
        const QVariantList programs = map.value(QStringLiteral("programs")).toList();
        REQUIRE(programs.size() == 8);
        CHECK(map.value(QStringLiteral("name")).toString() == soundFamily(expected));
        for (const QVariant& program : programs) {
            const QVariantMap one = program.toMap();
            CHECK(one.value(QStringLiteral("program")).toInt() == expected);
            CHECK(one.value(QStringLiteral("name")).toString() == soundName(expected));
            ++expected;
        }
    }
    CHECK(expected == 128);
}

TEST_CASE("general MIDI: every preset and program maps to an instrument icon") {
    const QSet<QString> valid{
        QStringLiteral("electric-guitar"),
        QStringLiteral("acoustic-guitar"),
        QStringLiteral("bass"),
        QStringLiteral("ukulele"),
        QStringLiteral("banjo"),
        QStringLiteral("drums"),
        QStringLiteral("piano"),
        QStringLiteral("organ"),
        QStringLiteral("chromatic-percussion"),
        QStringLiteral("voice"),
        QStringLiteral("violin"),
        QStringLiteral("flute"),
        QStringLiteral("trumpet"),
        QStringLiteral("saxophone"),
        QStringLiteral("synth"),
    };

    for (const auto& preset : ghostnote::core::instrumentPresets()) {
        int strings = 0;
        if (!preset.tuningPreset.empty()) {
            if (const auto tuning = ghostnote::core::Tuning::preset(preset.tuningPreset)) {
                strings = tuning->stringCount();
            }
        }
        const QString icon =
            instrumentIcon(preset.kind, preset.midiProgram, preset.clefs[0], strings);
        INFO(preset.id);
        CHECK(valid.contains(icon));
    }

    QSet<QString> seen;
    for (int program = 0; program < 128; ++program) {
        const QString icon = instrumentIcon(ghostnote::core::InstrumentKind::Pitched, program);
        INFO(program);
        CHECK(valid.contains(icon));
        seen.insert(icon);
    }
    // Percussion kit gives drums; every other icon appears across GM or fretted presets.
    seen.insert(instrumentIcon(ghostnote::core::InstrumentKind::Percussion, 0));
    seen.insert(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 24,
                               ghostnote::core::Clef::Treble, 4));
    CHECK(seen.size() == valid.size());

    // Fretted refinements: 4-string bass stays bass (clef), 4-string treble is ukulele.
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 33,
                         ghostnote::core::Clef::Bass8vb, 4) == QStringLiteral("bass"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 24,
                         ghostnote::core::Clef::Treble, 4) == QStringLiteral("ukulele"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 25,
                         ghostnote::core::Clef::Treble8vb, 6) == QStringLiteral("acoustic-guitar"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 30,
                         ghostnote::core::Clef::Treble8vb, 6) == QStringLiteral("electric-guitar"));
}
