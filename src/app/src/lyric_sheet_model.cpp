// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lyric_sheet_model.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "score_common.hpp"
#include <QClipboard>
#include <QGuiApplication>
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <span>
#include <string_view>

namespace ghostnote::app {

namespace {

/// How long after a note is heard a finger marks it, in seconds.
constexpr double kReaction = 0.03;
/// How early the first tap may come before the first note.
constexpr double kEarly = 0.6;
/// How long the last note of a line stays lit once it ended.
constexpr double kLinger = 1.0;
/// A cursor past the end of any text.
constexpr int kEnd = std::numeric_limits<int>::max();

/// How many characters of a QString the first `bytes` of `text` take.
int lengthAsQString(std::string_view text, std::size_t bytes) {
    int length = 0;
    for (const char c : text.substr(0, bytes)) {
        const auto byte = static_cast<unsigned char>(c);
        length += byte >= 0xF0 ? 2 : (byte & 0xC0U) != 0x80 ? 1 : 0;
    }
    return length;
}

LyricRowWords wordsOf(const core::LyricLine& line) {
    LyricRowWords words{.text = qstring(line.text), .notes = line.notes};
    words.parts.reserve(line.syllables.size());
    for (const core::LineSyllable& each : line.syllables) {
        words.parts.push_back({.begin = lengthAsQString(line.text, each.begin),
                               .end = lengthAsQString(line.text, each.end),
                               .wordStart = each.wordStart,
                               .wordEnd = each.wordEnd});
    }
    return words;
}

bool sameStart(const core::LyricNote& a, const core::LyricNote& b) {
    return a.place == b.place && a.verse == b.verse;
}

core::SyllableRule rulePreferred() {
    return QLocale().language() == QLocale::Spanish ? core::SyllableRule::Spanish
                                                    : core::SyllableRule::Hyphens;
}

} // namespace

LyricSheetModel::LyricSheetModel(QObject* parent) : QAbstractListModel(parent) {}

void LyricSheetModel::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, &LyricSheetModel::songChanged);
        connect(document_, &ScoreDocument::songReplaced, this, [this] {
            forgetSong();
            reload();
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            if (caret().track != track_ || caret().staff != staff_) {
                reload();
            }
        });
        connect(document_, &ScoreDocument::sequenceChanged, this, [this] {
            moments_.reset();
            findPlayed();
        });
    }
    forgetSong();
    emit documentChanged();
    reload();
}

void LyricSheetModel::forgetSong() {
    starts_.clear();
    dropUnplaced();
}

void LyricSheetModel::setActive(bool active) {
    if (active == active_) {
        return;
    }
    active_ = active;
    if (!active) {
        finishMarking();
    }
    emit activeChanged();
    reload();
}

void LyricSheetModel::setSpanish(bool spanish) {
    if (!sheet_ || marking_ || spanish == this->spanish()) {
        return;
    }
    // What is written keeps its words and its lines, parted the other way.
    for (std::size_t row = 0; row < sheet_->rows().size(); ++row) {
        keepStart(row);
    }
    draft_.reset();
    ruleChosen_ = true;
    rule_ = spanish ? core::SyllableRule::Spanish : core::SyllableRule::Hyphens;
    if (!edit(sheet_->part(rule_, caret()))) {
        rebuild(true);
    }
    emit textChanged();
    emit hintChanged();
    emit fieldReset(kEnd);
}

bool LyricSheetModel::spanish() const noexcept {
    return sheet_ && sheet_->rule() == core::SyllableRule::Spanish;
}

bool LyricSheetModel::fretted() const noexcept {
    return sheet_ && document_ && document_->song() != nullptr &&
           document_->song()->track(track_).staff(staff_).isFretted();
}

bool LyricSheetModel::empty() const {
    return !sheet_ || std::ranges::all_of(sheet_->rows(), [](const core::LyricRow& row) {
        return row.line.syllables.empty();
    });
}

int LyricSheetModel::count() const noexcept {
    return count_;
}

void LyricSheetModel::setRow(int row) {
    row = std::clamp(row, -1, count_ - 1);
    if (row == row_) {
        return;
    }
    const int before = std::exchange(row_, row);
    const bool drafted = draft_.has_value();
    draft_.reset();
    typing_ = {};
    said_.clear();
    if (drafted) {
        emit rowEdited(before);
    }
    emit rowChanged();
    emit textChanged();
    emit hintChanged();
}

