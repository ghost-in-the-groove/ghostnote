// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using ghostnote::core::ChordAnalysis;
using ghostnote::core::ChordDescription;
using ghostnote::core::ChordInterval;
using ghostnote::core::ChordPitch;
using ghostnote::core::ChordQuality;
using ghostnote::core::chordQualityName;
using ghostnote::core::ChordSeventh;
using ghostnote::core::chordSeventhName;
using ghostnote::core::ChordTone;
using ghostnote::core::chordVocabulary;
using ghostnote::core::describeChord;
using ghostnote::core::describeChordName;
using ghostnote::core::parseChordDescription;
using ghostnote::core::Step;

ChordAnalysis analyze(std::string_view name) {
    const auto result = describeChordName(name);
    CAPTURE(name);
    REQUIRE(result.has_value());
    return *result;
}

const ChordTone* findToneByInterval(const ChordAnalysis& analysis, std::string_view intervalText) {
    for (const ChordTone& tone : analysis.tones) {
        if (tone.interval.toString() == intervalText) {
            return &tone;
        }
    }
    return nullptr;
}

const ChordTone& requireToneByInterval(const ChordAnalysis& analysis,
                                       std::string_view intervalText) {
    const ChordTone* tone = findToneByInterval(analysis, intervalText);
    CAPTURE(intervalText);
    REQUIRE(tone != nullptr);
    return *tone;
}

const ChordTone* findToneByPitch(const ChordAnalysis& analysis, std::string_view pitchText) {
    for (const ChordTone& tone : analysis.tones) {
        if (tone.pitch.toString() == pitchText) {
            return &tone;
        }
    }
    return nullptr;
}

const ChordTone& requireToneByPitch(const ChordAnalysis& analysis, std::string_view pitchText) {
    const ChordTone* tone = findToneByPitch(analysis, pitchText);
    CAPTURE(pitchText);
    REQUIRE(tone != nullptr);
    return *tone;
}

std::vector<std::string> pitchNames(const ChordAnalysis& analysis) {
    std::vector<std::string> names;
    names.reserve(analysis.tones.size());
    for (const ChordTone& tone : analysis.tones) {
        names.push_back(tone.pitch.toString());
    }
    return names;
}

std::vector<std::string> intervalNames(const ChordAnalysis& analysis) {
    std::vector<std::string> names;
    names.reserve(analysis.tones.size());
    for (const ChordTone& tone : analysis.tones) {
        names.push_back(tone.interval.toString());
    }
    return names;
}

bool hasInterval(const ChordAnalysis& analysis, std::string_view intervalText) {
    return findToneByInterval(analysis, intervalText) != nullptr;
}

bool hasPitch(const ChordAnalysis& analysis, std::string_view pitchText) {
    return findToneByPitch(analysis, pitchText) != nullptr;
}

} // namespace

