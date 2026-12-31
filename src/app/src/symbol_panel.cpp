// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol_panel.hpp"

#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/tuning.hpp>

#include "panel_sample.hpp"
#include "score_common.hpp"
#include <QLocale>
#include <QSettings>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

constexpr std::array<const char*, kSymbolPlayerCount> kPlayers{"guitar", "bass",  "keys", "bowed",
                                                               "wind",   "voice", "drums"};
const QString kPinnedKey = QStringLiteral("symbols/pinned");
const QString kViewKey = QStringLiteral("symbols/view");

// The players by name, where one has a symbol the track's does not.
QString playerName(SymbolPlayer player) {
    switch (player) {
    case SymbolPlayer::Guitar:
        return SymbolPanel::tr("guitar");
    case SymbolPlayer::Bass:
        return SymbolPanel::tr("bass");
    case SymbolPlayer::Keys:
        return SymbolPanel::tr("piano");
    case SymbolPlayer::Bowed:
        return SymbolPanel::tr("bowed strings");
    case SymbolPlayer::Wind:
        return SymbolPanel::tr("wind");
    case SymbolPlayer::Voice:
        return SymbolPanel::tr("voice");
    case SymbolPlayer::Drums:
        return SymbolPanel::tr("drums");
    }
    return {};
}

QString notFor(SymbolPlayer player) {
    switch (player) {
    case SymbolPlayer::Guitar:
        return SymbolPanel::tr("Not for the guitar.");
    case SymbolPlayer::Bass:
        return SymbolPanel::tr("Not for the bass.");
    case SymbolPlayer::Keys:
        return SymbolPanel::tr("Not for the piano.");
    case SymbolPlayer::Bowed:
        return SymbolPanel::tr("Not for bowed strings.");
    case SymbolPlayer::Wind:
        return SymbolPanel::tr("Not for wind instruments.");
    case SymbolPlayer::Voice:
        return SymbolPanel::tr("Not for the voice.");
    case SymbolPlayer::Drums:
        return SymbolPanel::tr("Not for the drums.");
    }
    return {};
}

QString latin(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

// Whether the window opens a dialog for `symbol` (SymbolPanel::requested()).
bool opensDialog(Symbol symbol) {
    switch (symbol) {
    case Symbol::Text:
    case Symbol::Lyrics:
    case Symbol::Chord:
    case Symbol::Measure:
    case Symbol::Section:
        return true;
    default:
        return false;
    }
}

// `symbol` as the first player who has it calls it, and all who have it, in a
// sentence.
struct Elsewhere {
    SymbolEntry entry;
    QString says;
};
std::optional<Elsewhere> elsewhere(Symbol symbol) {
    QStringList players;
    std::optional<SymbolEntry> entry;
    for (std::size_t i = 0; i < kSymbolPlayerCount; ++i) {
        const auto player = static_cast<SymbolPlayer>(i);
        if (hasSymbol(player, symbol, false)) {
            players.append(playerName(player));
            if (!entry) {
                entry = symbolEntry(symbol, player);
            }
        }
    }
    if (!entry) {
        return std::nullopt;
    }
    return Elsewhere{
        .entry = *entry,
        .says = SymbolPanel::tr("It is for: %1.").arg(QLocale().createSeparatedList(players))};
}

// Why whoever plays `player` is not offered `form` of `symbol`: who has it, in
// a sentence; empty when nobody does.
QString formElsewhere(SymbolPlayer player, Symbol symbol, std::string_view form) {
    QStringList players;
    for (std::size_t i = 0; i < kSymbolPlayerCount; ++i) {
        const auto other = static_cast<SymbolPlayer>(i);
        if (hasSymbol(other, symbol, false) && symbolEntry(symbol, other).formNamed(form)) {
            players.append(playerName(other));
        }
    }
    return players.isEmpty()
               ? QString()
               : notFor(player) + u' ' +
                     SymbolPanel::tr("It is for: %1.").arg(QLocale().createSeparatedList(players));
}

// The words that find `form` of `entry` besides its name: in the language of
// the window, in English where that is another, and the letters it is written
// with ("P.M.").
QString searchWords(const SymbolEntry& entry, const SymbolForm& form) {
    QString words = symbolText(entry.name) + u' ' + symbolText(form.words);
    for (const char* const source : {entry.name, form.name, form.words}) {
        if (const QString english = QString::fromUtf8(source); english != symbolText(source)) {
            words += u' ' + english;
        }
    }
    const std::string_view sign = form.sign;
    if (sign.starts_with("l:") || sign.starts_with("t:") || sign.starts_with("e:")) {
        words += u' ' + QString::fromUtf8(sign.data() + 2, static_cast<qsizetype>(sign.size() - 2));
    }
    return words;
}

// What `form` of a symbol goes on with several notes chosen.
core::EffectScope effectScope(const SymbolEntry& entry, std::string_view form) {
    switch (entry.symbol) {
    case Symbol::Slur:
        return core::EffectScope::Join;
    case Symbol::Crescendo:
    case Symbol::Diminuendo:
    case Symbol::Ottava:
        return core::EffectScope::Line;
    case Symbol::Pedal: // changed at each, or held down from the first to the last
        return form == "change" ? core::EffectScope::Beat : core::EffectScope::Line;
    case Symbol::Dynamic:
        return core::EffectScope::Beat;
    default:
        return entry.scope == SymbolScope::Note ? core::EffectScope::Note : core::EffectScope::Beat;
    }
}

} // namespace

