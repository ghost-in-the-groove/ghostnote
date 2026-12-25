// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace ghostnote::core {

namespace {

using enum InstrumentKind;

constexpr std::array<Clef, 2> treble8vb{Clef::Treble8vb, Clef::Treble8vb};
constexpr std::array<Clef, 2> treble{Clef::Treble, Clef::Treble};
constexpr std::array<Clef, 2> bass{Clef::Bass, Clef::Bass};
constexpr std::array<Clef, 2> bass8vb{Clef::Bass8vb, Clef::Bass8vb};
constexpr std::array<Clef, 2> alto{Clef::Alto, Clef::Alto};
constexpr std::array<Clef, 2> grandStaff{Clef::Treble, Clef::Bass};
constexpr std::array<Clef, 2> percussion{Clef::Percussion, Clef::Percussion};

constexpr std::array kFamilies{
    InstrumentFamilyInfo{InstrumentFamily::Guitars, "guitars", "Guitars"},
    InstrumentFamilyInfo{InstrumentFamily::Basses, "basses", "Basses"},
    InstrumentFamilyInfo{InstrumentFamily::Keyboards, "keyboards", "Keyboards"},
    InstrumentFamilyInfo{InstrumentFamily::Percussion, "percussion", "Percussion"},
    InstrumentFamilyInfo{InstrumentFamily::Strings, "strings", "Strings"},
    InstrumentFamilyInfo{InstrumentFamily::Winds, "winds", "Winds"},
    InstrumentFamilyInfo{InstrumentFamily::Brass, "brass", "Brass"},
    InstrumentFamilyInfo{InstrumentFamily::Voices, "voices", "Voices"},
    InstrumentFamilyInfo{InstrumentFamily::Folk, "folk", "Folk"},
};

// Searchable alternate names for each preset, in static storage so the
// catalogue needs no runtime allocation.
constexpr auto kAliasesElectricGuitar = std::to_array<std::string_view>(
    {"guitar", "clean guitar", "lead guitar", "rhythm guitar", "6-string guitar"});
constexpr auto kAliasesDistortionGuitar = std::to_array<std::string_view>(
    {"overdrive guitar", "overdriven guitar", "rock guitar", "metal guitar", "distorted guitar"});
constexpr auto kAliasesAcousticGuitar = std::to_array<std::string_view>(
    {"acoustic", "steel guitar", "steel-string guitar", "folk guitar"});
constexpr auto kAliasesClassicalGuitar = std::to_array<std::string_view>(
    {"nylon guitar", "nylon-string guitar", "spanish guitar", "nylon"});
constexpr auto kAliasesSevenStringGuitar = std::to_array<std::string_view>(
    {"7 string guitar", "seven string guitar", "7-string", "extended range guitar"});
constexpr auto kAliasesEightStringGuitar = std::to_array<std::string_view>(
    {"8 string guitar", "eight string guitar", "8-string", "extended range guitar"});
constexpr auto kAliasesJazzGuitar =
    std::to_array<std::string_view>({"hollow body guitar", "semi-hollow guitar", "archtop guitar"});
constexpr auto kAliasesTwelveStringGuitar =
    std::to_array<std::string_view>({"12 string guitar", "twelve string guitar", "12-string"});

constexpr auto kAliasesElectricBass =
    std::to_array<std::string_view>({"bass", "bass guitar", "4-string bass", "finger bass"});
constexpr auto kAliasesFiveStringBass =
    std::to_array<std::string_view>({"5 string bass", "five string bass", "5-string"});
constexpr auto kAliasesSixStringBass =
    std::to_array<std::string_view>({"6 string bass", "six string bass", "6-string"});
constexpr auto kAliasesFretlessBass =
    std::to_array<std::string_view>({"fretless", "fretless electric bass"});

constexpr auto kAliasesPiano =
    std::to_array<std::string_view>({"grand piano", "acoustic piano", "keyboard", "keys"});
constexpr auto kAliasesElectricPiano =
    std::to_array<std::string_view>({"e-piano", "ep", "rhodes", "wurlitzer", "keys"});
constexpr auto kAliasesOrgan =
    std::to_array<std::string_view>({"hammond", "drawbar organ", "rock organ", "keys"});
constexpr auto kAliasesSynth =
    std::to_array<std::string_view>({"synthesiser", "synth lead", "moog", "keyboard"});
constexpr auto kAliasesHarpsichord =
    std::to_array<std::string_view>({"cembalo", "baroque keyboard"});
constexpr auto kAliasesAccordion = std::to_array<std::string_view>({"squeezebox", "keys"});

constexpr auto kAliasesDrumKit =
    std::to_array<std::string_view>({"drum kit", "drum set", "kit", "percussion"});
constexpr auto kAliasesDrumMachine =
    std::to_array<std::string_view>({"808", "909", "electronic drums", "beat box"});
constexpr auto kAliasesTimpani =
    std::to_array<std::string_view>({"kettledrums", "orchestral percussion"});
constexpr auto kAliasesXylophone =
    std::to_array<std::string_view>({"mallets", "orchestral percussion"});
constexpr auto kAliasesMarimba =
    std::to_array<std::string_view>({"mallets", "orchestral percussion"});
constexpr auto kAliasesVibraphone = std::to_array<std::string_view>({"vibes", "mallets"});
constexpr auto kAliasesGlockenspiel = std::to_array<std::string_view>({"bells", "mallets"});
constexpr auto kAliasesTubularBells =
    std::to_array<std::string_view>({"chimes", "orchestral bells"});
constexpr auto kAliasesKalimba = std::to_array<std::string_view>({"thumb piano", "mbira", "sanza"});

constexpr auto kAliasesViolin = std::to_array<std::string_view>({"fiddle", "bowed strings"});
constexpr auto kAliasesViola = std::to_array<std::string_view>({"alto strings", "bowed strings"});
constexpr auto kAliasesCello = std::to_array<std::string_view>({"violoncello", "bowed strings"});
constexpr auto kAliasesContrabass =
    std::to_array<std::string_view>({"double bass", "upright bass", "string bass"});
constexpr auto kAliasesStringEnsemble =
    std::to_array<std::string_view>({"string section", "orchestral strings", "strings"});
constexpr auto kAliasesHarp = std::to_array<std::string_view>({"concert harp", "plucked strings"});

constexpr auto kAliasesFlute = std::to_array<std::string_view>({"concert flute", "woodwind"});
constexpr auto kAliasesPiccolo = std::to_array<std::string_view>({"small flute", "woodwind"});
constexpr auto kAliasesRecorder = std::to_array<std::string_view>({"block flute", "woodwind"});
constexpr auto kAliasesClarinet =
    std::to_array<std::string_view>({"clarinet", "bb clarinet", "b-flat clarinet", "woodwind"});
constexpr auto kAliasesOboe = std::to_array<std::string_view>({"double reed", "woodwind"});
constexpr auto kAliasesEnglishHorn =
    std::to_array<std::string_view>({"cor anglais", "double reed", "woodwind"});
constexpr auto kAliasesBassoon = std::to_array<std::string_view>({"double reed", "woodwind"});
constexpr auto kAliasesSopranoSax =
    std::to_array<std::string_view>({"soprano sax", "bb sax", "saxophone", "sax"});
constexpr auto kAliasesAltoSax =
    std::to_array<std::string_view>({"alto sax", "eb sax", "e-flat sax", "saxophone", "sax"});
constexpr auto kAliasesTenorSax =
    std::to_array<std::string_view>({"tenor sax", "bb sax", "b-flat sax", "saxophone", "sax"});
constexpr auto kAliasesBaritoneSax =
    std::to_array<std::string_view>({"baritone sax", "bari sax", "eb sax", "saxophone", "sax"});
constexpr auto kAliasesHarmonica = std::to_array<std::string_view>({"blues harp", "mouth organ"});
constexpr auto kAliasesPanFlute =
    std::to_array<std::string_view>({"pan pipes", "panpipes", "siku"});
constexpr auto kAliasesOcarina = std::to_array<std::string_view>({"vessel flute"});

constexpr auto kAliasesTrumpet =
    std::to_array<std::string_view>({"trumpet", "bb trumpet", "b-flat trumpet", "horn"});
constexpr auto kAliasesFrenchHorn =
    std::to_array<std::string_view>({"french horn", "f horn", "horn"});
constexpr auto kAliasesTrombone =
    std::to_array<std::string_view>({"tenor trombone", "slide trombone"});
constexpr auto kAliasesTuba = std::to_array<std::string_view>({"bass tuba", "sousaphone"});
constexpr auto kAliasesCornet =
    std::to_array<std::string_view>({"bb cornet", "b-flat cornet", "horn"});
constexpr auto kAliasesBrassSection =
    std::to_array<std::string_view>({"horn section", "brass ensemble", "horns"});

constexpr auto kAliasesVoice =
    std::to_array<std::string_view>({"vocal", "vocals", "lead vocal", "singer", "singing"});
constexpr auto kAliasesChoir =
    std::to_array<std::string_view>({"chorus", "vocal ensemble", "backing vocals"});

constexpr auto kAliasesUkulele = std::to_array<std::string_view>({"uke", "soprano ukulele"});
constexpr auto kAliasesMandolin = std::to_array<std::string_view>({"mando"});
constexpr auto kAliasesBanjo =
    std::to_array<std::string_view>({"5-string banjo", "five-string banjo"});

// General MIDI programs are 0-based. Written offsets follow common practice:
// guitars, basses and contrabass are written an octave above the sound,
// B-flat instruments a major second above, F horn a perfect fifth above,
// E-flat alto saxophone a major sixth above, B-flat tenor saxophone a major
// ninth above, E-flat baritone saxophone an octave and a major sixth above;
// piccolo and xylophone an octave below, glockenspiel two octaves below.
//
// Presets stay grouped in `kFamilies` order so `instrumentPresets(family)` is
// a zero-allocation contiguous subspan. Within fretted families, standard
// string counts precede extended-range ones and guitars precede ukulele and
// mandolin; of two presets with one program (steel and 12-string guitar,
// trumpet and cornet) the commoner comes first. That keeps MIDI program lookup
// deterministic.
constexpr std::array kPresets{
    // Guitars
    InstrumentPreset{"electric-guitar", "Electric Guitar", InstrumentFamily::Guitars, Fretted, 27,
                     12, 1, treble8vb, "guitar", kAliasesElectricGuitar},
    InstrumentPreset{"distortion-guitar", "Distortion Guitar", InstrumentFamily::Guitars, Fretted,
                     30, 12, 1, treble8vb, "guitar", kAliasesDistortionGuitar},
    InstrumentPreset{"acoustic-guitar", "Acoustic Guitar", InstrumentFamily::Guitars, Fretted, 25,
                     12, 1, treble8vb, "guitar", kAliasesAcousticGuitar},
    InstrumentPreset{"classical-guitar", "Classical Guitar", InstrumentFamily::Guitars, Fretted, 24,
                     12, 1, treble8vb, "guitar", kAliasesClassicalGuitar},
    InstrumentPreset{"seven-string-guitar", "7-String Guitar", InstrumentFamily::Guitars, Fretted,
                     30, 12, 1, treble8vb, "guitar-7", kAliasesSevenStringGuitar},
    InstrumentPreset{"eight-string-guitar", "8-String Guitar", InstrumentFamily::Guitars, Fretted,
                     30, 12, 1, treble8vb, "guitar-8", kAliasesEightStringGuitar},
    InstrumentPreset{"jazz-guitar", "Jazz Guitar", InstrumentFamily::Guitars, Fretted, 26, 12, 1,
                     treble8vb, "guitar", kAliasesJazzGuitar},
    InstrumentPreset{"twelve-string-guitar", "12-String Guitar", InstrumentFamily::Guitars, Fretted,
                     25, 12, 1, treble8vb, "guitar", kAliasesTwelveStringGuitar},
    // Basses
    InstrumentPreset{"electric-bass", "Electric Bass", InstrumentFamily::Basses, Fretted, 33, 12, 1,
                     bass8vb, "bass", kAliasesElectricBass},
    InstrumentPreset{"five-string-bass", "5-String Bass", InstrumentFamily::Basses, Fretted, 33, 12,
                     1, bass8vb, "bass-5", kAliasesFiveStringBass},
    InstrumentPreset{"six-string-bass", "6-String Bass", InstrumentFamily::Basses, Fretted, 33, 12,
                     1, bass8vb, "bass-6", kAliasesSixStringBass},
    InstrumentPreset{"fretless-bass", "Fretless Bass", InstrumentFamily::Basses, Fretted, 35, 12, 1,
                     bass8vb, "bass", kAliasesFretlessBass},
    // Keyboards
    InstrumentPreset{"piano", "Piano", InstrumentFamily::Keyboards, Keyboard, 0, 0, 2, grandStaff,
                     "", kAliasesPiano},
    InstrumentPreset{"electric-piano", "Electric Piano", InstrumentFamily::Keyboards, Keyboard, 4,
                     0, 2, grandStaff, "", kAliasesElectricPiano},
    InstrumentPreset{"organ", "Organ", InstrumentFamily::Keyboards, Keyboard, 16, 0, 2, grandStaff,
                     "", kAliasesOrgan},
    InstrumentPreset{"synth", "Synthesizer", InstrumentFamily::Keyboards, Keyboard, 81, 0, 1,
                     treble, "", kAliasesSynth},
    InstrumentPreset{"harpsichord", "Harpsichord", InstrumentFamily::Keyboards, Keyboard, 6, 0, 2,
                     grandStaff, "", kAliasesHarpsichord},
    InstrumentPreset{"accordion", "Accordion", InstrumentFamily::Keyboards, Keyboard, 21, 0, 1,
                     treble, "", kAliasesAccordion},
    // Percussion
    InstrumentPreset{"drum-kit", "Drums", InstrumentFamily::Percussion, InstrumentKind::Percussion,
                     0, 0, 1, percussion, "", kAliasesDrumKit},
    InstrumentPreset{"drum-machine", "Drum Machine", InstrumentFamily::Percussion,
                     InstrumentKind::Percussion, 0, 0, 1, percussion, "", kAliasesDrumMachine},
    InstrumentPreset{"timpani", "Timpani", InstrumentFamily::Percussion, Pitched, 47, 0, 1, bass,
                     "", kAliasesTimpani},
    InstrumentPreset{"xylophone", "Xylophone", InstrumentFamily::Percussion, Pitched, 13, -12, 1,
                     treble, "", kAliasesXylophone},
    InstrumentPreset{"marimba", "Marimba", InstrumentFamily::Percussion, Pitched, 12, 0, 2,
                     grandStaff, "", kAliasesMarimba},
    InstrumentPreset{"vibraphone", "Vibraphone", InstrumentFamily::Percussion, Pitched, 11, 0, 1,
                     treble, "", kAliasesVibraphone},
    InstrumentPreset{"glockenspiel", "Glockenspiel", InstrumentFamily::Percussion, Pitched, 9, -24,
                     1, treble, "", kAliasesGlockenspiel},
    InstrumentPreset{"tubular-bells", "Tubular Bells", InstrumentFamily::Percussion, Pitched, 14, 0,
                     1, treble, "", kAliasesTubularBells},
    InstrumentPreset{"kalimba", "Kalimba", InstrumentFamily::Percussion, Pitched, 108, 0, 1, treble,
                     "", kAliasesKalimba},
    // Strings
    InstrumentPreset{"violin", "Violin", InstrumentFamily::Strings, Pitched, 40, 0, 1, treble, "",
                     kAliasesViolin},
    InstrumentPreset{"viola", "Viola", InstrumentFamily::Strings, Pitched, 41, 0, 1, alto, "",
                     kAliasesViola},
    InstrumentPreset{"cello", "Cello", InstrumentFamily::Strings, Pitched, 42, 0, 1, bass, "",
                     kAliasesCello},
    InstrumentPreset{"contrabass", "Contrabass", InstrumentFamily::Strings, Pitched, 43, 12, 1,
                     bass8vb, "", kAliasesContrabass},
    InstrumentPreset{"string-ensemble", "String Ensemble", InstrumentFamily::Strings, Pitched, 48,
                     0, 2, grandStaff, "", kAliasesStringEnsemble},
    InstrumentPreset{"harp", "Harp", InstrumentFamily::Strings, Pitched, 46, 0, 2, grandStaff, "",
                     kAliasesHarp},
    // Winds
    InstrumentPreset{"flute", "Flute", InstrumentFamily::Winds, Pitched, 73, 0, 1, treble, "",
                     kAliasesFlute},
    InstrumentPreset{"piccolo", "Piccolo", InstrumentFamily::Winds, Pitched, 72, -12, 1, treble, "",
                     kAliasesPiccolo},
    InstrumentPreset{"recorder", "Recorder", InstrumentFamily::Winds, Pitched, 74, 0, 1, treble, "",
                     kAliasesRecorder},
    InstrumentPreset{"clarinet", "Clarinet in B-flat", InstrumentFamily::Winds, Pitched, 71, 2, 1,
                     treble, "", kAliasesClarinet},
    InstrumentPreset{"oboe", "Oboe", InstrumentFamily::Winds, Pitched, 68, 0, 1, treble, "",
                     kAliasesOboe},
    InstrumentPreset{"english-horn", "English Horn", InstrumentFamily::Winds, Pitched, 69, 7, 1,
                     treble, "", kAliasesEnglishHorn},
    InstrumentPreset{"bassoon", "Bassoon", InstrumentFamily::Winds, Pitched, 70, 0, 1, bass, "",
                     kAliasesBassoon},
    InstrumentPreset{"soprano-sax", "Soprano Saxophone", InstrumentFamily::Winds, Pitched, 64, 2, 1,
                     treble, "", kAliasesSopranoSax},
    InstrumentPreset{"alto-sax", "Alto Saxophone", InstrumentFamily::Winds, Pitched, 65, 9, 1,
                     treble, "", kAliasesAltoSax},
    InstrumentPreset{"tenor-sax", "Tenor Saxophone", InstrumentFamily::Winds, Pitched, 66, 14, 1,
                     treble, "", kAliasesTenorSax},
    InstrumentPreset{"baritone-sax", "Baritone Saxophone", InstrumentFamily::Winds, Pitched, 67, 21,
                     1, treble, "", kAliasesBaritoneSax},
    InstrumentPreset{"harmonica", "Harmonica", InstrumentFamily::Winds, Pitched, 22, 0, 1, treble,
                     "", kAliasesHarmonica},
    InstrumentPreset{"pan-flute", "Pan Flute", InstrumentFamily::Winds, Pitched, 75, 0, 1, treble,
                     "", kAliasesPanFlute},
    InstrumentPreset{"ocarina", "Ocarina", InstrumentFamily::Winds, Pitched, 79, 0, 1, treble, "",
                     kAliasesOcarina},
    // Brass
    InstrumentPreset{"trumpet", "Trumpet in B-flat", InstrumentFamily::Brass, Pitched, 56, 2, 1,
                     treble, "", kAliasesTrumpet},
    InstrumentPreset{"french-horn", "Horn in F", InstrumentFamily::Brass, Pitched, 60, 7, 1, treble,
                     "", kAliasesFrenchHorn},
    InstrumentPreset{"trombone", "Trombone", InstrumentFamily::Brass, Pitched, 57, 0, 1, bass, "",
                     kAliasesTrombone},
    InstrumentPreset{"tuba", "Tuba", InstrumentFamily::Brass, Pitched, 58, 0, 1, bass, "",
                     kAliasesTuba},
    InstrumentPreset{"cornet", "Cornet in B-flat", InstrumentFamily::Brass, Pitched, 56, 2, 1,
                     treble, "", kAliasesCornet},
    InstrumentPreset{"brass-section", "Brass Section", InstrumentFamily::Brass, Pitched, 61, 0, 1,
                     treble, "", kAliasesBrassSection},
    // Voices
    InstrumentPreset{"voice", "Voice", InstrumentFamily::Voices, Pitched, 53, 0, 1, treble, "",
                     kAliasesVoice},
    InstrumentPreset{"choir", "Choir", InstrumentFamily::Voices, Pitched, 52, 0, 1, treble, "",
                     kAliasesChoir},
    // Folk
    InstrumentPreset{"ukulele", "Ukulele", InstrumentFamily::Folk, Fretted, 24, 0, 1, treble,
                     "ukulele", kAliasesUkulele},
    InstrumentPreset{"mandolin", "Mandolin", InstrumentFamily::Folk, Fretted, 25, 0, 1, treble,
                     "mandolin", kAliasesMandolin},
    InstrumentPreset{"banjo", "Banjo", InstrumentFamily::Folk, Fretted, 105, 12, 1, treble8vb,
                     "banjo", kAliasesBanjo},
};

constexpr bool familiesMatchAndPartition() {
    if (kFamilies.size() != EnumNames<InstrumentFamily>::kNames.size()) {
        return false;
    }
    for (std::size_t i = 0; i < kFamilies.size(); ++i) {
        if (static_cast<std::size_t>(kFamilies[i].family) != i ||
            kFamilies[i].id != nameOf(kFamilies[i].family)) {
            return false;
        }
    }
    std::array<std::size_t, kFamilies.size()> counts{};
    std::size_t prevFamily = 0;
    for (const InstrumentPreset& preset : kPresets) {
        const auto familyIndex = static_cast<std::size_t>(preset.family);
        if (familyIndex >= kFamilies.size() || familyIndex < prevFamily) {
            return false;
        }
        ++counts[familyIndex];
        prevFamily = familyIndex;
    }
    for (const std::size_t count : counts) {
        if (count == 0) {
            return false;
        }
    }
    return true;
}
static_assert(familiesMatchAndPartition());

} // namespace

