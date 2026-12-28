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
#include <ghostnote/core/string_choice.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "failure_text.hpp"
#include "score_common.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>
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

bool sameBeat(const core::RollNoteRef& a, const core::RollNoteRef& b) {
    return std::tie(a.track, a.staff, a.measure, a.voice, a.beat) ==
           std::tie(b.track, b.staff, b.measure, b.voice, b.beat);
}

// The note under the point, or every one of the chord whose stem is.
std::vector<ScoreNote> choice(ScoreDocument* document, int index, QPointF point) {
    if (const std::optional<ScoreNote> note = pick(document, index, point)) {
        return {*note};
    }
    const auto page = document != nullptr ? document->page(index) : nullptr;
    const auto stem =
        page ? std::ranges::find_if(page->lines,
                                    [&](const notation::LineItem& line) {
                                        const auto [top, bottom] =
                                            std::minmax(line.from.y, line.to.y);
                                        return line.role == notation::Role::Stem &&
                                               std::abs(line.from.x - point.x()) < 0.35 &&
                                               point.y() > top - 0.2 && point.y() < bottom + 0.2;
                                    })
             : decltype(page->lines.begin()){};
    if (!page || stem == page->lines.end()) {
        return {};
    }
    const auto [top, bottom] = std::minmax(stem->from.y, stem->to.y);
    std::vector<ScoreNote> all = targets(document, index);
    std::optional<ScoreNote> head;
    double best = 1.0;
    for (const ScoreNote& note : all) {
        const double away = std::max({top - note.centre.y, note.centre.y - bottom, 0.0});
        if (std::abs(note.centre.x - stem->from.x) < 1.3 && away < best &&
            (stem->voice == 0 || stem->voice == note.ref.voice + 1)) {
            head = note;
            best = away;
        }
    }
    std::erase_if(all, [&](const ScoreNote& note) {
        return !head || !sameBeat(note.ref, head->ref) || note.tablature != head->tablature;
    });
    return all;
}

QRectF headBox(const ScoreNote& note) {
    const double w = note.space * 2;
    const double h = note.space * 1.45;
    return {note.centre.x - w / 2, note.centre.y - h / 2, w, h};
}

// How far the staff writes the beat of `ref` from where it sounds.
core::Interval toWritten(const core::Song& song, const core::RollNoteRef& ref) {
    const core::Track& track = song.track(ref.track);
    const core::Beat& beat =
        track.staff(ref.staff).measure(ref.measure).voices[ref.voice].beats[ref.beat];
    return core::writtenInterval(track.instrument().writtenOffset -
                                 core::kSemitonesPerOctave *
                                     core::ottavaOctaves(beat.effects.ottava));
}

bool isDrums(const core::Song& song, const core::RollNoteRef& ref) {
    const core::Track& track = song.track(ref.track);
    return track.instrument().kind == core::InstrumentKind::Percussion ||
           track.staff(ref.staff).clefAt(ref.measure) == core::Clef::Percussion;
}

} // namespace

QString writtenName(const core::Song& song, const core::RollNoteRef& ref) {
    const core::Note& note = *core::noteAt(song, ref);
    if (isDrums(song, ref)) {
        return drumSoundName(core::drumSound(core::drumId(note)).name);
    }
    return pitchText(core::transposed(note.pitch, toWritten(song, ref)).value_or(note.pitch));
}

bool ScoreNotePicker::drags(ScoreDocument* document, int page, QPointF point, bool any) const {
    const auto note = pick(document, page, point);
    return note && (any || std::ranges::binary_search(document->rollSelection(), note->ref));
}

