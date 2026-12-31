// SPDX-License-Identifier: AGPL-3.0-or-later
#include "staff_caret.hpp"

#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "score_common.hpp"
#include "score_note_tools.hpp"
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace ghostnote::app {

namespace {

// How far from the staff's top line the caret goes, in its steps: about four
// ledger lines on each side, and as far down as the strings go.
constexpr int kOver = 12;
constexpr int kUnder = 17;
constexpr int kStaffSteps = 8; // from the top line to the bottom one
constexpr int kOctave = 7;
// How near a beat the pointer offers its strings, in staff spaces.
constexpr double kStringReach = 1.6;
constexpr int kWidestHand = 8; // frets no hand opens over, but two do

int stepUnderTop(const notation::NotePlace& place) {
    return static_cast<int>(std::lround((place.head.y - place.top) / (place.space / 2)));
}

bool sameBeat(const core::Caret& a, const core::Caret& b) {
    return a.track == b.track && a.staff == b.staff && a.measure == b.measure &&
           a.voice == b.voice && a.beat == b.beat;
}

const core::Note& heldNote(const core::Song& song, const core::RollNoteRef& ref) {
    return song.track(ref.track)
        .staff(ref.staff)
        .measure(ref.measure)
        .voices[ref.voice]
        .beats[ref.beat]
        .notes[ref.note];
}

} // namespace

StaffCaret::StaffCaret(QObject* parent) : QObject(parent) {}

void StaffCaret::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::caretPlaced, this, &StaffCaret::refresh);
        connect(document_, &ScoreDocument::songReplaced, this, &StaffCaret::leave);
    }
    leave();
    show();
    emit documentChanged();
}

void StaffCaret::setAids(const WritingAids& aids) {
    if (aids == aids_) {
        return;
    }
    aids_ = aids;
    show();
    emit documentChanged();
}

std::vector<core::RollNoteRef> StaffCaret::notes() const {
    std::vector<core::RollNoteRef> found;
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !core::hasCaret(*song)) {
        return found;
    }
    const core::Caret at = core::clampCaret(*song, document_->caret());
    const auto& beats =
        song->track(at.track).staff(at.staff).measure(at.measure).voices[at.voice].beats;
    if (at.beat < beats.size()) {
        for (std::size_t n = 0; n < beats[at.beat].notes.size(); ++n) {
            found.push_back({.track = at.track,
                             .staff = at.staff,
                             .measure = at.measure,
                             .voice = at.voice,
                             .beat = at.beat,
                             .note = n});
        }
    }
    return found;
}

std::optional<int> StaffCaret::nearestNote(int step) const {
    std::optional<int> nearest;
    for (const core::RollNoteRef& note : notes()) {
        const std::optional<int> written = notation::writtenStep(*document_->editedSong(), note);
        if (written && (!nearest || std::abs(*written - step) < std::abs(*nearest - step))) {
            nearest = written;
        }
    }
    return nearest;
}

std::optional<core::RollNoteRef> StaffCaret::noteOn(int step) const {
    const std::vector<core::RollNoteRef> all = notes();
    const auto found = std::ranges::find_if(all, [&](const core::RollNoteRef& note) {
        return notation::writtenStep(*document_->editedSong(), note) == step;
    });
    return found == all.end() ? std::nullopt : std::optional(*found);
}

std::optional<notation::NotePlace> StaffCaret::placeOf(int written) const {
    const auto page = document_ ? document_->page(document_->caretPage()) : nullptr;
    const auto song = document_ ? document_->song() : nullptr;
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (!page || !song || font == nullptr) {
        return std::nullopt;
    }
    return notation::writtenPlace(*page, *song, document_->caret(), written, *font);
}

std::optional<notation::StaffBox> StaffCaret::tablature() const {
    const auto page = document_ ? document_->page(document_->caretPage()) : nullptr;
    const auto staff = page ? notation::caretStaff(*page, document_->caret()) : std::nullopt;
    return staff && staff->view == notation::StaffView::Tablature ? staff : std::nullopt;
}

int StaffCaret::stringCount() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !core::hasCaret(*song)) {
        return 0;
    }
    const core::Caret at = core::clampCaret(*song, document_->caret());
    const core::Tuning* tuning = song->track(at.track).staff(at.staff).tuningAt(at.measure);
    return tuning == nullptr ? 0 : tuning->stringCount();
}