TEST_CASE("Chord quality, seventh and interval helpers use canonical text names", "[core][chord]") {
    CHECK(chordQualityName(ChordQuality::Major) == "major");
    CHECK(chordQualityName(ChordQuality::Minor) == "minor");
    CHECK(chordQualityName(ChordQuality::Diminished) == "diminished");
    CHECK(chordQualityName(ChordQuality::Augmented) == "augmented");
    CHECK(chordQualityName(ChordQuality::Suspended2) == "sus2");
    CHECK(chordQualityName(ChordQuality::Suspended4) == "sus4");
    CHECK(chordQualityName(ChordQuality::Power) == "power");

    CHECK(chordSeventhName(ChordSeventh::None) == "none");
    CHECK(chordSeventhName(ChordSeventh::Minor7) == "minor7");
    CHECK(chordSeventhName(ChordSeventh::Major7) == "major7");
    CHECK(chordSeventhName(ChordSeventh::Diminished7) == "diminished7");

    CHECK(ChordInterval{.degree = 1, .alter = 0}.toString() == "1");
    CHECK(ChordInterval{.degree = 1, .alter = 0}.semitones() == 0);
    CHECK(ChordInterval{.degree = 3, .alter = -1}.toString() == "b3");
    CHECK(ChordInterval{.degree = 3, .alter = -1}.semitones() == 3);
    CHECK(ChordInterval{.degree = 3, .alter = 0}.toString() == "3");
    CHECK(ChordInterval{.degree = 3, .alter = 0}.semitones() == 4);
    CHECK(ChordInterval{.degree = 5, .alter = -1}.toString() == "b5");
    CHECK(ChordInterval{.degree = 5, .alter = -1}.semitones() == 6);
    CHECK(ChordInterval{.degree = 5, .alter = 0}.toString() == "5");
    CHECK(ChordInterval{.degree = 5, .alter = 0}.semitones() == 7);
    CHECK(ChordInterval{.degree = 5, .alter = 1}.toString() == "#5");
    CHECK(ChordInterval{.degree = 5, .alter = 1}.semitones() == 8);
    CHECK(ChordInterval{.degree = 7, .alter = -2}.toString() == "bb7");
    CHECK(ChordInterval{.degree = 7, .alter = -2}.semitones() == 9);
    CHECK(ChordInterval{.degree = 7, .alter = -1}.toString() == "b7");
    CHECK(ChordInterval{.degree = 7, .alter = -1}.semitones() == 10);
    CHECK(ChordInterval{.degree = 7, .alter = 0}.toString() == "7");
    CHECK(ChordInterval{.degree = 7, .alter = 0}.semitones() == 11);
    CHECK(ChordInterval{.degree = 9, .alter = -1}.toString() == "b9");
    CHECK(ChordInterval{.degree = 11, .alter = 1}.toString() == "#11");
    CHECK(ChordInterval{.degree = 13, .alter = -1}.toString() == "b13");
}

TEST_CASE("Triads, suspended and power chords describe quality and tones", "[core][chord]") {
    SECTION("major") {
        const ChordAnalysis c = analyze("C");
        CHECK(c.description.root == ChordPitch{.step = Step::C, .alter = 0});
        CHECK(c.description.quality == ChordQuality::Major);
        CHECK(c.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(c) == std::vector<std::string>{"C", "E", "G"});
        CHECK(intervalNames(c) == std::vector<std::string>{"1", "3", "5"});
        CHECK(c.bassPitch == ChordPitch{.step = Step::C, .alter = 0});
        CHECK_FALSE(c.bassOutsideChord);
        for (const ChordTone& tone : c.tones) {
            CHECK(tone.required);
            CHECK_FALSE(tone.outsideChord);
        }
    }

    SECTION("minor") {
        const ChordAnalysis am = analyze("Am");
        CHECK(am.description.root == ChordPitch{.step = Step::A, .alter = 0});
        CHECK(am.description.quality == ChordQuality::Minor);
        CHECK(am.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(am) == std::vector<std::string>{"A", "C", "E"});
        CHECK(intervalNames(am) == std::vector<std::string>{"1", "b3", "5"});
    }

    SECTION("diminished") {
        const ChordAnalysis cdim = analyze("Cdim");
        CHECK(cdim.description.quality == ChordQuality::Diminished);
        CHECK(cdim.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(cdim) == std::vector<std::string>{"C", "Eb", "Gb"});
        CHECK(intervalNames(cdim) == std::vector<std::string>{"1", "b3", "b5"});
    }

    SECTION("augmented") {
        for (const std::string_view name : {"Caug", "C+"}) {
            const ChordAnalysis caug = analyze(name);
            CHECK(caug.description.quality == ChordQuality::Augmented);
            CHECK(caug.description.seventh == ChordSeventh::None);
            CHECK(pitchNames(caug) == std::vector<std::string>{"C", "E", "G#"});
            CHECK(intervalNames(caug) == std::vector<std::string>{"1", "3", "#5"});
        }
    }

    SECTION("suspended") {
        const ChordAnalysis sus2 = analyze("Csus2");
        CHECK(sus2.description.quality == ChordQuality::Suspended2);
        CHECK(sus2.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(sus2) == std::vector<std::string>{"C", "D", "G"});
        CHECK(intervalNames(sus2) == std::vector<std::string>{"1", "2", "5"});

        const ChordAnalysis sus4 = analyze("Csus4");
        CHECK(sus4.description.quality == ChordQuality::Suspended4);
        CHECK(sus4.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(sus4) == std::vector<std::string>{"C", "F", "G"});
        CHECK(intervalNames(sus4) == std::vector<std::string>{"1", "4", "5"});
    }

    SECTION("power") {
        const ChordAnalysis c5 = analyze("C5");
        CHECK(c5.description.quality == ChordQuality::Power);
        CHECK(c5.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(c5) == std::vector<std::string>{"C", "G"});
        CHECK(intervalNames(c5) == std::vector<std::string>{"1", "5"});
        CHECK(c5.tones[0].pitchClass == 0);
        CHECK(c5.tones[1].pitchClass == 7);
    }
}

