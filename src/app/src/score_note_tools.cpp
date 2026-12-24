// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_note_tools.hpp"

#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "failure_text.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::app {
namespace {
using notation::ScoreNote;

std::vector<ScoreNote> targets(ScoreDocument* document, int index) {
    if (!document || !document->editedSong() || document->busy()) {
        return {};
    }
    const auto page = document->page(index);
    return page ? notation::scoreNotes(*page, *document->editedSong()) : std::vector<ScoreNote>{};
}

QPointF centre(const ScoreNote& note) {
    return {note.centre.x, note.centre.y};
}

std::optional<ScoreNote> pick(ScoreDocument* document, int index, QPointF point) {
    std::optional<ScoreNote> closest;
    double best = 1.0;
    for (const auto& note : targets(document, index)) {
        const auto delta = (centre(note) - point) / note.space;
        const double distance = delta.x() * delta.x() + 2 * delta.y() * delta.y();
        if (distance < best) {
            closest = note;
            best = distance;
        }
    }
    return closest;
}

} // namespace

bool ScoreNotePicker::hit(ScoreDocument* document, int page, QPointF point) const {
    return pick(document, page, point).has_value();
}

bool ScoreNotePicker::tap(ScoreDocument* document, int page, QPointF point, int modifiers) const {
    const auto note = pick(document, page, point);
    if (!note) {
        return false;
    }
    const auto& ref = note->ref;
    if (document->hasSelection()) {
        document->clearSelection();
    }
    document->selectRollNote(static_cast<int>(ref.track), static_cast<int>(ref.staff),
                             static_cast<int>(ref.measure), static_cast<int>(ref.voice),
                             static_cast<int>(ref.beat), static_cast<int>(ref.note),
                             (modifiers & static_cast<int>(Qt::ShiftModifier)) != 0,
                             (modifiers & static_cast<int>(Qt::ControlModifier)) != 0);
    return true;
}

void ScoreNotePicker::selectBox(ScoreDocument* document, int fromPage, QPointF from, int toPage,
                                QPointF to, bool across) const {
    if (!document || document->busy()) {
        return;
    }
    if (toPage < fromPage) {
        std::swap(fromPage, toPage);
        std::swap(from, to);
    }
    // On one page a plain box; on several, each page's part of it.
    constexpr double kFar = 1e6;
    std::vector<core::RollNoteRef> selected;
    for (int page = fromPage; page <= toPage; ++page) {
        QPointF start = from;
        QPointF end = to;
        if (page != fromPage) {
            (across ? start.rx() : start.ry()) = -kFar;
        }
        if (page != toPage) {
            (across ? end.rx() : end.ry()) = kFar;
        }
        const QRectF area = QRectF(start, end).normalized();
        for (const auto& note : targets(document, page)) {
            if (area.contains(centre(note))) {
                selected.push_back(note.ref);
            }
        }
    }
    // A note stands on the notation and on the tablature.
    std::ranges::sort(selected);
    const auto twice = std::ranges::unique(selected);
    selected.erase(twice.begin(), twice.end());
    if (document->hasSelection()) {
        document->clearSelection();
    }
    if (selected != document->rollSelection()) {
        document->setRollSelection(std::move(selected));
    }
}

QVariantList ScoreNotePicker::boxes(ScoreDocument* document, int page) const {
    QVariantList result;
    if (!document || !document->hasRollSelection()) {
        return result;
    }
    if (document->rollSelectionCount() == 1 && document->editedSong() != nullptr &&
        core::notesAtCaret(*document->editedSong(), document->caret()) ==
            document->rollSelection()) {
        return result;
    }
    // The document keeps its selection in the order of the song.
    for (const auto& note : targets(document, page)) {
        if (std::ranges::binary_search(document->rollSelection(), note.ref)) {
            const double w = note.space * 2;
            const double h = note.space * 1.45;
            result.append(QRectF(note.centre.x - w / 2, note.centre.y - h / 2, w, h));
        }
    }
    return result;
}