QString StaffCaret::nameOf(int written) const {
    const core::Song& song = *document_->editedSong();
    const core::Caret at = core::clampCaret(song, document_->caret());
    const core::KeySignature key =
        core::transposed(song.measureHeader(at.measure).keySignature,
                         core::writtenInterval(song.track(at.track).instrument().writtenOffset));
    const int octave = static_cast<int>(std::floor(written / static_cast<double>(kOctave)));
    const auto step = static_cast<core::Step>(written - kOctave * octave);
    return pitchText(core::Pitch(step, key.alterFor(step), octave));
}

core::PitchMode StaffCaret::modeFor(Way way) const {
    const bool joins = aids_.chord == QLatin1StringView("join") ||
                       (aids_.chord == QLatin1StringView("point") && way == Way::Point);
    return joins ? core::PitchMode::AddToChord : core::PitchMode::Replace;
}

core::StringPlan StaffCaret::plan(int written, core::PitchMode mode) const {
    core::StringRules rules = aids_.strings();
    rules.string = asked_;
    rules.handFret = handFret_;
    return core::planWritten(*document_->editedSong(), document_->caret(), written, mode,
                             document_->session().typing(), rules);
}

std::optional<int> StaffCaret::fretOn(int string) const {
    // Alone on its beat, a note goes on the string asked for whenever it has one.
    const core::StringPlan alone = core::planWritten(
        *document_->editedSong(), document_->caret(), written_, core::PitchMode::Replace,
        document_->session().typing(), {.string = string});
    return alone.position.string == string ? std::optional<int>(alone.position.fret) : std::nullopt;
}

int StaffCaret::nextString(int from, bool up) const {
    const int count = stringCount();
    for (int string = from + (up ? -1 : 1); string >= 1 && string <= count; string += up ? -1 : 1) {
        if (fretOn(string)) {
            return string;
        }
    }
    return 0;
}

bool StaffCaret::tells(const Notice& notice) const {
    return !notice.text.isEmpty() && aids_.notices != QLatin1StringView("none") &&
           (notice.important || aids_.notices == QLatin1StringView("all"));
}

StaffCaret::Notice StaffCaret::refusal(const core::StringPlan& plan, int written) const {
    if (plan.fit == core::StringFit::NoRoom) {
        return {.text = tr("No free string for %1").arg(nameOf(written)),
                .more = tr("Type the number of the string to change.")};
    }
    return {.text = tr("%1 is off the neck").arg(nameOf(written))};
}

StaffCaret::Notice StaffCaret::remark(const core::StringPlan& plan, core::PitchMode mode,
                                      int written) const {
    const std::vector<core::RollNoteRef> chord = notes();
    const core::Song& song = *document_->editedSong();
    const auto warning = QStringLiteral("warning");
    if (mode == core::PitchMode::Replace && !chord.empty() &&
        document_->session().typing() == core::TypingMode::Overwrite) {
        if (chord.size() > 1) {
            return {.text = tr("Deletes the chord (%n note(s))", nullptr,
                               static_cast<int>(chord.size())),
                    .level = warning};
        }
        return {.text = tr("Changes %1 to %2").arg(writtenName(song, chord[0]), nameOf(written)),
                .level = warning,
                .important = false};
    }
    switch (plan.fit) {
    case core::StringFit::Regrouped: {
        QStringList moved;
        int to = 0;
        for (std::size_t n = 0; n < plan.others.size(); ++n) {
            if (heldNote(song, chord[n]).position != plan.others[n]) {
                moved.append(writtenName(song, chord[n]));
                to = plan.others[n].string;
            }
        }
        return {.text = moved.size() == 1
                            ? tr("Moves %1 to string %2").arg(moved.front()).arg(to)
                            : tr("Moves %1 to other strings").arg(moved.join(tr(" and "))),
                .level = QStringLiteral("info"),
                .important = false};
    }
    case core::StringFit::Replaces: {
        const auto there = std::ranges::find_if(chord, [&](const core::RollNoteRef& ref) {
            const auto& position = heldNote(song, ref).position;
            return position && position->string == plan.position.string;
        });
        return {.text =
                    there == chord.end()
                        ? QString()
                        : tr("Changes %1 to %2").arg(writtenName(song, *there), nameOf(written)),
                .level = warning};
    }
    case core::StringFit::Stretched:
        return {.text = (plan.stretch > kWidestHand ? tr("A stretch of %1 frets: tapping?")
                                                    : tr("A stretch of %1 frets"))
                            .arg(plan.stretch),
                .level = warning,
                .important = false};
    case core::StringFit::HighFret:
        return {.text = tr("Fret %1: very high").arg(int{plan.position.fret}),
                .level = warning,
                .important = false};
    case core::StringFit::OtherVoice:
        return {
            .text = tr("The other voice is on this string"), .level = warning, .important = false};
    default:
        return {};
    }
}