TEST_CASE("Sixth, six-nine and add9 chords omit sevenths", "[core][chord]") {
    SECTION("6th") {
        const ChordAnalysis c6 = analyze("C6");
        CHECK(c6.description.quality == ChordQuality::Major);
        CHECK(c6.description.seventh == ChordSeventh::None);
        CHECK(c6.description.hasSixth);
        CHECK(pitchNames(c6) == std::vector<std::string>{"C", "E", "G", "A"});
        CHECK(intervalNames(c6) == std::vector<std::string>{"1", "3", "5", "6"});

        const ChordAnalysis am6 = analyze("Am6");
        CHECK(am6.description.quality == ChordQuality::Minor);
        CHECK(am6.description.seventh == ChordSeventh::None);
        CHECK(am6.description.hasSixth);
        CHECK(pitchNames(am6) == std::vector<std::string>{"A", "C", "E", "F#"});
        CHECK(intervalNames(am6) == std::vector<std::string>{"1", "b3", "5", "6"});
    }

    SECTION("6/9") {
        const ChordAnalysis c69 = analyze("C6/9");
        CHECK(c69.description.quality == ChordQuality::Major);
        CHECK(c69.description.seventh == ChordSeventh::None);
        CHECK(c69.description.hasSixth);
        CHECK_FALSE(c69.description.bass.has_value());
        CHECK(hasPitch(c69, "C"));
        CHECK(hasPitch(c69, "E"));
        CHECK(hasPitch(c69, "G"));
        CHECK(hasPitch(c69, "A"));
        CHECK(hasPitch(c69, "D"));
        CHECK(hasInterval(c69, "6"));
        CHECK(hasInterval(c69, "9"));
    }

    SECTION("Cadd9 has no seventh and an optional fifth") {
        const ChordAnalysis add9 = analyze("Cadd9");
        CHECK(add9.description.quality == ChordQuality::Major);
        CHECK(add9.description.seventh == ChordSeventh::None);
        CHECK(pitchNames(add9) == std::vector<std::string>{"C", "E", "G", "D"});
        CHECK(intervalNames(add9) == std::vector<std::string>{"1", "3", "5", "9"});
        const ChordTone* root = findToneByInterval(add9, "1");
        const ChordTone* third = findToneByInterval(add9, "3");
        const ChordTone* fifth = findToneByInterval(add9, "5");
        const ChordTone* ninth = findToneByInterval(add9, "9");
        REQUIRE(root != nullptr);
        REQUIRE(third != nullptr);
        REQUIRE(fifth != nullptr);
        REQUIRE(ninth != nullptr);
        CHECK(root->required);
        CHECK(third->required);
        CHECK_FALSE(fifth->required);
        CHECK(ninth->required);
    }
}

