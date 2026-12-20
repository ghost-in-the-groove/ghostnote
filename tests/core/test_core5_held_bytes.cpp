// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using ghostnote::core::changeTimeSignature;
using ghostnote::core::CommandGroup;
using ghostnote::core::copyMeasures;
using ghostnote::core::Document;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Fraction;
using ghostnote::core::makePaste;
using ghostnote::core::Measure;
using ghostnote::core::MeasureHeader;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::ReplaceSong;
using ghostnote::core::SetMeasureHeader;
using ghostnote::core::SetSongInfo;
using ghostnote::core::SetTrackName;
using ghostnote::core::Song;
using ghostnote::core::SongInfo;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;

namespace {

Song baseSong(std::size_t measures = 4) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(measures);
    return song;
}

} // namespace

TEST_CASE("SetMeasureHeader heldBytes counts header, tempo changes and section strings",
          "[core][document]") {
    Song initial = baseSong(4);
    initial.measureHeader(0).section = std::string(128, 'A');
    initial.measureHeader(0).tempoChanges.reserve(8);
    initial.measureHeader(0).tempoChanges.push_back(
        {.offset = Fraction(1, 4), .tempo = Tempo(120.0)});
    const std::size_t initialSectionCap = initial.measureHeader(0).section.capacity() + 1;
    const std::size_t initialTempoCap =
        initial.measureHeader(0).tempoChanges.capacity() * sizeof(TempoChange);

    Document doc(std::move(initial));
    MeasureHeader replacement;
    replacement.section = std::string(256, 'B');
    const std::size_t replSectionCap = replacement.section.capacity() + 1;

    auto cmd = std::make_unique<SetMeasureHeader>(0, replacement);
    CHECK(cmd->heldBytes() == sizeof(MeasureHeader) + replSectionCap);

    doc.execute(std::move(cmd));
    // After apply(), the command holds the old header with its section and tempoChanges.
    CHECK(doc.historyBytes() == sizeof(MeasureHeader) + initialSectionCap + initialTempoCap);

    doc.undo();
    // After undo(), the command holds the replacement header again.
    CHECK(doc.historyBytes() == sizeof(MeasureHeader) + replSectionCap);

    doc.redo();
    CHECK(doc.historyBytes() == sizeof(MeasureHeader) + initialSectionCap + initialTempoCap);
}

TEST_CASE("Whole-song header edits are bounded by the history byte budget", "[core][document]") {
    Song initial = baseSong(64);
    for (std::size_t m = 0; m < initial.measureCount(); ++m) {
        initial.measureHeader(m).section = "Long section name " + std::to_string(m) + " padding";
    }

    Document probe(initial);
    probe.execute(changeTimeSignature(probe.song(), 0, TimeSignature(6, 8)));
    const std::size_t oneStepBytes = probe.historyBytes();
    REQUIRE(oneStepBytes >= 64 * sizeof(MeasureHeader));

    const std::size_t budget = (2 * oneStepBytes) + (oneStepBytes / 2);
    Document doc(std::move(initial), Document::kDefaultUndoLimit, budget);
    for (int i = 0; i < 6; ++i) {
        doc.execute(changeTimeSignature(doc.song(), 0,
                                        (i % 2 == 0) ? TimeSignature(6, 8) : TimeSignature(4, 4)));
    }
    CHECK(doc.undoCount() == 2);
    CHECK(doc.historyBytes() <= budget);
}

TEST_CASE("SetSongInfo heldBytes counts SongInfo and heap strings and bounds history",
          "[core][document]") {
    Song initial = baseSong(2);
    initial.info().title = std::string(120, 'T');
    initial.info().notes = std::string(2048, 'N');
    const std::size_t initialInfoBytes = sizeof(SongInfo) + (initial.info().title.capacity() + 1) +
                                         (initial.info().notes.capacity() + 1);

    SongInfo smallInfo;
    smallInfo.title = "Short";
    auto probe = std::make_unique<SetSongInfo>(smallInfo);
    CHECK(probe->heldBytes() == sizeof(SongInfo));

    Document doc(std::move(initial), Document::kDefaultUndoLimit, initialInfoBytes * 2 + 128);
    for (int i = 0; i < 8; ++i) {
        SongInfo next;
        next.title = std::string(120, static_cast<char>('A' + i));
        next.notes = std::string(2048, static_cast<char>('a' + i));
        doc.execute(std::make_unique<SetSongInfo>(std::move(next)));
    }
    CHECK(doc.undoCount() == 2);
    CHECK(doc.historyBytes() == 2 * initialInfoBytes);

    doc.undo();
    CHECK(doc.historyBytes() == 2 * initialInfoBytes);
}

TEST_CASE("SetTrackName heldBytes counts non-SSO track names and bounds history",
          "[core][document]") {
    auto shortCmd = std::make_unique<SetTrackName>(0, "Lead");
    CHECK(shortCmd->heldBytes() == 0);

    const std::string longA(256, 'A');
    const std::string longB(512, 'B');
    Song initial = baseSong(2);
    initial.track(0).setName(longA);
    const std::size_t capA = initial.track(0).name().capacity() + 1;

    Document doc(std::move(initial), Document::kDefaultUndoLimit, capA + 64);
    doc.execute(std::make_unique<SetTrackName>(0, longB));
    CHECK(doc.historyBytes() == capA);

    doc.undo();
    CHECK(doc.historyBytes() >= 513);

    doc.redo();
    CHECK(doc.historyBytes() == capA);

    // Pushing another large rename drops the oldest step once over budget.
    doc.execute(std::make_unique<SetTrackName>(0, std::string(512, 'C')));
    CHECK(doc.undoCount() == 1);
}

TEST_CASE("ReplaceSong heldBytes includes SongInfo and MeasureHeader heap data",
          "[core][document]") {
    Song plain = baseSong(4);
    Song rich = baseSong(4);
    rich.info().notes = std::string(4096, 'R');
    rich.measureHeader(0).section = std::string(256, 'S');
    rich.measureHeader(0).tempoChanges.reserve(16);
    rich.measureHeader(0).tempoChanges.push_back({.offset = Fraction(1, 4), .tempo = Tempo(140.0)});

    const std::size_t plainBytes =
        std::make_unique<ReplaceSong>(std::move(plain), "Plain")->heldBytes();
    const std::size_t richBytes =
        std::make_unique<ReplaceSong>(std::move(rich), "Rich")->heldBytes();
    CHECK(richBytes >= plainBytes + 4096 + 256 + (16 * sizeof(TempoChange)));
}

TEST_CASE("ReplaceMeasure heldBytes stays deterministic when measures are shared (ADR-0121)",
          "[core][document]") {
    Song initial = baseSong(4);
    initial.track(0).staff(0).measure(0).voices[0].beats.push_back(ghostnote::core::Beat{
        .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Whole),
        .notes = {initial.track(0).staff(0).frettedNote(6, 3)}});

    Document doc(std::move(initial));
    const auto clip = copyMeasures(doc.song(), 0, 1);
    doc.execute(makePaste(doc.song(), clip, 1));
    const Song snapshot = doc.song(); // shares every measure with the document

    const std::size_t before = doc.historyBytes();
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, Measure{}));
    const std::size_t withSnapshot = doc.historyBytes() - before;

    Document withoutSnapDoc(snapshot);
    withoutSnapDoc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, Measure{}));
    const std::size_t withoutSnapshot = withoutSnapDoc.historyBytes();

    CHECK(snapshot.track(0).staff(0).measure(0).voices[0].beats.size() == 1);
    CHECK(withSnapshot > 0);
    CHECK(withSnapshot == withoutSnapshot);
}