PanelSymbolState::PanelSymbolState(Symbol symbol, QObject* parent)
    : QObject(parent), entry_(symbolEntry(symbol, SymbolPlayer::Guitar)) {}

QString PanelSymbolState::id() const {
    return latin(entry_.id);
}

bool PanelSymbolState::isAction() const {
    return entry_.scope == SymbolScope::Action;
}

QVariantList PanelSymbolState::amounts() const {
    return {entry_.amounts.begin(), entry_.amounts.end()};
}

bool PanelSymbolState::spreads() const {
    return entry_.symbol == Symbol::Strum || entry_.symbol == Symbol::Arpeggio;
}

bool PanelSymbolState::hasCurve() const {
    return entry_.symbol == Symbol::Bend || entry_.symbol == Symbol::Whammy;
}

int PanelSymbolState::effect() const {
    return entry_.effect ? static_cast<int>(*entry_.effect) : -1;
}

QString PanelSymbolState::usualForm() const {
    return latin(entry_.forms[entry_.usual].id);
}

QString PanelSymbolState::label() const {
    if (state_.form.isEmpty() || entry_.forms.size() < 2) {
        return name();
    }
    const QString form = formName(state_.form);
    return form.isEmpty() ? name() : form;
}

bool PanelSymbolState::isUsual() const {
    return state_.form == latin(entry_.forms[entry_.usual].id);
}

bool PanelSymbolState::goesFar(const QString& form) const {
    return entry_.amount > 0 && form != QLatin1String("custom") &&
           !form.startsWith(QLatin1String("vibrato"));
}

QString PanelSymbolState::title() const {
    return !state_.form.isEmpty() && goesFar(state_.form)
               ? label() + u' ' + amountText(state_.amount)
               : label();
}

QString PanelSymbolState::amountText(int cents) const {
    constexpr int kStep = 200;
    static const std::array<QString, 4> kQuarters{QString(), QStringLiteral("¼"),
                                                  QStringLiteral("½"), QStringLiteral("¾")};
    const int whole = std::abs(cents) / kStep;
    const QString& part =
        kQuarters.at(static_cast<std::size_t>((std::abs(cents) % kStep) / (kStep / 4)));
    return (entry_.symbol == Symbol::Whammy ? QStringLiteral("−") : QString()) +
           (whole == 0 ? part : QString::number(whole) + part);
}

const SymbolForm* PanelSymbolState::formAt(const QString& form) const {
    const std::optional<std::size_t> at = entry_.formNamed(form.toStdString());
    return at ? &entry_.forms[*at] : nullptr;
}

QString PanelSymbolState::formName(const QString& form) const {
    const SymbolForm* at = formAt(form);
    return at != nullptr ? symbolText(at->name) : QString();
}

QString PanelSymbolState::formDoes(const QString& form) const {
    const SymbolForm* at = formAt(form);
    return at != nullptr ? symbolText(at->does) : QString();
}

QString PanelSymbolState::formSign(const QString& form) const {
    const SymbolForm* at = formAt(form);
    return at != nullptr ? QString::fromUtf8(at->sign) : QString();
}

void PanelSymbolState::describe(SymbolPlayer player) {
    player_ = player;
    entry_ = symbolEntry(entry_.symbol, player);
    forms_.clear();
    for (const SymbolForm& form : entry_.forms) {
        forms_.append(QVariantMap{{QStringLiteral("id"), latin(form.id)},
                                  {QStringLiteral("name"), symbolText(form.name)},
                                  {QStringLiteral("does"), symbolText(form.does)},
                                  {QStringLiteral("sign"), QString::fromUtf8(form.sign)}});
    }
    state_.shown = latin(entry_.forms[entry_.usual].id);
    emit described();
    emit changed();
}

void PanelSymbolState::read(const std::optional<CaretSymbols::Mark>& mark, int amount,
                            const std::function<QString(std::string_view)>& refused) {
    const std::string_view usual = entry_.forms[entry_.usual].id;
    State now{.amount = amount, .shown = latin(usual)};
    if (mark) {
        if (*mark) {
            now.form = latin(mark->form);
            now.amount = mark->amount > 0 ? mark->amount : amount;
            now.shown = now.form;
        } else if (QString why = refused(usual); !why.isEmpty()) {
            now.refusal = std::move(why);
            for (const SymbolForm& form : entry_.forms) {
                if (refused(form.id).isEmpty()) {
                    now.shown = latin(form.id);
                    now.refusal.clear();
                    break;
                }
            }
        }
    }
    if (now != state_) {
        state_ = std::move(now);
        emit changed();
    }
}

SymbolPanel::SymbolPanel(QObject* parent) : QObject(parent) {
    for (std::size_t i = 0; i < states_.size(); ++i) {
        states_[i] = new PanelSymbolState(static_cast<Symbol>(i), this);
    }
    describePlayer(SymbolPlayer::Guitar);
}

void SymbolPanel::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
        document_->endTryOut();
    }
    document_ = document;
    if (document_) {
        // Said when the caret moves and when the song under it changes.
        connect(document_, &ScoreDocument::editPlaceChanged, this, &SymbolPanel::refresh);
    }
    emit documentChanged();
    refresh();
}

void SymbolPanel::setSound(AudioController* sound) {
    if (sound_ != sound) {
        sound_ = sound;
        emit soundChanged();
    }
}