TEST_CASE("Seventh chord qualities spell their chord tones", "[core][chord]") {
    const ChordAnalysis c7 = analyze("C7");
    CHECK(c7.description.quality == ChordQuality::Major);
    CHECK(c7.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(c7) == std::vector<std::string>{"C", "E", "G", "Bb"});
    CHECK(intervalNames(c7) == std::vector<std::string>{"1", "3", "5", "b7"});

    const ChordAnalysis cmaj7 = analyze("Cmaj7");
    CHECK(cmaj7.description.quality == ChordQuality::Major);
    CHECK(cmaj7.description.seventh == ChordSeventh::Major7);
    CHECK(pitchNames(cmaj7) == std::vector<std::string>{"C", "E", "G", "B"});
    CHECK(intervalNames(cmaj7) == std::vector<std::string>{"1", "3", "5", "7"});

    const ChordAnalysis cm7 = analyze("Cm7");
    CHECK(cm7.description.quality == ChordQuality::Minor);
    CHECK(cm7.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(cm7) == std::vector<std::string>{"C", "Eb", "G", "Bb"});
    CHECK(intervalNames(cm7) == std::vector<std::string>{"1", "b3", "5", "b7"});

    const ChordAnalysis cmmaj7 = analyze("Cm(maj7)");
    CHECK(cmmaj7.description.quality == ChordQuality::Minor);
    CHECK(cmmaj7.description.seventh == ChordSeventh::Major7);
    CHECK(pitchNames(cmmaj7) == std::vector<std::string>{"C", "Eb", "G", "B"});
    CHECK(intervalNames(cmmaj7) == std::vector<std::string>{"1", "b3", "5", "7"});

    const ChordAnalysis cdim7 = analyze("Cdim7");
    CHECK(cdim7.description.quality == ChordQuality::Diminished);
    CHECK(cdim7.description.seventh == ChordSeventh::Diminished7);
    CHECK(pitchNames(cdim7) == std::vector<std::string>{"C", "Eb", "Gb", "Bbb"});
    CHECK(intervalNames(cdim7) == std::vector<std::string>{"1", "b3", "b5", "bb7"});

    const ChordAnalysis halfDim = analyze("F#m7b5");
    CHECK(halfDim.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(halfDim) == std::vector<std::string>{"F#", "A", "C", "E"});
    CHECK(intervalNames(halfDim) == std::vector<std::string>{"1", "b3", "b5", "b7"});

    const ChordAnalysis aug7 = analyze("Caug7");
    CHECK(aug7.description.quality == ChordQuality::Augmented);
    CHECK(aug7.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(aug7) == std::vector<std::string>{"C", "E", "G#", "Bb"});
    CHECK(intervalNames(aug7) == std::vector<std::string>{"1", "3", "#5", "b7"});

    const ChordAnalysis sus7 = analyze("C7sus4");
    CHECK(sus7.description.quality == ChordQuality::Suspended4);
    CHECK(sus7.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(sus7) == std::vector<std::string>{"C", "F", "G", "Bb"});
    CHECK(intervalNames(sus7) == std::vector<std::string>{"1", "4", "5", "b7"});
}

TEST_CASE("Extended chords distinguish required and optional tones", "[core][chord]") {
    SECTION("dominant 9") {
        const ChordAnalysis c9 = analyze("C9");
        CHECK(c9.description.seventh == ChordSeventh::Minor7);
        CHECK(std::ranges::find(c9.description.extensions, 9) != c9.description.extensions.end());
        CHECK(pitchNames(c9) == std::vector<std::string>{"C", "E", "G", "Bb", "D"});
        CHECK(intervalNames(c9) == std::vector<std::string>{"1", "3", "5", "b7", "9"});
        CHECK(requireToneByInterval(c9, "1").required);
        CHECK(requireToneByInterval(c9, "3").required);
        CHECK_FALSE(requireToneByInterval(c9, "5").required);
        CHECK(requireToneByInterval(c9, "b7").required);
        CHECK(requireToneByInterval(c9, "9").required);
    }

    SECTION("dominant 11") {
        const ChordAnalysis c11 = analyze("C11");
        CHECK(c11.description.seventh == ChordSeventh::Minor7);
        CHECK(std::ranges::find(c11.description.extensions, 11) !=
              c11.description.extensions.end());
        CHECK(requireToneByInterval(c11, "1").required);
        CHECK(requireToneByInterval(c11, "b7").required);
        const ChordTone& eleventh = requireToneByInterval(c11, "11");
        CHECK(eleventh.required);
        CHECK(eleventh.pitch.toString() == "F");
        if (const ChordTone* fifth = findToneByInterval(c11, "5")) {
            CHECK_FALSE(fifth->required);
        }
    }

    SECTION("dominant 13") {
        const ChordAnalysis c13 = analyze("C13");
        CHECK(c13.description.seventh == ChordSeventh::Minor7);
        CHECK(std::ranges::find(c13.description.extensions, 13) !=
              c13.description.extensions.end());
        CHECK(requireToneByInterval(c13, "1").required);
        CHECK(requireToneByInterval(c13, "3").required);
        CHECK(requireToneByInterval(c13, "b7").required);
        const ChordTone& thirteenth = requireToneByInterval(c13, "13");
        CHECK(thirteenth.required);
        CHECK(thirteenth.pitch.toString() == "A");
        if (const ChordTone* fifth = findToneByInterval(c13, "5")) {
            CHECK_FALSE(fifth->required);
        }
        if (const ChordTone* eleventh = findToneByInterval(c13, "11")) {
            CHECK_FALSE(eleventh->required);
        }
    }
}

