// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_gestures.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/cursor.hpp>
#include <ghostnote/notation/measure_numbers.hpp>

#include <QScopedValueRollback>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

// The A-B loop's row: its height, and the air between it and the ink of its
// system or the numbers over it, in staff spaces.
constexpr double kLoopRow = 1.2;
constexpr double kLoopAir = 0.25;
constexpr double kNumbersTop = 2.1; // over the staff

// How far a selection and what is dimmed go over and under a system's staves.
constexpr double kSelectionAir = 0.55;
constexpr double kVeilAir = 0.3;
// A drag starts on a staff this near its lines, and this far out of its
// system's ends.
constexpr double kStaffReach = 0.7;
constexpr double kSystemReach = 0.6;
// From a column to the middle and to the right of its notes.
constexpr double kHeadMiddle = 0.6;
constexpr double kHeadRight = 1.2;
/// Between an end of the loop inside a measure and the notes after it.
constexpr double kLoopLead = 1.4;
constexpr double kGripUnder = 1.5; // from a single staff to its barline's grip
constexpr double kGripReach = 0.8; // from the middle of the grip to its foot
// How far past its measure's end a barline of several lines is drawn.
constexpr double kBarlineReach = 1.6;
constexpr double kNear = 1e-6;

const notation::SystemBox* systemOf(const notation::DisplayList& page, std::size_t measure) {
    const auto found = std::ranges::find_if(page.systems, [measure](const auto& each) {
        return measure >= each.firstMeasure && measure - each.firstMeasure < each.measureCount;
    });
    return found == page.systems.end() ? nullptr : &*found;
}

const notation::MeasureBox* boxOf(const notation::DisplayList& page, int measure) {
    const auto found = measure < 0
                           ? page.measures.end()
                           : std::ranges::find(page.measures, static_cast<std::size_t>(measure),
                                               &notation::MeasureBox::index);
    return found == page.measures.end() ? nullptr : &*found;
}

// The system of `page` nearest to `y`, or none on a page without one.
const notation::SystemBox* systemNear(const notation::DisplayList& page, double y) {
    const notation::SystemBox* nearest = nullptr;
    double best = 0.0;
    for (const notation::SystemBox& system : page.systems) {
        const double away = std::max({system.y - y, y - system.y - system.height, 0.0});
        if (nearest == nullptr || away < best) {
            nearest = &system;
            best = away;
        }
    }
    return nearest;
}

bool isIn(const notation::StaffBox& staff, const notation::SystemBox& system) {
    return staff.y >= system.y - kNear && staff.y <= system.y + system.height + kNear;
}

QRectF rowOver(const notation::DisplayList& page, const notation::MeasureBox& box) {
    const notation::SystemBox* system = systemOf(page, box.index);
    const double top = std::min(system != nullptr ? system->top : box.y, box.y - kNumbersTop);
    return {box.x, top - kLoopAir - kLoopRow, box.width, kLoopRow};
}

// Where a beat of a staff stands on a page: a column's place, or the middle of
// a measure with a rest alone.
struct Stop {
    std::size_t measure = 0;
    core::Fraction start;
    double x = 0.0; // of the left of its notes
    bool first = false;
    bool last = false;
    bool whole = false; // alone in its measure and silent

    [[nodiscard]] double middle(const notation::MeasureBox& box) const {
        return whole ? box.x + box.width / 2 : x + kHeadMiddle;
    }
};

// The beats of a staff in a measure, every voice's, in order.
std::vector<Stop> stopsOf(const notation::DisplayList& page, const core::Song& song,
                          std::size_t track, std::size_t staff, const notation::MeasureBox& box) {
    std::vector<Stop> stops;
    if (track >= song.trackCount() || staff >= song.track(track).staffCount() ||
        box.index >= song.measureCount()) {
        return stops;
    }
    const core::Measure& measure = song.track(track).staff(staff).measure(box.index);
    bool silent = true;
    for (const core::Voice& voice : measure.voices) {
        core::Fraction start;
        for (const core::Beat& beat : voice.beats) {
            stops.push_back({.measure = box.index, .start = start});
            silent = silent && beat.isRest();
            start += beat.duration.length();
        }
    }
    std::ranges::sort(stops, {}, &Stop::start);
    const auto same = std::ranges::unique(stops, {}, &Stop::start);
    stops.erase(same.begin(), same.end());
    auto column =
        std::ranges::lower_bound(page.columns, box.index, {}, &notation::ColumnBox::measure);
    std::erase_if(stops, [&](Stop& stop) {
        while (column != page.columns.end() && column->measure == box.index &&
               column->start < stop.start) {
            ++column;
        }
        const bool shown = column != page.columns.end() && column->measure == box.index &&
                           column->start == stop.start;
        stop.x = shown ? column->x : 0.0;
        return !shown;
    });
    if (stops.empty()) {
        stops.push_back({.measure = box.index, .start = {}, .x = box.x});
    }
    stops.front().first = true;
    stops.back().last = true;
    stops.front().whole = silent && stops.size() == 1;
    return stops;
}

