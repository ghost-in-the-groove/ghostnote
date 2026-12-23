// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_symbols.hpp"

#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "score_common.hpp"
#include "symbol_panel.hpp"
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>

namespace ghostnote::app {

namespace {

using core::BeatEffects;
using core::Caret;
using core::NoteEffects;
using core::Song;
using notation::SymbolKind;

// How far a trill goes, which the menu asks in cents: a semitone to four.
constexpr std::array kTrillAmounts{100, 200, 300, 400};

QString ornamentName(core::Ornament kind) {
    switch (kind) {
    case core::Ornament::Mordent:
        return NoteSymbols::tr("Mordent");
    case core::Ornament::UpperMordent:
        return NoteSymbols::tr("Upper mordent");
    case core::Ornament::Turn:
        return NoteSymbols::tr("Turn");
    case core::Ornament::InvertedTurn:
        return NoteSymbols::tr("Inverted turn");
    case core::Ornament::None:
        break;
    }
    return {};
}

// "Hammer-on" or "Pull-off", from the note before on the same string; both
// when there is no telling.
QString legatoName(const Song& song, const Caret& caret, const NoteEffects& note) {
    if (!note.legatoFromPrevious) {
        return NoteSymbols::tr("Slur");
    }
    const core::Staff& staff = song.track(caret.track).staff(caret.staff);
    const core::Beat* before =
        core::TieChains(song, staff, caret.voice).beatBefore(caret.measure, caret.beat);
    const auto fretOf = [&caret](const core::Beat& beat) {
        const auto found = std::ranges::find_if(beat.notes, [&caret](const core::Note& at) {
            return at.position && at.position->string == caret.string;
        });
        return found == beat.notes.end() ? -1 : static_cast<int>(found->position->fret);
    };
    const int from = before != nullptr ? fretOf(*before) : -1;
    const int to = fretOf(staff.measure(caret.measure).voices.at(caret.voice).beats[caret.beat]);
    if (from < 0 || to < 0) {
        return NoteSymbols::tr("Hammer-on or pull-off");
    }
    return from > to ? NoteSymbols::tr("Pull-off") : NoteSymbols::tr("Hammer-on");
}

QString strokeName(const BeatEffects& beat) {
    if (beat.pickStroke != core::PickStroke::None) {
        return NoteSymbols::tr("Pick stroke");
    }
    if (beat.strum != core::Strum::None) {
        return beat.strumStyle == core::StrumStyle::Arpeggio    ? NoteSymbols::tr("Arpeggio")
               : beat.strumStyle == core::StrumStyle::Rasgueado ? NoteSymbols::tr("Rasgueado")
                                                                : NoteSymbols::tr("Strum");
    }
    if (beat.tremoloPicking) {
        return NoteSymbols::tr("Tremolo picking");
    }
    switch (beat.bassTechnique) {
    case core::BassTechnique::Tap:
        return NoteSymbols::tr("Tapping");
    case core::BassTechnique::Slap:
        return NoteSymbols::tr("Slap");
    case core::BassTechnique::Pop:
        return NoteSymbols::tr("Pop");
    case core::BassTechnique::LeftTap:
        return NoteSymbols::tr("Left-hand tapping");
    case core::BassTechnique::None:
        break;
    }
    if (beat.pickScrape != core::PickScrape::None) {
        return NoteSymbols::tr("Pick scrape");
    }
    if (beat.golpe) {
        return NoteSymbols::tr("Golpe");
    }
    if (beat.fade != core::Fade::None) {
        return NoteSymbols::tr("Volume in the note");
    }
    if (beat.buzzRoll) {
        return NoteSymbols::tr("Buzz roll");
    }
    if (beat.pizzicato != core::Pizzicato::None) {
        return NoteSymbols::tr("Pizzicato and arco");
    }
    return NoteSymbols::tr("Wah pedal");
}

} // namespace

void NoteSymbols::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        // Said when the caret moves and when the song under it changes.
        connect(document_, &ScoreDocument::caretChanged, this, &NoteSymbols::refresh);
        connect(document_, &ScoreDocument::selectionChanged, this, &NoteSymbols::refresh);
    }
    emit documentChanged();
    refresh();
}

void NoteSymbols::refresh() {
    groups_.reset();
    emit changed();
}

const Song* NoteSymbols::song() const {
    const Song* song = document_ ? document_->editedSong() : nullptr;
    return song != nullptr && core::hasCaret(*song) ? song : nullptr;
}