StaffCaret::Notice StaffCaret::unreached(int string) const {
    QStringList others;
    bool thicker = false;
    for (int each = 1; each <= stringCount(); ++each) {
        if (fretOn(each)) {
            others.append(QString::number(each));
            thicker = thicker || each > string;
        }
    }
    QString more;
    if (!others.isEmpty()) {
        const QString last = others.takeLast();
        more = others.isEmpty()
                   ? tr("Try string %1.").arg(last)
                   : tr("Try string %1 or %2.").arg(others.join(QStringLiteral(", ")), last);
    }
    // The strings past it that have the note are the thicker ones when the
    // open string is over it.
    return {.text =
                (thicker ? tr("Too low for string %1") : tr("Too high for string %1")).arg(string),
            .more = more};
}

void StaffCaret::set(bool active, int written) {
    if (!active || written != written_ || (document_ && !sameBeat(document_->caret(), at_))) {
        asked_ = 0;
        onString_ = false;
        if (!active || !document_ || !sameBeat(document_->caret(), at_)) {
            handFret_ = 0;
        }
    }
    active_ = active;
    written_ = written;
    offered_ = 0;
    if (document_) {
        at_ = document_->caret();
    }
    show();
}

void StaffCaret::show() {
    Shown shown{.active = active_, .onString = onString_};
    if (active_) {
        if (const auto place = placeOf(written_)) {
            shown.place = {{QStringLiteral("x"), place->head.x},
                           {QStringLiteral("y"), place->head.y},
                           {QStringLiteral("top"), place->top},
                           {QStringLiteral("bottom"), place->bottom},
                           {QStringLiteral("space"), place->space},
                           {QStringLiteral("name"), nameOf(written_)},
                           {QStringLiteral("there"), noteOn(written_).has_value()}};
            showNote(shown, *place);
        }
    } else if (const auto strings = tablature()) {
        // The note on the caret's string, on the notation over it.
        for (const core::RollNoteRef& ref : notes()) {
            const auto& position = heldNote(*document_->editedSong(), ref).position;
            const auto step = position && position->string == document_->caret().string
                                  ? notation::writtenStep(*document_->editedSong(), ref)
                                  : std::nullopt;
            if (const auto place = step ? placeOf(*step) : std::nullopt) {
                const double space = place->space;
                shown.twin = QRectF(place->head.x - 1.05 * space, place->head.y - 0.9 * space,
                                    2.1 * space, 1.8 * space);
            }
        }
    }
    if (shown != shown_) {
        shown_ = std::move(shown);
        emit changed();
    }
}

void StaffCaret::showNote(Shown& shown, const notation::NotePlace& place) const {
    const core::Song& song = *document_->editedSong();
    const std::optional<notation::StaffBox> tab = tablature();
    const double gap =
        tab && tab->lines > 1 ? tab->height / static_cast<double>(tab->lines - 1) : 1.0;
    const auto stringY = [&](int string) {
        return tab ? tab->y + gap * (string - 1) : 0.0;
    };
    const auto onNeck = [this](const core::FretPosition& at) {
        return at.fret == 0
                   ? tr("Staff · %1 · string %2, open").arg(nameOf(written_)).arg(int{at.string})
                   : tr("Staff · %1 · string %2, fret %3")
                         .arg(nameOf(written_))
                         .arg(int{at.string})
                         .arg(int{at.fret});
    };
    const auto tell = [&](const Notice& notice) {
        if (tells(notice)) {
            shown.notice = {{QStringLiteral("text"), notice.text},
                            {QStringLiteral("level"), notice.level}};
        }
    };
    shown.status = tr("Staff · %1").arg(nameOf(written_));

    if (const std::optional<core::RollNoteRef> there = noteOn(written_)) {
        if (const auto& position = heldNote(song, *there).position) {
            shown.status = onNeck(*position);
            if (tab) {
                shown.twin =
                    QRectF(place.head.x - 1.1, stringY(position->string) - gap / 2, 2.2, gap);
            }
        }
    } else if (stringCount() == 0) {
        if (aids_.keys) {
            shown.keys.append(keyHint(tr("Enter", "a key"), tr("writes it")));
        }
    } else {
        const core::PitchMode mode = modeFor(Way::Point);
        const core::StringPlan found = plan(written_, mode);
        // Without a preview only a string asked for shows, to see which it is.
        const bool previews = aids_.preview || asked_ != 0;
        if (previews && found.possible()) {
            shown.status = onNeck(found.position);
        }
        if (previews) {
            tell(found.possible() ? remark(found, mode, written_) : refusal(found, written_));
        }
        if (previews && tab) {
            showNumbers(shown, found, mode, place.head.x, gap, stringY);
        }
        if (aids_.keys) {
            showKeys(shown, found);
        }
    }
    if (said_) {
        tell(*said_);
        shown.status =
            said_->more.isEmpty() ? said_->text : said_->text + QStringLiteral(". ") + said_->more;
    }
}