TEST_CASE("Altered seventh chords and 7alt apply alterations accurately", "[core][chord]") {
    const ChordAnalysis b5 = analyze("G7b5");
    CHECK(pitchNames(b5) == std::vector<std::string>{"G", "B", "Db", "F"});
    CHECK(intervalNames(b5) == std::vector<std::string>{"1", "3", "b5", "b7"});

    const ChordAnalysis sharp5 = analyze("G7#5");
    CHECK(pitchNames(sharp5) == std::vector<std::string>{"G", "B", "D#", "F"});
    CHECK(intervalNames(sharp5) == std::vector<std::string>{"1", "3", "#5", "b7"});

    const ChordAnalysis b9 = analyze("G7b9");
    CHECK(pitchNames(b9) == std::vector<std::string>{"G", "B", "D", "F", "Ab"});
    CHECK(intervalNames(b9) == std::vector<std::string>{"1", "3", "5", "b7", "b9"});

    const ChordAnalysis sharp9 = analyze("G7#9");
    CHECK(pitchNames(sharp9) == std::vector<std::string>{"G", "B", "D", "F", "A#"});
    CHECK(intervalNames(sharp9) == std::vector<std::string>{"1", "3", "5", "b7", "#9"});

    const ChordAnalysis sharp11 = analyze("G7#11");
    CHECK(pitchNames(sharp11) == std::vector<std::string>{"G", "B", "D", "F", "C#"});
    CHECK(intervalNames(sharp11) == std::vector<std::string>{"1", "3", "5", "b7", "#11"});

    const ChordAnalysis b13 = analyze("G7b13");
    CHECK(pitchNames(b13) == std::vector<std::string>{"G", "B", "D", "F", "Eb"});
    CHECK(intervalNames(b13) == std::vector<std::string>{"1", "3", "5", "b7", "b13"});

    const ChordAnalysis combo = analyze("G7(b9,#11)");
    CHECK(hasPitch(combo, "G"));
    CHECK(hasPitch(combo, "B"));
    CHECK(hasPitch(combo, "F"));
    CHECK(hasPitch(combo, "Ab"));
    CHECK(hasPitch(combo, "C#"));
    CHECK(hasInterval(combo, "b9"));
    CHECK(hasInterval(combo, "#11"));

    const ChordAnalysis alt = analyze("G7alt");
    CHECK(pitchNames(alt) == std::vector<std::string>{"G", "B", "F", "Db", "D#", "Ab", "A#"});
    CHECK(intervalNames(alt) == std::vector<std::string>{"1", "3", "b7", "b5", "#5", "b9", "#9"});
    CHECK_FALSE(hasInterval(alt, "5"));
    CHECK_FALSE(hasInterval(alt, "9"));
}