QStringList NoteSymbols::symbols() const {
    QStringList names;
    if (const Song* at = song()) {
        for (const SymbolKind kind : notation::symbolsAt(*at, caret())) {
            names.append(qstring(notation::symbolName(kind)));
        }
    }
    return names;
}

std::optional<SymbolKind> NoteSymbols::kind() const {
    const Song* at = song();
    if (at == nullptr) {
        return std::nullopt;
    }
    const std::vector<SymbolKind> found = notation::symbolsAt(*at, caret());
    const auto asked = std::ranges::find_if(
        found, [this](SymbolKind kind) { return asked_ == qstring(notation::symbolName(kind)); });
    if (asked != found.end()) {
        return *asked;
    }
    return found.empty() ? std::nullopt : std::optional(found.front());
}

QString NoteSymbols::symbol() const {
    const std::optional<SymbolKind> now = kind();
    return now ? QString(qstring(notation::symbolName(*now))) : QString();
}

void NoteSymbols::setSymbol(const QString& symbol) {
    if (std::exchange(asked_, symbol) != symbol) {
        refresh();
    }
}

QString NoteSymbols::title() const {
    const std::optional<SymbolKind> now = kind();
    if (!now) {
        return {};
    }
    const NoteEffects note = core::noteEffectsAt(*song(), caret());
    const BeatEffects beat = core::beatEffectsAt(*song(), caret());
    switch (*now) {
    case SymbolKind::Vibrato:
        return note.vibrato == core::Vibrato::Wide ? tr("Wide vibrato") : tr("Vibrato");
    case SymbolKind::Bend:
        return tr("Bend");
    case SymbolKind::Whammy:
        return beat.barVibrato != core::Vibrato::None ? tr("Vibrato with the bar")
                                                      : tr("Whammy bar");
    case SymbolKind::Legato:
        return legatoName(*song(), caret(), note);
    case SymbolKind::Slide:
        return tr("Slide");
    case SymbolKind::Tie:
        return tr("Tied note");
    case SymbolKind::Ornament:
        return note.trill != core::Trill{} ? tr("Trill") : ornamentName(note.ornament);
    case SymbolKind::PalmMute:
        return tr("Palm mute");
    case SymbolKind::LetRing:
        return tr("Let ring");
    case SymbolKind::Harmonic:
        return tr("Harmonic");
    case SymbolKind::Articulation:
        return tr("Accents and staccato");
    case SymbolKind::Stroke:
        return strokeName(beat);
    }
    return {};
}

int NoteSymbols::measure() const {
    return song() != nullptr ? static_cast<int>(caret().measure) + 1 : 0;
}

int NoteSymbols::passage() const {
    const std::optional<SymbolKind> now = kind();
    const std::optional<core::NoteEffect> effect =
        now ? notation::passageEffect(*now) : std::nullopt;
    return effect ? static_cast<int>(core::effectRun(*song(), caret(), *effect).beats) : 0;
}

const std::vector<NoteSymbols::Group>& NoteSymbols::groups() const {
    if (!groups_) {
        groups_ = offered();
    }
    return *groups_;
}