std::span<const InstrumentFamilyInfo> instrumentFamilies() noexcept {
    return kFamilies;
}

const InstrumentFamilyInfo* findInstrumentFamily(std::string_view id) noexcept {
    const auto found = std::ranges::find(kFamilies, id, &InstrumentFamilyInfo::id);
    return found == kFamilies.end() ? nullptr : &*found;
}

std::string_view instrumentFamilyName(InstrumentFamily family) noexcept {
    const auto index = static_cast<std::size_t>(family);
    return index < kFamilies.size() ? kFamilies[index].name : std::string_view();
}

std::span<const InstrumentPreset> instrumentPresets() noexcept {
    return kPresets;
}

std::span<const InstrumentPreset> instrumentPresets(InstrumentFamily family) noexcept {
    const auto first = std::ranges::find(kPresets, family, &InstrumentPreset::family);
    if (first == kPresets.end()) {
        return {};
    }
    const auto last = std::ranges::find_if(
        first, kPresets.end(), [family](const auto& preset) { return preset.family != family; });
    return std::span<const InstrumentPreset>(first, last);
}

int defaultStringCount(const InstrumentPreset& preset) {
    if (preset.tuningPreset.empty()) {
        return 0;
    }
    const auto tuning = Tuning::preset(preset.tuningPreset);
    return tuning ? tuning->stringCount() : 0;
}