void StaffCaret::showNumbers(Shown& shown, const core::StringPlan& found, core::PitchMode mode,
                             double x, double gap,
                             const std::function<double(int)>& stringY) const {
    const auto add = [&](int string, int fret, const QString& kind, bool far = false) {
        shown.numbers.append(QVariantMap{{QStringLiteral("x"), x},
                                         {QStringLiteral("y"), stringY(string)},
                                         {QStringLiteral("space"), gap},
                                         {QStringLiteral("string"), string},
                                         {QStringLiteral("fret"), fret},
                                         {QStringLiteral("kind"), kind},
                                         {QStringLiteral("far"), far}});
    };
    if (found.possible()) {
        std::vector<core::FretPosition> was;
        for (const core::RollNoteRef& ref : notes()) {
            was.push_back(heldNote(*document_->editedSong(), ref)
                              .position.value_or(core::FretPosition{.string = 0}));
        }
        // The chord as it would be, but for the new note.
        std::vector<core::FretPosition> then = was;
        if (mode == core::PitchMode::Replace) {
            if (document_->session().typing() == core::TypingMode::Overwrite) {
                then.clear();
            }
        } else if (!found.others.empty()) {
            then = found.others;
        }
        const auto stays = [&](int string) {
            return string == found.position.string ||
                   std::ranges::contains(then, string, &core::FretPosition::string);
        };
        for (const core::FretPosition& each : was) {
            if (each.string > 0 && !stays(each.string)) {
                add(each.string, each.fret, QStringLiteral("gone"));
            }
        }
        for (const core::FretPosition& each : then) {
            if (each.string != found.position.string && !std::ranges::contains(was, each)) {
                add(each.string, each.fret, QStringLiteral("moved"));
            }
        }
        add(found.position.string, found.position.fret, QStringLiteral("new"),
            aids_.notices == QLatin1StringView("all") &&
                (found.fit == core::StringFit::Stretched ||
                 found.fit == core::StringFit::HighFret ||
                 found.fit == core::StringFit::OtherVoice));
    }
    if (offered_ != 0 && offered_ != found.position.string) {
        if (const std::optional<int> fret = fretOn(offered_)) {
            add(offered_, *fret, QStringLiteral("offered"));
        }
    }
}

QVariantMap StaffCaret::keyHint(const QString& keys, const QString& does) {
    return {{QStringLiteral("keys"), keys}, {QStringLiteral("does"), does}};
}

void StaffCaret::showKeys(Shown& shown, const core::StringPlan& found) const {
#ifdef Q_OS_MACOS
    const QString control = QStringLiteral("⌘ ");
#else
    const QString control = tr("Ctrl + ");
#endif
    if (found.fit == core::StringFit::OutOfReach) {
        return;
    }
    const bool fits = found.possible();
    if (fits) {
        shown.keys.append(keyHint(tr("Enter", "a key"), tr("writes it")));
        if (nextString(found.position.string, false) != 0) {
            shown.keys.append(keyHint(control + QStringLiteral("↓"), tr("higher fret")));
        } else if (nextString(found.position.string, true) != 0) {
            shown.keys.append(keyHint(control + QStringLiteral("↑"), tr("lower fret")));
        }
    }
    if (!onString_ && aids_.digits == QLatin1StringView("string")) {
        shown.keys.append(keyHint(QStringLiteral("1–%1").arg(std::min(stringCount(), 9)),
                                  fits ? tr("string") : tr("change that string")));
        if (asked_ != 0) {
            shown.keys.append(keyHint(QStringLiteral("0"), tr("back to the suggestion")));
        }
    }
}