void SymbolPanel::setEditor(CaretEditor* editor) {
    if (editor_ != editor) {
        editor_ = editor;
        emit documentChanged();
    }
}

void SymbolPanel::setFollowing(bool following) {
    if (following_ != following) {
        following_ = following;
        emit followingChanged();
        endTryOut();
        refresh();
    }
}

void SymbolPanel::setRemember(bool remember) {
    if (remember_ == remember) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        const QSettings settings;
        pinned_.clear();
        for (const QString& id : settings.value(kPinnedKey).toStringList()) {
            if (symbolNamed(id.toStdString()) && !pinned_.contains(id)) {
                pinned_.append(id);
            }
        }
        emit quickChanged();
        setView(settings.value(kViewKey, view_).toString());
    }
    emit rememberChanged();
}

void SymbolPanel::save(const QString& key, const QVariant& value) const {
    if (remember_) {
        QSettings().setValue(key, value);
    }
}

void SymbolPanel::setView(const QString& view) {
    if (view_ == view || !(view == QLatin1String("cards") || view == QLatin1String("list") ||
                           view == QLatin1String("all"))) {
        return;
    }
    view_ = view;
    save(kViewKey, view_);
    emit viewChanged();
}

QString SymbolPanel::player() const {
    return latin(kPlayers[static_cast<std::size_t>(*player_)]);
}

QStringList SymbolPanel::players() {
    QStringList names;
    for (const char* const player : kPlayers) {
        names.append(latin(player));
    }
    return names;
}

const core::Song* SymbolPanel::song() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    return song != nullptr && core::hasCaret(*song) ? song : nullptr;
}

core::Caret SymbolPanel::notePlace() const {
    const core::Song& song = *this->song();
    const core::Caret caret = core::clampCaret(song, document_->session().caret());
    std::optional<core::Caret> first;
    for (const core::RollNoteRef& note : document_->notesGiven()) {
        // Of measures selected the caret's is the one a sign of a measure goes to.
        if (core::noteAt(song, note) == nullptr ||
            (document_->hasSelection() && note.measure != caret.measure)) {
            continue;
        }
        const core::Caret on = core::caretOn(song, note);
        if (on == caret) {
            return caret;
        }
        if (!first) {
            first = on;
        }
    }
    return first.value_or(caret);
}

std::optional<CaretSymbols> SymbolPanel::caretSymbols() const {
    const core::Song* song = this->song();
    return song == nullptr ? std::nullopt
                           : std::optional<CaretSymbols>(std::in_place, *song, notePlace(),
                                                         document_->shownScope());
}

std::vector<core::Caret> SymbolPanel::places(Symbol symbol, std::string_view form) const {
    const SymbolEntry& entry = state(symbol).entry();
    return entry.scope == SymbolScope::Measure ? std::vector{notePlace()}
                                               : document_->places(effectScope(entry, form));
}

CaretSymbols::Mark SymbolPanel::sharedMark(Symbol symbol, const CaretSymbols& here) const {
    const CaretSymbols::Mark mark = here.mark(symbol);
    const SymbolEntry& entry = state(symbol).entry();
    // The last of the notes joined has no slur of its own.
    const bool joins = effectScope(entry, mark.form) == core::EffectScope::Join;
    if (document_->notesGiven().size() < 2 || entry.scope == SymbolScope::Measure ||
        (!mark && !joins)) {
        return mark;
    }
    std::optional<CaretSymbols::Mark> shared;
    for (const core::Caret& at : places(symbol, mark.form)) {
        const CaretSymbols::Mark other =
            CaretSymbols(*song(), at, document_->shownScope()).mark(symbol);
        if (!other || (shared && other.form != shared->form)) {
            return {};
        }
        if (!shared) {
            shared = other;
        } else if (other.amount != shared->amount) {
            shared->amount = 0;
        }
    }
    return shared.value_or(mark);
}

QString SymbolPanel::refusalFor(Symbol symbol, std::string_view form, const CaretSymbols& here,
                                ChosenSymbols& read) const {
    QString why = here.refusal(symbol, form);
    const SymbolEntry& entry = state(symbol).entry();
    const SymbolScope scope = entry.scope;
    const std::size_t chosen = document_->notesGiven().size();
    if (why.isEmpty() || chosen < 2 || scope == SymbolScope::Measure ||
        scope == SymbolScope::Action) {
        return why;
    }
    // Every symbol the caret refuses would look at every note of a whole song
    // each time the caret moves: with many chosen they are all offered, and the
    // edit says so when none could have it.
    constexpr std::size_t kLookedAt = 64;
    if (chosen > kLookedAt) {
        return {};
    }
    std::optional<std::vector<CaretSymbols>>& all =
        read[static_cast<std::size_t>(effectScope(entry, form))];
    if (!all) {
        const std::vector<core::Caret> at = places(symbol, form);
        all.emplace().reserve(at.size());
        for (const core::Caret& each : at) {
            all->emplace_back(*song(), each, document_->shownScope());
        }
    }
    const bool goes = std::ranges::any_of(
        *all, [&](const CaretSymbols& at) { return at.refusal(symbol, form).isEmpty(); });
    return goes ? QString() : why;
}

int SymbolPanel::amountFor(Symbol symbol) const {
    const int last = amounts_[static_cast<std::size_t>(symbol)];
    return last > 0 ? last : state(symbol).entry().amount;
}

