// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_builder.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace {

using ghostnote::core::buildChord;
using ghostnote::core::builderStateFromDescription;
using ghostnote::core::ChordAnalysis;
using ghostnote::core::ChordBuilderState;
using ghostnote::core::ChordExplorerSession;
using ghostnote::core::ChordInterval;
using ghostnote::core::ChordPitch;
using ghostnote::core::ChordQuality;
using ghostnote::core::ChordQueryResult;
using ghostnote::core::ChordQueryStatus;
using ghostnote::core::ChordSeventh;
using ghostnote::core::describeChordName;
using ghostnote::core::nameOf;
using ghostnote::core::normalizeChordQuery;
using ghostnote::core::queryChordByName;
using ghostnote::core::Step;

std::vector<std::string> pitchNames(const ChordAnalysis& analysis) {
    std::vector<std::string> out;
    for (const auto& tone : analysis.tones) {
        out.push_back(tone.pitch.toString());
    }
    return out;
}

std::vector<std::string> intervalNames(const ChordAnalysis& analysis) {
    std::vector<std::string> out;
    for (const auto& tone : analysis.tones) {
        out.push_back(tone.interval.toString());
    }
    return out;
}

// Each tone's interval and spelling, whatever their order.
std::vector<std::string> spelledTones(const ChordAnalysis& analysis) {
    std::vector<std::string> out;
    for (const auto& tone : analysis.tones) {
        out.push_back(tone.interval.toString() + ' ' + tone.pitch.toString());
    }
    std::ranges::sort(out);
    return out;
}

// The name of the chord in `session` reads back as the chord its controls make.
void checkNameSaysChord(const ChordExplorerSession& session) {
    INFO(session.activeSymbol());
    const auto read = describeChordName(session.activeSymbol());
    REQUIRE(read);
    CHECK(spelledTones(*read) == spelledTones(session.analysis()));
}

constexpr std::array kQualities{
    ChordQuality::Major,     ChordQuality::Minor,      ChordQuality::Diminished,
    ChordQuality::Augmented, ChordQuality::Suspended2, ChordQuality::Suspended4,
    ChordQuality::Power,
};
constexpr std::array kSevenths{ChordSeventh::None, ChordSeventh::Minor7, ChordSeventh::Major7,
                               ChordSeventh::Diminished7};

} // namespace

TEST_CASE("Chord builder query normalization handles casing, symbols and spoken words",
          "[chord_builder][core]") {
    REQUIRE(normalizeChordQuery("  am7  ") == "Am7");
    REQUIRE(normalizeChordQuery("f# minor 7") == "F#m7");
    REQUIRE(normalizeChordQuery("b flat major 7 / f") == "Bbmaj7/F");
    REQUIRE(normalizeChordQuery("c\xCE\x94"
                                "7") == "Cmaj7");
    REQUIRE(normalizeChordQuery("b\xC3\xB8"
                                "7") == "Bm7b5");
    REQUIRE(normalizeChordQuery("c6/9") == "C6/9");
    REQUIRE(normalizeChordQuery("c / e") == "C/E");
}

TEST_CASE("Chord name lookup and structured builder controls yield identical tones",
          "[chord_builder][core]") {
    SECTION("Dominant seventh flat-9 with slash bass") {
        const ChordQueryResult queried = queryChordByName("G7b9/D");
        REQUIRE(queried.status == ChordQueryStatus::Resolved);
        REQUIRE(queried.analysis.has_value());
        REQUIRE(queried.builderState.has_value());

        ChordBuilderState built;
        built.root = ChordPitch{Step::G, 0};
        built.quality = ChordQuality::Major;
        built.seventh = ChordSeventh::Minor7;
        built.alterations = {ChordInterval{9, -1}};
        built.bass = ChordPitch{Step::D, 0};

        const ChordAnalysis builtAnalysis = buildChord(built);
        REQUIRE(queried.analysis->canonicalName == builtAnalysis.canonicalName);
        REQUIRE(pitchNames(*queried.analysis) == pitchNames(builtAnalysis));
        REQUIRE(intervalNames(*queried.analysis) == intervalNames(builtAnalysis));
        REQUIRE(builderStateFromDescription(queried.analysis->description) == built);
    }

    SECTION("Aliases and alternate accidentals resolve consistently") {
        const ChordQueryResult minAlias = queryChordByName("A-7");
        const ChordQueryResult minWord = queryChordByName("a minor 7");
        REQUIRE(minAlias.status == ChordQueryStatus::Resolved);
        REQUIRE(minWord.status == ChordQueryStatus::Resolved);
        REQUIRE(minAlias.analysis->canonicalName == "Am7");
        REQUIRE(minWord.analysis->canonicalName == "Am7");
        REQUIRE(pitchNames(*minAlias.analysis) == pitchNames(*minWord.analysis));

        const ChordQueryResult sharpSpelling = queryChordByName("C#m7");
        const ChordQueryResult flatSpelling = queryChordByName("Dbm7");
        REQUIRE(sharpSpelling.status == ChordQueryStatus::Resolved);
        REQUIRE(flatSpelling.status == ChordQueryStatus::Resolved);
        REQUIRE(pitchNames(*sharpSpelling.analysis) != pitchNames(*flatSpelling.analysis));
        REQUIRE(intervalNames(*sharpSpelling.analysis) == intervalNames(*flatSpelling.analysis));
    }
}