void StaffCaret::refresh() {
    if (writing_) {
        return;
    }
    if (!active_) {
        show();
        return;
    }
    if (!document_->busy() && !placeOf(written_)) {
        leave(); // another track, or its notation no longer shows
        return;
    }
    if (sameBeat(document_->caret(), at_)) {
        show();
        return;
    }
    last_.reset();
    said_.reset();
    set(true, nearestNote(written_).value_or(written_));
}

void StaffCaret::leave() {
    last_.reset();
    if (active_) {
        said_.reset();
        set(false, written_);
    }
}

void StaffCaret::follow() {
    const core::Song* song = active_ && document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return;
    }
    const std::vector<core::RollNoteRef> on = document_->hasRollSelection()
                                                  ? document_->rollSelection()
                                                  : core::notesAtCaret(*song, document_->caret());
    if (!on.empty()) {
        set(true, notation::writtenStep(*song, on.front()).value_or(written_));
    }
}

// The string of the caret's beat under a point, 0 when it is on no string.
int StaffCaret::stringUnder(int page, double x, double y) const {
    if (!active_ || !document_ || page != document_->caretPage() || !tablature() ||
        !document_->notePlaceAt(page, x, y, holdsGap()).isEmpty()) {
        return 0;
    }
    const std::optional<core::Caret> under = document_->beatUnder(page, x, y);
    return under && sameBeat(*under, document_->caret()) ? under->string : 0;
}

bool StaffCaret::write(int page, double x, double y) {
    if (!aids_.mouse || !active_ || !document_ || page != document_->caretPage() ||
        noteOn(written_)) {
        return false;
    }
    if (onString_) {
        if (stringUnder(page, x, y) != asked_) {
            return false;
        }
    } else {
        const QVariantMap under = document_->notePlaceAt(page, x, y, true);
        const QVariantMap& place = shown_.place;
        if (under.value(QStringLiteral("written"), -1).toInt() != written_ ||
            std::abs(under.value(QStringLiteral("x")).toDouble() -
                     place.value(QStringLiteral("x")).toDouble()) > 0.01 ||
            under.value(QStringLiteral("top")) != place.value(QStringLiteral("top"))) {
            return false;
        }
    }
    said_.reset();
    put(written_, Way::Point, false);
    show();
    return true;
}

bool StaffCaret::pick(int page, double x, double y) {
    const int string = aids_.preview && !noteOn(written_) ? stringUnder(page, x, y) : 0;
    if (string == 0) {
        return false;
    }
    said_.reset();
    if (fretOn(string)) {
        ask(string);
        onString_ = true;
        toString(string);
    } else {
        said_ = unreached(string);
    }
    show();
    return true;
}

bool StaffCaret::over(int page, double x, double y) {
    const std::optional<notation::StaffBox> tab =
        active_ && aids_.preview && page == (document_ ? document_->caretPage() : -1)
            ? tablature()
            : std::nullopt;
    int string = 0;
    if (tab && y > tab->y - 0.7 && y < tab->y + tab->height + 0.7 && !noteOn(written_) &&
        std::abs(x - shown_.place.value(QStringLiteral("x")).toDouble()) < kStringReach) {
        string = stringUnder(page, x, y);
        string = string != 0 && fretOn(string) ? string : 0;
    }
    if (string != offered_) {
        offered_ = string;
        show();
    }
    return string != 0;
}

void StaffCaret::mark(int page, double x, double y, bool onNote) {
    const QVariantMap under =
        document_ ? document_->notePlaceAt(page, x, y, holdsGap()) : QVariantMap{};
    said_.reset();
    if (under.isEmpty()) {
        leave();
        return;
    }
    const int written = under.value(QStringLiteral("written")).toInt();
    set(true, onNote ? nearestNote(written).value_or(written) : written);
}

bool StaffCaret::chooseMarked() {
    if (!active_ || document_->hasSelection() || document_->hasRollSelection()) {
        return false;
    }
    const std::optional<core::RollNoteRef> marked = noteOn(written_);
    if (marked) {
        document_->setRollSelection({*marked});
    }
    return marked.has_value();
}