TEST_CASE("Omissions remove degrees and doubledTones marks doubled chord tones", "[core][chord]") {
    for (const std::string_view name : {"Cno3", "C(no3)"}) {
        const ChordAnalysis no3 = analyze(name);
        CHECK(hasInterval(no3, "1"));
        CHECK_FALSE(hasInterval(no3, "3"));
        CHECK(hasInterval(no3, "5"));
        CHECK(pitchNames(no3) == std::vector<std::string>{"C", "G"});
        CHECK(std::ranges::find(no3.description.omissions, 3) != no3.description.omissions.end());
    }

    for (const std::string_view name : {"C7(no5)", "C7no5"}) {
        const ChordAnalysis no5 = analyze(name);
        CHECK(hasInterval(no5, "1"));
        CHECK(hasInterval(no5, "3"));
        CHECK_FALSE(hasInterval(no5, "5"));
        CHECK(hasInterval(no5, "b7"));
        CHECK(pitchNames(no5) == std::vector<std::string>{"C", "E", "Bb"});
        CHECK(std::ranges::find(no5.description.omissions, 5) != no5.description.omissions.end());
    }

    std::optional<ChordDescription> desc = parseChordDescription("C");
    REQUIRE(desc.has_value());
    desc->doubledTones.push_back(ChordInterval{.degree = 5, .alter = 0});
    const ChordAnalysis doubled = describeChord(*desc);
    CHECK_FALSE(requireToneByInterval(doubled, "1").doubled);
    CHECK_FALSE(requireToneByInterval(doubled, "3").doubled);
    CHECK(requireToneByInterval(doubled, "5").doubled);
}

TEST_CASE("Slash bass computes inversion, doubling and outside-chord bass tones", "[core][chord]") {
    SECTION("C/E is first inversion with E doubled in bass") {
        const ChordAnalysis ce = analyze("C/E");
        REQUIRE(ce.description.bass.has_value());
        CHECK(*ce.description.bass == ChordPitch{.step = Step::E, .alter = 0});
        CHECK(ce.bassPitch == ChordPitch{.step = Step::E, .alter = 0});
        CHECK(ce.inversion == 1);
        CHECK_FALSE(ce.bassOutsideChord);
        const ChordTone& eTone = requireToneByPitch(ce, "E");
        CHECK(eTone.isBass);
        CHECK(eTone.doubled);
        CHECK_FALSE(eTone.outsideChord);
        CHECK(eTone.required);
        CHECK_FALSE(requireToneByPitch(ce, "C").isBass);
        CHECK_FALSE(requireToneByPitch(ce, "G").isBass);
    }

    SECTION("C/G is second inversion") {
        const ChordAnalysis cg = analyze("C/G");
        CHECK(cg.inversion == 2);
        CHECK_FALSE(cg.bassOutsideChord);
        const ChordTone& gTone = requireToneByPitch(cg, "G");
        CHECK(gTone.isBass);
        CHECK(gTone.doubled);
        CHECK_FALSE(gTone.outsideChord);
    }

    SECTION("C7/Bb is third inversion") {
        const ChordAnalysis c7bb = analyze("C7/Bb");
        CHECK(c7bb.inversion == 3);
        CHECK_FALSE(c7bb.bassOutsideChord);
        const ChordTone& bbTone = requireToneByPitch(c7bb, "Bb");
        CHECK(bbTone.isBass);
        CHECK(bbTone.doubled);
        CHECK_FALSE(bbTone.outsideChord);
    }

    SECTION("C/C is root position with root doubled") {
        const ChordAnalysis cc = analyze("C/C");
        CHECK(cc.inversion == 0);
        CHECK_FALSE(cc.bassOutsideChord);
        const ChordTone& cTone = requireToneByPitch(cc, "C");
        CHECK(cTone.isBass);
        CHECK(cTone.doubled);
        CHECK_FALSE(cTone.outsideChord);
    }

    SECTION("C/D adds D as a required outside-chord bass tone") {
        const ChordAnalysis cd = analyze("C/D");
        CHECK(cd.bassPitch == ChordPitch{.step = Step::D, .alter = 0});
        CHECK(cd.bassOutsideChord);
        CHECK_FALSE(cd.inversion.has_value());
        const ChordTone& dTone = requireToneByPitch(cd, "D");
        CHECK(dTone.isBass);
        CHECK(dTone.outsideChord);
        CHECK(dTone.required);
    }
}

