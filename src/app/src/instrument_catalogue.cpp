// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_catalogue.hpp"

#include <ghostnote/core/tuning.hpp>

#include "command_search.hpp"
#include "general_midi.hpp"
#include "score_common.hpp"
#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr char kContext[] = "ghostnote::app::InstrumentCatalogue";

struct LabelEntry {
    std::string_view id;
    const char* text;
};

struct AliasText {
    const char* text;
    const char* disambiguation;
};

struct AliasEntry {
    std::string_view id;
    AliasText aliases;
};

constexpr std::array<const char*, 9> kFamilyLabels{
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Guitars"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Basses"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Keyboards"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Percussion"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Strings"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Winds"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Brass"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Voices"),
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Folk"),
};

constexpr std::array kPresetNames{
    LabelEntry{"electric-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric guitar")},
    LabelEntry{"distortion-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Distortion guitar")},
    LabelEntry{"acoustic-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Acoustic guitar")},
    LabelEntry{"classical-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Classical guitar")},
    LabelEntry{"seven-string-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "7-string guitar")},
    LabelEntry{"eight-string-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "8-string guitar")},
    LabelEntry{"jazz-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Jazz guitar")},
    LabelEntry{"twelve-string-guitar",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "12-string guitar")},
    LabelEntry{"electric-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric bass")},
    LabelEntry{"five-string-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "5-string bass")},
    LabelEntry{"six-string-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "6-string bass")},
    LabelEntry{"fretless-bass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Fretless bass")},
    LabelEntry{"piano", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Piano")},
    LabelEntry{"electric-piano",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Electric piano")},
    LabelEntry{"organ", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Organ")},
    LabelEntry{"synth", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Synthesizer")},
    LabelEntry{"harpsichord",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Harpsichord")},
    LabelEntry{"accordion", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Accordion")},
    LabelEntry{"drum-kit", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Drums")},
    LabelEntry{"drum-machine",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Drum machine")},
    LabelEntry{"timpani", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Timpani")},
    LabelEntry{"xylophone", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Xylophone")},
    LabelEntry{"marimba", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Marimba")},
    LabelEntry{"vibraphone",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Vibraphone")},
    LabelEntry{"glockenspiel",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Glockenspiel")},
    LabelEntry{"tubular-bells",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Tubular bells")},
    LabelEntry{"kalimba", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Kalimba")},
    LabelEntry{"violin", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Violin")},
    LabelEntry{"viola", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Viola")},
    LabelEntry{"cello", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Cello")},
    LabelEntry{"contrabass",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Contrabass")},
    LabelEntry{"string-ensemble",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "String ensemble")},
    LabelEntry{"harp", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Harp")},
    LabelEntry{"flute", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Flute")},
    LabelEntry{"piccolo", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Piccolo")},
    LabelEntry{"recorder", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Recorder")},
    LabelEntry{"clarinet",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Clarinet in B-flat")},
    LabelEntry{"oboe", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Oboe")},
    LabelEntry{"english-horn",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "English horn")},
    LabelEntry{"bassoon", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Bassoon")},
    LabelEntry{"soprano-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Soprano saxophone")},
    LabelEntry{"alto-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Alto saxophone")},
    LabelEntry{"tenor-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Tenor saxophone")},
    LabelEntry{"baritone-sax",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Baritone saxophone")},
    LabelEntry{"harmonica", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Harmonica")},
    LabelEntry{"pan-flute", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Pan flute")},
    LabelEntry{"ocarina", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Ocarina")},
    LabelEntry{"trumpet",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Trumpet in B-flat")},
    LabelEntry{"french-horn",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Horn in F")},
    LabelEntry{"trombone", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Trombone")},
    LabelEntry{"tuba", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Tuba")},
    LabelEntry{"cornet",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Cornet in B-flat")},
    LabelEntry{"brass-section",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Brass section")},
    LabelEntry{"voice", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Voice")},
    LabelEntry{"choir", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Choir")},
    LabelEntry{"ukulele", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Ukulele")},
    LabelEntry{"mandolin", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Mandolin")},
    LabelEntry{"banjo", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Banjo")},
};

constexpr std::array kPresetAliases{
    AliasEntry{
        "electric-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "guitar, clean guitar, lead guitar, rhythm guitar, 6-string guitar",
                           "search aliases")},
    AliasEntry{
        "distortion-guitar",
        QT_TRANSLATE_NOOP3(
            "ghostnote::app::InstrumentCatalogue",
            "overdrive guitar, overdriven guitar, rock guitar, metal guitar, distorted guitar",
            "search aliases")},
    AliasEntry{"acoustic-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "acoustic, steel guitar, steel-string guitar, folk guitar",
                                  "search aliases")},
    AliasEntry{"classical-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "nylon guitar, nylon-string guitar, spanish guitar, nylon",
                                  "search aliases")},
    AliasEntry{
        "seven-string-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "7 string guitar, seven string guitar, 7-string, extended range guitar",
                           "search aliases")},
    AliasEntry{
        "eight-string-guitar",
        QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                           "8 string guitar, eight string guitar, 8-string, extended range guitar",
                           "search aliases")},
    AliasEntry{"jazz-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "hollow body guitar, semi-hollow guitar, archtop guitar",
                                  "search aliases")},
    AliasEntry{"twelve-string-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "12 string guitar, twelve string guitar, 12-string",
                                  "search aliases")},
    AliasEntry{"electric-bass", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                   "bass, bass guitar, 4-string bass, finger bass",
                                                   "search aliases")},
    AliasEntry{"five-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "5 string bass, five string bass, 5-string", "search aliases")},
    AliasEntry{"six-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "6 string bass, six string bass, 6-string", "search aliases")},
    AliasEntry{"fretless-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "fretless, fretless electric bass", "search aliases")},
    AliasEntry{"piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "grand piano, acoustic piano, keyboard, keys", "search aliases")},
    AliasEntry{"electric-piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "e-piano, ep, rhodes, wurlitzer, keys", "search aliases")},
    AliasEntry{"organ",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "hammond, drawbar organ, rock organ, keys", "search aliases")},
    AliasEntry{"synth",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "synthesiser, synth lead, moog, keyboard", "search aliases")},
    AliasEntry{"harpsichord", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                 "cembalo, baroque keyboard", "search aliases")},
    AliasEntry{"accordion", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "squeezebox, keys", "search aliases")},
    AliasEntry{"drum-kit",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "drum kit, drum set, kit, percussion", "search aliases")},
    AliasEntry{"drum-machine",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "808, 909, electronic drums, beat box", "search aliases")},
    AliasEntry{"timpani",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "kettledrums, orchestral percussion", "search aliases")},
    AliasEntry{"xylophone", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "mallets, orchestral percussion", "search aliases")},
    AliasEntry{"marimba", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "mallets, orchestral percussion", "search aliases")},
    AliasEntry{"vibraphone", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                "vibes, mallets", "search aliases")},
    AliasEntry{"glockenspiel", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                  "bells, mallets", "search aliases")},
    AliasEntry{"tubular-bells", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                   "chimes, orchestral bells", "search aliases")},
    AliasEntry{"kalimba", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "thumb piano, mbira, sanza", "search aliases")},
    AliasEntry{"violin", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                            "fiddle, bowed strings", "search aliases")},
    AliasEntry{"viola", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "alto strings, bowed strings", "search aliases")},
    AliasEntry{"cello", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "violoncello, bowed strings", "search aliases")},
    AliasEntry{"contrabass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "double bass, upright bass, string bass", "search aliases")},
    AliasEntry{"string-ensemble",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "string section, orchestral strings, strings", "search aliases")},
    AliasEntry{"harp", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                          "concert harp, plucked strings", "search aliases")},
    AliasEntry{"flute", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "concert flute, woodwind", "search aliases")},
    AliasEntry{"piccolo", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "small flute, woodwind", "search aliases")},
    AliasEntry{"recorder", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "block flute, woodwind", "search aliases")},
    AliasEntry{"clarinet", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "clarinet, bb clarinet, b-flat clarinet, woodwind",
                                              "search aliases")},
    AliasEntry{"oboe", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                          "double reed, woodwind", "search aliases")},
    AliasEntry{"english-horn",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "cor anglais, double reed, woodwind", "search aliases")},
    AliasEntry{"bassoon", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "double reed, woodwind", "search aliases")},
    AliasEntry{"soprano-sax",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "soprano sax, bb sax, saxophone, sax", "search aliases")},
    AliasEntry{"alto-sax", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "alto sax, eb sax, e-flat sax, saxophone, sax",
                                              "search aliases")},
    AliasEntry{"tenor-sax", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "tenor sax, bb sax, b-flat sax, saxophone, sax",
                                               "search aliases")},
    AliasEntry{"baritone-sax", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                  "baritone sax, bari sax, eb sax, saxophone, sax",
                                                  "search aliases")},
    AliasEntry{"harmonica", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "blues harp, mouth organ", "search aliases")},
    AliasEntry{"pan-flute", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                               "pan pipes, panpipes, siku", "search aliases")},
    AliasEntry{"ocarina", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "vessel flute",
                                             "search aliases")},
    AliasEntry{"trumpet",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "trumpet, bb trumpet, b-flat trumpet, horn", "search aliases")},
    AliasEntry{"french-horn", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                 "french horn, f horn, horn", "search aliases")},
    AliasEntry{"trombone", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                              "tenor trombone, slide trombone", "search aliases")},
    AliasEntry{"tuba", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                          "bass tuba, sousaphone", "search aliases")},
    AliasEntry{"cornet", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                            "bb cornet, b-flat cornet, horn", "search aliases")},
    AliasEntry{"brass-section",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "horn section, brass ensemble, horns", "search aliases")},
    AliasEntry{"voice",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "vocal, vocals, lead vocal, singer, singing", "search aliases")},
    AliasEntry{"choir",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                  "chorus, vocal ensemble, backing vocals", "search aliases")},
    AliasEntry{"ukulele", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                             "uke, soprano ukulele", "search aliases")},
    AliasEntry{"mandolin", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "mando",
                                              "search aliases")},
    AliasEntry{"banjo", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                           "5-string banjo, five-string banjo", "search aliases")},
};