TEST_CASE("Chord query distinguishes empty, partial, unsupported suffix and invalid root",
          "[chord_builder][core]") {
    REQUIRE(nameOf(ChordQueryStatus::Empty) == "empty");
    REQUIRE(nameOf(ChordQueryStatus::UnsupportedSuffix) == "unsupported-suffix");

    const ChordQueryResult empty = queryChordByName("   ");
    REQUIRE(empty.status == ChordQueryStatus::Empty);
    REQUIRE(!empty.message.empty());
    REQUIRE(!empty.suggestions.empty());

    const ChordQueryResult partialMaj = queryChordByName("Cma");
    REQUIRE(partialMaj.status == ChordQueryStatus::Partial);
    REQUIRE(!partialMaj.message.empty());
    REQUIRE(!partialMaj.suggestions.empty());
    REQUIRE(std::ranges::any_of(partialMaj.suggestions,
                                [](const auto& item) { return item.symbol == "Cmaj7"; }));

    const ChordQueryResult partialSlash = queryChordByName("C/");
    REQUIRE(partialSlash.status == ChordQueryStatus::Partial);
    REQUIRE(std::ranges::any_of(partialSlash.suggestions,
                                [](const auto& item) { return item.symbol == "C/E"; }));

    const ChordQueryResult partialAlt = queryChordByName("Cm7b");
    REQUIRE(partialAlt.status == ChordQueryStatus::Partial);

    const ChordQueryResult badSuffix = queryChordByName("Cblarg");
    REQUIRE(badSuffix.status == ChordQueryStatus::UnsupportedSuffix);
    REQUIRE(!badSuffix.message.empty());

    const ChordQueryResult badBass = queryChordByName("C/H");
    REQUIRE(badBass.status == ChordQueryStatus::UnsupportedSuffix);
    REQUIRE(!badBass.message.empty());

    const ChordQueryResult badRoot = queryChordByName("H7");
    REQUIRE(badRoot.status == ChordQueryStatus::InvalidRoot);
    REQUIRE(!badRoot.message.empty());

    const ChordQueryResult mixedAcc = queryChordByName("C#b7");
    REQUIRE(mixedAcc.status == ChordQueryStatus::InvalidRoot);
}

TEST_CASE("The name of every chord the builder makes reads back as that chord",
          "[chord_builder][core]") {
    const std::vector<std::vector<int>> extensions{{},      {9},     {11},     {13},
                                                   {9, 11}, {9, 13}, {11, 13}, {9, 11, 13}};
    const std::vector<std::vector<ChordInterval>> alterations{
        {},
        {ChordInterval{5, -1}, ChordInterval{9, 1}},
        {ChordInterval{11, 1}, ChordInterval{13, -1}}};
    ChordExplorerSession session;
    for (const ChordQuality quality : kQualities) {
        for (const ChordSeventh seventh : kSevenths) {
            for (const bool sixth : {false, true}) {
                for (const auto& extended : extensions) {
                    for (const auto& altered : alterations) {
                        session.setBuilderState({.root = ChordPitch{Step::B, -1},
                                                 .quality = quality,
                                                 .seventh = seventh,
                                                 .hasSixth = sixth,
                                                 .extensions = extended,
                                                 .alterations = altered,
                                                 .bass = ChordPitch{Step::D, 0}});
                        checkNameSaysChord(session);
                    }
                }
            }
        }
    }

    // A name typed, then one control changed, which keeps the rest of it.
    for (const char* typed : {"C7b9", "F#m7b5", "Cadd9", "G7sus4", "C(no3)", "C7alt", "Db6/9",
                              "Bdim7", "C5(b9)", "Am(add9)", "C7(11)"}) {
        for (const ChordQuality quality : kQualities) {
            session.setQuery(typed);
            ChordBuilderState state = session.builderState();
            state.quality = quality;
            session.setBuilderState(state);
            CHECK(session.builderState().quality == quality);
            checkNameSaysChord(session);
        }
        for (const ChordSeventh seventh : kSevenths) {
            session.setQuery(typed);
            ChordBuilderState state = session.builderState();
            state.seventh = seventh;
            session.setBuilderState(state);
            CHECK(session.builderState().seventh == seventh);
            checkNameSaysChord(session);
        }
        session.setQuery(typed);
        ChordBuilderState state = session.builderState();
        state.extensions = {9, 13};
        session.setBuilderState(state);
        CHECK(session.builderState().extensions == std::vector<int>{9, 13});
        checkNameSaysChord(session);
    }
}