// A beat of `staff` that starts at `start`, one with notes before a rest, as an
// edit of the notes leaves a rest its length; the first when none does.
core::RollNoteRef beatFrom(const core::Song& song, std::size_t track, std::size_t staff,
                           std::size_t measure, const core::Fraction& start) {
    core::RollNoteRef found{.track = track, .staff = staff, .measure = measure};
    bool any = false;
    const auto& voices = song.track(track).staff(staff).measure(measure).voices;
    for (std::size_t v = 0; v < voices.size(); ++v) {
        core::Fraction at;
        for (std::size_t b = 0; b < voices[v].beats.size(); ++b) {
            const core::Beat& beat = voices[v].beats[b];
            if (at == start && (!any || !beat.isRest())) {
                found.voice = v;
                found.beat = b;
                if (!beat.isRest()) {
                    return found;
                }
                any = true;
            }
            at += beat.duration.length();
        }
    }
    return found;
}

// Where the beat `at` starts in its measure; nothing when the song has none there.
std::optional<core::Fraction> startOf(const core::Song& song, const core::RollNoteRef& at) {
    if (at.track >= song.trackCount() || at.staff >= song.track(at.track).staffCount() ||
        at.measure >= song.measureCount()) {
        return std::nullopt;
    }
    const auto& beats =
        song.track(at.track).staff(at.staff).measure(at.measure).voices[at.voice].beats;
    if (at.beat > beats.size()) {
        return std::nullopt;
    }
    core::Fraction start;
    for (std::size_t b = 0; b < at.beat; ++b) {
        start += beats[b].duration.length();
    }
    return start;
}

} // namespace

void ScoreGestures::setDocument(ScoreDocument* score) {
    if (document_ == score) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = score;
    if (document_) {
        connect(document_, &ScoreDocument::selectionChanged, this, &ScoreGestures::checkBeats);
        connect(document_, &ScoreDocument::caretChanged, this, &ScoreGestures::checkBeats);
        connect(document_, &ScoreDocument::selectionChanged, this, &ScoreGestures::passageChanged);
        connect(document_, &ScoreDocument::sequenceChanged, this, &ScoreGestures::passageChanged);
    }
    setBeats(std::nullopt);
    emit documentChanged();
    emit passageChanged();
}

QVariantList ScoreGestures::measureNumbers(int page) const {
    QVariantList result;
    const auto list = document_ ? document_->page(page) : nullptr;
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (list && font != nullptr) {
        for (const notation::MeasureNumber& each : notation::measureNumbers(*list, *font)) {
            result.push_back(
                QVariantMap{{QStringLiteral("number"), static_cast<int>(each.measure) + 1},
                            {QStringLiteral("x"), each.foot.x},
                            {QStringLiteral("y"), each.foot.y}});
        }
    }
    return result;
}