std::vector<NoteSymbols::Group> NoteSymbols::offered() const {
    const std::optional<SymbolKind> now = kind();
    if (!now) {
        return {};
    }
    const Song& written = *song();
    const core::LayoutScope scope = document_->shownScope();
    // What there is to offer is the caret's note's; a choice is on when every
    // note chosen has it, and dimmed when none of them can.
    const CaretSymbols here(written, caret(), scope);
    const std::vector<Caret> places =
        document_->session().places(written, core::EffectScope::Note);
    std::vector<CaretSymbols> chosen;
    chosen.reserve(places.size());
    for (const Caret& at : places) {
        chosen.emplace_back(written, at, scope);
    }

    const auto choiceOf = [&](Symbol symbol, std::string_view form, int amount, QString name) {
        const PanelSymbolState state(symbol, nullptr);
        const SymbolEntry entry = symbolEntry(symbol, here.player());
        Choice made{.symbol = symbol,
                    .form = form,
                    .amount = amount,
                    .name = std::move(name),
                    .on = true};
        bool takes = false; // whether one of them can have it
        for (const CaretSymbols& at : chosen) {
            const CaretSymbols::Mark mark = at.mark(symbol);
            // An amount alone goes on the form the note has, when it goes anywhere.
            const bool far = mark && state.goesFar(qstring(mark.form));
            const bool has = form.empty()
                                 ? far && mark.amount == amount
                                 : mark.form == form && (amount == 0 || mark.amount == amount);
            const std::string_view put = !form.empty() ? form
                                         : far         ? mark.form
                                                       : entry.forms[entry.usual].id;
            QString why = has ? QString() : at.refusal(symbol, put);
            made.on = made.on && has;
            takes = takes || why.isEmpty();
            if (made.refusal.isEmpty()) {
                made.refusal = std::move(why);
            }
        }
        if (takes) {
            made.refusal.clear();
        }
        return made;
    };

    const std::vector<std::vector<Symbol>> rows = symbolsOf(*now);
    std::vector<Group> groups;
    // How far it goes first.
    for (const std::vector<Symbol>& row : rows) {
        for (const Symbol symbol : row) {
            const CaretSymbols::Mark mark = here.mark(symbol);
            const bool trill = symbol == Symbol::Trill;
            const std::span<const int> amounts =
                trill ? std::span<const int>(kTrillAmounts)
                      : symbolEntry(symbol, here.player()).amounts;
            // A vibrato with the bar goes no way down.
            if (!mark || amounts.empty() || mark.form.starts_with("vibrato")) {
                continue;
            }
            const PanelSymbolState state(symbol, nullptr);
            Group& group = groups.emplace_back();
            group.name = trill ? tr("How far the other note is, in steps")
                         : symbol == Symbol::Whammy ? tr("How far it goes down, in steps")
                                                    : tr("How far it goes up, in steps");
            for (const int cents : amounts) {
                group.choices.push_back(
                    choiceOf(symbol, trill ? std::string_view("on") : std::string_view(), cents,
                             state.amountText(cents)));
            }
        }
    }
    // Then what it may be: those that take one another's place together.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const std::vector<Symbol>& row = rows[i];
        // More than one accent may be on, so they are there to be added.
        const bool many = *now == SymbolKind::Articulation && i == 0;
        if (!many && std::ranges::none_of(row, [&here](Symbol symbol) {
                return static_cast<bool>(here.mark(symbol));
            })) {
            continue;
        }
        Group group{.name = {}, .choices = {}, .many = many};
        for (const Symbol symbol : row) {
            if (!here.mark(symbol) && !hasSymbol(here.player(), symbol)) {
                continue;
            }
            for (const SymbolForm& form : symbolEntry(symbol, here.player()).forms) {
                // A curve of one's own is drawn, and a natural harmonic needs
                // a fret with a node: it is chosen by its key.
                const std::string_view id = form.id;
                if (id == "custom" || (symbol == Symbol::Harmonic && id == "natural")) {
                    continue;
                }
                group.choices.push_back(choiceOf(symbol, id, 0, symbolText(form.name)));
            }
        }
        // A symbol of one form is there or not.
        if (group.choices.size() > 1) {
            groups.push_back(std::move(group));
        }
    }
    return groups;
}

QVariantList NoteSymbols::forms() const {
    QVariantList list;
    for (const Group& group : groups()) {
        QVariantList choices;
        for (const Choice& choice : group.choices) {
            choices.append(QVariantMap{{QStringLiteral("name"), choice.name},
                                       {QStringLiteral("on"), choice.on},
                                       {QStringLiteral("refusal"), choice.refusal}});
        }
        list.append(QVariantMap{{QStringLiteral("name"), group.name},
                                {QStringLiteral("many"), group.many},
                                {QStringLiteral("choices"), choices}});
    }
    return list;
}

void NoteSymbols::choose(int group, int choice) {
    const std::vector<Group>& all = groups();
    if (group < 0 || group >= static_cast<int>(all.size())) {
        return;
    }
    const Group& row = all[static_cast<std::size_t>(group)];
    if (choice < 0 || choice >= static_cast<int>(row.choices.size())) {
        return;
    }
    // Copied: the edit makes the groups anew.
    const Choice made = row.choices[static_cast<std::size_t>(choice)];
    const bool keep = !row.many;
    // Put on, or taken off, as the panel beside the score does it.
    SymbolPanel panel;
    panel.setDocument(document_);
    panel.apply(QString::fromUtf8(symbolEntry(made.symbol, SymbolPlayer::Guitar).id),
                qstring(made.form), made.amount, keep);
}

void NoteSymbols::remove() {
    const std::optional<SymbolKind> now = kind();
    if (!now) {
        return;
    }
    // Off every note chosen, as one undo step.
    document_->change([this, kind = *now](const Song& written) {
        return core::editPlaces(
            written, document_->session().places(written, core::EffectScope::Note),
            [kind](const Song& working, const Caret& at) {
                return notation::removeSymbol(working, at, kind);
            });
    });
}

} // namespace ghostnote::app