// The name a score writes from the second system on.
constexpr std::array kPresetShortNames{
    AliasEntry{"electric-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "E.Gtr.", "abbreviation")},
    AliasEntry{"distortion-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Dist.", "abbreviation")},
    AliasEntry{"acoustic-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "A.Gtr.", "abbreviation")},
    AliasEntry{"classical-guitar", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                      "Cl.Gtr.", "abbreviation")},
    AliasEntry{"seven-string-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Gtr. 7", "abbreviation")},
    AliasEntry{"eight-string-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Gtr. 8", "abbreviation")},
    AliasEntry{"jazz-guitar",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "J.Gtr.", "abbreviation")},
    AliasEntry{"twelve-string-guitar", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue",
                                                          "Gtr. 12", "abbreviation")},
    AliasEntry{"electric-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Bass", "abbreviation")},
    AliasEntry{"five-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Bass 5", "abbreviation")},
    AliasEntry{"six-string-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Bass 6", "abbreviation")},
    AliasEntry{"fretless-bass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Fretl.", "abbreviation")},
    AliasEntry{"piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Pno.", "abbreviation")},
    AliasEntry{"electric-piano",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "E.Pno.", "abbreviation")},
    AliasEntry{"organ",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Org.", "abbreviation")},
    AliasEntry{"synth",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Synth.", "abbreviation")},
    AliasEntry{"harpsichord",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Hpsd.", "abbreviation")},
    AliasEntry{"accordion",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Acc.", "abbreviation")},
    AliasEntry{"drum-kit",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Dr.", "abbreviation")},
    AliasEntry{"drum-machine",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Dr.M.", "abbreviation")},
    AliasEntry{"timpani",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Timp.", "abbreviation")},
    AliasEntry{"xylophone",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Xyl.", "abbreviation")},
    AliasEntry{"marimba",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Mar.", "abbreviation")},
    AliasEntry{"vibraphone",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Vib.", "abbreviation")},
    AliasEntry{"glockenspiel",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Glock.", "abbreviation")},
    AliasEntry{"tubular-bells",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "T.B.", "abbreviation")},
    AliasEntry{"kalimba",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Kal.", "abbreviation")},
    AliasEntry{"violin",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Vln.", "abbreviation")},
    AliasEntry{"viola",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Vla.", "abbreviation")},
    AliasEntry{"cello",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Vc.", "abbreviation")},
    AliasEntry{"contrabass",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Cb.", "abbreviation")},
    AliasEntry{"string-ensemble",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Str.", "abbreviation")},
    AliasEntry{"harp",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Hp.", "abbreviation")},
    AliasEntry{"flute",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Fl.", "abbreviation")},
    AliasEntry{"piccolo",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Picc.", "abbreviation")},
    AliasEntry{"recorder",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Rec.", "abbreviation")},
    AliasEntry{"clarinet",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Cl.", "abbreviation")},
    AliasEntry{"oboe",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Ob.", "abbreviation")},
    AliasEntry{"english-horn",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "E.H.", "abbreviation")},
    AliasEntry{"bassoon",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Bsn.", "abbreviation")},
    AliasEntry{"soprano-sax",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "S.Sax.", "abbreviation")},
    AliasEntry{"alto-sax",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "A.Sax.", "abbreviation")},
    AliasEntry{"tenor-sax",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "T.Sax.", "abbreviation")},
    AliasEntry{"baritone-sax",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "B.Sax.", "abbreviation")},
    AliasEntry{"harmonica",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Harm.", "abbreviation")},
    AliasEntry{"pan-flute", QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Pan Fl.",
                                               "abbreviation")},
    AliasEntry{"ocarina",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Oc.", "abbreviation")},
    AliasEntry{"trumpet",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Tpt.", "abbreviation")},
    AliasEntry{"french-horn",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Hn.", "abbreviation")},
    AliasEntry{"trombone",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Tbn.", "abbreviation")},
    AliasEntry{"tuba",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Tba.", "abbreviation")},
    AliasEntry{"cornet",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Cnt.", "abbreviation")},
    AliasEntry{"brass-section",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Brs.", "abbreviation")},
    AliasEntry{"voice",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Voice", "abbreviation")},
    AliasEntry{"choir",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Choir", "abbreviation")},
    AliasEntry{"ukulele",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Uke.", "abbreviation")},
    AliasEntry{"mandolin",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Mand.", "abbreviation")},
    AliasEntry{"banjo",
               QT_TRANSLATE_NOOP3("ghostnote::app::InstrumentCatalogue", "Bjo.", "abbreviation")},
};

// What each family is told by, whole instruments: InstrumentFamily's order.
constexpr std::array kFamilyIcons{
    "guitar_full_strat", "bass_full", "piano", "drums", "violin",
    "saxophone",         "trumpet",   "voice", "banjo",
};
static_assert(kFamilyIcons.size() == kFamilyLabels.size());

// The drawings that the kind and the sound alone do not tell.
constexpr std::array kPresetIcons{
    LabelEntry{"twelve-string-guitar", "twelve-string-guitar"},
    LabelEntry{"drum-machine", "drum-machine"},
    LabelEntry{"cornet", "cornet"},
};

// What a tuning is called among those of its instrument, by its id without the
// instrument's: "drop-d" of "guitar-drop-d".
constexpr std::array kTuningNames{
    LabelEntry{"drop-d", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Drop D")},
    LabelEntry{"half-step-down",
               QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Half a step down")},
    LabelEntry{"dadgad", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "DADGAD")},
    LabelEntry{"open-g", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Open G")},
    LabelEntry{"open-d", QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Open D")},
};
constexpr const char* kStandardTuning =
    QT_TRANSLATE_NOOP("ghostnote::app::InstrumentCatalogue", "Standard");

// Canonical Spanish family labels and preset names/aliases kept alongside
// English core names so bilingual alias search works regardless of active UI
// language.
constexpr std::array<const char*, 9> kSpanishFamilyLabels{
    "Guitarras", "Bajos", "Teclados", "Percusión", "Cuerdas", "Vientos", "Metales", "Voces", "Folk",
};

constexpr std::array kSpanishPresetTerms{
    LabelEntry{"electric-guitar",
               "Guitarra eléctrica, guitarra, guitarra limpia, guitarra solista, guitarra rítmica, "
               "guitarra de 6 cuerdas"},
    LabelEntry{"distortion-guitar",
               "Guitarra con distorsión, guitarra saturada, guitarra rock, guitarra metal, "
               "distorsión, overdrive"},
    LabelEntry{"acoustic-guitar", "Guitarra acústica, acústica, cuerdas de acero, guitarra folk"},
    LabelEntry{"classical-guitar",
               "Guitarra clásica, guitarra española, guitarra de nailon, nailon, criolla"},
    LabelEntry{
        "seven-string-guitar",
        "Guitarra de 7 cuerdas, guitarra 7 cuerdas, siete cuerdas, 7 cuerdas, rango extendido"},
    LabelEntry{
        "eight-string-guitar",
        "Guitarra de 8 cuerdas, guitarra 8 cuerdas, ocho cuerdas, 8 cuerdas, rango extendido"},
    LabelEntry{"jazz-guitar", "Guitarra de jazz, guitarra de caja, semicaja"},
    LabelEntry{"twelve-string-guitar", "Guitarra de 12 cuerdas, doce cuerdas, 12 cuerdas"},
    LabelEntry{"electric-bass", "Bajo eléctrico, bajo, bajo de 4 cuerdas, bajo con dedos"},
    LabelEntry{"five-string-bass", "Bajo de 5 cuerdas, bajo 5 cuerdas, cinco cuerdas, 5 cuerdas"},
    LabelEntry{"six-string-bass", "Bajo de 6 cuerdas, bajo 6 cuerdas, seis cuerdas, 6 cuerdas"},
    LabelEntry{"fretless-bass",
               "Bajo sin trastes, sin trastes, bajo eléctrico sin trastes, fretless"},
    LabelEntry{"piano", "Piano, piano de cola, piano acústico, teclado, teclas"},
    LabelEntry{"electric-piano", "Piano eléctrico, teclado eléctrico, rhodes, wurlitzer, teclas"},
    LabelEntry{"organ", "Órgano, hammond, órgano de tubos, órgano rock, teclas"},
    LabelEntry{"synth", "Sintetizador, sinte, teclado"},
    LabelEntry{"harpsichord", "Clavecín, clave, teclado barroco"},
    LabelEntry{"accordion", "Acordeón, fuelle, teclas"},
    LabelEntry{"drum-kit", "Batería, kit de batería, set de batería, percusión, tambores"},
    LabelEntry{"drum-machine", "Caja de ritmos, batería electrónica, ritmos"},
    LabelEntry{"timpani", "Timbales, percusión de orquesta"},
    LabelEntry{"xylophone", "Xilófono, xilofón, láminas"},
    LabelEntry{"marimba", "Marimba, láminas"},
    LabelEntry{"vibraphone", "Vibráfono, láminas"},
    LabelEntry{"glockenspiel", "Glockenspiel, campanólogo, lira, láminas"},
    LabelEntry{"tubular-bells", "Campanas tubulares, campanas de orquesta"},
    LabelEntry{"kalimba", "Kalimba, piano de pulgar"},
    LabelEntry{"violin", "Violín, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"viola", "Viola, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"cello", "Violonchelo, chelo, cello, cuerda frotada, cuerdas frotadas"},
    LabelEntry{"contrabass", "Contrabajo, bajo acústico, contrabajo acústico, cuerda frotada"},
    LabelEntry{"string-ensemble", "Conjunto de cuerdas, sección de cuerdas, orquesta, violines"},
    LabelEntry{"harp", "Arpa, cuerda pulsada"},
    LabelEntry{"flute", "Flauta, flauta travesera, viento madera"},
    LabelEntry{"piccolo", "Flautín, flauta piccolo, viento madera"},
    LabelEntry{"recorder", "Flauta dulce, flauta de pico, viento madera"},
    LabelEntry{"clarinet", "Clarinete en si bemol, clarinete, clarinete en sib, viento madera"},
    LabelEntry{"oboe", "Oboe, doble lengüeta, viento madera"},
    LabelEntry{"english-horn", "Corno inglés, doble lengüeta, viento madera"},
    LabelEntry{"bassoon", "Fagot, doble lengüeta, viento madera"},
    LabelEntry{"soprano-sax", "Saxofón soprano, saxo soprano, saxo en sib, saxofón, saxo"},
    LabelEntry{"alto-sax", "Saxofón alto, saxo alto, saxo en mib, saxofón, saxo"},
    LabelEntry{"tenor-sax", "Saxofón tenor, saxo tenor, saxo en sib, saxofón, saxo"},
    LabelEntry{"baritone-sax", "Saxofón barítono, saxo barítono, saxo en mib, saxofón, saxo"},
    LabelEntry{"harmonica", "Armónica, armónica de blues"},
    LabelEntry{"pan-flute", "Flauta de pan, zampoña, siringa"},
    LabelEntry{"ocarina", "Ocarina"},
    LabelEntry{"trumpet", "Trompeta en si bemol, trompeta, trompeta en sib, metal"},
    LabelEntry{"french-horn", "Trompa en fa, corno francés, trompa, corno en fa"},
    LabelEntry{"trombone", "Trombón, trombón tenor, trombón de varas"},
    LabelEntry{"tuba", "Tuba, tuba baja, helicón, sousafón"},
    LabelEntry{"cornet", "Corneta en si bemol, corneta, corneta en sib, metal"},
    LabelEntry{"brass-section", "Sección de metales, metales, vientos"},
    LabelEntry{"voice", "Voz, vocal, voz principal, cantante, canto"},
    LabelEntry{"choir", "Coro, coros, conjunto vocal, voces de acompañamiento"},
    LabelEntry{"ukulele", "Ukelele, uke, ukelele soprano"},
    LabelEntry{"mandolin", "Mandolina, bandurria"},
    LabelEntry{"banjo", "Banjo, banjo de 5 cuerdas, banyo"},
};

QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

void appendUniqueAlias(QStringList& out, QStringList& foldedSeen, const QString& raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    const QString folded = foldForSearch(trimmed);
    if (folded.isEmpty() || foldedSeen.contains(folded)) {
        return;
    }
    foldedSeen.append(folded);
    out.append(trimmed);
}

// The id of a tuning without its instrument's: "drop-d", "7"; "" is the
// standard one.
std::string_view tuningVariant(std::string_view id) {
    const auto dash = id.find('-');
    return dash == std::string_view::npos ? std::string_view() : id.substr(dash + 1);
}

bool sameInstrument(std::string_view a, std::string_view b) {
    return a.substr(0, a.find('-')) == b.substr(0, b.find('-'));
}

// ---- Search ---------------------------------------------------------------

using Words = QStringList;

Words wordsOf(const QString& text) {
    return foldForSearch(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

/// A tuning found by its name: "drop d".
struct TuningWords {
    QString id;
    Words words;
};

/// What one instrument, or one sound, is found by.
struct Entry {
    const core::InstrumentPreset* preset = nullptr;
    Words name;   ///< of the name as it is shown
    Words others; ///< of every other name, in English and in Spanish
    Words family;
    std::vector<TuningWords> tunings{};
    bool sound = false;
};

template <typename Table>
QString textOf(const Table& table, std::string_view id) {
    const auto found = std::ranges::find(table, id, [](const auto& entry) { return entry.id; });
    if (found == table.end()) {
        return {};
    }
    if constexpr (requires { found->aliases; }) {
        return QString::fromUtf8(found->aliases.text);
    } else {
        return QString::fromUtf8(found->text);
    }
}

Entry instrumentEntry(const core::InstrumentPreset& preset) {
    const auto family = static_cast<std::size_t>(preset.family);
    Entry entry{.preset = &preset,
                .name = wordsOf(instrumentPresetName(preset.id)),
                .others = wordsOf(qstring(preset.id) + u' ' + qstring(preset.name) + u' ' +
                                  textOf(kPresetAliases, preset.id) + u' ' +
                                  textOf(kSpanishPresetTerms, preset.id) + u' ' +
                                  instrumentPresetAliases(preset.id).join(u' ')),
                .family = wordsOf(instrumentFamilyLabel(preset.family) + u' ' +
                                  qstring(core::instrumentFamilyName(preset.family)) + u' ' +
                                  QString::fromUtf8(kSpanishFamilyLabels.at(family)))};
    if (preset.tuningPreset.empty()) {
        return entry;
    }
    const int strings = core::defaultStringCount(preset);
    for (const std::string_view id : core::Tuning::presetNames()) {
        const std::string_view variant = tuningVariant(id);
        if (!sameInstrument(id, preset.tuningPreset) ||
            std::ranges::find(kTuningNames, variant, &LabelEntry::id) == kTuningNames.end() ||
            core::Tuning::preset(id)->stringCount() != strings) {
            continue;
        }
        entry.tunings.push_back(
            {.id = qstring(id), .words = wordsOf(tuningName(id) + u' ' + qstring(variant))});
    }
    return entry;
}

Entry soundEntry(const core::InstrumentPreset& preset) {
    return {.preset = &preset,
            .name = wordsOf(soundName(preset.midiProgram)),
            .others = wordsOf(qstring(preset.name) + u' ' + soundFamily(preset.midiProgram) + u' ' +
                              qstring(core::generalMidiFamily(preset.midiProgram)) +
                              QStringLiteral(" general midi")),
            .family = {QStringLiteral("midi")},
            .sound = true};
}

/// Every entry in the language shown, made again when that changes: the names
/// are folded once, not on each key.
const std::vector<Entry>& entries() {
    static QString language;
    static std::vector<Entry> made;
    const QString now = instrumentFamilyLabel(core::InstrumentFamily::Guitars) + soundName(0);
    if (made.empty() || language != now) {
        language = now;
        made.clear();
        for (const core::InstrumentPreset& preset : core::instrumentPresets()) {
            made.push_back(instrumentEntry(preset));
        }
        // A sound that an instrument has already is found as that one.
        for (const core::InstrumentPreset& preset : core::soundPresets()) {
            if (!std::ranges::contains(core::instrumentPresets(), preset.midiProgram,
                                       [](const core::InstrumentPreset& instrument) {
                                           return instrument.kind ==
                                                          core::InstrumentKind::Percussion
                                                      ? -1
                                                      : instrument.midiProgram;
                                       })) {
                made.push_back(soundEntry(preset));
            }
        }
    }
    return made;
}

/// Whether the words are one slip apart: a letter changed, left out, put in, or
/// two swapped.
bool isSlip(QStringView a, QStringView b) {
    if (a.size() > b.size()) {
        std::swap(a, b);
    }
    if (b.size() - a.size() > 1) {
        return false;
    }
    qsizetype at = 0;
    while (at < a.size() && a[at] == b[at]) {
        ++at;
    }
    if (a.size() < b.size()) {
        return a.sliced(at) == b.sliced(at + 1);
    }
    if (at == a.size() || a.sliced(at + 1) == b.sliced(at + 1)) {
        return true;
    }
    return at + 1 < a.size() && a[at] == b[at + 1] && a[at + 1] == b[at] &&
           a.sliced(at + 2) == b.sliced(at + 2);
}

/// How well `typed` names `entry`: 0 when a word of it is nowhere there. Slips
/// count only when `loose`.
double scoreOf(const Entry& entry, const Words& typed, bool loose) {
    constexpr qsizetype kLongWord = 4; // shorter ones are slips of too much
    double total = 0.0;
    bool whole = true; // every word as it was typed
    for (const QString& word : typed) {
        const auto starts = [&word](const QString& other) {
            return other.startsWith(word);
        };
        const auto slips = [&word](const QString& other) {
            return isSlip(word, other) || isSlip(word, QStringView(other).left(word.size()));
        };
        const auto inAny = [&](const auto& matches) {
            return std::ranges::any_of(entry.name, matches) ||
                   std::ranges::any_of(entry.others, matches) ||
                   std::ranges::any_of(entry.family, matches);
        };
        const auto first = std::ranges::find_if(entry.name, starts);
        whole = whole && (entry.name.contains(word) || entry.others.contains(word) ||
                          entry.family.contains(word));
        if (const qsizetype at = entry.name.indexOf(word); at >= 0) {
            total += at == 0 ? 100 : 80;
        } else if (first != entry.name.end()) {
            total += first == entry.name.begin() ? 75 : 60;
        } else if (entry.others.contains(word) || entry.family.contains(word)) {
            total += 45;
        } else if (inAny(starts)) {
            total += 30;
        } else if (loose && word.size() >= kLongWord && inAny(slips)) {
            total += 10;
        } else {
            return 0.0;
        }
    }
    // "double bass" is the contrabass, not the double reed called bassoon.
    double score = total / static_cast<double>(typed.size()) + (whole ? 30 : 0);
    // "guitarras" asks for all of them.
    if (typed.size() == 1 && typed.front().size() >= kLongWord &&
        std::ranges::any_of(entry.family,
                            [&](const QString& word) { return word.startsWith(typed.front()); })) {
        score += 80;
    }
    return score;
}

struct Hit {
    double score = 0.0;
    const Entry* entry = nullptr;
    QString tuning{};
};

/// "drop d", "guitarra dadgad": the instrument already in that tuning.
void addTunings(std::vector<Hit>& hits, const Entry& entry, const Words& typed, double order) {
    struct Found {
        const TuningWords* tuning;
        qsizetype words;
        Words rest;
    };
    std::vector<Found> found;
    qsizetype most = 0;
    for (const TuningWords& tuning : entry.tunings) {
        Words rest;
        bool told = false; // by more than a letter or an article
        for (const QString& word : typed) {
            if (std::ranges::any_of(tuning.words, [&word](const QString& other) {
                    return other == word || (word.size() > 2 && other.startsWith(word));
                })) {
                told = told || word.size() > 3;
            } else {
                rest.append(word);
            }
        }
        if (told) {
            const qsizetype used = typed.size() - rest.size();
            most = std::max(most, used);
            found.push_back({.tuning = &tuning, .words = used, .rest = std::move(rest)});
        }
    }
    for (const Found& match : found) {
        if (match.words < most) {
            continue;
        }
        const double score = match.rest.isEmpty() ? 50.0 : scoreOf(entry, match.rest, false);
        if (score > 0.0) {
            hits.push_back(
                {.score = score + 30.0 - order, .entry = &entry, .tuning = match.tuning->id});
        }
    }
}

} // namespace

QString instrumentFamilyLabel(core::InstrumentFamily family) {
    const auto index = static_cast<std::size_t>(family);
    if (index >= kFamilyLabels.size()) {
        return {};
    }
    return QCoreApplication::translate(kContext, kFamilyLabels[index]);
}

QString instrumentPresetName(std::string_view id) {
    if (const auto found = std::ranges::find(kPresetNames, id, &LabelEntry::id);
        found != kPresetNames.end()) {
        return QCoreApplication::translate(kContext, found->text);
    }
    if (const core::InstrumentPreset* preset = core::findInstrumentPreset(id)) {
        return isSound(*preset) ? soundName(preset->midiProgram) : qstring(preset->name);
    }
    return qstring(id);
}

QString instrumentPresetShortName(std::string_view id) {
    if (const auto found = std::ranges::find(kPresetShortNames, id, &AliasEntry::id);
        found != kPresetShortNames.end()) {
        return QCoreApplication::translate(kContext, found->aliases.text,
                                           found->aliases.disambiguation);
    }
    constexpr qsizetype kShortEnough = 8;
    const QString name = instrumentPresetName(id);
    return name.size() < kShortEnough ? name : name.left(4).trimmed() + u'.';
}

QString instrumentPresetIcon(const core::InstrumentPreset& preset) {
    if (const auto found = std::ranges::find(kPresetIcons, preset.id, &LabelEntry::id);
        found != kPresetIcons.end()) {
        return QString::fromLatin1(found->text);
    }
    return instrumentIcon(preset.kind, preset.midiProgram, preset.clefs[0],
                          core::defaultStringCount(preset));
}

bool isSound(const core::InstrumentPreset& preset) {
    return !std::ranges::contains(core::instrumentPresets(), preset.id,
                                  &core::InstrumentPreset::id);
}

QString openStrings(const core::Tuning& tuning) {
    QString text;
    for (int string = tuning.stringCount(); string >= 1; --string) {
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                pitchName(tuning.openString(string));
    }
    return text;
}

QStringList instrumentPresetAliases(std::string_view id) {
    QStringList aliases;
    QStringList foldedSeen;
    if (const auto found = std::ranges::find(kPresetAliases, id, &AliasEntry::id);
        found != kPresetAliases.end()) {
        const QString translated = QCoreApplication::translate(kContext, found->aliases.text,
                                                               found->aliases.disambiguation);
        for (const QString& part : translated.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            appendUniqueAlias(aliases, foldedSeen, part);
        }
    }
    if (const core::InstrumentPreset* preset = core::findInstrumentPreset(id)) {
        for (const std::string_view alias : preset->aliases) {
            appendUniqueAlias(aliases, foldedSeen, qstring(alias));
        }
    }
    return aliases;
}

QVariantMap instrumentCatalogueEntry(const core::InstrumentPreset& preset) {
    const bool sound = isSound(preset);
    return QVariantMap{
        {QStringLiteral("id"), qstring(preset.id)},
        {QStringLiteral("name"), instrumentPresetName(preset.id)},
        {QStringLiteral("family"),
         sound ? QStringLiteral("midi") : qstring(core::nameOf(preset.family))},
        {QStringLiteral("group"),
         sound ? soundFamily(preset.midiProgram) : instrumentFamilyLabel(preset.family)},
        {QStringLiteral("icon"), instrumentPresetIcon(preset)},
        {QStringLiteral("tuning"), QString()},
        {QStringLiteral("detail"), QString()},
    };
}

QVariantMap instrumentCataloguePreset(QStringView id) {
    const std::string utf8 = id.toUtf8().toStdString();
    const core::InstrumentPreset* preset = core::findInstrumentPreset(utf8);
    return preset != nullptr ? instrumentCatalogueEntry(*preset) : QVariantMap{};
}

QVariantList instrumentCatalogueFamilies() {
    QVariantList families;
    for (const core::InstrumentFamilyInfo& info : core::instrumentFamilies()) {
        families.append(QVariantMap{
            {QStringLiteral("id"), qstring(info.id)},
            {QStringLiteral("name"), instrumentFamilyLabel(info.family)},
            {QStringLiteral("icon"),
             QString::fromLatin1(kFamilyIcons.at(static_cast<std::size_t>(info.family)))},
        });
    }
    return families;
}

QVariantList instrumentCatalogueFamily(const QString& id) {
    QVariantList entries;
    if (id == u"midi") {
        for (const core::InstrumentPreset& preset : core::soundPresets()) {
            entries.append(instrumentCatalogueEntry(preset));
        }
        return entries;
    }
    const auto family = core::parseName<core::InstrumentFamily>(id.toStdString());
    for (const core::InstrumentPreset& preset : core::instrumentPresets()) {
        if (family == preset.family) {
            entries.append(instrumentCatalogueEntry(preset));
        }
    }
    return entries;
}

QString tuningName(std::string_view id) {
    if (id.empty()) {
        return {};
    }
    const std::string_view variant = tuningVariant(id == "banjo" ? "banjo-open-g" : id);
    const auto found = std::ranges::find(kTuningNames, variant, &LabelEntry::id);
    return QCoreApplication::translate(kContext,
                                       found == kTuningNames.end() ? kStandardTuning : found->text);
}

QString tuningId(const core::Tuning& tuning) {
    const auto soundsAsIn = [&tuning](std::string_view id) {
        const core::Tuning preset = *core::Tuning::preset(id);
        if (preset.stringCount() != tuning.stringCount()) {
            return false;
        }
        for (int string = 1; string <= tuning.stringCount(); ++string) {
            if (!preset.openString(string).isEnharmonicWith(tuning.openString(string))) {
                return false;
            }
        }
        return true;
    };
    const auto ids = core::Tuning::presetNames();
    const auto found = std::ranges::find_if(ids, soundsAsIn);
    return found == ids.end() ? QString() : qstring(*found);
}

QVariantList searchInstrumentCatalogue(const QString& query) {
    constexpr std::size_t kMost = 24;
    static const Words kSmall{QStringLiteral("de"),  QStringLiteral("en"), QStringLiteral("con"),
                              QStringLiteral("a"),   QStringLiteral("la"), QStringLiteral("el"),
                              QStringLiteral("y"),   QStringLiteral("of"), QStringLiteral("in"),
                              QStringLiteral("the"), QStringLiteral("and")};
    Words typed = wordsOf(query);
    typed.removeIf([](const QString& word) { return kSmall.contains(word); });
    std::vector<Hit> hits;
    // Slips count only when nothing is called as typed.
    for (const bool loose : {false, true}) {
        double order = 0.0;
        for (const Entry& entry : entries()) {
            if (typed.isEmpty()) {
                break;
            }
            order += 0.01;
            if (const double score = scoreOf(entry, typed, loose); score > 0.0) {
                hits.push_back(
                    {.score = score + (entry.sound ? -60.0 : 20.0) - order, .entry = &entry});
            }
            addTunings(hits, entry, typed, order);
        }
        if (!hits.empty()) {
            break;
        }
    }
    std::ranges::stable_sort(hits, std::ranges::greater{}, &Hit::score);
    hits.resize(std::min(hits.size(), kMost));
    QVariantList found;
    found.reserve(static_cast<qsizetype>(hits.size()));
    for (const Hit& hit : hits) {
        QVariantMap row = instrumentCatalogueEntry(*hit.entry->preset);
        if (!hit.tuning.isEmpty()) {
            const std::string id = hit.tuning.toStdString();
            row.insert(QStringLiteral("tuning"), hit.tuning);
            row.insert(QStringLiteral("detail"),
                       QStringLiteral("%1 · %2").arg(tuningName(id),
                                                     openStrings(*core::Tuning::preset(id))));
        } else if (hit.entry->sound) {
            row.insert(QStringLiteral("detail"),
                       QCoreApplication::translate(kContext, "MIDI sound"));
        }
        found.append(row);
    }
    return found;
}

} // namespace ghostnote::app
