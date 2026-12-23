// SPDX-License-Identifier: AGPL-3.0-or-later
#include "note_symbols.hpp"

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "failure_text.hpp"
#include "score_common.hpp"
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <exception>
#include <utility>

namespace ghostnote::app {

namespace {

using core::BeatEffects;
using core::Caret;
using core::NoteEffects;
using core::Song;
using notation::SymbolKind;

constexpr int kStep = 200; // cents in a whole step

// A distance in steps: "¼", "1½".
QString steps(int cents) {
    static const std::array<QString, 4> kQuarters{QString(), QStringLiteral("¼"),
                                                  QStringLiteral("½"), QStringLiteral("¾")};
    const int whole = cents / kStep;
    const QString& part = kQuarters.at(static_cast<std::size_t>((cents % kStep) / (kStep / 4)));
    return whole == 0 ? part : QString::number(whole) + part;
}

QString harmonicName(core::HarmonicKind kind) {
    switch (kind) {
    case core::HarmonicKind::Artificial:
        return NoteSymbols::tr("Artificial");
    case core::HarmonicKind::Pinch:
        return NoteSymbols::tr("Pinch");
    case core::HarmonicKind::Tapped:
        return NoteSymbols::tr("Tapped");
    case core::HarmonicKind::Semi:
        return NoteSymbols::tr("Semi");
    case core::HarmonicKind::Natural:
        return NoteSymbols::tr("Natural");
    case core::HarmonicKind::None:
        break;
    }
    return {};
}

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
        connect(document_, &ScoreDocument::caretChanged, this, &NoteSymbols::changed);
    }
    emit documentChanged();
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
        emit changed();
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

std::vector<NoteSymbols::Group> NoteSymbols::groups() const {
    const std::optional<SymbolKind> now = kind();
    if (!now) {
        return {};
    }
    const NoteEffects note = core::noteEffectsAt(*song(), caret());
    const BeatEffects beat = core::beatEffectsAt(*song(), caret());
    // A choice that gives one field of the beat a value.
    const auto ofBeat = [](auto field, auto value) -> Make {
        return [field, value](const Song& song, const Caret& at) {
            return core::setBeatEffect(song, at, field, value);
        };
    };
    std::vector<Group> groups;
    switch (*now) {
    case SymbolKind::Vibrato: {
        Group& group = groups.emplace_back();
        for (const auto& [kind, name] : {std::pair{core::Vibrato::Slight, tr("Slight")},
                                         std::pair{core::Vibrato::Wide, tr("Wide")}}) {
            group.choices.push_back({.name = name,
                                     .on = note.vibrato == kind,
                                     .make = [kind](const Song& song, const Caret& at) {
                                         return core::setVibrato(song, at, kind);
                                     }});
        }
        break;
    }
    case SymbolKind::Bend: {
        Group& group = groups.emplace_back();
        group.name = tr("How far it goes up, in steps");
        const core::BendForm form = core::bendForm(note.bend);
        // A curve drawn point by point becomes a plain bend.
        const core::BendForm kept = form == core::BendForm::Custom ? core::BendForm::Bend : form;
        for (const int cents : {50, 100, 150, 200, 300, 400}) {
            group.choices.push_back(
                {.name = steps(cents),
                 .on = form != core::BendForm::Custom && note.bend.maxCents() == cents,
                 .make = [kept, cents](const Song& song, const Caret& at) {
                     return core::setBend(song, at, core::bendCurve(kept, cents));
                 }});
        }
        break;
    }
    case SymbolKind::Whammy: {
        Group& group = groups.emplace_back();
        if (beat.barVibrato != core::Vibrato::None) {
            for (const auto& [kind, name] : {std::pair{core::Vibrato::Slight, tr("Slight")},
                                             std::pair{core::Vibrato::Wide, tr("Wide")}}) {
                group.choices.push_back({.name = name,
                                         .on = beat.barVibrato == kind,
                                         .make = ofBeat(&BeatEffects::barVibrato, kind)});
            }
            break;
        }
        const int depth = core::whammyCents(beat.whammyBar);
        const core::BendForm form = core::whammyForm(beat.whammyBar);
        const core::BendForm kept = form == core::BendForm::Custom ? core::BendForm::Bend : form;
        group.name =
            depth > 0 ? tr("How far it goes up, in steps") : tr("How far it goes down, in steps");
        for (const int cents : {100, 200, 300, 400, 500}) {
            const int to = depth > 0 ? cents : -cents;
            group.choices.push_back(
                {.name = steps(cents),
                 .on = form != core::BendForm::Custom && depth == to,
                 .make = ofBeat(&BeatEffects::whammyBar, core::whammyCurve(kept, to))});
        }
        break;
    }
    case SymbolKind::Slide: {
        const auto out = [&](core::SlideOut kind, const QString& name) {
            return Choice{.name = name,
                          .on = note.slideOut == kind,
                          .make = [kind](const Song& song, const Caret& at) {
                              return core::setSlideOut(song, at, kind);
                          }};
        };
        const auto in = [&](core::SlideIn kind, const QString& name) {
            return Choice{.name = name,
                          .on = note.slideIn == kind,
                          .make = [kind](const Song& song, const Caret& at) {
                              return core::setSlideIn(song, at, kind);
                          }};
        };
        if (note.slideIn != core::SlideIn::None) {
            groups.push_back({.name = tr("Into the note"),
                              .choices = {in(core::SlideIn::FromBelow, tr("From below")),
                                          in(core::SlideIn::FromAbove, tr("From above"))}});
        }
        if (note.slideOut == core::SlideOut::Shift || note.slideOut == core::SlideOut::Legato) {
            groups.push_back({.name = tr("To the next note"),
                              .choices = {out(core::SlideOut::Shift, tr("Picked")),
                                          out(core::SlideOut::Legato, tr("Not picked"))}});
        } else if (note.slideOut != core::SlideOut::None) {
            groups.push_back({.name = tr("Out of the note"),
                              .choices = {out(core::SlideOut::Downwards, tr("Downwards")),
                                          out(core::SlideOut::Upwards, tr("Upwards"))}});
        }
        break;
    }
    case SymbolKind::Ornament: {
        if (note.trill != core::Trill{}) {
            Group& group = groups.emplace_back();
            group.name = tr("How far the other note is, in steps");
            for (const int semitones : {1, 2, 3, 4}) {
                core::Trill trill = note.trill;
                trill.semitones = static_cast<std::int8_t>(semitones);
                group.choices.push_back({.name = steps(semitones * (kStep / 2)),
                                         .on = note.trill.semitones == semitones,
                                         .make = [trill](const Song& song, const Caret& at) {
                                             return core::setTrill(song, at, trill);
                                         }});
            }
        }
        if (note.ornament != core::Ornament::None) {
            Group& group = groups.emplace_back();
            for (const core::Ornament kind : {core::Ornament::Mordent, core::Ornament::UpperMordent,
                                              core::Ornament::Turn, core::Ornament::InvertedTurn}) {
                group.choices.push_back({.name = ornamentName(kind),
                                         .on = note.ornament == kind,
                                         .make = [kind](const Song& song, const Caret& at) {
                                             return core::setOrnament(song, at, kind);
                                         }});
            }
        }
        break;
    }
    case SymbolKind::Harmonic: {
        // A natural one needs a fret with a node: it is chosen by its key.
        Group& group = groups.emplace_back();
        for (const core::HarmonicKind kind :
             {core::HarmonicKind::Artificial, core::HarmonicKind::Pinch, core::HarmonicKind::Tapped,
              core::HarmonicKind::Semi}) {
            group.choices.push_back({.name = harmonicName(kind),
                                     .on = note.harmonic.kind == kind,
                                     .make = [kind](const Song& song, const Caret& at) {
                                         return core::setHarmonic(song, at, kind);
                                     }});
        }
        break;
    }
    case SymbolKind::Articulation: {
        Group& group = groups.emplace_back();
        group.many = true;
        const auto toggles = [](core::NoteEffect effect) -> Make {
            return [effect](const Song& song, const Caret& at) {
                return core::toggleEffect(song, at, effect);
            };
        };
        const bool marcato = note.accent == core::Accent::Marcato;
        group.choices = {
            {.name = tr("Accent"),
             .on = note.accent == core::Accent::Accent,
             .make =
                 [on = note.accent == core::Accent::Accent](const Song& song, const Caret& at) {
                     return core::setAccent(song, at,
                                            on ? core::Accent::None : core::Accent::Accent);
                 }},
            {.name = tr("Marcato"),
             .on = marcato,
             .make =
                 [marcato](const Song& song, const Caret& at) {
                     return core::setAccent(song, at,
                                            marcato ? core::Accent::None : core::Accent::Marcato);
                 }},
            {.name = tr("Staccato"),
             .on = note.staccato,
             .make = toggles(core::NoteEffect::Staccato)},
            {.name = tr("Tenuto"), .on = note.tenuto, .make = toggles(core::NoteEffect::Tenuto)},
        };
        if (beat.breath != core::Breath::None) {
            groups.push_back(
                {.name = tr("After the note"),
                 .choices = {{.name = tr("Breath mark"),
                              .on = beat.breath == core::Breath::Comma,
                              .make = ofBeat(&BeatEffects::breath, core::Breath::Comma)},
                             {.name = tr("Caesura"),
                              .on = beat.breath == core::Breath::Caesura,
                              .make = ofBeat(&BeatEffects::breath, core::Breath::Caesura)}}});
        }
        break;
    }
    case SymbolKind::Stroke: {
        const auto both = [&](const QString& name, auto field, auto down, auto up) {
            groups.push_back(
                {.name = name,
                 .choices = {
                     {.name = tr("Down"), .on = beat.*field == down, .make = ofBeat(field, down)},
                     {.name = tr("Up"), .on = beat.*field == up, .make = ofBeat(field, up)}}});
        };
        if (beat.pickStroke != core::PickStroke::None) {
            both(tr("Pick stroke"), &BeatEffects::pickStroke, core::PickStroke::Down,
                 core::PickStroke::Up);
        }
        if (beat.strum != core::Strum::None) {
            both(beat.strumStyle == core::StrumStyle::Brush ? tr("Strum") : strokeName(beat),
                 &BeatEffects::strum, core::Strum::Down, core::Strum::Up);
            Group& group = groups.emplace_back();
            group.name = tr("How");
            for (const auto& [kind, name] :
                 {std::pair{core::StrumStyle::Brush, tr("At once")},
                  std::pair{core::StrumStyle::Arpeggio, tr("String by string")},
                  std::pair{core::StrumStyle::Rasgueado, tr("Rasgueado")}}) {
                group.choices.push_back({.name = name,
                                         .on = beat.strumStyle == kind,
                                         .make = ofBeat(&BeatEffects::strumStyle, kind)});
            }
        }
        if (beat.pickScrape != core::PickScrape::None) {
            both(tr("Pick scrape"), &BeatEffects::pickScrape, core::PickScrape::Down,
                 core::PickScrape::Up);
        }
        if (beat.fade != core::Fade::None) {
            Group& group = groups.emplace_back();
            group.name = tr("Volume in the note");
            for (const auto& [kind, name] : {std::pair{core::Fade::In, tr("Fade in")},
                                             std::pair{core::Fade::Out, tr("Fade out")},
                                             std::pair{core::Fade::Swell, tr("Swell")}}) {
                group.choices.push_back({.name = name,
                                         .on = beat.fade == kind,
                                         .make = ofBeat(&BeatEffects::fade, kind)});
            }
        }
        if (beat.pizzicato != core::Pizzicato::None) {
            Group& group = groups.emplace_back();
            for (const auto& [kind, name] : {std::pair{core::Pizzicato::Pizzicato, tr("Pizzicato")},
                                             std::pair{core::Pizzicato::Arco, tr("Arco")}}) {
                group.choices.push_back({.name = name,
                                         .on = beat.pizzicato == kind,
                                         .make = ofBeat(&BeatEffects::pizzicato, kind)});
            }
        }
        if (beat.tremoloPicking) {
            Group& group = groups.emplace_back();
            group.name = tr("Tremolo picking");
            for (const core::NoteValue value : {core::NoteValue::Eighth, core::NoteValue::Sixteenth,
                                                core::NoteValue::ThirtySecond}) {
                group.choices.push_back(
                    {.name = QStringLiteral("1/%1").arg(denominatorOf(value)),
                     .on = beat.tremoloPicking == value,
                     .make = ofBeat(&BeatEffects::tremoloPicking, std::optional(value))});
            }
        }
        if (beat.bassTechnique != core::BassTechnique::None) {
            Group& group = groups.emplace_back();
            for (const auto& [kind, name] :
                 {std::pair{core::BassTechnique::Tap, tr("Tapping")},
                  std::pair{core::BassTechnique::LeftTap, tr("Left-hand tapping")},
                  std::pair{core::BassTechnique::Slap, tr("Slap")},
                  std::pair{core::BassTechnique::Pop, tr("Pop")}}) {
                group.choices.push_back({.name = name,
                                         .on = beat.bassTechnique == kind,
                                         .make = ofBeat(&BeatEffects::bassTechnique, kind)});
            }
        }
        if (beat.wah != core::Wah::None) {
            groups.push_back({.name = tr("Wah pedal"),
                              .choices = {{.name = tr("Open"),
                                           .on = beat.wah == core::Wah::Open,
                                           .make = ofBeat(&BeatEffects::wah, core::Wah::Open)},
                                          {.name = tr("Closed"),
                                           .on = beat.wah == core::Wah::Closed,
                                           .make = ofBeat(&BeatEffects::wah, core::Wah::Closed)}}});
        }
        break;
    }
    case SymbolKind::Legato:
    case SymbolKind::Tie:
    case SymbolKind::PalmMute:
    case SymbolKind::LetRing:
        break; // there or not
    }
    return groups;
}

QVariantList NoteSymbols::forms() const {
    QVariantList list;
    for (const Group& group : groups()) {
        QVariantList choices;
        for (const Choice& choice : group.choices) {
            choices.append(QVariantMap{{QStringLiteral("name"), choice.name},
                                       {QStringLiteral("on"), choice.on}});
        }
        list.append(QVariantMap{{QStringLiteral("name"), group.name},
                                {QStringLiteral("many"), group.many},
                                {QStringLiteral("choices"), choices}});
    }
    return list;
}

void NoteSymbols::choose(int group, int choice) {
    const std::vector<Group> now = groups();
    if (group < 0 || group >= static_cast<int>(now.size())) {
        return;
    }
    const Group& chosen = now[static_cast<std::size_t>(group)];
    if (choice >= 0 && choice < static_cast<int>(chosen.choices.size())) {
        enter(chosen.choices[static_cast<std::size_t>(choice)].make);
    }
}

void NoteSymbols::remove() {
    if (const std::optional<SymbolKind> now = kind()) {
        enter([kind = *now](const Song& song, const Caret& at) {
            return notation::removeSymbol(song, at, kind);
        });
    }
}

void NoteSymbols::enter(const Make& make) {
    if (song() == nullptr) {
        return;
    }
    document_->endTyping();
    try {
        document_->enter(make(*song(), caret()));
    } catch (const std::exception& error) {
        document_->refuse(failureText(error));
    }
}

} // namespace ghostnote::app