TEST_CASE("Of two controls no chord name says together the one just picked stays",
          "[chord_builder][core]") {
    ChordExplorerSession session;
    const auto pick = [&session](const auto& change) {
        ChordBuilderState state = session.builderState();
        change(state);
        session.setBuilderState(state);
        checkNameSaysChord(session);
        return session.activeSymbol();
    };
    // The diminished seventh is a diminished chord's.
    CHECK(pick([](auto& state) { state.seventh = ChordSeventh::Diminished7; }) == "Cdim7");
    CHECK(session.builderState().quality == ChordQuality::Diminished);
    CHECK(pick([](auto& state) { state.quality = ChordQuality::Major; }) == "C");
    CHECK(session.builderState().seventh == ChordSeventh::None);
    // A power chord is a root and a fifth.
    CHECK(pick([](auto& state) {
              state.seventh = ChordSeventh::Minor7;
              state.extensions = {9};
              state.hasSixth = true;
          }) == "C9(add6)");
    CHECK(pick([](auto& state) { state.quality = ChordQuality::Power; }) == "C5");
    CHECK(session.builderState().extensions.empty());
    CHECK(pick([](auto& state) { state.extensions = {9}; }) == "Cadd9");
    CHECK(session.builderState().quality == ChordQuality::Major);
    // A diminished triad under a minor seventh is the half-diminished chord.
    CHECK(pick([](auto& state) {
              state.quality = ChordQuality::Diminished;
              state.seventh = ChordSeventh::Minor7;
              state.extensions.clear();
          }) == "Cm7b5");
    CHECK(session.builderState().quality == ChordQuality::Diminished);
}

TEST_CASE(
    "ChordExplorerSession preserves original symbol on unresolved queries and supports cancel",
    "[chord_builder][core]") {
    ChordExplorerSession session;
    session.openForSymbol("Dm7");
    REQUIRE(session.originalSymbol() == "Dm7");
    REQUIRE(session.activeSymbol() == "Dm7");

    session.setQuery("Dma");
    REQUIRE(session.queryResult().status == ChordQueryStatus::Partial);
    REQUIRE(session.activeSymbol() == "Dm7");
    REQUIRE(session.originalSymbol() == "Dm7");

    session.setQuery("Dxyz");
    REQUIRE(session.queryResult().status == ChordQueryStatus::UnsupportedSuffix);
    REQUIRE(session.activeSymbol() == "Dm7");

    session.setQuery("Hmaj7");
    REQUIRE(session.queryResult().status == ChordQueryStatus::InvalidRoot);
    REQUIRE(session.activeSymbol() == "Dm7");

    session.setQuery("");
    REQUIRE(session.queryResult().status == ChordQueryStatus::Empty);
    REQUIRE(session.activeSymbol() == "Dm7");

    ChordBuilderState edited = session.builderState();
    edited.bass = ChordPitch{Step::A, 0};
    session.setBuilderState(edited);
    REQUIRE(session.activeSymbol() == "Dm7/A");
    REQUIRE(session.originalSymbol() == "Dm7");

    REQUIRE(session.applyFreeTextSymbol("N.C."));
    REQUIRE(session.isFreeTextMode());
    REQUIRE(session.activeSymbol() == "N.C.");

    session.cancel();
    REQUIRE(session.activeSymbol() == "Dm7");
    REQUIRE(!session.isFreeTextMode());
}