namespace {

// The General MIDI Level 1 sound set, by program from 0.
constexpr std::array<std::string_view, 128> kGeneralMidiNames{
    // Piano
    "Acoustic Grand Piano",
    "Bright Acoustic Piano",
    "Electric Grand Piano",
    "Honky-tonk Piano",
    "Electric Piano 1",
    "Electric Piano 2",
    "Harpsichord",
    "Clavinet",
    // Chromatic Percussion
    "Celesta",
    "Glockenspiel",
    "Music Box",
    "Vibraphone",
    "Marimba",
    "Xylophone",
    "Tubular Bells",
    "Dulcimer",
    // Organ
    "Drawbar Organ",
    "Percussive Organ",
    "Rock Organ",
    "Church Organ",
    "Reed Organ",
    "Accordion",
    "Harmonica",
    "Tango Accordion",
    // Guitar
    "Acoustic Guitar (nylon)",
    "Acoustic Guitar (steel)",
    "Electric Guitar (jazz)",
    "Electric Guitar (clean)",
    "Electric Guitar (muted)",
    "Overdriven Guitar",
    "Distortion Guitar",
    "Guitar Harmonics",
    // Bass
    "Acoustic Bass",
    "Electric Bass (finger)",
    "Electric Bass (pick)",
    "Fretless Bass",
    "Slap Bass 1",
    "Slap Bass 2",
    "Synth Bass 1",
    "Synth Bass 2",
    // Strings
    "Violin",
    "Viola",
    "Cello",
    "Contrabass",
    "Tremolo Strings",
    "Pizzicato Strings",
    "Orchestral Harp",
    "Timpani",
    // Ensemble
    "String Ensemble 1",
    "String Ensemble 2",
    "Synth Strings 1",
    "Synth Strings 2",
    "Choir Aahs",
    "Voice Oohs",
    "Synth Voice",
    "Orchestra Hit",
    // Brass
    "Trumpet",
    "Trombone",
    "Tuba",
    "Muted Trumpet",
    "French Horn",
    "Brass Section",
    "Synth Brass 1",
    "Synth Brass 2",
    // Reed
    "Soprano Sax",
    "Alto Sax",
    "Tenor Sax",
    "Baritone Sax",
    "Oboe",
    "English Horn",
    "Bassoon",
    "Clarinet",
    // Pipe
    "Piccolo",
    "Flute",
    "Recorder",
    "Pan Flute",
    "Blown Bottle",
    "Shakuhachi",
    "Whistle",
    "Ocarina",
    // Synth Lead
    "Lead 1 (square)",
    "Lead 2 (sawtooth)",
    "Lead 3 (calliope)",
    "Lead 4 (chiff)",
    "Lead 5 (charang)",
    "Lead 6 (voice)",
    "Lead 7 (fifths)",
    "Lead 8 (bass + lead)",
    // Synth Pad
    "Pad 1 (new age)",
    "Pad 2 (warm)",
    "Pad 3 (polysynth)",
    "Pad 4 (choir)",
    "Pad 5 (bowed)",
    "Pad 6 (metallic)",
    "Pad 7 (halo)",
    "Pad 8 (sweep)",
    // Synth Effects
    "FX 1 (rain)",
    "FX 2 (soundtrack)",
    "FX 3 (crystal)",
    "FX 4 (atmosphere)",
    "FX 5 (brightness)",
    "FX 6 (goblins)",
    "FX 7 (echoes)",
    "FX 8 (sci-fi)",
    // Ethnic
    "Sitar",
    "Banjo",
    "Shamisen",
    "Koto",
    "Kalimba",
    "Bagpipe",
    "Fiddle",
    "Shanai",
    // Percussive
    "Tinkle Bell",
    "Agogo",
    "Steel Drums",
    "Woodblock",
    "Taiko Drum",
    "Melodic Tom",
    "Synth Drum",
    "Reverse Cymbal",
    // Sound Effects
    "Guitar Fret Noise",
    "Breath Noise",
    "Seashore",
    "Bird Tweet",
    "Telephone Ring",
    "Helicopter",
    "Applause",
    "Gunshot",
};

constexpr std::array<std::string_view, 16> kGeneralMidiFamilies{
    "Piano",         "Chromatic Percussion",
    "Organ",         "Guitar",
    "Bass",          "Strings",
    "Ensemble",      "Brass",
    "Reed",          "Pipe",
    "Synth Lead",    "Synth Pad",
    "Synth Effects", "Ethnic",
    "Percussive",    "Sound Effects",
};

} // namespace