void SymbolPanel::describePlayer(SymbolPlayer player) {
    player_ = player;
    search_.reset();
    for (PanelSymbolState* symbol : states_) {
        symbol->describe(player);
    }
    const SymbolSet& set = symbolSet(player);
    groups_.clear();
    for (const SymbolGroup& group : set.groups) {
        QVariantList symbols;
        for (const Symbol symbol : group.symbols) {
            symbols.append(QVariant::fromValue(&state(symbol)));
        }
        groups_.append(QVariantMap{{QStringLiteral("id"), latin(group.id)},
                                   {QStringLiteral("shortName"), symbolText(group.shortName)},
                                   {QStringLiteral("name"), symbolText(group.name)},
                                   {QStringLiteral("symbols"), symbols}});
    }
    // The rows as symbol_table.hpp writes them.
    rows_.clear();
    for (const char* const text : set.rows) {
        std::string_view row(text);
        const bool opens = row.starts_with('/');
        row.remove_prefix(opens ? 1 : 0);
        QVariantList blocks;
        QVariantList cells;
        bool apart = false;
        const auto close = [&] {
            blocks.append(QVariantMap{{QStringLiteral("apart"), apart},
                                      {QStringLiteral("cells"), std::exchange(cells, {})}});
        };
        while (!row.empty()) {
            const std::size_t end = row.find_first_of(" |!");
            std::string_view word = row.substr(0, end);
            const char after = end == std::string_view::npos ? '\0' : row[end];
            row.remove_prefix(end == std::string_view::npos ? row.size() : end + 1);
            const char kind = word.empty() ? '\0' : word.back();
            if (kind == '$' || kind == '>') {
                word.remove_suffix(1);
            }
            if (word == "semitone") {
                for (const int step : {-1, 1}) {
                    cells.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("semitone")},
                                             {QStringLiteral("step"), step}});
                }
            } else if (const std::optional<Symbol> named = symbolNamed(word)) {
                PanelSymbolState& symbol = state(*named);
                const QVariant held = QVariant::fromValue(&symbol);
                if (kind == '$') {
                    for (const int amount : symbol.entry().amounts) {
                        cells.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("amount")},
                                                 {QStringLiteral("symbol"), held},
                                                 {QStringLiteral("amount"), amount}});
                    }
                } else if (kind == '>') {
                    cells.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("more")},
                                             {QStringLiteral("symbol"), held}});
                } else {
                    for (const SymbolForm& form : symbol.entry().forms) {
                        if (std::string_view(form.id) == "custom") {
                            continue; // drawn, not chosen
                        }
                        cells.append(
                            QVariantMap{{QStringLiteral("kind"), QStringLiteral("form")},
                                        {QStringLiteral("symbol"), held},
                                        {QStringLiteral("form"), latin(form.id)},
                                        {QStringLiteral("sign"), QString::fromUtf8(form.sign)}});
                    }
                }
            }
            if (after == '|' || after == '!' || row.empty()) {
                close();
                apart = after == '!';
            }
        }
        rows_.append(
            QVariantMap{{QStringLiteral("opens"), opens}, {QStringLiteral("blocks"), blocks}});
    }
    emit playerChanged();
    emit quickChanged();
}

void SymbolPanel::readPlace(const CaretSymbols& caret, At& at) const {
    const core::Song& song = *this->song();
    const core::Caret where = notePlace();
    const core::Staff& staff = song.track(where.track).staff(where.staff);
    const auto& beats = staff.measure(where.measure).voices.at(where.voice).beats;
    // The highest, on a staff without strings.
    const std::vector<core::RollNoteRef> here = core::notesAtCaret(song, where);
    const core::Note* note = here.empty() ? nullptr : core::noteAt(song, here.back());
    if (staff.isFretted()) {
        at.place = note != nullptr ? tr("string %1, fret %2")
                                         .arg(where.string)
                                         .arg(static_cast<int>(note->position->fret))
                                   : tr("string %1").arg(where.string);
    }
    if (note == nullptr) {
        at.note = tr("No note");
        return;
    }
    if (caret.player() == SymbolPlayer::Drums) {
        at.note = CaretEditor::laneName(where.string);
        return;
    }
    at.note = pitchText(note->pitch);
    at.pitch = note->pitch;
    at.key = song.measureHeader(where.measure).keySignature;
    core::Fraction offset;
    for (std::size_t beat = 0; beat < where.beat; ++beat) {
        offset += beats[beat].duration.length();
    }
    constexpr double kQuartersInWhole = 4.0;
    at.quarters = beats[where.beat].duration.length().toDouble() * kQuartersInWhole;
    at.seconds =
        song.tempoAt(where.measure, offset).secondsFor(beats[where.beat].duration.length());
    const int midi = note->pitch.midiNumber();
    const int fret = note->position ? note->position->fret : -1;
    at.fret = fret;
    at.canLower = fret < 0 ? midi > 0 : fret > 0;
    at.canRaise = fret < 0 ? midi < core::kMidiMax : fret + staff.capo() < core::Tuning::kMaxFret;
}

