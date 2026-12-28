// SPDX-License-Identifier: AGPL-3.0-or-later
// The General MIDI sounds as the interface names them (ADR-0206).
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/tuning.hpp>

#include "general_midi.hpp"
#include "instrument_catalogue.hpp"
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::generalMidiSounds;
using ghostnote::app::instrumentIcon;
using ghostnote::app::instrumentPresetIcon;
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
        QStringLiteral("distortion-guitar"),
        QStringLiteral("jazz-guitar"),
        QStringLiteral("acoustic-guitar"),
        QStringLiteral("classical-guitar"),
        QStringLiteral("seven-string-guitar"),
        QStringLiteral("eight-string-guitar"),
        QStringLiteral("bass"),
        QStringLiteral("five-string-bass"),
        QStringLiteral("six-string-bass"),
        QStringLiteral("fretless-bass"),
        QStringLiteral("ukulele"),
        QStringLiteral("mandolin"),
        QStringLiteral("banjo"),
        QStringLiteral("lute"),
        QStringLiteral("shamisen"),
        QStringLiteral("lyre"),
        QStringLiteral("harp"),
        QStringLiteral("drums"),
        QStringLiteral("cymbal"),
        QStringLiteral("tom"),
        QStringLiteral("drum-machine"),
        QStringLiteral("bell"),
        QStringLiteral("chimes"),
        QStringLiteral("claves"),
        QStringLiteral("cowbell"),
        QStringLiteral("chromatic-percussion"),
        QStringLiteral("vibraphone"),
        QStringLiteral("taiko"),
        QStringLiteral("timpani"),
        QStringLiteral("kalimba"),
        QStringLiteral("piano"),
        QStringLiteral("electric-piano"),
        QStringLiteral("organ"),
        QStringLiteral("harmonica"),
        QStringLiteral("accordion"),
        QStringLiteral("synth"),
        QStringLiteral("voice"),
        QStringLiteral("choir"),
        QStringLiteral("violin"),
        QStringLiteral("viola"),
        QStringLiteral("cello"),
        QStringLiteral("contrabass"),
        QStringLiteral("string-ensemble"),
        QStringLiteral("french-horn"),
        QStringLiteral("trumpet"),
        QStringLiteral("tuba"),
        QStringLiteral("trombone"),
        QStringLiteral("brass-section"),
        QStringLiteral("flute"),
        QStringLiteral("clarinet"),
        QStringLiteral("bassoon"),
        QStringLiteral("oboe"),
        QStringLiteral("recorder"),
        QStringLiteral("pan-flute"),
        QStringLiteral("ocarina"),
        QStringLiteral("saxophone"),
        QStringLiteral("tenor-sax"),
        QStringLiteral("baritone-sax"),
        QStringLiteral("soprano-sax"),
        QStringLiteral("twelve-string-guitar"),
        QStringLiteral("glockenspiel"),
        QStringLiteral("harpsichord"),
        QStringLiteral("cornet"),
        QStringLiteral("piccolo"),
    };

    QSet<QString> seen;
    for (const auto& preset : ghostnote::core::instrumentPresets()) {
        const QString icon = instrumentPresetIcon(preset);
        INFO(preset.id << ": " << icon.toStdString());
        CHECK(valid.contains(icon));
        seen.insert(icon);
    }

    for (int program = 0; program < 128; ++program) {
        const QString icon = instrumentIcon(ghostnote::core::InstrumentKind::Pitched, program);
        INFO(program);
        CHECK(valid.contains(icon));
        seen.insert(icon);
    }
    // Additional fretted string counts that no preset has.
    seen.insert(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 30,
                               ghostnote::core::Clef::Treble8vb, 8));
    seen.insert(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 33,
                               ghostnote::core::Clef::Bass8vb, 6));
    CHECK(seen.size() == valid.size());

    // Fretted refinements across presets and string counts.
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 33,
                         ghostnote::core::Clef::Bass8vb, 4) == QStringLiteral("bass"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 33,
                         ghostnote::core::Clef::Bass8vb, 5) == QStringLiteral("five-string-bass"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 35,
                         ghostnote::core::Clef::Bass8vb, 4) == QStringLiteral("fretless-bass"));
    // A slap bass has frets.
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 36,
                         ghostnote::core::Clef::Bass8vb, 4) == QStringLiteral("bass"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Pitched, 37, ghostnote::core::Clef::Bass,
                         0) == QStringLiteral("bass"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 24,
                         ghostnote::core::Clef::Treble, 4) == QStringLiteral("ukulele"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 25,
                         ghostnote::core::Clef::Treble, 4) == QStringLiteral("mandolin"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 24,
                         ghostnote::core::Clef::Treble8vb,
                         6) == QStringLiteral("classical-guitar"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 25,
                         ghostnote::core::Clef::Treble8vb, 6) == QStringLiteral("acoustic-guitar"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 27,
                         ghostnote::core::Clef::Treble8vb, 6) == QStringLiteral("electric-guitar"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 30,
                         ghostnote::core::Clef::Treble8vb,
                         6) == QStringLiteral("distortion-guitar"));
    CHECK(instrumentIcon(ghostnote::core::InstrumentKind::Fretted, 30,
                         ghostnote::core::Clef::Treble8vb,
                         7) == QStringLiteral("seven-string-guitar"));
}