QVariantList ScoreGestures::loopSpans(int page, int first, int last, double from, double to) const {
    QVariantList spans;
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list || first < 0) {
        return spans;
    }
    // Just before the notes that play at `seconds`, past the start of `box`.
    const auto within = [&](const notation::MeasureBox& box,
                            double seconds) -> std::optional<double> {
        const auto sequence = document_->sequence();
        if (!sequence || seconds < 0.0 ||
            document_->measureAt(seconds) != static_cast<int>(box.index) ||
            sequence->shareAt(sequence->playedMeasureAt(seconds), seconds) < 1e-6) {
            return std::nullopt;
        }
        const QVariantMap cursor = document_->cursorAt(seconds);
        return cursor.value(QStringLiteral("page"), -1).toInt() == page
                   ? std::optional(cursor.value(QStringLiteral("x")).toDouble() - kLoopLead)
                   : std::nullopt;
    };
    QRectF span;
    double system = 0.0;
    for (const notation::MeasureBox& box : list->measures) {
        if (box.index < static_cast<std::size_t>(first) || last < 0 ||
            box.index > static_cast<std::size_t>(last)) {
            continue;
        }
        const auto end = within(box, to);
        if (!span.isEmpty() && box.y == system) {
            span.setRight(end.value_or(box.x + box.width));
            continue;
        }
        if (!span.isEmpty()) {
            spans.append(span);
        }
        span = rowOver(*list, box);
        if (const auto start = within(box, from)) {
            span.setLeft(*start);
        }
        if (end) {
            span.setRight(*end);
        }
        system = box.y;
    }
    if (!span.isEmpty()) {
        spans.append(span);
    }
    return spans;
}

QVariantList ScoreGestures::veils(int page, int shown) const {
    QVariantList veils;
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list) {
        return veils;
    }
    for (const notation::SystemBox& system : list->systems) {
        const double top = system.top - kVeilAir;
        const double height = system.bottom + kVeilAir - top;
        const double end = system.x + system.width + kSystemReach;
        const auto veil = [&](double from, double to) {
            if (to > from) {
                veils.append(QRectF(from, top, to - from, height));
            }
        };
        const notation::MeasureBox* head = nullptr;
        const notation::MeasureBox* first = nullptr;
        const notation::MeasureBox* last = nullptr;
        for (const notation::MeasureBox& box : list->measures) {
            if (box.index < system.firstMeasure ||
                box.index - system.firstMeasure >= system.measureCount) {
                continue;
            }
            head = head == nullptr ? &box : head;
            const int measure = static_cast<int>(box.index);
            if (measure == shown || covers(measure)) {
                first = first == nullptr ? &box : first;
                last = &box;
            }
        }
        if (first == nullptr) {
            veil(system.x - kSystemReach, end);
        } else {
            veil(head->x, first->x);
            veil(last->x + last->width, end);
        }
    }
    return veils;
}

QVariantMap ScoreGestures::barlineAt(int page, int measure) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    const notation::MeasureBox* box = list ? boxOf(*list, measure) : nullptr;
    const notation::SystemBox* system = box != nullptr ? systemOf(*list, box->index) : nullptr;
    if (system == nullptr) {
        return {};
    }
    const double end = box->x + box->width;
    double right = end;
    for (const notation::LineItem& line : list->lines) {
        // A repeat's or the last one's several lines are one barline.
        if (line.role == notation::Role::Barline && line.from.x == line.to.x &&
            line.from.x > end - 0.1 && line.from.x < end + kBarlineReach && line.to.y > system->y &&
            line.from.y < system->y + system->height) {
            right = std::max(right, line.from.x);
        }
    }
    QVariantList pieces;
    std::vector<const notation::StaffBox*> staves;
    for (const notation::StaffBox& staff : list->staves) {
        if (isIn(staff, *system)) {
            pieces.append(QPointF(staff.y, staff.y + staff.height));
            staves.push_back(&staff);
        }
    }
    if (staves.empty()) {
        return {};
    }
    std::ranges::sort(staves, {}, &notation::StaffBox::y);
    const double under = staves.front()->y + staves.front()->height;
    return {{QStringLiteral("x"), right > end ? (end + right) / 2 : end},
            {QStringLiteral("pieces"), pieces},
            {QStringLiteral("grip"),
             staves.size() > 1 ? (under + staves[1]->y) / 2 : under + kGripUnder}};
}

int ScoreGestures::barlineUnder(int page, double x, double y, double reach) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list) {
        return -1;
    }
    int under = -1;
    double best = reach;
    for (const notation::MeasureBox& box : list->measures) {
        const double end = box.x + box.width;
        if (y < box.y || x < end - reach || x > end + kBarlineReach + reach) {
            continue;
        }
        const int measure = static_cast<int>(box.index);
        const QVariantMap bar = barlineAt(page, measure);
        const double away = std::abs(x - bar.value(QStringLiteral("x"), end).toDouble());
        const double foot =
            std::max(box.y + box.height, bar.value(QStringLiteral("grip")).toDouble() + kGripReach);
        if (away <= best && y <= foot) {
            under = measure;
            best = away;
        }
    }
    return under;
}

