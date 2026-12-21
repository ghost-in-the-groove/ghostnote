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

constexpr std::array<const char*, 128> kProgramIcons{
    // Piano (0..7)
    "piano",
    "piano",
    "piano",
    "piano",
    "electric-piano",
    "electric-piano",
    "piano",
    "piano",
    // Chromatic Percussion (8..15)
    "chromatic-percussion",
    "chimes",
    "chimes",
    "vibraphone",
    "chromatic-percussion",
    "chromatic-percussion",
    "chimes",
    "chromatic-percussion",
    // Organ (16..23)
    "organ",
    "organ",
    "organ",
    "organ",
    "organ",
    "accordion",
    "harmonica",
    "accordion",
    // Guitar (24..31)
    "classical-guitar",
    "acoustic-guitar",
    "jazz-guitar",
    "electric-guitar",
    "electric-guitar",
    "distortion-guitar",
    "distortion-guitar",
    "electric-guitar",
    // Bass (32..39)
    "contrabass",
    "bass",
    "bass",
    "fretless-bass",
    "fretless-bass",
    "fretless-bass",
    "synth",
    "synth",
    // Strings (40..47)
    "violin",
    "viola",
    "cello",
    "contrabass",
    "string-ensemble",
    "string-ensemble",
    "harp",
    "timpani",
    // Ensemble (48..55)
    "string-ensemble",
    "string-ensemble",
    "string-ensemble",
    "string-ensemble",
    "choir",
    "voice",
    "voice",
    "string-ensemble",
    // Brass (56..63)
    "trumpet",
    "trombone",
    "tuba",
    "trumpet",
    "french-horn",
    "brass-section",
    "brass-section",
    "brass-section",
    // Reed (64..71)
    "soprano-sax",
    "saxophone",
    "tenor-sax",
    "baritone-sax",
    "oboe",
    "oboe",
    "bassoon",
    "clarinet",
    // Pipe (72..79)
    "flute",
    "flute",
    "recorder",
    "pan-flute",
    "flute",
    "flute",
    "recorder",
    "ocarina",
    // Synth Lead (80..87)
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    // Synth Pad (88..95)
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    // Synth Effects (96..103)
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    // Ethnic (104..111)
    "lute",
    "banjo",
    "shamisen",
    "lyre",
    "kalimba",
    "flute",
    "violin",
    "oboe",
    // Percussive (112..119)
    "bell",
    "cowbell",
    "drums",
    "claves",
    "taiko",
    "tom",
    "drum-machine",
    "cymbal",
    // Sound Effects (120..127)
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
    "synth",
};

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
        if (program == 4 || program == 5) {
            return QStringLiteral("electric-piano");
        }
        if (program == 21 || program == 23) {
            return QStringLiteral("accordion");
        }
        if (program == 22) {
            return QStringLiteral("harmonica");
        }
        if (program >= 16 && program <= 20) {
            return QStringLiteral("organ");
        }
        if (program >= 80 && program <= 103) {
            return QStringLiteral("synth");
        }
        return QStringLiteral("piano");
    case core::InstrumentKind::Fretted:
        if (program == 104) {
            return QStringLiteral("lute");
        }
        if (program == 105) {
            return QStringLiteral("banjo");
        }
        if (program == 106) {
            return QStringLiteral("shamisen");
        }
        if (program == 107) {
            return QStringLiteral("lyre");
        }
        if (bassClef || (program >= 32 && program <= 39)) {
            if (program == 32) {
                return QStringLiteral("contrabass");
            }
            if (program == 38 || program == 39) {
                return QStringLiteral("synth");
            }
            if (stringCount >= 6) {
                return QStringLiteral("six-string-bass");
            }
            if (stringCount == 5) {
                return QStringLiteral("five-string-bass");
            }
            if (program >= 35 && program <= 37) {
                return QStringLiteral("fretless-bass");
            }
            return QStringLiteral("bass");
        }
        if (stringCount == 4) {
            return program == 25 ? QStringLiteral("mandolin") : QStringLiteral("ukulele");
        }
        if (stringCount >= 8) {
            return QStringLiteral("eight-string-guitar");
        }
        if (stringCount == 7) {
            return QStringLiteral("seven-string-guitar");
        }
        if (program == 24) {
            return QStringLiteral("classical-guitar");
        }
        if (program == 25) {
            return QStringLiteral("acoustic-guitar");
        }
        if (program == 26) {
            return QStringLiteral("jazz-guitar");
        }
        if (program == 29 || program == 30) {
            return QStringLiteral("distortion-guitar");
        }
        return QStringLiteral("electric-guitar");
    case core::InstrumentKind::Pitched:
        break;
    }

    if (isProgram(program)) {
        return QString::fromLatin1(kProgramIcons[static_cast<std::size_t>(program)]);
    }
    return bassClef ? QStringLiteral("bass") : QStringLiteral("violin");
}