QString ScoreNotePicker::description(ScoreDocument* document, int page, QPointF point) const {
    const auto picked = pick(document, page, point);
    if (!picked) {
        return {};
    }
    const auto& ref = picked->ref;
    const auto& beat = document->editedSong()
                           ->track(ref.track)
                           .staff(ref.staff)
                           .measure(ref.measure)
                           .voices[ref.voice]
                           .beats[ref.beat];
    const auto& note = beat.notes[ref.note];
    const auto length = beat.duration.length();
    return QStringLiteral("%1   %2/%3   MIDI %4")
        .arg(QString::fromStdString(note.pitch.toString()))
        .arg(length.numerator())
        .arg(length.denominator())
        .arg(picked->key);
}

QVariantMap ScoreNotePicker::copyMeasure(ScoreDocument* document, int page, QPointF from,
                                         QPointF to, bool apply) const {
    const auto list = document ? document->page(page) : nullptr;
    if (!list) {
        return {};
    }
    const auto measureAt = [&list](QPointF point) {
        const auto box = std::ranges::find_if(list->measures, [point](const auto& each) {
            return QRectF(each.x, each.y, each.width, each.height).contains(point);
        });
        return box != list->measures.end() ? static_cast<int>(box->index) : -1;
    };
    return copyRange(document, measureAt(from), measureAt(to), apply);
}

QVariantMap ScoreNotePicker::copyRange(ScoreDocument* document, int source, int destination,
                                       bool apply) const {
    if (!document || !document->editedSong() || document->busy() || source < 0 || destination < 0 ||
        source == destination || source >= document->measureCount() ||
        destination >= document->measureCount()) {
        return {};
    }
    const auto reject = [&](const QString& why) {
        if (apply) {
            document->refuse(why);
        }
        return QVariantMap{{QStringLiteral("label"), why}, {QStringLiteral("invalid"), true}};
    };
    const bool selected = document->hasSelection() && source >= document->selectionFirst() &&
                          source <= document->selectionLast();
    const auto first = selected ? document->selectionFirst() : source;
    const auto last = selected ? document->selectionLast() : source;
    if (destination >= first && destination <= last) {
        return reject(tr("Drop outside the measures you copy."));
    }
    const QVariantMap plan{
        {QStringLiteral("label"),
         tr("Insert %1 measure(s) before %2").arg(last - first + 1).arg(destination + 1)}};
    if (!apply) {
        return plan;
    }
    // Inserting before the drop preserves the destination and leaves the
    // shared clipboard untouched.
    const auto& song = *document->editedSong();
    const bool all = document->multiTrack();
    const std::size_t track = all ? 0 : static_cast<std::size_t>(document->track());
    try {
        const auto clip =
            core::copyMeasures(song, static_cast<std::size_t>(first),
                               static_cast<std::size_t>(last - first + 1), track, all ? 0 : 1);
        auto command = core::makePaste(song, clip, static_cast<std::size_t>(destination), track,
                                       core::PasteMode::Insert);
        document->endTyping();
        if (document->executeEdit(std::move(command))) {
            document->clearSelection();
            document->caretToMeasure(destination);
        }
    } catch (const std::length_error&) {
        return reject(ScoreDocument::tr("The song cannot hold more measures."));
    } catch (const std::exception& error) {
        return reject(failureText(error));
    }
    return plan;
}