void SymbolPanel::refresh() {
    if (!following_) {
        return;
    }
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (caret && caret->player() != *player_) {
        describePlayer(caret->player());
    }
    At at{.caret = caret.has_value()};
    if (caret) {
        readPlace(*caret, at);
    }
    ChosenSymbols read;
    for (PanelSymbolState* symbol : states_) {
        const std::optional<CaretSymbols::Mark> mark =
            caret ? std::optional(sharedMark(symbol->symbol(), *caret)) : std::nullopt;
        symbol->read(mark, amountFor(symbol->symbol()),
                     [this, symbol, &caret, &read](std::string_view form) {
                         return refusalFor(symbol->symbol(), form, *caret, read);
                     });
        // The dynamic in force is no mark of the note.
        if (!symbol->form().isEmpty() && symbol->symbol() != Symbol::Dynamic) {
            at.present.append(QVariant::fromValue(symbol));
        }
    }
    for (const SymbolGroup& group : symbolSet(*player_).groups) {
        if (std::ranges::any_of(group.symbols, [this](Symbol symbol) {
                return symbol != Symbol::Dynamic && !state(symbol).form().isEmpty();
            })) {
            at.groups.append(latin(group.id));
        }
    }
    if (at != at_) {
        at_ = std::move(at);
        emit changed();
    }
    ++revision_;
    emit refreshed();
}

QVariantList SymbolPanel::quick() const {
    QVariantList shown;
    const auto show = [&](Symbol symbol) {
        const QVariant held = QVariant::fromValue(&state(symbol));
        if (hasSymbol(*player_, symbol) && !shown.contains(held)) {
            shown.append(held);
        }
    };
    for (const QString& id : pinned_) {
        if (const std::optional<Symbol> symbol = symbolNamed(id.toStdString())) {
            show(*symbol);
        }
    }
    const std::vector<Symbol>& recent = recent_[static_cast<std::size_t>(*player_)];
    for (const Symbol symbol : recent) {
        show(symbol);
    }
    if (recent.empty()) {
        for (const Symbol symbol : symbolSet(*player_).recent) {
            show(symbol);
        }
    }
    return shown;
}

PanelSymbolState* SymbolPanel::symbol(const QString& id) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    return named ? &state(*named) : nullptr;
}

bool SymbolPanel::offers(const QString& id) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    return named && hasSymbol(*player_, *named);
}

QString SymbolPanel::refusal(const QString& id, const QString& form) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    const std::string asked = form.toStdString();
    if (!named || !caret || caret->mark(*named).form == asked) {
        return {};
    }
    ChosenSymbols read;
    return refusalFor(*named, asked, *caret, read);
}

QString SymbolPanel::replaced(const QString& id, const QString& form) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret) {
        return {};
    }
    const auto gone = caret->replaced(*named, form.toStdString());
    return gone ? state(gone->symbol).formName(latin(gone->form)) : QString();
}

std::optional<bool> SymbolPanel::change(Symbol symbol, std::string_view form,
                                        const core::PlaceTest& has, const core::PlaceEdit& put,
                                        const core::PlaceEdit& take) {
    QString why; // the first place that cannot have it
    const auto allowed = [&](const core::Song& song, const core::Caret& at) {
        QString reason = CaretSymbols(song, at, document_->shownScope()).refusal(symbol, form);
        if (reason.isEmpty()) {
            return put(song, at);
        }
        why = why.isEmpty() ? std::move(reason) : why;
        return core::Entry{.command = nullptr, .caret = at};
    };
    bool on = true;
    const bool changed = document_->change([&](const core::Song& song) {
        core::PlaceToggle toggled =
            core::togglePlaces(song, places(symbol, form), has, allowed, take);
        on = toggled.on;
        if (!why.isEmpty()) {
            toggled.entry.refused.reset(); // told below, with what it needs
        }
        return std::move(toggled.entry);
    });
    if (!changed) {
        if (!why.isEmpty()) {
            document_->refuse(why);
        }
        return std::nullopt;
    }
    return on;
}