QString LyricSheetModel::text() const {
    if (draft_) {
        return *draft_;
    }
    const core::LyricRow* row = rowOf(row_);
    return row != nullptr ? qstring(row->line.text) : QString();
}

bool LyricSheetModel::settled() const {
    return rowOf(row_) == nullptr || sheet_->settled(static_cast<std::size_t>(row_));
}

QString LyricSheetModel::hint() const {
    if (!said_.isEmpty()) {
        return said_;
    }
    if (rowOf(row_) == nullptr) {
        return tr("Click a line and type. Drag a syllable that falls on the wrong note.");
    }
    const LyricRowWords said = words(row_);
    const auto notes = sheet_->notes(static_cast<std::size_t>(row_));
    const auto here = static_cast<std::size_t>(row_);
    if (const std::size_t left = sheet_->leftover(here); left > 0) {
        return tr("%n syllable(s) without a note.", nullptr, static_cast<int>(left));
    }
    if (said.parts.empty()) {
        return tr("This line has %n note(s).", nullptr, static_cast<int>(notes.size()));
    }
    const std::size_t next = said.notes.back() + 1;
    const auto free =
        std::ranges::count_if(notes.subspan(std::min(next, notes.size())),
                              [](const core::LyricNote& note) { return !note.slurred; });
    return free > 0 ? tr("%n note(s) left.", nullptr, static_cast<int>(free))
                    : tr("Every syllable has its note.");
}

void LyricSheetModel::setPosition(double seconds) {
    if (seconds == position_) {
        return;
    }
    position_ = seconds;
    emit positionChanged();
    findPlayed();
}

QString LyricSheetModel::nextSyllable() const {
    if (!marking_ || !sheet_ || marking_->row >= sheet_->rows().size()) {
        return {};
    }
    const core::LyricLine& line = sheet_->rows()[marking_->row].line;
    return marking_->syllable < line.syllables.size() ? qstring(line.syllable(marking_->syllable))
                                                      : QString();
}

int LyricSheetModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count_;
}

QVariant LyricSheetModel::data(const QModelIndex& index, int role) const {
    const core::LyricRow* row = index.isValid() ? rowOf(index.row()) : nullptr;
    if (row == nullptr) {
        return {};
    }
    const auto here = static_cast<std::size_t>(index.row());
    const core::LyricStanza& stanza = sheet_->stanzas()[row->stanza];
    const std::size_t measure = stanza.notes[row->from].place.measure;
    switch (role) {
    case HeadingRole:
        if (row->from != 0) {
            return QString();
        }
        return stanza.section.empty() ? tr("Measure %1").arg(measure + 1) : qstring(stanza.section);
    case PassRole: {
        if (row->from != 0) {
            return QString();
        }
        if (!stanza.played) {
            return tr("verse %1, not sung by any repeat").arg(stanza.pass + 1);
        }
        const std::size_t first = stanza.measures.front().measure;
        const bool several = std::ranges::count_if(sheet_->stanzas(), [&](const auto& each) {
                                 return each.measures.front().measure == first;
                             }) > 1;
        return several ? tr("time %1").arg(stanza.pass + 1) : QString();
    }
    case MeasureRole:
        return static_cast<int>(measure) + 1;
    case LeftoverRole:
        return static_cast<int>(sheet_->leftover(here));
    case RunsOnRole:
        return sheet_->canRunOn(here);
    case TextRole:
        return qstring(row->line.text);
    default:
        return {};
    }
}

QHash<int, QByteArray> LyricSheetModel::roleNames() const {
    return {{HeadingRole, "heading"},   {PassRole, "pass"},     {MeasureRole, "measure"},
            {LeftoverRole, "leftover"}, {RunsOnRole, "runsOn"}, {TextRole, "text"}};
}