QVariantList instrumentIconChoices() {
    struct IconEntry {
        const char* id;
        const char* name;
    };
    static constexpr std::array<IconEntry, 60> kIcons{{
        {"electric-guitar", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric guitar")},
        {"distortion-guitar",
         QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Distortion guitar")},
        {"jazz-guitar", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Jazz guitar")},
        {"acoustic-guitar", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Acoustic guitar")},
        {"classical-guitar", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Classical guitar")},
        {"seven-string-guitar",
         QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "7-string guitar")},
        {"eight-string-guitar",
         QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "8-string guitar")},
        {"bass", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric bass")},
        {"five-string-bass", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "5-string bass")},
        {"six-string-bass", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "6-string bass")},
        {"fretless-bass", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Fretless bass")},
        {"ukulele", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Ukulele")},
        {"mandolin", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Mandolin")},
        {"banjo", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Banjo")},
        {"lute", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lute")},
        {"shamisen", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Shamisen")},
        {"lyre", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Lyre")},
        {"harp", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Harp")},
        {"drums", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Drums")},
        {"cymbal", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Cymbal")},
        {"tom", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tom")},
        {"drum-machine", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Drum machine")},
        {"bell", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bell")},
        {"chimes", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Chimes")},
        {"claves", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Claves")},
        {"cowbell", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Cowbell")},
        {"chromatic-percussion",
         QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Chromatic percussion")},
        {"vibraphone", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Vibraphone")},
        {"taiko", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Taiko drum")},
        {"timpani", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Timpani")},
        {"kalimba", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Kalimba")},
        {"piano", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Piano")},
        {"electric-piano", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Electric piano")},
        {"organ", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Organ")},
        {"harmonica", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Harmonica")},
        {"accordion", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Accordion")},
        {"synth", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Synthesizer")},
        {"voice", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Voice")},
        {"choir", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Choir")},
        {"violin", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Violin")},
        {"viola", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Viola")},
        {"cello", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Cello")},
        {"contrabass", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Contrabass")},
        {"string-ensemble", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "String ensemble")},
        {"french-horn", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Horn in F")},
        {"trumpet", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Trumpet")},
        {"tuba", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tuba")},
        {"trombone", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Trombone")},
        {"brass-section", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Brass section")},
        {"flute", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Flute")},
        {"clarinet", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Clarinet")},
        {"bassoon", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Bassoon")},
        {"oboe", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Oboe")},
        {"recorder", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Recorder")},
        {"pan-flute", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Pan flute")},
        {"ocarina", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Ocarina")},
        {"saxophone", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Alto saxophone")},
        {"tenor-sax", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Tenor saxophone")},
        {"baritone-sax", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Baritone saxophone")},
        {"soprano-sax", QT_TRANSLATE_NOOP("ghostnote::app::GeneralMidi", "Soprano saxophone")},
    }};
    QVariantList list;
    list.reserve(static_cast<qsizetype>(kIcons.size()));
    for (const IconEntry& item : kIcons) {
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromLatin1(item.id)},
                                {QStringLiteral("name"), translated(item.name)}});
    }
    return list;
}

} // namespace ghostnote::app