void SymbolPanel::apply(const QString& id, const QString& form, int amount, bool keep) {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret) {
        return;
    }
    const PanelSymbolState& symbol = state(*named);
    const SymbolEntry& entry = symbol.entry();
    const std::string asked = form.toStdString();
    if (symbol.isAction()) {
        if (const QString why = caret->refusal(*named, asked); !why.isEmpty()) {
            document_->refuse(why);
            return;
        }
        act(*named);
        return;
    }
    if (asked.empty() ? entry.amounts.empty() || amount <= 0 : !entry.formNamed(asked)) {
        // A form another instrument has, such as a buzz roll: said, not passed over.
        if (const QString why = formElsewhere(caret->player(), *named, asked); !why.isEmpty()) {
            document_->refuse(why);
        }
        return;
    }
    if (isPalmRamp(*named, asked)) {
        const std::vector<core::Caret> chosen = places(*named, asked);
        if (const QString why = caret->refusal(*named, asked); !why.isEmpty()) {
            document_->refuse(why);
        } else if (chosen.size() < 2) {
            document_->refuse(tr("It goes over several notes: choose them first."));
        } else if (document_->change(
                       [&](const core::Song& song) { return rampedPalm(song, chosen, asked); })) {
            used(*named);
            emit said(tr("“%1” added.").arg(symbol.formName(form)));
        }
        return;
    }
    // The form for a note that has `mark`: the one asked for or, for an amount
    // alone, the one it has.
    const auto formOn = [&](const CaretSymbols::Mark& mark) -> std::string_view {
        if (!asked.empty()) {
            return asked;
        }
        return mark && symbol.goesFar(latin(mark.form)) ? mark.form : entry.forms[entry.usual].id;
    };
    // Told once the note is read again, when it is something else.
    const CaretSymbols::Mark before = caret->mark(*named);
    const QString chosen = latin(formOn(before));
    const QString gone = replaced(id, chosen);
    const QString label = symbol.label();
    const int usual = amountFor(*named);
    const core::LayoutScope scope = document_->shownScope();
    const auto has = [&](const core::Song& song, const core::Caret& at) {
        const CaretSymbols::Mark mark = CaretSymbols(song, at, scope).mark(*named);
        return mark.form == formOn(mark) && (amount == 0 || amount == mark.amount);
    };
    // As far as asked, as the one there goes or as the last did.
    const auto put = [&](const core::Song& song, const core::Caret& at) {
        const CaretSymbols symbols(song, at, scope);
        const CaretSymbols::Mark there = symbols.mark(*named);
        return symbols.put(*named, formOn(there),
                           amount > 0         ? amount
                           : there.amount > 0 ? there.amount
                                              : usual);
    };
    core::PlaceEdit take;
    if (!keep && *named != Symbol::Dynamic) {
        take = [&](const core::Song& song, const core::Caret& at) {
            return CaretSymbols(song, at, scope).remove(*named);
        };
    }
    const std::optional<bool> on = change(*named, formOn(before), has, put, take);
    if (!on) {
        return;
    }
    if (!*on) {
        emit said(tr("“%1” removed.").arg(label));
        return;
    }
    const int cents = amount > 0 ? amount : before.amount > 0 ? before.amount : usual;
    QString name = symbol.formName(chosen);
    if (symbol.goesFar(chosen)) {
        amounts_[static_cast<std::size_t>(*named)] = cents;
        name += u' ' + symbol.amountText(cents);
    }
    used(*named);
    emit said(gone.isEmpty() ? tr("“%1” added.").arg(name)
                             : tr("“%1” added in place of “%2”.").arg(name, gone));
}

void SymbolPanel::remove(const QString& id) {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret || !caret->mark(*named)) {
        return;
    }
    const PanelSymbolState& symbol = state(*named);
    const QString name = symbol.label();
    const bool changed = document_->change([&](const core::Song& song) {
        return core::editPlaces(
            song, places(*named, caret->mark(*named).form),
            [&](const core::Song& working, const core::Caret& at) {
                return CaretSymbols(working, at, document_->shownScope()).remove(*named);
            });
    });
    if (changed) {
        emit said(tr("“%1” removed.").arg(name));
    }
}

QVariantList SymbolPanel::curve(const QString& id) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    QVariantList points;
    if (!named || !caret || !state(*named).hasCurve()) {
        return points;
    }
    const PanelSymbolState& symbol = state(*named);
    const core::BendCurve curve =
        caret->curve(*named, symbol.shown().toStdString(), symbol.amount());
    for (const core::BendPoint& point : curve.points()) {
        points.append(QVariantMap{{QStringLiteral("at"), point.position},
                                  {QStringLiteral("cents"), point.cents}});
    }
    return points;
}

void SymbolPanel::setCurve(const QString& id, const QVariantList& points) {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret || !state(*named).hasCurve()) {
        return;
    }
    core::BendCurve curve;
    try {
        std::vector<core::BendPoint> drawn;
        for (const QVariant& point : points) {
            const QVariantMap at = point.toMap();
            drawn.push_back({.position = at.value(QStringLiteral("at")).toInt(),
                             .cents = at.value(QStringLiteral("cents")).toInt()});
        }
        curve = core::BendCurve(std::move(drawn));
    } catch (const std::invalid_argument&) {
        return;
    }
    if (curve.maxCents() == 0) {
        return;
    }
    const core::LayoutScope scope = document_->shownScope();
    const auto has = [&](const core::Song& song, const core::Caret& at) {
        const CaretSymbols symbols(song, at, scope);
        return symbols.mark(*named) && curve == symbols.curve(*named, {}, 0);
    };
    const auto put = [&](const core::Song& song, const core::Caret& at) {
        return CaretSymbols(song, at, scope).putCurve(*named, curve);
    };
    if (change(*named, state(*named).shown().toStdString(), has, put, {})) {
        used(*named);
    }
}

QVariantMap SymbolPanel::spread(const QString& id) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret) {
        return {};
    }
    const auto spread = caret->spread(*named, state(*named).shown().toStdString());
    if (!spread) {
        return {};
    }
    QStringList notes;
    for (const core::Note* note : spread->notes) {
        notes.append(note->effects.deadNote ? QStringLiteral("X")
                     : note->position ? QString::number(static_cast<int>(note->position->fret))
                                      : pitchText(note->pitch));
    }
    return {
        {QStringLiteral("on"), spread->on},       {QStringLiteral("lowFirst"), spread->lowFirst},
        {QStringLiteral("ticks"), spread->ticks}, {QStringLiteral("before"), spread->before},
        {QStringLiteral("most"), spread->most},   {QStringLiteral("notes"), notes}};
}

void SymbolPanel::setSpread(const QString& id, int ticks, int before) {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret || !state(*named).spreads()) {
        return;
    }
    const std::string form = state(*named).shown().toStdString();
    const core::StrumTiming timing{
        .ticks = static_cast<std::uint16_t>(std::clamp(ticks, 1, core::StrumTiming::kMaxTicks)),
        .before = static_cast<std::uint8_t>(std::clamp(before, 0, 100))};
    const auto put = [&](const core::Song& song, const core::Caret& at) {
        return CaretSymbols(song, at, document_->shownScope()).putSpread(*named, form, timing);
    };
    const auto never = [](const core::Song&, const core::Caret&) {
        return false;
    };
    if (change(*named, form, never, put, {})) {
        used(*named);
    }
}