int LyricSheetModel::rowAtCaret() const {
    if (!sheet_ || count_ == 0) {
        return -1;
    }
    const core::Caret at = caret();
    const core::LyricBeat place{.measure = at.measure, .beat = at.beat};
    if (const auto row = sheet_->rowAt(place, 0)) {
        return static_cast<int>(*row);
    }
    // A rest, or another voice: the first line that ends after it.
    for (std::size_t row = 0; row < sheet_->rows().size(); ++row) {
        const core::LyricNote& last = sheet_->notes(row).back();
        if (last.verse == 0 && last.place.measure >= at.measure) {
            return static_cast<int>(row);
        }
    }
    return 0;
}

void LyricSheetModel::caretToRow(int row) {
    if (rowOf(row) == nullptr) {
        return;
    }
    const core::LyricBeat place = sheet_->notes(static_cast<std::size_t>(row)).front().place;
    const std::vector<core::Note>& notes = document_->song()
                                               ->track(track_)
                                               .staff(staff_)
                                               .measure(place.measure)
                                               .voices[0]
                                               .beats[place.beat]
                                               .notes;
    const int string = notes.front().position ? notes.front().position->string : 1;
    document_->caretToNote(static_cast<int>(track_), static_cast<int>(staff_),
                           static_cast<int>(place.measure), 0, static_cast<int>(place.beat),
                           string);
}

double LyricSheetModel::secondsAt(int row) const {
    const auto found = std::ranges::find(moments(), row, &Moment::row);
    return found == moments().end() ? -1.0 : found->from;
}

void LyricSheetModel::type(const QString& text) {
    if (rowOf(row_) == nullptr || marking_) {
        return;
    }
    const auto here = static_cast<std::size_t>(row_);
    keepStart(here);
    keepStart(here + 1);
    said_.clear();
    draft_ = text;
    core::Entry entry = sheet_->type(here, text.toStdString(), caret());
    if (!edit(std::move(entry), &typing_)) {
        emit rowEdited(row_); // the caret moved, if nothing else
    }
    if (const core::LyricRow* now = rowOf(row_);
        now != nullptr && qstring(now->line.text) == text) {
        draft_.reset();
    }
    emit textChanged();
    emit hintChanged();
}

void LyricSheetModel::breakLine(int at, bool keep) {
    if (rowOf(row_) == nullptr) {
        return;
    }
    const LyricRowWords written = words(row_);
    const auto part = std::ranges::find_if(
        written.parts, [at](const LyricRowWords::Part& each) { return each.end > at; });
    if (part == written.parts.end()) {
        if (row_ + 1 < count_) {
            writeAt(row_ + 1, 0);
        }
        return;
    }
    const auto here = static_cast<std::size_t>(row_);
    const auto syllable = static_cast<std::size_t>(part - written.parts.begin());
    keepStart(here);
    keepStart(here + 1);
    if (edit(keep ? sheet_->cut(here, syllable, caret())
                  : sheet_->pushDown(here, syllable, caret()))) {
        writeAt(static_cast<int>(here) + 1, 0);
    }
}

void LyricSheetModel::joinUp() {
    if (row_ <= 0 || rowOf(row_) == nullptr) {
        return;
    }
    const auto here = static_cast<std::size_t>(row_);
    const auto before = static_cast<int>(qstring(sheet_->rows()[here - 1].line.text).size());
    // Its start is given up only for the line to go on over it.
    const std::vector<core::LyricNote> starts = starts_;
    dropStart(here);
    if (!edit(sheet_->join(here, caret()))) {
        starts_ = starts;
        writeAt(row_ - 1, before);
        return;
    }
    writeAt(static_cast<int>(here) - 1, before + 1);
}

void LyricSheetModel::nudge(int at, int by) {
    const int syllable = syllableAt(at);
    if (syllable < 0) {
        return;
    }
    const auto here = static_cast<std::size_t>(row_);
    const std::size_t last = sheet_->notes(here).size() - 1;
    const auto now = static_cast<int>(
        std::min(sheet_->rows()[here].line.notes[static_cast<std::size_t>(syllable)], last));
    moveSyllable(row_, syllable, now + by);
    emit fieldReset(at);
}

