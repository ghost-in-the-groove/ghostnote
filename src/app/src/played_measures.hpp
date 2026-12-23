// SPDX-License-Identifier: AGPL-3.0-or-later
// The measures of the song as they are played, repeats unrolled, and the
// translation between them, their times and the written measures: what the
// song string draws and the A-B loop is read through.
#pragma once

#include <ghostnote/audio/sequence.hpp>

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <span>
#include <vector>

namespace ghostnote::core {
class Song;
} // namespace ghostnote::core

namespace ghostnote::app {

/// The line of played measures of a song. A measure is *written* where it is
/// counted as the score numbers it, and *played* where it is counted along
/// this line, both from 0: with a repeat, one written measure is several
/// played ones. Every argument and result says which of the two it is.
///
/// A value made from a sequence's measures and never changed: the document
/// makes a new one when the measures played or their times do, so that what
/// reads it in QML asks again. (When a written range first plays is
/// audio::Sequence::passage(), which ScoreDocument::loopSpan() gives.)
class PlayedMeasures {
    Q_GADGET
    QML_VALUE_TYPE(playedMeasures)
    Q_PROPERTY(int count READ count CONSTANT)

public:
    /// No measures: before a song is sequenced.
    PlayedMeasures() = default;
    /// `measures` as audio::Sequence::measures() has them.
    explicit PlayedMeasures(std::vector<audio::PlayedMeasure> measures);

    /// How many measures are played.
    [[nodiscard]] int count() const;
    /// Whether these are the measures played, at these times.
    [[nodiscard]] bool holds(std::span<const audio::PlayedMeasure> measures) const;

    /// The played measure at `seconds`: the last that has started by then, a
    /// millisecond early counting; the first before the song; -1 with none.
    Q_INVOKABLE int playedMeasureAt(double seconds) const;
    /// When played measure `playedMeasure` starts and ends, in seconds;
    /// outside the line, the nearest one's; 0 with none.
    Q_INVOKABLE double startOf(int playedMeasure) const;
    Q_INVOKABLE double endOf(int playedMeasure) const;
    /// The written measure that played measure `playedMeasure` is; -1 outside
    /// the line.
    Q_INVOKABLE int writtenMeasureOf(int playedMeasure) const;

    /// The first and last played measure that a loop from `from` to `to`
    /// seconds plays any of; empty with none.
    Q_INVOKABLE QVariantList playedMeasuresIn(double from, double to) const;
    /// The least and greatest written measure among those a loop from `from`
    /// to `to` seconds plays: the written passage that holds them all, which
    /// a loop going back over a repeat needs, its ends alone leaving measures
    /// out. Empty with none.
    Q_INVOKABLE QVariantList writtenMeasuresIn(double from, double to) const;

    /// The played measure, up to `atMost`, whose start is nearest `seconds`,
    /// the earlier of two as near: where a loop's start is dragged to.
    Q_INVOKABLE int nearestStart(double seconds, int atMost) const;
    /// The played measure, from `atLeast` on, whose end is nearest `seconds`,
    /// the later of two as near: where a loop's end is dragged to.
    Q_INVOKABLE int nearestEnd(double seconds, int atLeast) const;
    /// Where a step of a measure from `seconds` lands: the next played
    /// measure's start (the song's end from the last one), or back to the
    /// start of the one playing, and from there of the one before.
    Q_INVOKABLE double stepFrom(double seconds, bool forward) const;
    /// When the first played measure and every `step`th after it start, in
    /// seconds.
    Q_INVOKABLE QVariantList startsEvery(int step) const;

private:
    [[nodiscard]] std::span<const audio::PlayedMeasure> line() const;
    /// `playedMeasure` kept on the line, which must not be empty.
    [[nodiscard]] int onLine(int playedMeasure) const;

    std::shared_ptr<const std::vector<audio::PlayedMeasure>> measures_;
};

/// The sections of `song` along the line its measures are played: maps with
/// "name" and "seconds", one where a section starts, every time it plays, and
/// where a repeat or a jump lands in another one; an empty name where it goes
/// back before the first.
[[nodiscard]] QVariantList sectionsAsPlayed(const core::Song& song,
                                            std::span<const audio::PlayedMeasure> line);

} // namespace ghostnote::app
