// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/transpose.hpp>

#include <algorithm>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

namespace ghostnote::core {

namespace {

// The track or measure of a note that was removed with it.
constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();

// The beat `caret` is on, which is no free slot.
const Beat& beatOf(const Song& song, const Caret& caret) {
    return song.track(caret.track)
        .staff(caret.staff)
        .measure(caret.measure)
        .voices.at(caret.voice)
        .beats.at(caret.beat);
}

} // namespace

void EditSession::start(std::size_t track) noexcept {
    caret_ = Caret{.track = track};
    input_ = Duration{};
    typed_.reset();
    selected_ = std::monostate{};
    landed_ = {};
}

void EditSession::showTrack(const Song& song, std::optional<std::size_t> track) {
    shown_ = track;
    fit(song);
}

void EditSession::songChanged(const Song& song, const Changes& changes) {
    typed_.reset();
    caret_.track = changes.tracks.followOrNext(caret_.track, landed_.track);
    caret_.measure = changes.measures.followOrNext(caret_.measure, landed_.measure);
    if (shown_) {
        shown_ = changes.tracks.followOrNext(*shown_, landed_.shown);
    }
    if (Range* const range = std::get_if<Range>(&selected_)) {
        range->anchor = changes.measures.followOrNext(range->anchor);
    } else if (Chosen* const chosen = std::get_if<Chosen>(&selected_)) {
        if (changes.tracks.kind == IndexMove::Kind::Unknown ||
            changes.measures.kind == IndexMove::Kind::Unknown) {
            selected_ = std::monostate{};
        } else if (changes.tracks.moves() || changes.measures.moves()) {
            // A note whose track or measure was removed is none the song has.
            const auto follow = [&changes](RollNoteRef& note) {
                note.track = changes.tracks.follow(note.track).value_or(kNowhere);
                note.measure = changes.measures.follow(note.measure).value_or(kNowhere);
            };
            std::ranges::for_each(chosen->notes, follow);
            follow(chosen->focus);
            follow(chosen->anchor);
        }
    }
    fit(song);
}

void EditSession::undo(Document& document) {
    step(document, &Document::undo);
}

void EditSession::redo(Document& document) {
    step(document, &Document::redo);
}

void EditSession::step(Document& document, void (Document::*back)()) {
    const Song& before = document.song();
    const bool followed = hasCaret(before) && !onFreeSlot(before, caret_) &&
                          beatOf(before, caret_).duration == input_;
    (document.*back)();
    songChanged(document.song(), document.lastChanges());
    if (followed && hasCaret(document.song())) {
        followBeat(document.song());
    }
}

void EditSession::move(const Song& song, CaretMove move) {
    if (!hasCaret(song)) {
        return;
    }
    typed_.reset();
    selected_ = std::monostate{};
    caret_ = moveCaret(song, caret_, move);
    followBeat(song);
}

bool EditSession::setVoice(const Song& song, std::size_t voice) {
    if (!hasCaret(song) || voice >= Measure::kMaxVoices || voice == caret_.voice) {
        return false;
    }
    typed_.reset();
    clearNotes();
    caret_.voice = voice;
    caret_ = clampCaret(song, caret_);
    followBeat(song);
    return true;
}

void EditSession::place(const Song& song, const Caret& caret) {
    if (!hasCaret(song)) {
        return;
    }
    selected_ = std::monostate{};
    moveTo(song, caret);
}

void EditSession::moveTo(const Song& song, const Caret& caret) {
    typed_.reset();
    caret_ = clampCaret(song, caret);
    followBeat(song);
}

EditSession::Measures EditSession::selection() const noexcept {
    if (const Chosen* const chosen = std::get_if<Chosen>(&selected_)) {
        const auto [first, last] =
            std::ranges::minmax_element(chosen->notes, {}, &RollNoteRef::measure);
        return {.first = first->measure, .count = last->measure - first->measure + 1};
    }
    const Range* const range = std::get_if<Range>(&selected_);
    const std::size_t from = range != nullptr ? range->anchor : caret_.measure;
    const std::size_t first = std::min(from, caret_.measure);
    return {.first = first, .count = std::max(from, caret_.measure) - first + 1};
}

const std::vector<RollNoteRef>& EditSession::notes() const noexcept {
    static const std::vector<RollNoteRef> kNone;
    const Chosen* const chosen = std::get_if<Chosen>(&selected_);
    return chosen != nullptr ? chosen->notes : kNone;
}

std::optional<RollNoteRef> EditSession::focusedNote() const noexcept {
    const Chosen* const chosen = std::get_if<Chosen>(&selected_);
    return chosen != nullptr ? std::optional(chosen->focus) : std::nullopt;
}

std::optional<RollNoteRef> EditSession::anchorNote() const noexcept {
    const Chosen* const chosen = std::get_if<Chosen>(&selected_);
    return chosen != nullptr ? std::optional(chosen->anchor) : std::nullopt;
}

void EditSession::selectNotes(const Song& song, std::vector<RollNoteRef> notes,
                              const std::optional<RollNoteRef>& focus,
                              const std::optional<RollNoteRef>& anchor) {
    std::ranges::sort(notes);
    const auto twice = std::ranges::unique(notes);
    notes.erase(twice.begin(), twice.end());
    std::erase_if(notes, [&song](const RollNoteRef& note) { return !noteAt(song, note); });
    if (notes.empty()) {
        selected_ = std::monostate{};
        return;
    }
    const auto among = [&notes](const std::optional<RollNoteRef>& note) {
        return note && std::ranges::binary_search(notes, *note);
    };
    Chosen chosen{.notes = {}, .focus = among(focus) ? *focus : notes.back(), .anchor = {}};
    chosen.anchor = among(anchor) ? *anchor : chosen.focus;
    if (among(focus)) {
        moveTo(song, caretOn(song, chosen.focus));
    }
    chosen.notes = std::move(notes);
    selected_ = std::move(chosen);
}

bool EditSession::clearNotes() noexcept {
    const bool had = std::holds_alternative<Chosen>(selected_);
    if (had) {
        selected_ = std::monostate{};
    }
    return had;
}

void EditSession::extendSelection(const Song& song, long long measures) {
    if (!hasCaret(song) || measures == 0) {
        return;
    }
    if (!hasSelection()) {
        selected_ = Range{.anchor = caret_.measure};
    }
    const auto last = static_cast<long long>(song.measureCount()) - 1;
    Caret caret = caret_;
    caret.measure = static_cast<std::size_t>(
        std::clamp(static_cast<long long>(caret_.measure) + measures, 0LL, last));
    caret.beat = 0;
    moveTo(song, caret);
}

void EditSession::selectAll(const Song& song) {
    if (!hasCaret(song)) {
        return;
    }
    selected_ = Range{.anchor = song.measureCount() - 1};
    Caret caret = caret_;
    caret.measure = 0;
    caret.beat = 0;
    moveTo(song, caret);
}

bool EditSession::clearSelection() noexcept {
    const bool had = !std::holds_alternative<std::monostate>(selected_);
    selected_ = std::monostate{};
    return had;
}

EditSession::EditSession(std::shared_ptr<Clipboard> clipboard) {
    shareClipboard(std::move(clipboard));
}

void EditSession::shareClipboard(std::shared_ptr<Clipboard> clipboard) {
    clipboard_ = clipboard ? std::move(clipboard) : std::make_shared<Clipboard>();
}

EditSession::Measures EditSession::copy(const Song& song, std::span<const std::size_t> inView) {
    const Measures range = selection();
    // The track shown alone, or every track from the first.
    const bool alone = shown_ || inView.size() == 1;
    clipboard_->hold(
        copyMeasures(song, range.first, range.count, alone ? caret_.track : 0, alone ? 1 : 0));
    return range;
}

bool EditSession::paste(Document& document, PasteMode mode, std::span<const std::size_t> inView) {
    // Held while it is pasted, whatever else is copied meanwhile.
    const std::shared_ptr<const MeasureClip> clip = clipboard_->clip();
    if (!clip) {
        throw std::logic_error("paste: nothing was copied");
    }
    const std::size_t at = selection().first;
    // One copied track goes to the caret's; several to the tracks of the same
    // places from the first.
    const std::size_t track = clip->tracks.size() == 1 ? caret_.track : 0;
    std::unique_ptr<Command> command = makePaste(document.song(), *clip, at, track, mode, inView);
    if (!command) {
        return false;
    }
    Caret caret = caret_;
    caret.measure = at + clip->measureCount() - 1;
    caret.beat = 0;
    selected_ = std::monostate{};
    const bool changed =
        enter(document, Entry{.command = std::move(command), .caret = caret}).changed;
    selected_ = Range{.anchor = at}; // once in, so that it does not follow its own measures
    return changed;
}

bool EditSession::transpose(Document& document, int semitones,
                            std::span<const std::size_t> inView) {
    if (semitones == 0 || !hasCaret(document.song())) {
        return false;
    }
    const Measures range = selection();
    Transposition what{.semitones = semitones,
                       .first = range.first,
                       .count = range.count,
                       .tracks = std::vector<std::size_t>(inView.begin(), inView.end())};
    if (shown_) {
        what.tracks = {caret_.track};
    }
    std::unique_ptr<Command> command = makeTranspose(document.song(), what);
    typed_.reset();
    if (!command) {
        return false;
    }
    document.execute(std::move(command));
    fit(document.song());
    return true;
}

EntryResult EditSession::enter(Document& document, Entry entry) {
    clearNotes();
    return run(document, std::move(entry));
}

EntryResult EditSession::enter(Document& document, NoteGroupEdit edit) {
    typed_.reset();
    EntryResult result{.changed = false, .refused = edit.refused};
    if (edit.refused) {
        return result;
    }
    if (edit.command) {
        document.execute(std::move(edit.command));
        result.changed = true;
    }
    if (edit.notes.empty() && hasSelection()) {
        fit(document.song());
        followBeat(document.song());
        return result;
    }
    std::vector<RollNoteRef> notes;
    notes.reserve(edit.notes.size());
    for (const PlacedNote& note : edit.notes) {
        notes.push_back(note.ref);
    }
    const std::optional<RollNoteRef> first =
        notes.empty() ? std::nullopt : std::optional(notes.front());
    selectNotes(document.song(), std::move(notes), first);
    fit(document.song());
    return result;
}

EntryResult EditSession::run(Document& document, Entry entry) {
    typed_.reset();
    caret_ = entry.caret;
    EntryResult result{.changed = false, .refused = entry.refused};
    try {
        if (entry.command && !entry.refused) {
            document.execute(std::move(entry.command));
            result.changed = true;
            // The entry says where the caret goes; where the selection started
            // follows its measure.
            if (Range* const range = std::get_if<Range>(&selected_)) {
                range->anchor = document.lastChanges().measures.followOrNext(range->anchor);
            }
        }
    } catch (...) {
        fit(document.song());
        throw;
    }
    fit(document.song());
    return result;
}

EntryResult EditSession::typeDigit(Document& document, int digit, Clock::time_point now) {
    const std::optional<Typed> first = std::exchange(typed_, std::nullopt);
    const bool second = first && first->digit > 0 && first->caret == caret_ &&
                        first->revision == document.revision() &&
                        (twoDigitWindow_ == std::chrono::milliseconds::zero() ||
                         now - first->at <= twoDigitWindow_);
    if (second) {
        // The first digit's note goes, so that both digits are one undo step.
        const bool undone = first->changed;
        if (undone) {
            document.undo();
        }
        const int fret = first->digit * 10 + digit;
        Entry two = enterFret(document.song(), caret_, fret, input_, typing_);
        if (!two.refused) {
            const EntryResult entered = enter(document, std::move(two));
            if (undone && !entered.changed) {
                // Both digits restored the original fret. The first digit was provisional.
                document.discardRedo();
            }
            return EntryResult{.changed = entered.changed || undone};
        }
        // Off the neck: the first digit stays, and the second starts a fret.
        if (undone) {
            document.redo();
        }
    }
    const EntryResult result =
        enter(document, enterFret(document.song(), caret_, digit, input_, typing_));
    if (!result.refused) {
        clearSelection();
        typed_ = Typed{.digit = digit,
                       .caret = caret_,
                       .revision = document.revision(),
                       .changed = result.changed,
                       .at = now};
    }
    return result;
}

EntryResult EditSession::setInput(Document& document, Duration duration) {
    typed_.reset();
    input_ = duration;
    if (!hasCaret(document.song())) {
        return {};
    }
    return run(document, setBeatDuration(document.song(), caret_, input_));
}

void EditSession::fit(const Song& song) {
    if (!hasCaret(song)) {
        clearNotes();
        return;
    }
    if (shown_) {
        caret_.track = *shown_;
    }
    caret_ = clampCaret(song, caret_);
    if (Range* const range = std::get_if<Range>(&selected_)) {
        range->anchor = std::min(range->anchor, song.measureCount() - 1);
    } else if (Chosen* const chosen = std::get_if<Chosen>(&selected_)) {
        std::erase_if(chosen->notes,
                      [&song](const RollNoteRef& note) { return !noteAt(song, note); });
        if (chosen->notes.empty()) {
            selected_ = std::monostate{};
            return;
        }
        if (!std::ranges::binary_search(chosen->notes, chosen->focus)) {
            chosen->focus = chosen->notes.back();
        }
        if (!std::ranges::binary_search(chosen->notes, chosen->anchor)) {
            chosen->anchor = chosen->focus;
        }
    }
}

std::optional<NoteValue> EditSession::steppedValue(NoteValue value, int steps) {
    const auto it = std::ranges::find(kInputValues, value);
    const auto to = it - kInputValues.begin() + steps;
    if (it == kInputValues.end() || to < 0 || to >= std::ssize(kInputValues)) {
        return std::nullopt;
    }
    return kInputValues.at(static_cast<std::size_t>(to));
}

void EditSession::followBeat(const Song& song) {
    if (onFreeSlot(song, caret_)) {
        return;
    }
    const Duration duration = beatOf(song, caret_).duration;
    const Tuplet tuplet = duration.tuplet();
    const bool offered =
        tuplet.isNone() || std::ranges::any_of(kInputTuplets, [&tuplet](const InputTuplet& item) {
            return item.actual == tuplet.actual() && item.normal == tuplet.normal();
        });
    const bool typed = std::ranges::find(kInputValues, duration.value()) != kInputValues.end();
    if (offered && typed && duration.dots() <= 1) {
        input_ = duration;
    }
}

} // namespace ghostnote::core