void LyricSheetModel::pour(const QString& text) {
    if (!sheet_ || count_ == 0 || marking_) {
        return;
    }
    QString lines = text;
    lines.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    const std::string poured = lines.toStdString();
    if (!ruleChosen_ && empty()) {
        // The first words say what language they are in, the interface does not.
        const core::SyllableRule rule = core::syllableRuleOf(poured, core::SyllableRule::Spanish);
        if (rule != rule_) {
            rule_ = rule;
            rebuild(true);
        }
    }
    const auto here = static_cast<std::size_t>(std::max(row_, 0));
    keepStart(here);
    beforePour_ = this->text();
    core::PouredLyrics out = sheet_->pour(here, poured, caret());
    unplaced_.clear();
    for (const std::string& line : out.left) {
        unplaced_.append(qstring(line));
    }
    edit(std::move(out.entry));
    emit unplacedChanged();
    std::optional<std::size_t> last;
    if (out.last) {
        last = sheet_->rowAt(out.last->place, out.last->verse);
    }
    writeAt(static_cast<int>(last.value_or(here)), kEnd);
    say(tr("Lyrics placed, a line on each phrase."));
}

bool LyricSheetModel::pasteLines() {
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    if (!text.contains(u'\n') && !text.contains(u'\r')) {
        return false;
    }
    pour(text);
    return true;
}

void LyricSheetModel::moveSyllable(int row, int syllable, int note) {
    const core::LyricRow* at = rowOf(row);
    if (at == nullptr || syllable < 0 || note < 0 || marking_ ||
        static_cast<std::size_t>(syllable) >= at->line.syllables.size() ||
        static_cast<std::size_t>(note) >= at->to - at->from) {
        return;
    }
    const auto here = static_cast<std::size_t>(row);
    keepStart(here);
    keepStart(here + 1);
    edit(sheet_->move(here, static_cast<std::size_t>(syllable), static_cast<std::size_t>(note),
                      caret()));
}

void LyricSheetModel::settle() {
    if (rowOf(row_) != nullptr) {
        edit(sheet_->settle(static_cast<std::size_t>(row_), caret()));
    }
}

void LyricSheetModel::splitNote(int row) {
    if (rowOf(row) == nullptr) {
        return;
    }
    const auto here = static_cast<std::size_t>(row);
    const std::size_t verse = sheet_->notes(here).front().verse;
    const bool again =
        sheet_->stanzas()[sheet_->rows()[here].stanza].played &&
        (verse > 0 || std::ranges::any_of(sheet_->stanzas(), [&](const auto& each) {
             return each.played && each.pass == verse + 1 &&
                    each.measures.front().measure ==
                        sheet_->stanzas()[sheet_->rows()[here].stanza].measures.front().measure;
         }));
    if (!edit(sheet_->splitLongest(here, caret()))) {
        say(tr("No note of this line can be split."));
    } else if (again) {
        say(tr("Note split in two. The other verses sing both parts as one."));
    }
}

void LyricSheetModel::runOn(int row) {
    if (rowOf(row) == nullptr || !sheet_->canRunOn(static_cast<std::size_t>(row))) {
        return;
    }
    const std::vector<core::LyricNote> starts = starts_;
    dropStart(static_cast<std::size_t>(row) + 1);
    if (!edit(sheet_->runOn(static_cast<std::size_t>(row), caret()))) {
        starts_ = starts;
    }
}

void LyricSheetModel::clear() {
    if (!sheet_ || marking_) {
        return;
    }
    dropUnplaced();
    if (edit(sheet_->clear(caret()))) {
        say(tr("Lyrics removed. Undo brings them back."));
    }
}

void LyricSheetModel::dropUnplaced() {
    if (!unplaced_.isEmpty()) {
        unplaced_.clear();
        emit unplacedChanged();
    }
}

double LyricSheetModel::startMarking() {
    if (!sheet_ || marking_) {
        return -1.0;
    }
    const auto sings = [&](const Moment& moment) {
        return !sheet_->rows()[static_cast<std::size_t>(moment.row)].line.syllables.empty();
    };
    const std::vector<Moment>& all = moments();
    auto first = std::ranges::find_if(all, [&](const Moment& moment) {
        return moment.row >= std::max(row_, 0) && sings(moment);
    });
    if (first == all.end()) {
        first = std::ranges::find_if(all, sings);
    }
    if (first == all.end()) {
        return -1.0;
    }
    said_.clear();
    marking_ = Marking{.row = static_cast<std::size_t>(first->row)};
    emit markingChanged();
    emit hintChanged();
    return first->from;
}