std::string_view generalMidiName(int program) noexcept {
    return program < 0 || program >= static_cast<int>(kGeneralMidiNames.size())
               ? std::string_view()
               : kGeneralMidiNames[static_cast<std::size_t>(program)];
}

bool isBowed(const Instrument& instrument) noexcept {
    // Violin to tremolo strings and the pizzicato ones, then the ensembles;
    // the harp and the timpani between them are not.
    const int program = instrument.midiProgram;
    return instrument.kind == InstrumentKind::Pitched &&
           ((program >= 40 && program <= kPizzicatoProgram) || (program >= 48 && program <= 51));
}

Clef frettedClef(const Tuning& tuning) noexcept {
    // The highest of them all, not string 1: a banjo's are not in order.
    constexpr int kHighestBassTop = 53; // F3, a seven-string bass
    for (int string = 1; string <= tuning.stringCount(); ++string) {
        if (tuning.openString(string).midiNumber() > kHighestBassTop) {
            return Clef::Treble8vb;
        }
    }
    return Clef::Bass8vb;
}

namespace {

// "midi-0" to "midi-127", in static storage as every preset's id is.
constexpr std::string_view kSoundIdPrefix = "midi-";
constexpr auto kSoundIds = [] {
    std::array<std::array<char, 8>, kGeneralMidiNames.size()> ids{};
    for (std::size_t program = 0; program < ids.size(); ++program) {
        auto next = std::ranges::copy(kSoundIdPrefix, ids[program].begin()).out;
        for (std::size_t unit = program >= 100  ? 100
                                : program >= 10 ? 10
                                                : 1;
             unit > 0; unit /= 10) {
            *next++ = static_cast<char>('0' + ((program / unit) % 10));
        }
    }
    return ids;
}();

constexpr InstrumentPreset soundPreset(std::size_t program) {
    const int number = static_cast<int>(program);
    const std::size_t digits = program >= 100 ? 3 : program >= 10 ? 2 : 1;
    const auto shape = [&] {
        for (const InstrumentPreset& preset : kPresets) {
            if (preset.midiProgram == number && preset.kind != InstrumentKind::Percussion) {
                return preset;
            }
        }
        switch (instrumentKindOf(number)) {
        case Fretted:
            return *std::ranges::find(kPresets, number >= 32 ? "electric-bass" : "electric-guitar",
                                      &InstrumentPreset::id);
        case Keyboard:
            return *std::ranges::find(kPresets, "piano", &InstrumentPreset::id);
        default:
            // The rest of the organs are played as the first of them.
            return *std::ranges::find(kPresets,
                                      number == 23      ? "accordion"
                                      : number / 8 == 2 ? "organ"
                                                        : "violin",
                                      &InstrumentPreset::id);
        }
    }();
    return {std::string_view(kSoundIds[program].data(), kSoundIdPrefix.size() + digits),
            kGeneralMidiNames[program],
            shape.family,
            shape.kind,
            number,
            shape.writtenOffset,
            shape.staffCount,
            shape.clefs,
            shape.tuningPreset,
            {}};
}

constexpr auto kSoundPresets = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array{soundPreset(I)...};
}(std::make_index_sequence<kGeneralMidiNames.size()>());

} // namespace