bool ScoreGestures::onStaff(int page, double x, double y) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    const notation::SystemBox* system = list ? systemNear(*list, y) : nullptr;
    if (system == nullptr) {
        return false;
    }
    const notation::MeasureBox* first = boxOf(*list, static_cast<int>(system->firstMeasure));
    return first != nullptr && x > first->x - kSystemReach &&
           x < system->x + system->width + kSystemReach &&
           std::ranges::any_of(
               list->staves,
               [&](const notation::StaffBox& over) {
                   return isIn(over, *system) && y > over.y - kStaffReach &&
                          std::ranges::any_of(list->staves, [&](const notation::StaffBox& under) {
                              return under.track == over.track && under.staff == over.staff &&
                                     isIn(under, *system) &&
                                     y < under.y + under.height + kStaffReach;
                          });
               });
}

void ScoreGestures::selectBeats(int fromPage, QPointF from, int toPage, QPointF to) {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const auto list = document_ ? document_->page(fromPage) : nullptr;
    const notation::SystemBox* start = list ? systemNear(*list, from.y()) : nullptr;
    const auto end = document_ ? document_->page(toPage) : nullptr;
    const notation::SystemBox* stop = end ? systemNear(*end, to.y()) : nullptr;
    if (song == nullptr || start == nullptr || stop == nullptr || document_->busy()) {
        return;
    }
    const notation::StaffBox* staff = nullptr;
    double best = 0.0;
    for (const notation::StaffBox& each : list->staves) {
        const double away = std::max({each.y - from.y(), from.y() - each.y - each.height, 0.0});
        if (isIn(each, *start) && (staff == nullptr || away < best)) {
            staff = &each;
            best = away;
        }
    }
    if (staff == nullptr) {
        return;
    }
    // Reading order: the systems one after the other, then across.
    const auto placeOf = [](const notation::SystemBox& system, double x) {
        return std::pair{system.firstMeasure, x};
    };
    const auto pressed = placeOf(*start, from.x());
    const auto reached = placeOf(*stop, to.x());
    const auto [low, high] = std::minmax(pressed, reached);
    std::optional<Stop> first;
    std::optional<Stop> last;
    for (int p = std::min(fromPage, toPage); p <= std::max(fromPage, toPage); ++p) {
        const auto page = document_->page(p);
        for (const notation::MeasureBox& box : page->measures) {
            const notation::SystemBox* system = systemOf(*page, box.index);
            if (system == nullptr || system->firstMeasure < low.first ||
                system->firstMeasure > high.first) {
                continue;
            }
            for (const Stop& each : stopsOf(*page, *song, staff->track, staff->staff, box)) {
                const auto at = placeOf(*system, each.middle(box));
                if (at > low && at < high) {
                    first = first ? first : each;
                    last = each;
                }
            }
        }
    }
    const QScopedValueRollback guard(selecting_, true);
    if (!first) {
        document_->clearSelection();
        setBeats(std::nullopt);
        return;
    }
    const bool forward = pressed <= reached;
    if (first->first && last->last) {
        const int head = static_cast<int>(first->measure);
        const int tail = static_cast<int>(last->measure);
        const core::Caret at = document_->caret();
        if (document_->selectionFirst() != head || document_->selectionLast() != tail ||
            at.track != staff->track || at.staff != staff->staff) {
            // On the staff dragged, ending at the first one: playback and what
            // is typed next go on from there.
            document_->caretToNote(static_cast<int>(staff->track), static_cast<int>(staff->staff),
                                   tail, 0, 0, at.string);
            selectMeasure(tail, false);
            selectMeasure(head, true);
        }
        setBeats(std::nullopt);
        return;
    }
    Beats chosen{.track = staff->track,
                 .staff = staff->staff,
                 .first = {first->measure, first->start},
                 .last = {last->measure, last->start},
                 .firstAt =
                     beatFrom(*song, staff->track, staff->staff, first->measure, first->start),
                 .lastAt = beatFrom(*song, staff->track, staff->staff, last->measure, last->start),
                 .notes = {},
                 .caret = {}};
    const core::Staff& part = song->track(chosen.track).staff(chosen.staff);
    for (std::size_t m = chosen.first.measure; m <= chosen.last.measure; ++m) {
        const auto& voices = part.measure(m).voices;
        for (std::size_t v = 0; v < voices.size(); ++v) {
            core::Fraction at;
            for (std::size_t b = 0; b < voices[v].beats.size(); ++b) {
                const core::Beat& beat = voices[v].beats[b];
                const Beat here{m, at};
                for (std::size_t n = 0;
                     here >= chosen.first && here <= chosen.last && n < beat.notes.size(); ++n) {
                    chosen.notes.push_back({chosen.track, chosen.staff, m, v, b, n});
                }
                at += beat.duration.length();
            }
        }
    }
    std::ranges::sort(chosen.notes);
    // The caret stays where the drag started: playback and what is typed next
    // go on from there.
    const Stop& anchor = forward ? *first : *last;
    const auto& voices = part.measure(anchor.measure).voices;
    core::Caret caret = document_->caret();
    caret.track = chosen.track;
    caret.staff = chosen.staff;
    caret.measure = anchor.measure;
    if (caret.voice >= voices.size() || voices[caret.voice].beats.empty()) {
        caret.voice = 0;
    }
    core::Fraction at;
    caret.beat = 0;
    for (const core::Beat& beat : voices[caret.voice].beats) {
        at += beat.duration.length();
        if (at > anchor.start) {
            break;
        }
        ++caret.beat;
    }
    if (staff->view == notation::StaffView::Tablature && staff->lines > 1) {
        const double space = staff->height / static_cast<double>(staff->lines - 1);
        caret.string = std::clamp(static_cast<int>(std::lround((from.y() - staff->y) / space)) + 1,
                                  1, static_cast<int>(staff->lines));
    }
    caret = core::clampCaret(*song, caret);
    chosen.caret = caret;
    if (beats_ == chosen) {
        return;
    }
    if (document_->caret() != caret || document_->hasSelection()) {
        document_->caretToNote(static_cast<int>(caret.track), static_cast<int>(caret.staff),
                               static_cast<int>(caret.measure), static_cast<int>(caret.voice),
                               static_cast<int>(caret.beat), caret.string);
    }
    document_->setRollSelection(chosen.notes);
    chosen.caret = document_->caret();
    setBeats(std::move(chosen));
}