void LyricSheetModel::mark(double seconds) {
    if (!marking_ || !sheet_) {
        return;
    }
    const double heard = seconds - kReaction;
    const std::vector<Moment>& all = moments();
    const auto nearest = std::ranges::min_element(
        all, {}, [heard](const Moment& moment) { return std::abs(moment.from - heard); });
    if (nearest == all.end() || heard < nearest->from - kEarly) {
        return;
    }
    const auto row = static_cast<std::size_t>(nearest->row);
    const auto syllables = [&](std::size_t at) {
        return sheet_->rows()[at].line.syllables.size();
    };
    if (row < marking_->row || syllables(row) == 0) {
        return;
    }
    if (row > marking_->row) { // the rest of the line before was let go
        marking_->row = row;
        marking_->syllable = 0;
    }
    if (marking_->syllable >= syllables(row)) {
        return;
    }
    if (marking_->rows.empty() || marking_->rows.back().row != row) {
        marking_->rows.push_back({.row = row});
    }
    marking_->rows.back().notes.push_back(static_cast<std::size_t>(nearest->note));
    ++marking_->count;
    ++marking_->syllable;
    // Past the end of a line, the next one with words.
    while (marking_->syllable >= syllables(marking_->row) &&
           marking_->row + 1 < sheet_->rows().size()) {
        const auto next = std::ranges::find_if(all, [&](const Moment& moment) {
            return static_cast<std::size_t>(moment.row) > marking_->row &&
                   syllables(static_cast<std::size_t>(moment.row)) > 0;
        });
        if (next == all.end()) {
            break;
        }
        marking_->row = static_cast<std::size_t>(next->row);
        marking_->syllable = 0;
    }
    emit rowEdited(nearest->row);
    emit markingChanged();
}

void LyricSheetModel::finishMarking() {
    if (!marking_) {
        return;
    }
    const Marking done = *std::exchange(marking_, std::nullopt);
    if (sheet_ && done.count > 0) {
        for (const core::PlacedRow& each : done.rows) {
            keepStart(each.row);
            keepStart(each.row + 1);
        }
        edit(sheet_->place(done.rows, caret()));
        for (const core::PlacedRow& each : done.rows) {
            emit rowEdited(static_cast<int>(each.row));
        }
        say(tr("%n syllable(s) marked. Drag any that falls on the wrong note.", nullptr,
               done.count));
    }
    emit markingChanged();
    emit hintChanged();
}

LyricRowMusic LyricSheetModel::music(int row) const {
    LyricRowMusic out;
    const core::LyricRow* at = rowOf(row);
    if (at == nullptr || !document_ || document_->song() == nullptr) {
        return out;
    }
    const core::Staff& staff = document_->song()->track(track_).staff(staff_);
    const core::LyricStanza& stanza = sheet_->stanzas()[at->stanza];
    const std::span<const core::LyricNote> notes = sheet_->notes(static_cast<std::size_t>(row));
    const core::Fraction start = notes.front().at;
    // The row lasts to the next one, or to the end of the measure its last
    // note ends in when that comes first.
    const core::Fraction sung = notes.back().at + notes.back().length;
    core::Fraction end = stanza.length;
    for (const core::LyricMeasure& measure : stanza.measures) {
        if (measure.at >= sung) {
            end = measure.at;
            break;
        }
    }
    if (at->to < stanza.notes.size()) {
        end = std::min(end, stanza.notes[at->to].at);
    }
    out.length = (end - start).toDouble();
    if (const core::Tuning* tuning = staff.tuningAt(notes.front().place.measure)) {
        out.strings = tuning->stringCount();
    }
    out.starts.reserve(notes.size());
    out.notes.reserve(notes.size());
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const core::LyricNote& note = notes[i];
        const core::Beat& beat = staff.measure(note.place.measure).voices[0].beats[note.place.beat];
        out.starts.push_back((note.at - start).toDouble());
        LyricRowMusic::Note& drawn = out.notes.emplace_back();
        drawn.slurred = note.slurred;
        const core::Fraction next = i + 1 < notes.size() ? notes[i + 1].at : end;
        if (next > note.at) {
            drawn.part = std::min(1.0, note.length.toDouble() / (next - note.at).toDouble());
        }
        for (const core::Note& each : beat.notes) {
            drawn.pitch = std::max(drawn.pitch, each.pitch.midiNumber());
            if (each.position) {
                drawn.frets.emplace_back(each.position->string - 1, each.position->fret);
            }
        }
    }
    // The chords from the first note's measure on, or from the row before.
    const core::Fraction from =
        at->from == 0 ? core::Fraction{}
                      : stanza.notes[at->from - 1].at + stanza.notes[at->from - 1].length;
    for (const core::LyricMeasure& measure : stanza.measures) {
        if (measure.at >= end) {
            break;
        }
        if (measure.at > start) {
            out.bars.push_back((measure.at - start).toDouble());
        }
        core::Fraction when = measure.at;
        for (const core::Beat& beat : staff.measure(measure.measure).voices[0].beats) {
            if (when >= end) {
                break;
            }
            if (beat.chord && when >= from) {
                const double place = std::max(0.0, (when - start).toDouble());
                if (!out.chords.empty() && out.chords.back().first == place) {
                    out.chords.pop_back(); // only the last of those before the first note
                }
                out.chords.emplace_back(place, qstring(beat.chord->name));
            }
            when += beat.duration.length();
        }
    }
    return out;
}