void StaffCaret::put(int written, Way way, bool addToChord) {
    if (editor_ == nullptr) {
        return;
    }
    // Shift adds to the chord just written, which the caret has gone on from.
    if (addToChord && last_ && aids_.advance && sameBeat(document_->caret(), after_)) {
        writing_ = true;
        document_->caretToNote(static_cast<int>(last_->track), static_cast<int>(last_->staff),
                               static_cast<int>(last_->measure), static_cast<int>(last_->voice),
                               static_cast<int>(last_->beat), last_->string);
        writing_ = false;
    }
    const core::PitchMode mode = addToChord ? core::PitchMode::AddToChord : modeFor(way);
    const std::vector<core::RollNoteRef> chord = notes();
    const core::Song& song = *document_->editedSong();
    const std::optional<core::RollNoteRef> same = noteOn(written);
    // A letter takes the place of what is there: a note on its line with another
    // accidental too. Inserting, it goes before whatever there is.
    const bool replaces =
        mode == core::PitchMode::Replace &&
        (chord.size() > 1 ||
         (same && way == Way::Letter &&
          (document_->session().typing() == core::TypingMode::Insert ||
           heldNote(song, *same).pitch != core::pitchWritten(song, document_->caret(), written))));
    const bool strings = stringCount() > 0;
    if (written != written_ && asked_ != 0) {
        // The string asked for stays with another note while it has it.
        const int marked = std::exchange(written_, written);
        if (!fretOn(asked_)) {
            asked_ = 0;
        }
        written_ = marked;
    }
    if (!same || replaces) {
        const core::StringPlan found = strings ? plan(written, mode) : core::StringPlan{};
        if (strings && !found.possible()) {
            said_ = refusal(found, written);
            return;
        }
        const Notice about = remark(found, mode, written);
        const QString message = !about.important && found.fit != core::StringFit::Regrouped
                                    ? QString()
                                    : tookMessage(found, mode, written);
        core::StringRules rules = aids_.strings();
        rules.string = asked_;
        rules.handFret = handFret_;
        writing_ = true;
        const bool changed = editor_->putWritten(written, mode, rules);
        writing_ = false;
        if (!changed) {
            set(true, written);
            return;
        }
        if (!message.isEmpty() && aids_.notices != QLatin1StringView("none")) {
            emit took(message);
        }
    } else if (way == Way::Point) {
        set(true, written);
        return;
    }
    last_ = document_->caret();
    asked_ = 0;
    handFret_ = 0;
    onString_ = false;
    if (aids_.advance) {
        writing_ = true;
        if (!addsMeasures_ || !document_->extendWriting(false)) {
            document_->moveCaret(ScoreDocument::CaretMove::NextBeat);
        }
        writing_ = false;
    }
    after_ = document_->caret();
    set(true, written);
}

QString StaffCaret::tookMessage(const core::StringPlan& found, core::PitchMode mode,
                                int written) const {
    const std::vector<core::RollNoteRef> chord = notes();
    const core::Song& song = *document_->editedSong();
    if (mode == core::PitchMode::Replace && chord.size() > 1) {
        return document_->session().typing() == core::TypingMode::Insert
                   ? QString()
                   : tr("Chord changed to %1").arg(nameOf(written));
    }
    QStringList names;
    int to = 0;
    for (std::size_t n = 0; n < chord.size(); ++n) {
        const core::Note& note = heldNote(song, chord[n]);
        if (found.fit == core::StringFit::Regrouped && note.position != found.others[n]) {
            names.append(writtenName(song, chord[n]));
            to = found.others[n].string;
        } else if (found.fit == core::StringFit::Replaces && note.position &&
                   note.position->string == found.position.string) {
            return tr("%1 changed to %2").arg(writtenName(song, chord[n]), nameOf(written));
        }
    }
    return names.size() == 1 ? tr("%1 moved to string %2").arg(names.front()).arg(to)
           : names.isEmpty() ? QString()
                             : tr("%1 moved to other strings").arg(names.join(tr(" and ")));
}

void StaffCaret::ask(int string) {
    asked_ = string;
    handFret_ = fretOn(string).value_or(0);
}

void StaffCaret::toString(int string) {
    const core::Caret at = document_->caret();
    if (at.string != string) {
        writing_ = true;
        document_->caretToNote(static_cast<int>(at.track), static_cast<int>(at.staff),
                               static_cast<int>(at.measure), static_cast<int>(at.voice),
                               static_cast<int>(at.beat), string);
        writing_ = false;
    }
}

void StaffCaret::moveNote(const core::RollNoteRef& note,
                          const std::function<core::Entry(const core::Caret&)>& make,
                          const Notice& noString) {
    core::Caret on = document_->caret();
    on.string =
        heldNote(*document_->editedSong(), note).position.value_or(core::FretPosition{}).string;
    core::Entry entry = make(on);
    if (entry.refused) {
        said_ = *entry.refused == core::Refusal::NoString
                    ? noString
                    : Notice{.text = ScoreDocument::refusalText(*entry.refused)};
        return;
    }
    writing_ = true;
    document_->enter(std::move(entry));
    writing_ = false;
}