void ScoreGestures::setBeats(std::optional<Beats> beats) {
    if (beats_ != beats) {
        beats_ = std::move(beats);
        ++beatsRevision_;
        emit beatsChanged();
        emit passageChanged();
    }
}

QVariantList ScoreGestures::passage() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const auto sequence = document_ ? document_->sequence() : nullptr;
    if (song == nullptr || !sequence) {
        return {};
    }
    if (document_->hasSelection()) {
        return document_->loopSpan(document_->selectionFirst(), document_->selectionLast());
    }
    const auto lengthOf = [&](std::size_t measure) {
        return song->measureHeader(measure).timeSignature.measureLength();
    };
    std::optional<Beat> first;
    std::optional<Beat> last;
    core::Fraction end; // in the last one's measure
    if (beats_) {
        if (!startOf(*song, beats_->lastAt)) {
            return {}; // an edit took them away
        }
        first = beats_->first;
        last = beats_->last;
        end = lengthOf(last->measure);
        // Up to the next beat of any voice, as it shows.
        for (const core::Voice& voice :
             song->track(beats_->track).staff(beats_->staff).measure(last->measure).voices) {
            core::Fraction start;
            for (const core::Beat& beat : voice.beats) {
                if (start > last->start) {
                    end = std::min(end, start);
                    break;
                }
                start += beat.duration.length();
            }
        }
    } else {
        const std::vector<core::RollNoteRef>& notes = document_->rollSelection();
        if (notes.size() < 2) {
            return {};
        }
        const auto [low, high] = std::ranges::minmax(notes, {}, &core::RollNoteRef::measure);
        for (const core::RollNoteRef& note : notes) {
            const bool opens = note.measure == low.measure;
            const bool closes = note.measure == high.measure;
            const auto start = opens || closes ? startOf(*song, note) : std::nullopt;
            const auto after = closes ? startOf(*song, {note.track, note.staff, note.measure,
                                                        note.voice, note.beat + 1, 0})
                                      : std::nullopt;
            if (start && opens) {
                first =
                    std::min(first.value_or(Beat{note.measure, *start}), {note.measure, *start});
            }
            if (start && after) {
                last = std::max(last.value_or(Beat{note.measure, *start}), {note.measure, *start});
                end = std::max(end, *after);
            }
        }
    }
    if (!first || !last || *first == *last) {
        return {};
    }
    const auto span = sequence->passage(first->measure, last->measure,
                                        (first->start / lengthOf(first->measure)).toDouble(),
                                        (end / lengthOf(last->measure)).toDouble());
    return span ? QVariantList{span->first, span->second} : QVariantList{};
}