LyricRowWords LyricSheetModel::words(int row) const {
    const core::LyricRow* at = rowOf(row);
    if (at == nullptr) {
        return {};
    }
    const auto here = static_cast<std::size_t>(row);
    if (marking_) {
        const auto found = std::ranges::find(marking_->rows, here, &core::PlacedRow::row);
        if (found != marking_->rows.end()) {
            LyricRowWords words = wordsOf(at->line);
            words.notes = sheet_->placed(here, found->notes);
            return words;
        }
    }
    if (row == row_ && draft_) {
        return wordsOf(sheet_->typed(here, draft_->toStdString()));
    }
    if (at->line.syllables.empty()) {
        LyricRowWords words = wordsOf(sheet_->firstVerse(here));
        words.borrowed = !words.parts.empty();
        return words;
    }
    return wordsOf(at->line);
}

std::vector<std::size_t> LyricSheetModel::moved(int row, int syllable, int note) const {
    const core::LyricRow* at = rowOf(row);
    if (at == nullptr || syllable < 0 || note < 0 ||
        static_cast<std::size_t>(syllable) >= at->line.syllables.size()) {
        return {};
    }
    return sheet_->moved(static_cast<std::size_t>(row), static_cast<std::size_t>(syllable),
                         static_cast<std::size_t>(note));
}

int LyricSheetModel::pitchAt(int row, int note) const {
    const LyricRowMusic all = music(row);
    return note >= 0 && static_cast<std::size_t>(note) < all.notes.size()
               ? all.notes[static_cast<std::size_t>(note)].pitch
               : -1;
}

const core::LyricRow* LyricSheetModel::rowOf(int row) const {
    return sheet_ && row >= 0 && static_cast<std::size_t>(row) < sheet_->rows().size()
               ? &sheet_->rows()[static_cast<std::size_t>(row)]
               : nullptr;
}

core::Caret LyricSheetModel::caret() const {
    return document_ ? document_->caret() : core::Caret{};
}

bool LyricSheetModel::edit(core::Entry entry, ScoreDocument::EditRun* run) {
    if (run == nullptr) {
        typing_ = {};
        said_.clear();
    }
    if (!document_ || !entry.command) {
        return false;
    }
    editing_ = true;
    const bool changed = run != nullptr ? document_->executeEdit(std::move(entry.command), *run)
                                        : document_->enter(std::move(entry));
    editing_ = false;
    emit hintChanged();
    return changed;
}

void LyricSheetModel::keepStart(std::size_t row) {
    if (row >= sheet_->rows().size()) {
        return;
    }
    const core::LyricNote& first = sheet_->notes(row).front();
    if (std::ranges::none_of(starts_,
                             [&](const core::LyricNote& each) { return sameStart(each, first); })) {
        starts_.push_back(first);
    }
}

void LyricSheetModel::dropStart(std::size_t row) {
    if (row < sheet_->rows().size()) {
        std::erase_if(starts_, [first = sheet_->notes(row).front()](const core::LyricNote& each) {
            return sameStart(each, first);
        });
    }
}