TEST_CASE("Diatonic spellings and Unicode accidentals are preserved", "[core][chord]") {
    CHECK(pitchNames(analyze("C#")) == std::vector<std::string>{"C#", "E#", "G#"});
    CHECK(pitchNames(analyze("Gb")) == std::vector<std::string>{"Gb", "Bb", "Db"});
    CHECK(pitchNames(analyze("Cdim7")) == std::vector<std::string>{"C", "Eb", "Gb", "Bbb"});
    CHECK(pitchNames(analyze("F#m7b5")) == std::vector<std::string>{"F#", "A", "C", "E"});

    const ChordAnalysis cSharpUnicode = analyze("C\u266F");
    CHECK(pitchNames(cSharpUnicode) == std::vector<std::string>{"C#", "E#", "G#"});

    const ChordAnalysis bFlatMinor7 = analyze("B\u266Dm7");
    CHECK(bFlatMinor7.description.quality == ChordQuality::Minor);
    CHECK(bFlatMinor7.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(bFlatMinor7) == std::vector<std::string>{"Bb", "Db", "F", "Ab"});

    const ChordAnalysis dimUnicode = analyze("C\u00B0");
    CHECK(dimUnicode.description.quality == ChordQuality::Diminished);
    CHECK(dimUnicode.description.seventh == ChordSeventh::None);
    CHECK(pitchNames(dimUnicode) == std::vector<std::string>{"C", "Eb", "Gb"});

    const ChordAnalysis dim7Unicode = analyze("C\u00B07");
    CHECK(dim7Unicode.description.quality == ChordQuality::Diminished);
    CHECK(dim7Unicode.description.seventh == ChordSeventh::Diminished7);
    CHECK(pitchNames(dim7Unicode) == std::vector<std::string>{"C", "Eb", "Gb", "Bbb"});

    const ChordAnalysis halfDimUnicode = analyze("F\u266F\u00F87");
    CHECK(halfDimUnicode.description.seventh == ChordSeventh::Minor7);
    CHECK(pitchNames(halfDimUnicode) == std::vector<std::string>{"F#", "A", "C", "E"});

    const ChordAnalysis maj7Unicode = analyze("C\u03947");
    CHECK(maj7Unicode.description.quality == ChordQuality::Major);
    CHECK(maj7Unicode.description.seventh == ChordSeventh::Major7);
    CHECK(pitchNames(maj7Unicode) == std::vector<std::string>{"C", "E", "G", "B"});

    const ChordAnalysis slashUnicode = analyze("C\u266F/E\u266F");
    CHECK(slashUnicode.inversion == 1);
    CHECK_FALSE(slashUnicode.bassOutsideChord);
    CHECK(slashUnicode.bassPitch == ChordPitch{.step = Step::E, .alter = 1});
}

TEST_CASE("Vocabulary examples parse cleanly and unknown chord names return nullopt",
          "[core][chord]") {
    const auto vocab = chordVocabulary();
    REQUIRE_FALSE(vocab.empty());
    for (const auto& entry : vocab) {
        CAPTURE(entry.family, entry.label, entry.example);
        CHECK_FALSE(entry.family.empty());
        CHECK_FALSE(entry.label.empty());
        CHECK_FALSE(entry.example.empty());
        const auto parsed = parseChordDescription(entry.example);
        REQUIRE(parsed.has_value());
        CHECK(parsed->writtenName == entry.example);
        CHECK_FALSE(parsed->canonicalName().empty());

        const ChordAnalysis described = describeChord(*parsed);
        CHECK_FALSE(described.tones.empty());
        CHECK(described.canonicalName == parsed->canonicalName());

        const auto byName = describeChordName(entry.example);
        REQUIRE(byName.has_value());
        CHECK(byName->canonicalName == described.canonicalName);
    }

    for (const std::string_view unknown : {"", "N.C.", "Cx99", "Hmaj7", "C(custom)"}) {
        CAPTURE(unknown);
        CHECK_FALSE(parseChordDescription(unknown).has_value());
        CHECK_FALSE(describeChordName(unknown).has_value());
    }
}

TEST_CASE("ma before a number is read as maj, and mi as m", "[core][chord]") {
    for (const auto& [written, usual] :
         {std::pair{"Cma7", "Cmaj7"}, std::pair{"Cma9", "Cmaj9"}, std::pair{"Cmi7", "Cm7"},
          std::pair{"Cmi9", "Cm9"}, std::pair{"Cmi", "Cm"}}) {
        CAPTURE(written);
        const auto read = describeChordName(written);
        REQUIRE(read.has_value());
        CHECK(read->canonicalName == usual);
        CHECK(read->description.writtenName == written);
    }
}
