// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_note_tools.hpp"

#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>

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

void move(ScoreDocument& document, const core::RollNoteRef& ref, std::size_t measure,
          core::Fraction offset, int key) {
    document.moveRollNote(static_cast<int>(ref.track), static_cast<int>(ref.staff),
                          static_cast<int>(ref.measure), static_cast<int>(ref.voice),
                          static_cast<int>(ref.beat), static_cast<int>(ref.note),
                          static_cast<int>(measure), static_cast<int>(offset.numerator()),
                          static_cast<int>(offset.denominator()), key);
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

void ScoreNotePicker::marquee(ScoreDocument* document, int page, QRectF area, bool extend) const {
    if (!document || document->busy()) {
        return;
    }
    if (document->hasSelection()) {
        document->clearSelection();
    }
    std::vector<core::RollNoteRef> selected;
    if (extend) {
        selected = document->rollSelection();
    }
    area = area.normalized();
    for (const auto& note : targets(document, page)) {
        if (area.contains(centre(note))) {
            selected.push_back(note.ref);
        }
    }
    document->setRollSelection(std::move(selected));
}

QVariantList ScoreNotePicker::boxes(ScoreDocument* document, int page) const {
    QVariantList result;
    if (!document || !document->hasRollSelection()) {
        return result;
    }
    // The document sorts its selection by written address.
    const auto address = [](const core::RollNoteRef& r) {
        return std::tie(r.track, r.staff, r.measure, r.voice, r.beat, r.note);
    };
    for (const auto& note : targets(document, page)) {
        if (std::ranges::binary_search(document->rollSelection(), address(note.ref), {}, address)) {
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

void ScoreNotePicker::copyMeasure(ScoreDocument* document, int page, QPointF from,
                                  QPointF to) const {
    if (!document || !document->editedSong() || document->busy()) {
        return;
    }
    const auto list = document->page(page);
    if (!list) {
        return;
    }
    const auto measureAt = [&](QPointF point) -> std::optional<std::size_t> {
        for (const auto& box : list->measures) {
            if (QRectF(box.x, box.y, box.width, box.height).contains(point)) {
                return box.index;
            }
        }
        return std::nullopt;
    };
    const auto source = measureAt(from);
    const auto destination = measureAt(to);
    if (!source || !destination || *source == *destination) {
        return;
    }
    // Inserting before the drop preserves the destination and leaves the
    // shared clipboard untouched.
    const auto& song = *document->editedSong();
    const bool all = document->multiTrack();
    const std::size_t track = all ? 0 : static_cast<std::size_t>(document->track());
    try {
        const auto clip = core::copyMeasures(song, *source, 1, track, all ? 0 : 1);
        auto command = core::makePaste(song, clip, *destination, track, core::PasteMode::Insert);
        document->endTyping();
        if (document->executeEdit(std::move(command))) {
            document->clearSelection();
            document->caretToMeasure(static_cast<int>(*destination));
        }
    } catch (const std::exception& error) {
        document->refuse(QString::fromUtf8(error.what()));
    }
}

QVariantMap ScoreNotePicker::drag(ScoreDocument* document, int page, QPointF from, QPointF to,
                                  bool vertical, bool apply) const {
    const auto note = pick(document, page, from);
    if (!note) {
        return {};
    }
    const auto& ref = note->ref;
    const auto& song = *document->editedSong();
    const auto& track = song.track(ref.track);
    const auto& staff = track.staff(ref.staff);
    const auto& beat = staff.measure(ref.measure).voices[ref.voice].beats[ref.beat];
    const auto& source = beat.notes[ref.note];
    const auto reject = [&](const QString& why) {
        if (apply) {
            document->refuse(why);
        }
        return QVariantMap{{QStringLiteral("label"), why}, {QStringLiteral("invalid"), true}};
    };
    if (source.effects.tiedFromPrevious) {
        return reject(tr("Drag the first note of the tie."));
    }
    auto measure = ref.measure;
    auto offset = note->offset;
    int key = note->key;
    const bool drums = track.instrument().kind == core::InstrumentKind::Percussion ||
                       staff.clefAt(ref.measure) == core::Clef::Percussion;
    if (vertical) {
        const int steps = static_cast<int>(std::lround((from.y() - to.y()) / note->space));
        if (drums) {
            const auto kit = core::drumPieces();
            const auto found = std::ranges::find(kit, key, &core::DrumPiece::key);
            const auto lane = (found - kit.begin()) - steps;
            if (found == kit.end() || lane < 0 || static_cast<std::size_t>(lane) >= kit.size()) {
                return reject(tr("Choose a lane in the drum kit."));
            }
            key = kit[static_cast<std::size_t>(lane)].key;
        } else {
            key += steps;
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
        if (target->beat < voice.beats.size() && !voice.beats[target->beat].isRest() &&
            (measure != ref.measure || offset != note->offset)) {
            return reject(tr("This position is occupied."));
        }
        if (beat.duration.tuplet() != core::Tuplet{} &&
            (target->beat >= voice.beats.size() ||
             voice.beats[target->beat].duration != beat.duration)) {
            return reject(tr("Choose a matching tuplet position."));
        }
    }
    if (!core::isMidi(key)) {
        return reject(ScoreDocument::refusalText(core::Refusal::OutOfRange));
    }
    if (measure == ref.measure && offset == note->offset && key == note->key) {
        return {};
    }
    const auto length =
        core::TieChains(song, staff, ref.voice).lengthFrom({ref.measure, ref.beat, ref.note});
    auto remaining = length + offset;
    for (auto at = measure; remaining > core::Fraction{}; ++at) {
        if (at >= song.measureCount() || staff.measure(at).repeat != core::MeasureRepeat::None) {
            return reject(tr("The whole note must fit before the end or a measure repeat."));
        }
        const auto capacity = song.measureHeader(at).timeSignature.measureLength();
        if (at == measure && offset >= capacity) {
            return reject(tr("This position is occupied."));
        }
        remaining = remaining - capacity;
    }
    if (vertical && std::ranges::any_of(beat.notes, [key](const auto& other) {
            return other.pitch.midiNumber() == key;
        })) {
        return reject(tr("This position is occupied."));
    }
    try {
        auto entry = core::moveRollNote(song, ref, measure, offset, key);
        if (entry.refused) {
            return reject(ScoreDocument::refusalText(*entry.refused));
        }
        if (!entry.command) {
            return reject(tr("This position is occupied."));
        }
        const int written =
            key + track.instrument().writtenOffset - 12 * core::ottavaOctaves(beat.effects.ottava);
        QString label = QString::fromStdString(
            core::Pitch::fromMidi(core::isMidi(written) ? written : key).toString());
        if (drums) {
            label = QStringLiteral("MIDI %1").arg(key);
        }
        if (staff.isFretted()) {
            const auto fret =
                staff.tuningAt(measure)->fretFor(entry.caret.string, key, staff.capo());
            if (!fret) {
                return reject(ScoreDocument::refusalText(core::Refusal::NoString));
            }
            label += tr(" · String %1, fret %2").arg(entry.caret.string).arg(*fret);
        }
        if (!vertical) {
            label += tr(" · Measure %1 + %2 · Length %3")
                         .arg(measure + 1)
                         .arg(QString::fromStdString(offset.toString()),
                              QString::fromStdString(length.toString()));
        }
        if (apply) {
            document->endTyping();
            document->enter(std::move(entry));
        }
        return {{QStringLiteral("key"), key}, {QStringLiteral("label"), label}};
    } catch (const std::exception& e) {
        return reject(QString::fromUtf8(e.what()));
    }
}

void ScoreNotePicker::drop(ScoreDocument* document, int page, QPointF from, QPointF to,
                           bool copy) const {
    const auto note = pick(document, page, from);
    const auto* font = ScoreDocument::musicFont();
    if (!note || !font) {
        return;
    }
    const auto& ref = note->ref;
    const auto& song = *document->editedSong();
    auto current = document->caret();
    current.voice = ref.voice;
    const auto caret =
        notation::caretAt(*document->page(page), song, {to.x(), to.y()}, current, *font);
    if (!caret || caret->track != ref.track || caret->staff != ref.staff) {
        return;
    }
    const auto& staff = song.track(ref.track).staff(ref.staff);
    const auto& voice = staff.measure(caret->measure).voices[ref.voice];
    const auto offset =
        caret->beat < voice.beats.size() ? voice.startOf(caret->beat) : voice.length();
    const int key = note->key + static_cast<int>(std::lround((from.y() - to.y()) / note->space));
    if (copy) {
        // A single selection sets the piano roll's insertion duration.
        tap(document, page, from, 0);
        document->addRollNoteAt(static_cast<int>(ref.track), static_cast<int>(ref.staff),
                                static_cast<int>(caret->measure), static_cast<int>(ref.voice),
                                static_cast<int>(offset.numerator()),
                                static_cast<int>(offset.denominator()), key);
    } else {
        move(*document, ref, caret->measure, offset, key);
    }
}
} // namespace ghostnote::app