void LyricSheetModel::writeAt(int row, int cursor) {
    setRow(row);
    emit fieldReset(std::min(cursor, static_cast<int>(text().size())));
}

void LyricSheetModel::say(const QString& what) {
    said_ = what;
    emit hintChanged();
}

int LyricSheetModel::syllableAt(int cursor) const {
    const core::LyricRow* row = rowOf(row_);
    if (row == nullptr || row->line.syllables.empty()) {
        return -1;
    }
    const LyricRowWords written = words(row_);
    int found = 0;
    for (std::size_t k = 0; k < written.parts.size() && k < row->line.syllables.size(); ++k) {
        if (written.parts[k].begin < cursor || k == 0) {
            found = static_cast<int>(k);
        }
    }
    return found;
}

// The song changed under the sheet: by an edit of its own, which keeps what is
// being typed, or by any other.
void LyricSheetModel::songChanged() {
    if (!sheet_) {
        return;
    }
    if (!document_ || document_->song() == nullptr) {
        reload();
        return;
    }
    if (editing_) {
        rebuild(false);
        return;
    }
    const QString before = text();
    marking_.reset();
    draft_.reset();
    typing_ = {};
    said_.clear();
    starts_.clear();
    if (track_ >= document_->song()->trackCount() ||
        staff_ >= document_->song()->track(track_).staffCount()) {
        reload();
        return;
    }
    rebuild(true);
    emit markingChanged();
    emit hintChanged();
    const QString now = text();
    if (now != before) {
        if (now == beforePour_ && !unplaced_.isEmpty()) {
            unplaced_.clear(); // its text undone, none of its lines is left over
            emit unplacedChanged();
        }
        emit textChanged();
        emit fieldReset(kEnd);
    }
}

void LyricSheetModel::reload() {
    const bool had = sheet_.has_value();
    const bool reads = active_ && document_ && document_->song() != nullptr;
    if (!had && !reads) {
        return;
    }
    if (reads && (caret().track != track_ || caret().staff != staff_)) {
        starts_.clear(); // of the part last shown; the lines left over wait for their place
    }
    beginResetModel();
    sheet_.reset();
    count_ = 0;
    row_ = -1;
    draft_.reset();
    typing_ = {};
    said_.clear();
    moments_.reset();
    marking_.reset();
    if (reads) {
        const core::Song& song = *document_->song();
        track_ = caret().track;
        staff_ = caret().staff;
        if (track_ < song.trackCount() && staff_ < song.track(track_).staffCount()) {
            const core::Staff& staff = song.track(track_).staff(staff_);
            ruleChosen_ = false;
            rule_ = core::verseCount(staff) > 0
                        ? core::syllableRuleOf(staff, core::SyllableRule::Spanish)
                        : rulePreferred();
            sheet_.emplace(song, track_, staff_, rule_, starts_);
            count_ = static_cast<int>(sheet_->rows().size());
        }
    }
    endResetModel();
    emit sheetChanged();
    emit rowChanged();
    emit textChanged();
    emit hintChanged();
    emit markingChanged();
    findPlayed();
}