QVariantMap ScoreNotePicker::drag(ScoreDocument* document, int page, QPointF from, QPointF to,
                                  bool vertical, bool apply, bool copy, bool chord) const {
    const auto note = pick(document, page, from);
    if (!note) {
        return {};
    }
    const auto& ref = note->ref;
    const auto& song = *document->editedSong();
    const auto& track = song.track(ref.track);
    const auto& staff = track.staff(ref.staff);
    const auto& beat = staff.measure(ref.measure).voices[ref.voice].beats[ref.beat];
    const auto reject = [&](const QString& why) {
        if (apply) {
            document->refuse(why);
        }
        return QVariantMap{{QStringLiteral("label"), why}, {QStringLiteral("invalid"), true}};
    };
    auto measure = ref.measure;
    auto offset = note->offset;
    int key = note->key;
    // Another lane of the kit whose stroke sounds the same key.
    bool restrike = false;
    const bool drums = track.instrument().kind == core::InstrumentKind::Percussion ||
                       staff.clefAt(ref.measure) == core::Clef::Percussion;
    if (vertical && !copy) {
        const int steps = static_cast<int>(std::lround((from.y() - to.y()) / note->space));
        if (!drums) {
            key += steps;
        } else if (steps != 0) {
            // From the lane of its stroke, which the key it sounds may not be.
            const int lane = core::drumLane(beat.notes[ref.note]);
            key = lane > 0 ? core::drumLaneKeyAt(lane - steps) : 0;
            if (key == 0) {
                return reject(tr("Choose a lane in the drum kit."));
            }
            restrike = key == note->key;
        }
    } else {
        auto current = document->caret();
        current.voice = ref.voice;
        const auto* font = ScoreDocument::musicFont();
        if (!font) {
            return {};
        }
        const auto target =
            notation::caretAt(*document->page(page), song, {to.x(), to.y()}, current, *font);
        if (!target || target->track != ref.track || target->staff != ref.staff) {
            return reject(tr("Drop on the same staff."));
        }
        measure = target->measure;
        const auto& voice = staff.measure(measure).voices[ref.voice];
        offset = target->beat < voice.beats.size() ? voice.startOf(target->beat) : voice.length();
    }
    if (measure == ref.measure && offset == note->offset && key == note->key && !restrike) {
        return {};
    }
    // The whole selection goes with a note of it. A hit goes to another drum
    // alone, and Shift copies the notes of its beat.
    std::vector<core::RollNoteRef> notes{ref};
    if (copy && chord) {
        for (std::size_t i = 0; i < beat.notes.size(); ++i) {
            if (i != ref.note) {
                notes.push_back(ref);
                notes.back().note = i;
            }
        }
    } else if (!drums || !vertical || copy) {
        notes = document->notesEditedWith(ref);
    }
    try {
        const auto by = core::writtenDistance(song, ref, measure, offset);
        auto edit = copy       ? core::copyNotes(song, notes, by)
                    : restrike ? core::restrikeNotes(song, notes, key)
                               : core::moveNotes(song, notes, by, key - note->key);
        if (edit.refused) {
            return reject(ScoreDocument::refusalText(*edit.refused));
        }
        const int string = edit.notes.front().string;
        const core::Interval toWritten = core::writtenInterval(
            track.instrument().writtenOffset - 12 * core::ottavaOctaves(beat.effects.ottava));
        const int written = key + toWritten.semitones;
        const core::KeySignature& sounding = song.measureHeader(measure).keySignature;
        QString label = QString::fromStdString(
            (core::isMidi(written) ? core::transposed(sounding, toWritten).spell(written)
                                   : sounding.spell(key))
                .toString());
        if (drums) {
            label = QStringLiteral("MIDI %1").arg(key);
        }
        if (staff.isFretted()) {
            const auto fret = staff.tuningAt(measure)->fretFor(string, key, staff.capo());
            label += tr(" · String %1, fret %2").arg(string).arg(fret.value_or(0));
        }
        if (copy) {
            label = tr("Copy %1 · ").arg(notes.size()) + label;
        }
        if (!vertical || copy) {
            const auto length = core::TieChains(song, staff, ref.voice)
                                    .lengthFrom({ref.measure, ref.beat, ref.note});
            label += tr(" · Measure %1 + %2 · Length %3")
                         .arg(measure + 1)
                         .arg(QString::fromStdString(offset.toString()),
                              QString::fromStdString(length.toString()));
        }
        if (apply) {
            document->takeNotes(std::move(edit));
        }
        return {{QStringLiteral("key"), key}, {QStringLiteral("label"), label}};
    } catch (const std::exception& e) {
        return reject(failureText(e));
    }
}

} // namespace ghostnote::app