void ScoreGestures::checkBeats() {
    if (!beats_ || selecting_) {
        return;
    }
    // Notes keep their beats through an edit that only changes them; with
    // rests alone there is but the caret to tell by.
    const core::Song* song = document_->editedSong();
    if (song == nullptr || document_->hasSelection() ||
        document_->rollSelection() != beats_->notes ||
        (beats_->notes.empty() && document_->caret() != beats_->caret)) {
        setBeats(std::nullopt);
        return;
    }
    auto first = startOf(*song, beats_->firstAt);
    auto last = startOf(*song, beats_->lastAt);
    if (!first || !last) {
        setBeats(std::nullopt);
        return;
    }
    // One voice's beats can move and another's stay: the area has them all.
    for (const core::RollNoteRef& note : beats_->notes) {
        const bool opens = note.measure == beats_->first.measure;
        const bool closes = note.measure == beats_->last.measure;
        const auto start = opens || closes ? startOf(*song, note) : std::nullopt;
        if (start && opens) {
            first = std::min(*first, *start);
        }
        if (start && closes) {
            last = std::max(*last, *start);
        }
    }
    Beats now = *beats_;
    now.first.start = *first;
    now.last.start = *last;
    setBeats(std::move(now));
}

bool ScoreGestures::clearBeats() {
    const bool had = beats_.has_value();
    if (had) {
        document_->clearSelection();
        setBeats(std::nullopt);
    }
    return had;
}

bool ScoreGestures::covers(int measure) const {
    if (measure < 0 || !document_) {
        return false;
    }
    if (beats_) {
        const auto m = static_cast<std::size_t>(measure);
        return m >= beats_->first.measure && m <= beats_->last.measure;
    }
    return document_->hasSelection() && measure >= document_->selectionFirst() &&
           measure <= document_->selectionLast();
}

QVariantList ScoreGestures::selectedAreas(int page) const {
    QVariantList areas;
    const auto list = document_ ? document_->page(page) : nullptr;
    const auto song = document_ ? document_->song() : nullptr;
    if (!list || !song || (!beats_ && !document_->hasSelection())) {
        return areas;
    }
    for (const notation::SystemBox& system : list->systems) {
        QRectF area;
        bool first = false;
        bool last = false;
        for (const notation::MeasureBox& box : list->measures) {
            const int measure = static_cast<int>(box.index);
            if (box.index < system.firstMeasure ||
                box.index - system.firstMeasure >= system.measureCount || !covers(measure)) {
                continue;
            }
            double left = box.x;
            double right = box.x + box.width;
            if (beats_) {
                const std::vector<Stop> stops =
                    stopsOf(*list, *song, beats_->track, beats_->staff, box);
                for (std::size_t s = 0; s < stops.size(); ++s) {
                    const Beat at{box.index, stops[s].start};
                    // Halfway between two beats, from the end of one's notes.
                    if (s > 0 && at == beats_->first) {
                        left = (stops[s - 1].x + kHeadRight + stops[s].x) / 2;
                        first = true;
                    }
                    if (s + 1 < stops.size() && at == beats_->last) {
                        right = (stops[s].x + kHeadRight + stops[s + 1].x) / 2;
                        last = true;
                    }
                }
                first = first || box.index == beats_->first.measure;
                last = last || box.index == beats_->last.measure;
            } else {
                first = first || measure == document_->selectionFirst();
                last = last || measure == document_->selectionLast();
            }
            if (area.isNull()) {
                area = QRectF(left, system.y, right - left, system.height);
            } else {
                area.setRight(right);
            }
        }
        if (area.isNull()) {
            continue;
        }
        if (beats_) {
            // The staff alone, its notation and its tablature.
            double top = system.y + system.height;
            double bottom = system.y;
            for (const notation::StaffBox& staff : list->staves) {
                if (staff.track == beats_->track && staff.staff == beats_->staff &&
                    isIn(staff, system)) {
                    top = std::min(top, staff.y);
                    bottom = std::max(bottom, staff.y + staff.height);
                }
            }
            if (bottom <= top) {
                continue;
            }
            area.setTop(top);
            area.setBottom(bottom);
        }
        areas.append(QVariantMap{
            {QStringLiteral("area"), area.adjusted(0.0, -kSelectionAir, 0.0, kSelectionAir)},
            {QStringLiteral("first"), first},
            {QStringLiteral("last"), last}});
    }
    return areas;
}