QVariantMap ScoreNotePicker::under(ScoreDocument* document, int page, QPointF point,
                                   double cramped) const {
    const std::vector<ScoreNote> chosen = choice(document, page, point);
    if (chosen.empty()) {
        return {};
    }
    const core::Song& song = *document->editedSong();
    const auto isChosen = [&](const core::RollNoteRef& ref) {
        return std::ranges::contains(chosen, ref, &ScoreNote::ref);
    };
    QVariantList boxes;
    QVariantList crowd;
    double top = chosen.front().centre.y;
    double bottom = top;
    for (const ScoreNote& note : targets(document, page)) {
        if (isChosen(note.ref)) {
            boxes.append(headBox(note));
        }
        if (sameBeat(note.ref, chosen.front().ref) && note.tablature == chosen.front().tablature) {
            top = std::min(top, note.centre.y);
            bottom = std::max(bottom, note.centre.y);
            const auto& position = core::noteAt(song, note.ref)->position;
            const QString name = writtenName(song, note.ref);
            crowd.append(
                QVariantMap{{QStringLiteral("name"), position ? tr("%1 · string %2, fret %3")
                                                                    .arg(name)
                                                                    .arg(int{position->string})
                                                                    .arg(int{position->fret})
                                                              : name},
                            {QStringLiteral("chosen"),
                             std::ranges::binary_search(document->rollSelection(), note.ref)}});
        }
    }
    if (crowd.size() < 3 || bottom - top > cramped * static_cast<double>(crowd.size() - 1)) {
        crowd.clear();
    }
    const auto notes = static_cast<int>(chosen.size());
    return {{QStringLiteral("boxes"), boxes},
            {QStringLiteral("crowd"), crowd},
            {QStringLiteral("name"), notes == 1
                                         ? writtenName(song, chosen.front().ref)
                                         : tr("The whole chord (%n note(s))", nullptr, notes)},
            {QStringLiteral("chosen"), std::ranges::all_of(chosen, [&](const ScoreNote& note) {
                 return std::ranges::binary_search(document->rollSelection(), note.ref);
             })}};
}

void ScoreNotePicker::chooseOf(ScoreDocument* document, int page, QPointF point, int first,
                               int last) const {
    const std::vector<ScoreNote> under = choice(document, page, point);
    if (under.empty()) {
        return;
    }
    core::RollNoteRef ref = under.front().ref;
    const auto& notes = document->editedSong()
                            ->track(ref.track)
                            .staff(ref.staff)
                            .measure(ref.measure)
                            .voices[ref.voice]
                            .beats[ref.beat]
                            .notes;
    std::vector<core::RollNoteRef> chosen;
    const auto [low, high] = std::minmax(first, last);
    for (int n = std::max(low, 0); n <= high && n < static_cast<int>(notes.size()); ++n) {
        ref.note = static_cast<std::size_t>(n);
        chosen.push_back(ref);
    }
    if (document->hasSelection()) {
        document->clearSelection();
    }
    document->setRollSelection(std::move(chosen));
}

QVariantMap ScoreNotePicker::chordColumn(ScoreDocument* document, int page, QPointF point) const {
    const std::vector<ScoreNote> all = targets(document, page);
    const ScoreNote* nearest = nullptr;
    const auto away = [&](const ScoreNote& note) {
        return std::max(std::abs(note.centre.x - point.x()) - 1.2, 0.0) * 8 +
               std::abs(note.centre.y - point.y());
    };
    for (const ScoreNote& note : all) {
        if (nearest == nullptr || away(note) < away(*nearest)) {
            nearest = &note;
        }
    }
    if (nearest == nullptr || std::abs(nearest->centre.x - point.x()) > 1.2 ||
        std::ranges::count_if(all, [&](const ScoreNote& note) {
            return note.tablature == nearest->tablature && sameBeat(note.ref, nearest->ref);
        }) < 2) {
        return {};
    }
    return {{QStringLiteral("left"), nearest->centre.x - 1.2},
            {QStringLiteral("right"), nearest->centre.x + 1.2}};
}

bool ScoreNotePicker::hit(ScoreDocument* document, int page, QPointF point) const {
    return pick(document, page, point).has_value();
}