void StaffCaret::askOrMove(int string) {
    if (string > stringCount()) {
        said_ = Notice{.text = tr("There are only %n string(s)", nullptr, stringCount())};
        return;
    }
    if (const std::optional<core::RollNoteRef> note = noteOn(written_)) {
        if (string == 0) {
            return;
        }
        const std::vector<core::RollNoteRef> all = notes();
        const bool taken = std::ranges::any_of(all, [&](const core::RollNoteRef& each) {
            const auto& position = heldNote(*document_->editedSong(), each).position;
            return each != *note && position && position->string == string;
        });
        if (taken) {
            said_ = Notice{.text = tr("String %1 is taken").arg(string)};
            return;
        }
        moveNote(
            *note,
            [&](const core::Caret& on) {
                return core::moveToString(*document_->editedSong(), on, string);
            },
            unreached(string));
    } else if (string == 0) {
        asked_ = 0;
        handFret_ = 0;
    } else if (fretOn(string)) {
        ask(string);
    } else {
        said_ = unreached(string);
    }
}

bool StaffCaret::toOtherString(bool up) {
    if (stringCount() == 0 || document_->hasSelection() || document_->rollSelectionCount() > 1) {
        return false; // the document's, which moves what is chosen
    }
    if (const std::optional<core::RollNoteRef> note = noteOn(written_)) {
        moveNote(*note,
                 [&](const core::Caret& on) {
                     return core::moveToString(*document_->editedSong(), on,
                                               up ? core::CaretMove::StringUp
                                                  : core::CaretMove::StringDown);
                 },
                 {.text = tr("No other free string")});
        return true;
    }
    const core::StringPlan found = plan(written_, modeFor(Way::Point));
    const int from = asked_ != 0        ? asked_
                     : found.possible() ? int{found.position.string}
                     : up               ? stringCount() + 1
                                        : 0;
    const int to = nextString(from, up);
    if (to != 0) {
        ask(to);
        if (onString_) {
            toString(to);
        }
    } else if (up) {
        said_ = Notice{.text = tr("Ctrl + ↓ goes up the neck"),
                       .more = tr("This is the thinnest string that has the note."),
                       .level = QStringLiteral("info"),
                       .important = false};
    } else {
        said_ = Notice{.text = tr("No higher fret"), .important = false};
    }
    return true;
}

bool StaffCaret::extendChord(bool up) {
    const std::vector<core::RollNoteRef> chord = notes();
    if (chord.size() < 2 || document_->hasSelection()) {
        return false;
    }
    const core::Song& song = *document_->editedSong();
    // The notes of a beat are kept from the highest to the lowest.
    const auto marked = std::ranges::find_if(chord, [&](const core::RollNoteRef& ref) {
        const auto& position = heldNote(song, ref).position;
        return active_ ? notation::writtenStep(song, ref) == written_
                       : position && position->string == document_->caret().string;
    });
    const std::size_t from =
        marked == chord.end() ? 0 : static_cast<std::size_t>(marked - chord.begin());
    std::vector<core::RollNoteRef> chosen = document_->rollSelection();
    std::size_t to = from;
    if (!std::ranges::contains(chosen, chord[from])) {
        chosen.push_back(chord[from]);
    }
    if (marked != chord.end() && (up ? from > 0 : from + 1 < chord.size())) {
        to = up ? from - 1 : from + 1;
        if (std::ranges::contains(chosen, chord[to])) {
            std::erase(chosen, chord[from]); // back over one: it is let go of
        } else {
            chosen.push_back(chord[to]);
        }
    }
    const int step = notation::writtenStep(song, chord[to]).value_or(written_);
    if (const auto& position = heldNote(song, chord[to]).position) {
        toString(position->string);
    }
    document_->endTyping();
    document_->setRollSelection(std::move(chosen));
    if (active_) {
        set(true, step);
    }
    return true;
}

void StaffCaret::typeFret(int digit) {
    const std::optional<core::RollNoteRef> note = noteOn(written_);
    const auto position = note ? heldNote(*document_->editedSong(), *note).position : std::nullopt;
    const core::StringPlan found = plan(written_, modeFor(Way::Point));
    toString(position ? int{position->string} : std::max(1, int{found.position.string}));
    writing_ = true;
    document_->typeDigit(digit);
    writing_ = false;
    for (const core::RollNoteRef& each : notes()) {
        const auto& at = heldNote(*document_->editedSong(), each).position;
        if (at && at->string == document_->caret().string) {
            set(true, notation::writtenStep(*document_->editedSong(), each).value_or(written_));
        }
    }
}

