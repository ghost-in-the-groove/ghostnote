// SPDX-License-Identifier: AGPL-3.0-or-later
// What the window says a written note plays as (played_as.hpp), and what its
// note sheet says a transposition will write.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/piano_roll.hpp>

#include "played_as.hpp"
#include "score_common.hpp"
#include "songs_to_edit.hpp"
#include <QString>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdint>
#include <ranges>
#include <vector>

namespace {

using ghostnote::app::pitchText;
using ghostnote::app::PlayedAs;
using ghostnote::app::playedAs;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::NoteEffect;
using ghostnote::core::RollNoteRef;

const std::vector<ghostnote::core::Beat>& beatsOf(const ScoreDocument& score) {
    return score.song()->track(0).staff(0).measure(0).voices[0].beats;
}

// Ties each note of beat `beat` of the first measure to the one before it.
void tie(SongToEdit& song, int beat) {
    const std::size_t notes = beatsOf(song.score)[static_cast<std::size_t>(beat)].notes.size();
    for (std::size_t n = 0; n < notes; ++n) {
        const auto& note = beatsOf(song.score)[static_cast<std::size_t>(beat)].notes[n];
        REQUIRE(note.position.has_value());
        song.score.caretToNote(0, 0, 0, 0, beat, note.position->string);
        song.editor.toggleEffect(static_cast<int>(NoteEffect::Tie));
        REQUIRE(
            beatsOf(song.score)[static_cast<std::size_t>(beat)].notes[n].effects.tiedFromPrevious);
    }
}

// The velocity playback strikes the note written on beat `beat` with; -1 when
// it strikes none there.
int heard(const ScoreDocument& score, std::uint32_t beat) {
    for (const ghostnote::audio::PlayedNote& note : score.sequence()->notes()) {
        if (note.measure == 0 && note.beat == beat) {
            return note.velocity;
        }
    }
    return -1;
}

QString writtenPitch(const ScoreDocument& score) {
    return pitchText(beatsOf(score)[0].notes[0].pitch);
}

} // namespace

TEST_CASE("app.played raising a tied note raises what it plays, whichever half is chosen") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52);
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 50);
    score.addRollNoteAt(0, 0, 0, 0, 1, 2, 50);
    tie(song, 2);
    score.setHairpinRange(0, 0, 0, 0, 0, 0, 2,
                          static_cast<int>(ghostnote::core::Hairpin::Crescendo));
    REQUIRE(song.laidOut());
    const int before = heard(score, 1);
    REQUIRE(before > ghostnote::core::dynamicVelocity(ghostnote::core::Dynamic::MF));
    REQUIRE(before <= 117);

    // As written, for a note no sequence has: the head's, for the whole chain.
    const std::vector<RollNoteRef> tail{{.beat = 2}};
    const std::vector<PlayedAs> written = playedAs(*score.song(), nullptr, tail);
    CHECK(written.front().velocity ==
          ghostnote::core::dynamicVelocity(ghostnote::core::Dynamic::MF));
    CHECK(written.front().lengthTicks == 960);

    for (const std::vector<int>& beats :
         {std::vector<int>{1}, std::vector<int>{2}, std::vector<int>{1, 2}}) {
        score.clearRollSelection();
        for (const int beat : beats) {
            score.selectRollNote(0, 0, 0, 0, beat, 0, false, beat != beats.front());
        }
        REQUIRE(score.rollSelectionCount() == static_cast<int>(beats.size()));
        if (beats.size() == 1) {
            const QVariantMap preview = score.selectedNotePreview();
            CHECK(preview.value(QStringLiteral("velocity")).toInt() == before);
            CHECK(preview.value(QStringLiteral("velocityUp")).toInt() == before + 10);
        }
        score.offsetSelectedVelocities(10);
        REQUIRE(song.laidOut());
        CHECK(heard(score, 1) == before + 10);
        score.undo(); // one step
        REQUIRE(song.laidOut());
        CHECK(heard(score, 1) == before);
    }
}

TEST_CASE("app.played a chord tied on plays as long as both of its beats") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 50);
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 57);
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 50);
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 57);
    REQUIRE(beatsOf(score).at(1).notes.size() == 2);
    tie(song, 1);
    REQUIRE(song.laidOut());

    const std::vector<RollNoteRef> refs{{.beat = 1, .note = 1},
                                        {.beat = 0, .note = 0},
                                        {.beat = 1, .note = 0},
                                        {.beat = 0, .note = 1}};
    CHECK(score.effectivePlayedLengthTicks(refs) == std::vector<int>(refs.size(), 960));

    // The sequence is walked once, however many notes are asked.
    const auto sequence = score.sequence();
    std::size_t read = 0;
    auto counted =
        sequence->notes() | std::views::transform([&read](const ghostnote::audio::PlayedNote& note)
                                                      -> const ghostnote::audio::PlayedNote& {
            ++read;
            return note;
        });
    const std::vector<PlayedAs> as = playedAs(*score.song(), counted, sequence->measures(), refs);
    CHECK(as.size() == refs.size());
    CHECK(read == sequence->notes().size());
}

TEST_CASE("app.played the note sheet names a transposed note as the edit writes it") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const bool sharps = GENERATE(false, true);
    CAPTURE(sharps);
    score.setKeySignature(sharps ? 2 : -2, false); // D major, B flat major
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 50);
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);

    const QVariantMap preview = score.selectedNotePreview();
    const QString up = preview.value(QStringLiteral("pitchUp")).toString();
    const QString down = preview.value(QStringLiteral("pitchDown")).toString();
    CHECK(up == (sharps ? QStringLiteral("D♯3") : QStringLiteral("E♭3")));

    score.transposeSelection(1);
    CHECK(writtenPitch(score) == up);
    score.undo();
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.transposeSelection(-1);
    CHECK(writtenPitch(score) == down);
}

TEST_CASE("app.played the note sheet names no pitch for a move the neck refuses") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 40); // the open sixth string
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    const QVariantMap preview = score.selectedNotePreview();
    CHECK(preview.value(QStringLiteral("pitchUp")).toString() == QStringLiteral("F2"));
    CHECK(preview.value(QStringLiteral("pitchDown")).toString().isEmpty());
}