bool ScoreNotePicker::tap(ScoreDocument* document, int page, QPointF point, int modifiers) const {
    const std::vector<ScoreNote> notes = choice(document, page, point);
    if (notes.empty()) {
        return false;
    }
    const auto& ref = notes.front().ref;
    if (notes.size() > 1) {
        chooseOf(document, page, point, 0, static_cast<int>(notes.size()) - 1);
        return true;
    }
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
            result.append(headBox(note));
        }
    }
    return result;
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
    // Strings down, on a tablature, where the note sounds the same.
    int strings = 0;
    QPointF landing(note->centre.x, note->centre.y);
    // Another lane of the kit whose stroke sounds the same key.
    bool restrike = false;
    const bool drums = isDrums(song, ref);
    if (vertical && !copy) {
        const int steps = static_cast<int>(std::lround((from.y() - to.y()) / note->space));
        if (!drums && note->tablature) {
            strings = steps * -1;
            landing.ry() += strings * note->space;
        } else if (!drums) {
            // The line or the space pointed at, with the key's accidental.
            const int lines = static_cast<int>(std::lround(2 * (from.y() - to.y()) / note->space));
            const std::optional<core::Pitch> pitch =
                lines == 0
                    ? std::nullopt
                    : core::pitchWritten(song, core::caretOn(song, ref),
                                         notation::writtenStep(song, ref).value_or(0) + lines);
            if (lines != 0 && !pitch) {
                return reject(ScoreDocument::refusalText(core::Refusal::OutOfRange));
            }
            key = pitch ? pitch->midiNumber() : key;
            landing.ry() -= lines * note->space / 2;
        } else if (steps != 0) {
            // From the lane of its stroke, which the key it sounds may not be.
            const int lane = core::drumLane(beat.notes[ref.note]);
            key = lane > 0 ? core::drumLaneKeyAt(lane - steps) : 0;
            if (key == 0) {
                return reject(tr("Choose a lane in the drum kit."));
            }
            restrike = key == note->key;
            const int was = core::drumSound(core::drumId(beat.notes[ref.note])).step;
            landing.ry() += (core::drumSound(key).step - was) * note->space / 2;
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
    if (measure == ref.measure && offset == note->offset && key == note->key && !restrike &&
        strings == 0) {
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
        auto edit = copy           ? core::copyNotes(song, notes, by)
                    : strings != 0 ? core::moveNotesAcross(song, notes, by, 0, strings)
                    : restrike     ? core::restrikeNotes(song, notes, key)
                                   : core::moveNotes(song, notes, by, key - note->key);
        if (edit.refused) {
            return reject(ScoreDocument::refusalText(*edit.refused));
        }
        const int string = edit.notes.front().string;
        if (!drums) {
            key = edit.notes.front().key; // a harmonic sounds another on another string
        }
        const core::Interval up = toWritten(song, ref);
        const int written = key + up.semitones;
        const core::KeySignature& sounding = song.measureHeader(measure).keySignature;
        QString label =
            pitchText(core::isMidi(written) ? core::transposed(sounding, up).spell(written)
                                            : sounding.spell(key));
        if (drums) {
            label = vertical && !copy ? drumSoundName(core::drumSound(key).name)
                                      : writtenName(song, ref);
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
        QVariantMap result{{QStringLiteral("key"), key}, {QStringLiteral("label"), label}};
        if (vertical && !copy) {
            result.insert(QStringLiteral("at"), landing);
        }
        if (apply) {
            const QString was = drums ? QString() : writtenName(song, ref);
            const auto moved = static_cast<int>(notes.size());
            if (document->takeNotes(std::move(edit)) && !copy) {
                result.insert(
                    QStringLiteral("done"),
                    moved > 1 || drums || !vertical ? tr("%n note(s) moved", nullptr, moved)
                    : strings != 0 ? tr("%1 moved to string %2").arg(was).arg(string)
                                   : tr("%1 changed to %2")
                                         .arg(was, label.section(QStringLiteral(" · "), 0, 0)));
            }
        }
        return result;
    } catch (const std::exception& e) {
        return reject(failureText(e));
    }
}

} // namespace ghostnote::app