bool StaffCaret::press(int key, int modifiers, const QString& text) {
    if (!document_ || document_->pageCount() == 0) {
        return false;
    }
    said_.reset();
    const bool taken = take(key, Qt::KeyboardModifiers(modifiers), text);
    show();
    return taken;
}

bool StaffCaret::take(int key, Qt::KeyboardModifiers held, const QString& text) {
    const bool shift = held.testFlag(Qt::ShiftModifier);
    const bool arrow = key == Qt::Key_Up || key == Qt::Key_Down;
    const bool up = key == Qt::Key_Up;
    if (held & (Qt::ControlModifier | Qt::AltModifier)) {
        if (active_ && arrow && held == Qt::ControlModifier) {
            return toOtherString(up);
        }
        // The document's, which moves the note marked rather than its string's.
        if (arrow && held.testFlag(Qt::AltModifier)) {
            chooseMarked();
        }
        return false;
    }
    if (arrow && shift) {
        return extendChord(up);
    }
    if (arrow) {
        return step(up);
    }
    if (!active_) {
        return false;
    }
    if (key == Qt::Key_Escape && (asked_ != 0 || onString_)) {
        asked_ = 0;
        handFret_ = 0;
        onString_ = false;
        return true;
    }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        put(written_, Way::Point, shift);
        return true;
    }
    const qsizetype name =
        text.size() == 1 ? QStringLiteral("CDEFGAB").indexOf(text, 0, Qt::CaseInsensitive) : -1;
    if (name >= 0) {
        // The nearest one of that name to the note marked.
        int written = written_ - kOctave / 2;
        while (((written % kOctave) + kOctave) % kOctave != name) {
            ++written;
        }
        put(written, Way::Letter, shift);
        return true;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        std::vector<core::RollNoteRef> gone = notes();
        if (editor_ == nullptr || gone.empty() || document_->hasSelection() ||
            document_->hasRollSelection()) {
            return false;
        }
        if (!chooseMarked()) {
            document_->setRollSelection(std::move(gone));
        }
        editor_->deleteAtCaret();
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9 && !shift && stringCount() > 0) {
        if (onString_) {
            leave(); // a fret of the string: the tablature's
            return false;
        }
        if (aids_.digits == QLatin1StringView("string")) {
            askOrMove(key - Qt::Key_0);
        } else {
            typeFret(key - Qt::Key_0);
        }
        return true;
    }
    return false;
}

// An arrow without modifiers: another note of the staff, or between it and the
// tablature.
bool StaffCaret::step(bool up) {
    if (onString_) {
        const int to = nextString(asked_, up);
        if (to != 0) {
            ask(to);
            toString(to);
        } else if (up) {
            onString_ = false; // back over the first string
            asked_ = 0;
        } else {
            said_ = Notice{.text = tr("No higher fret"), .important = false};
        }
        return true;
    }
    if (!active_) {
        if (tablature() && (!up || document_->caret().string > 1)) {
            return false;
        }
        // On the beat's note, or the bottom line: the nearest to the tablature.
        const auto staff = placeOf(0);
        if (!staff) {
            return false;
        }
        const int bottom = stepUnderTop(*staff) - kStaffSteps;
        document_->endTyping();
        document_->clearRollSelection();
        set(true, nearestNote(bottom).value_or(bottom));
        return true;
    }
    const int next = written_ + (up ? 1 : -1);
    const auto place = placeOf(next);
    if (!place) {
        return true;
    }
    const int under = stepUnderTop(*place);
    const auto onNeck = [this](int written) {
        return core::planWritten(*document_->editedSong(), document_->caret(), written,
                                 core::PitchMode::Replace, document_->session().typing())
            .possible();
    };
    // Down as far as the strings go, back towards the staff from any distance:
    // the beat's note may be further.
    const bool past = up                  ? under < -kOver
                      : stringCount() > 0 ? under > kStaffSteps && !onNeck(next)
                                          : under > kUnder;
    if (!past) {
        document_->endTyping();
        document_->clearRollSelection(); // the mark leaves the note a click chose
        set(true, next);
    } else if (!up && tablature()) {
        leave();
        toString(1);
        document_->clearRollSelection();
    }
    return true;
}

} // namespace ghostnote::app