bool SymbolPanel::canHear(const QString& id) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    return named && sound_ && hasSample(*named) &&
           state(*named).entry().scope != SymbolScope::Measure;
}

std::unique_ptr<core::Command> SymbolPanel::tried(const QString& id, const QString& form,
                                                  int amount) const {
    const std::optional<Symbol> named = symbolNamed(id.toStdString());
    const std::optional<CaretSymbols> caret = caretSymbols();
    if (!named || !caret || *named == Symbol::SystemBreak || *named == Symbol::PageBreak ||
        *named == Symbol::KeepWith) {
        return nullptr;
    }
    const PanelSymbolState& symbol = state(*named);
    const std::string asked = form.toStdString();
    if (symbol.isAction() || !symbol.entry().formNamed(asked)) {
        return nullptr;
    }
    if (isPalmRamp(*named, asked)) {
        return rampedPalm(*song(), places(*named, asked), asked).command;
    }
    // What apply() would put on: at every place that has not got it and can.
    const core::LayoutScope scope = document_->shownScope();
    const int usual = amountFor(*named);
    return core::editPlaces(
               *song(), places(*named, asked),
               [&](const core::Song& working, const core::Caret& at) {
                   const CaretSymbols symbols(working, at, scope);
                   const CaretSymbols::Mark mark = symbols.mark(*named);
                   if ((mark.form == asked && (amount == 0 || amount == mark.amount)) ||
                       !symbols.refusal(*named, asked).isEmpty()) {
                       return core::Entry{.command = nullptr, .caret = at};
                   }
                   return symbols.put(*named, asked,
                                      amount > 0        ? amount
                                      : mark.amount > 0 ? mark.amount
                                                        : usual);
               })
        .command;
}

void SymbolPanel::tryOut(const QString& id, const QString& form, int amount) {
    if (!document_) {
        return;
    }
    try {
        document_->tryOut(tried(id, form, amount));
    } catch (const std::exception&) {
        // What a click would say when it is made.
        document_->endTryOut();
    }
}

void SymbolPanel::endTryOut() {
    if (document_) {
        document_->endTryOut();
    }
}

void SymbolPanel::hear(const QString& id, const QString& form, int amount) {
    const core::Song* edited = song();
    if (!canHear(id) || edited == nullptr) {
        return;
    }
    const PanelSymbolState& symbol = state(*symbolNamed(id.toStdString()));
    const core::Caret& caret = document_->caret();
    std::optional<Phrase> phrase;
    if (!form.isEmpty() && symbol.form() == form && (symbol.hasCurve() || symbol.spreads())) {
        phrase = beatPhrase(*edited, caret, symbol.spreads());
    }
    if (!phrase) {
        phrase =
            panelPhrase(symbol.symbol(), form.toStdString(), amount > 0 ? amount : symbol.amount(),
                        symbol.player(), edited->track(caret.track).instrument());
    }
    sound_->playPhrase(*std::move(phrase));
}

QString SymbolPanel::pitchAt(int semitones) const {
    if (!at_.pitch) {
        return {};
    }
    if (semitones == 0) {
        return at_.note;
    }
    const int midi = at_.pitch->midiNumber() + semitones;
    return core::isMidi(midi) ? pitchText(at_.key.spell(midi)) : QString();
}

void SymbolPanel::act(Symbol symbol) {
    switch (symbol) {
    case Symbol::MeasureBefore:
        document_->insertMeasure(false);
        break;
    case Symbol::MeasureAfter:
        document_->insertMeasure(true);
        break;
    case Symbol::RemoveMeasure:
        document_->removeMeasure();
        break;
    default:
        emit requested(state(symbol).id());
        break;
    }
}

void SymbolPanel::shift(int semitones) {
    if (editor_) {
        editor_->shiftPitch(semitones);
    }
}

void SymbolPanel::used(Symbol symbol) {
    std::vector<Symbol>& recent = recent_[static_cast<std::size_t>(*player_)];
    if (symbol == Symbol::Dynamic || std::ranges::contains(recent, symbol) ||
        pinned_.contains(state(symbol).id())) {
        return; // where it is, so that nothing moves under the pointer
    }
    if (recent.empty()) {
        const auto proposed = symbolSet(*player_).recent;
        recent.assign(proposed.begin(), proposed.end());
        std::erase(recent, symbol);
    }
    recent.insert(recent.begin(), symbol);
    if (recent.size() > kMostRecent) {
        recent.resize(kMostRecent);
    }
    emit quickChanged();
}

void SymbolPanel::togglePinned(const QString& id) {
    if (!symbolNamed(id.toStdString())) {
        return;
    }
    if (pinned_.removeAll(id) == 0) {
        pinned_.append(id);
    }
    save(kPinnedKey, pinned_);
    emit quickChanged();
}