void LyricSheetModel::rebuild(bool musicToo) {
    const core::LyricSheet old = std::move(*sheet_);
    sheet_.emplace(*document_->song(), track_, staff_, rule_, starts_);
    moments_.reset();
    const auto before = static_cast<int>(old.rows().size());
    const auto after = static_cast<int>(sheet_->rows().size());
    const auto startOf = [](const core::LyricSheet& sheet, int row) -> const core::LyricNote& {
        return sheet.notes(static_cast<std::size_t>(row)).front();
    };
    // The rows at both ends that start where they did are the same ones.
    int head = 0;
    while (head < before && head < after && sameStart(startOf(old, head), startOf(*sheet_, head))) {
        ++head;
    }
    int tail = 0;
    while (tail < before - head && tail < after - head &&
           sameStart(startOf(old, before - 1 - tail), startOf(*sheet_, after - 1 - tail))) {
        ++tail;
    }
    if (before - head - tail > 0) {
        beginRemoveRows({}, head, before - tail - 1);
        count_ = head + tail;
        endRemoveRows();
    }
    if (after - head - tail > 0) {
        beginInsertRows({}, head, after - tail - 1);
        count_ = after;
        endInsertRows();
    }
    if (row_ >= 0) {
        // The row being written, wherever it is now.
        int row = std::min(row_, after - 1);
        if (row_ < before) {
            const core::LyricNote& first = startOf(old, row_);
            if (const auto found = sheet_->rowAt(first.place, first.verse)) {
                row = static_cast<int>(*found);
            }
        }
        if (row != row_) {
            row_ = row;
            emit rowChanged();
        }
    }
    const auto same = [&](int a, int b) {
        const core::LyricRow& one = old.rows()[static_cast<std::size_t>(a)];
        const core::LyricRow& other = sheet_->rows()[static_cast<std::size_t>(b)];
        return one.line == other.line &&
               std::ranges::equal(old.notes(static_cast<std::size_t>(a)),
                                  sheet_->notes(static_cast<std::size_t>(b)));
    };
    for (int row = 0; row < after; ++row) {
        const bool kept = row < head || row >= after - tail;
        const int was = row < head ? row : row - after + before;
        if (!kept || musicToo || !same(was, row)) {
            emit rowEdited(row);
            emit dataChanged(index(row), index(row));
        }
    }
    if (after > 0) { // what depends on the other rows
        emit dataChanged(index(0), index(after - 1), {PassRole, RunsOnRole});
    }
    emit sheetChanged();
    findPlayed();
}

const std::vector<LyricSheetModel::Moment>& LyricSheetModel::moments() const {
    if (moments_) {
        return *moments_;
    }
    std::vector<Moment>& out = moments_.emplace();
    const std::shared_ptr<const audio::Sequence> sequence =
        document_ ? document_->sequence() : nullptr;
    if (!sheet_ || !sequence) {
        return out;
    }
    const std::vector<audio::PlayedMeasure>& played = sequence->measures();
    for (std::size_t row = 0; row < sheet_->rows().size(); ++row) {
        const core::LyricStanza& stanza = sheet_->stanzas()[sheet_->rows()[row].stanza];
        if (!stanza.played) {
            continue;
        }
        std::size_t m = 0;
        // When a time of the stanza is played, in the measure it falls in.
        const auto secondsOf = [&](const core::Fraction& at) {
            while (m + 1 < stanza.measures.size() && stanza.measures[m + 1].at <= at) {
                ++m;
            }
            const core::LyricMeasure& measure = stanza.measures[m];
            if (measure.occurrence >= played.size()) {
                return -1.0; // the sequence is still that of another song
            }
            const core::Fraction end =
                m + 1 < stanza.measures.size() ? stanza.measures[m + 1].at : stanza.length;
            const double part = (at - measure.at).toDouble() / (end - measure.at).toDouble();
            const audio::PlayedMeasure& there = played[measure.occurrence];
            return there.start + std::min(part, 1.0) * (there.end - there.start);
        };
        const std::span<const core::LyricNote> notes = sheet_->notes(row);
        for (std::size_t i = 0; i < notes.size(); ++i) {
            const double from = secondsOf(notes[i].at);
            const double to = secondsOf(notes[i].at + notes[i].length);
            if (from >= 0.0) {
                out.push_back({.from = from,
                               .to = std::max(from, to),
                               .row = static_cast<int>(row),
                               .note = static_cast<int>(i)});
            }
        }
    }
    std::ranges::stable_sort(out, {}, &Moment::from);
    return out;
}

void LyricSheetModel::findPlayed() {
    Played now;
    if (sheet_ && position_ >= 0.0) {
        const std::vector<Moment>& all = moments();
        const auto next = std::ranges::upper_bound(all, position_, {}, &Moment::from);
        if (next != all.begin()) {
            const Moment& last = *std::prev(next);
            const bool rests = position_ >= last.to;
            const bool goesOn = next != all.end() && next->row == last.row;
            if (!rests || goesOn || position_ < last.to + kLinger) {
                now = {.row = last.row, .note = last.note, .sounding = !rests};
            }
        }
    }
    if (now == played_) {
        return;
    }
    played_ = now;
    emit playedChanged();
}

} // namespace ghostnote::app
