// SPDX-License-Identifier: AGPL-3.0-or-later
#include "general_midi.hpp"

#include <QCoreApplication>
#include <QVariantMap>

#include <array>
#include <cstddef>

namespace ghostnote::app {
namespace {

// The names of ghostnote::core::generalMidiName() and generalMidiFamily(), marked
// for translation here (the tests hold them to the core's).
constexpr std::array<const char*, 128> kSounds{
    // Piano
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Acoustic Grand Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bright Acoustic Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Grand Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Honky-tonk Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Piano 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Piano 2"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Harpsichord"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Clavinet"),
    // Chromatic Percussion
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Celesta"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Glockenspiel"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Music Box"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Vibraphone"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Marimba"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Xylophone"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tubular Bells"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Dulcimer"),
    // Organ
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Drawbar Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Percussive Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Rock Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Church Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Reed Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Accordion"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Harmonica"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tango Accordion"),
    // Guitar
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Acoustic Guitar (nylon)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Acoustic Guitar (steel)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Guitar (jazz)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Guitar (clean)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Guitar (muted)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Overdriven Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Distortion Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Guitar Harmonics"),
    // Bass
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Acoustic Bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Bass (finger)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric Bass (pick)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Fretless Bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Slap Bass 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Slap Bass 2"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Bass 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Bass 2"),
    // Strings
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Violin"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Viola"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Cello"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Contrabass"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tremolo Strings"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pizzicato Strings"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Orchestral Harp"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Timpani"),
    // Ensemble
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "String Ensemble 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "String Ensemble 2"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Strings 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Strings 2"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Choir Aahs"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Voice Oohs"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Voice"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Orchestra Hit"),
    // Brass
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Trumpet"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Trombone"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tuba"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Muted Trumpet"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "French Horn"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Brass Section"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Brass 1"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Brass 2"),
    // Reed
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Soprano Sax"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Alto Sax"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tenor Sax"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Baritone Sax"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Oboe"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "English Horn"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bassoon"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Clarinet"),
    // Pipe
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Piccolo"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Flute"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Recorder"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pan Flute"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Blown Bottle"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Shakuhachi"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Whistle"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Ocarina"),
    // Synth Lead
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 1 (square)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 2 (sawtooth)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 3 (calliope)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 4 (chiff)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 5 (charang)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 6 (voice)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 7 (fifths)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lead 8 (bass + lead)"),
    // Synth Pad
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 1 (new age)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 2 (warm)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 3 (polysynth)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 4 (choir)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 5 (bowed)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 6 (metallic)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 7 (halo)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pad 8 (sweep)"),
    // Synth Effects
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 1 (rain)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 2 (soundtrack)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 3 (crystal)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 4 (atmosphere)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 5 (brightness)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 6 (goblins)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 7 (echoes)"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "FX 8 (sci-fi)"),
    // Ethnic
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Sitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Banjo"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Shamisen"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Koto"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Kalimba"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bagpipe"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Fiddle"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Shanai"),
    // Percussive
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tinkle Bell"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Agogo"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Steel Drums"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Woodblock"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Taiko Drum"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Melodic Tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Drum"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Reverse Cymbal"),
    // Sound Effects
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Guitar Fret Noise"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Breath Noise"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Seashore"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bird Tweet"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Telephone Ring"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Helicopter"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Applause"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Gunshot"),
};

constexpr std::array<const char*, 16> kFamilies{
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Piano"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Chromatic Percussion"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Organ"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Guitar"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bass"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Strings"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Ensemble"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Brass"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Reed"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pipe"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Lead"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Pad"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synth Effects"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Ethnic"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Percussive"),
    QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Sound Effects"),
};

QString translated(const char* text) {
    return QCoreApplication::translate("ghostnote::app::GeneralMidi", text);
}

bool isProgram(int program) {
    return program >= 0 && program < static_cast<int>(kSounds.size());
}

} // namespace

QString soundName(int program) {
    return isProgram(program) ? translated(kSounds[static_cast<std::size_t>(program)]) : QString();
}

QString soundFamily(int program) {
    return isProgram(program) ? translated(kFamilies[static_cast<std::size_t>(program / 8)])
                              : QString();
}

QVariantList generalMidiSounds() {
    QVariantList families;
    families.reserve(static_cast<qsizetype>(kFamilies.size()));
    for (std::size_t family = 0; family < kFamilies.size(); ++family) {
        QVariantList programs;
        programs.reserve(8);
        for (std::size_t at = 0; at < 8; ++at) {
            const int program = static_cast<int>((family * 8) + at);
            programs.append(QVariantMap{{QStringLiteral("program"), program},
                                        {QStringLiteral("name"), soundName(program)}});
        }
        families.append(QVariantMap{{QStringLiteral("name"), translated(kFamilies[family])},
                                    {QStringLiteral("programs"), programs}});
    }
    return families;
}

QString instrumentIcon(core::InstrumentKind kind, int program, core::Clef clef, int stringCount) {
    const bool bassClef = clef == core::Clef::Bass || clef == core::Clef::Bass8vb;
    switch (kind) {
    case core::InstrumentKind::Percussion:
        return QStringLiteral("drums");
    case core::InstrumentKind::Keyboard:
        if (program >= 16 && program <= 23) {
            return QStringLiteral("organ");
        }
        if (program >= 80 && program <= 103) {
            return QStringLiteral("synth");
        }
        return QStringLiteral("piano");
    case core::InstrumentKind::Fretted:
        if (program >= 104 && program <= 107) {
            return QStringLiteral("banjo");
        }
        if (bassClef || (program >= 32 && program <= 39)) {
            return QStringLiteral("bass");
        }
        if (stringCount == 4) {
            return QStringLiteral("ukulele");
        }
        if (program == 24 || program == 25) {
            return QStringLiteral("acoustic-guitar");
        }
        return QStringLiteral("electric-guitar");
    case core::InstrumentKind::Pitched:
        break;
    }

    if (program >= 0 && program <= 7) {
        return QStringLiteral("piano");
    }
    if (program >= 8 && program <= 15) {
        return QStringLiteral("chromatic-percussion");
    }
    if (program >= 16 && program <= 23) {
        return QStringLiteral("organ");
    }
    if (program == 24 || program == 25) {
        return QStringLiteral("acoustic-guitar");
    }
    if (program >= 26 && program <= 31) {
        return QStringLiteral("electric-guitar");
    }
    if (program >= 32 && program <= 39) {
        return QStringLiteral("bass");
    }
    if (program == 47 || (program >= 116 && program <= 119)) {
        return QStringLiteral("drums");
    }
    if ((program >= 40 && program <= 51) || program == 55 || program == 110) {
        return QStringLiteral("violin");
    }
    if (program >= 52 && program <= 54) {
        return QStringLiteral("voice");
    }
    if (program >= 56 && program <= 63) {
        return QStringLiteral("trumpet");
    }
    if (program >= 64 && program <= 71) {
        return QStringLiteral("saxophone");
    }
    if ((program >= 72 && program <= 79) || program == 109 || program == 111) {
        return QStringLiteral("flute");
    }
    if ((program >= 80 && program <= 103) || (program >= 120 && program <= 127)) {
        return QStringLiteral("synth");
    }
    if (program >= 104 && program <= 107) {
        return QStringLiteral("banjo");
    }
    if (program == 108 || (program >= 112 && program <= 115)) {
        return QStringLiteral("chromatic-percussion");
    }
    return bassClef ? QStringLiteral("bass") : QStringLiteral("violin");
}

} // namespace ghostnote::app