int ScoreGestures::measureUnder(int page, double x, double y) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (!list) {
        return -1;
    }
    const auto position = notation::measurePositionAt(*list, x, y);
    return position ? static_cast<int>(position->measure) : -1;
}

QRectF ScoreGestures::systemInk(int page, int measure) const {
    const auto list = document_ ? document_->page(page) : nullptr;
    if (list && measure >= 0) {
        const auto index = static_cast<std::size_t>(measure);
        for (const auto& system : list->systems) {
            if (index >= system.firstMeasure && index - system.firstMeasure < system.measureCount) {
                return {system.x, system.top, system.width, system.bottom - system.top};
            }
        }
    }
    return {};
}

int ScoreGestures::creditUnder(int page, double x, double y) const {
    const auto list = document_ && page == 0 ? document_->page(page) : nullptr;
    if (!list || !document_->song() || (!list->systems.empty() && y > list->systems.front().y)) {
        return -1;
    }
    for (const auto& item : list->texts) {
        // Layout numbers the lines of a credit by its field, from 1; what it
        // does not number (a page number, the copyright) is not edited here.
        if (item.role != notation::Role::Credit || item.symbol == 0) {
            continue;
        }
        if (y < item.origin.y - item.size || y > item.origin.y + 0.25 * item.size) {
            continue;
        }
        const double width = notation::textWidth(item);
        const double left = item.origin.x - (item.align == notation::TextAlign::Centre  ? width / 2
                                             : item.align == notation::TextAlign::Right ? width
                                                                                        : 0.0);
        if (x >= left && x <= left + width) {
            return static_cast<int>(item.symbol) - 1;
        }
    }
    return -1;
}

void ScoreGestures::selectMeasure(int measure, bool extend) {
    if (!document_ || measure < 0 || measure >= document_->measureCount()) {
        return;
    }
    if (!extend) {
        document_->caretToMeasure(measure);
    }
    const int delta = measure - document_->caretMeasure();
    if (delta != 0) {
        document_->extendSelection(delta);
    } else if (!document_->hasSelection()) {
        // Shift-arrow establishes the anchor even at a document boundary.
        document_->extendSelection(measure == 0 ? -1 : 1);
        if (document_->caretMeasure() != measure) {
            document_->extendSelection(-1);
        }
    }
}

void ScoreGestures::changeBreak(int measure, int kind) {
    if (!document_ || measure <= 0 || measure >= document_->measureCount() || kind < 0 ||
        kind > static_cast<int>(core::Break::Keep)) {
        return;
    }
    const std::array changes{
        std::pair{static_cast<std::size_t>(measure), static_cast<core::Break>(kind)}};
    document_->executeEdit(
        core::changeBreaks(*document_->song(), document_->shownScope(), changes));
}

void ScoreGestures::groupMeasures(int count) {
    if (!document_ || count < 0 || (count == 0 && !document_->hasSelection())) {
        return;
    }
    const int first = document_->hasSelection() ? document_->selectionFirst() : 0;
    const int last =
        document_->hasSelection() ? document_->selectionLast() : document_->measureCount() - 1;
    if (last <= first) {
        return;
    }
    std::vector<std::pair<std::size_t, core::Break>> changes;
    changes.reserve(static_cast<std::size_t>(last - first));
    const auto song = document_->song();
    const auto scope = document_->shownScope();
    int start = first;
    for (int i = first + 1; i <= last; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if (song->measureLayout(scope, index).breakBefore == core::Break::Page) {
            start = i;
            continue;
        }
        const bool next = count > 0 && (i - start) % count == 0;
        changes.emplace_back(index, next ? core::Break::System : core::Break::Keep);
    }
    document_->executeEdit(core::changeBreaks(*song, scope, changes));
}

} // namespace ghostnote::app