QVariantList SymbolPanel::find(const QString& text) const {
    if (!search_) {
        search_ = std::make_unique<SymbolSearch>(*player_);
    }
    QVariantList found;
    for (const SymbolFound& hit : search_->find(text)) {
        PanelSymbolState& symbol = state(hit.symbol);
        QString where = tr("Seldom used here");
        for (const SymbolGroup& group : symbolSet(*player_).groups) {
            if (std::ranges::contains(group.symbols, hit.symbol)) {
                where = symbolText(group.shortName);
            }
        }
        const QString form = latin(symbol.entry().forms[hit.form].id);
        found.append(QVariantMap{
            {QStringLiteral("key"), symbol.id() + u'.' + form + u'.' + QString::number(hit.amount)},
            {QStringLiteral("symbol"), QVariant::fromValue(&symbol)},
            {QStringLiteral("form"), form},
            {QStringLiteral("amount"), hit.amount},
            {QStringLiteral("where"), where},
            {QStringLiteral("by"), hit.by}});
    }
    return found;
}

QVariantList SymbolPanel::foreign(const QString& text) const {
    if (!search_) {
        search_ = std::make_unique<SymbolSearch>(*player_);
    }
    QVariantList found;
    for (const Symbol symbol : search_->foreign(text)) {
        if (const std::optional<Elsewhere> other = elsewhere(symbol)) {
            const SymbolEntry& entry = other->entry;
            found.append(QVariantMap{
                {QStringLiteral("name"), symbolText(entry.name)},
                {QStringLiteral("sign"), QString::fromUtf8(entry.forms[entry.usual].sign)},
                {QStringLiteral("says"), notFor(*player_) + u' ' + other->says}});
        }
    }
    return found;
}

QVariantList SymbolPanel::commands() const {
    QVariantList all;
    const std::optional<CaretSymbols> caret = caretSymbols();
    const bool several = caret && document_->notesGiven().size() > 1;
    const auto list = [&](Symbol which, const QString& where) {
        const PanelSymbolState& symbol = state(which);
        const SymbolEntry& entry = symbol.entry();
        const CaretSymbols::Mark mark = caret ? sharedMark(which, *caret) : CaretSymbols::Mark{};
        const QString group =
            entry.forms.size() > 1 ? where + QStringLiteral(" › ") + symbol.name() : where;
        // What only some of the notes chosen cannot have goes on the others:
        // apply() says why when none can.
        const bool one =
            !several || entry.scope == SymbolScope::Measure || entry.scope == SymbolScope::Action;
        const auto add = [&](const QString& name, const QString& words, const QString& keys,
                             std::string_view form, int amount, bool on) {
            const QString named = amount > 0 ? QString::number(amount) : latin(form);
            all.append(QVariantMap{{QStringLiteral("id"), symbol.id() + u'.' + named},
                                   {QStringLiteral("name"), name},
                                   {QStringLiteral("group"), group},
                                   {QStringLiteral("words"), words},
                                   {QStringLiteral("keys"), keys},
                                   {QStringLiteral("on"), on},
                                   {QStringLiteral("refusal"),
                                    caret && one && !on ? caret->refusal(which, form) : QString()},
                                   {QStringLiteral("symbol"), symbol.id()},
                                   {QStringLiteral("form"), latin(form)},
                                   {QStringLiteral("amount"), amount}});
        };
        for (std::size_t i = 0; i < entry.forms.size(); ++i) {
            const SymbolForm& form = entry.forms[i];
            if (std::string_view(form.id) == "custom") {
                continue; // drawn, not chosen
            }
            add(symbolText(form.name), searchWords(entry, form),
                i == entry.usual ? CaretEditor::effectKey(symbol.effect()) : QString(), form.id, 0,
                mark.form == form.id);
        }
        const SymbolForm& usual = entry.forms[entry.usual];
        for (const int amount : entry.amounts) {
            add(symbol.name() + u' ' + symbol.amountText(amount),
                searchWords(entry, usual) + u' ' + CaretEditor::bendAmount(amount), {}, {}, amount,
                mark.amount == amount && symbol.goesFar(latin(mark.form)));
        }
    };
    for (const SymbolGroup& group : symbolSet(*player_).groups) {
        for (const Symbol symbol : group.symbols) {
            if (!opensDialog(symbol)) {
                list(symbol, symbolText(group.shortName));
            }
        }
    }
    const QString seldom = tr("Seldom used here");
    for (const Symbol symbol : symbolSet(*player_).rare) {
        list(symbol, seldom);
    }
    for (const PanelSymbolState* symbol : states_) {
        const Symbol which = symbol->symbol();
        if (opensDialog(which) || hasSymbol(*player_, which)) {
            continue;
        }
        if (caret && caret->mark(which)) {
            list(which, seldom); // a file brought it: to be taken off
        } else if (const std::optional<Elsewhere> other = elsewhere(which)) {
            QStringList words;
            for (const SymbolForm& form : other->entry.forms) {
                words.append(symbolText(form.name));
                words.append(searchWords(other->entry, form));
            }
            all.append(QVariantMap{{QStringLiteral("id"), symbol->id()},
                                   {QStringLiteral("name"), symbolText(other->entry.name)},
                                   {QStringLiteral("group"), QString()},
                                   {QStringLiteral("words"), words.join(u' ')},
                                   {QStringLiteral("keys"), QString()},
                                   {QStringLiteral("on"), false},
                                   {QStringLiteral("refusal"), other->says},
                                   {QStringLiteral("symbol"), symbol->id()},
                                   {QStringLiteral("form"), QString()},
                                   {QStringLiteral("amount"), 0}});
        }
    }
    return all;
}

} // namespace ghostnote::app