std::span<const InstrumentPreset> soundPresets() noexcept {
    return kSoundPresets;
}

const InstrumentPreset* findInstrumentPreset(std::string_view id) noexcept {
    if (const auto found = std::ranges::find(kPresets, id, &InstrumentPreset::id);
        found != kPresets.end()) {
        return &*found;
    }
    const auto sound = std::ranges::find(kSoundPresets, id, &InstrumentPreset::id);
    return sound == kSoundPresets.end() ? nullptr : &*sound;
}

std::string_view generalMidiFamily(int program) noexcept {
    return program < 0 || program >= static_cast<int>(kGeneralMidiNames.size())
               ? std::string_view()
               : kGeneralMidiFamilies[static_cast<std::size_t>(program / 8)];
}

namespace {

/// Top of the staff down, as the default drum map places them. A piece has no name
/// of its own: it is called what its stroke is (ADR-0470).
constexpr std::array<int, 12> kDrumPieceKeys{49, 42, 46, 51, 53, 50, 47, 38, 37, 43, 36, 44};

} // namespace

std::span<const DrumPiece> drumPieces() noexcept {
    static const auto pieces = [] {
        std::array<DrumPiece, kDrumPieceKeys.size()> made{};
        for (std::size_t i = 0; i < made.size(); ++i) {
            made[i] = {kDrumPieceKeys[i], drumSound(kDrumPieceKeys[i]).name};
        }
        return made;
    }();
    return pieces;
}

} // namespace ghostnote::core
