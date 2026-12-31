// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol_catalogue.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "symbol_table.hpp"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace ghostnote::app {

namespace {

using core::BeatEffects;
using core::Caret;
using core::Entry;
using core::NoteEffects;
using core::Song;

static_assert(kSymbols.size() == kSymbolCount);
static_assert(kSets.size() == kSymbolPlayerCount);
static_assert(std::ranges::is_sorted(kSymbols, {}, &SymbolEntry::symbol));

constexpr std::string_view kOn = "on";
constexpr std::string_view kCustom = "custom";
constexpr int kSemitoneCents = 100; // how far a trill goes is asked in cents

// The forms whose value is one of an enumeration, by name.
template <typename Value>
using Named = std::pair<std::string_view, Value>;

constexpr std::array kBendValues{
    Named<core::BendForm>{"bend", core::BendForm::Bend},
    Named<core::BendForm>{"release", core::BendForm::BendRelease},
    Named<core::BendForm>{"prebend", core::BendForm::PreBend},
    Named<core::BendForm>{"prebend-release", core::BendForm::PreBendRelease},
    Named<core::BendForm>{kCustom, core::BendForm::Custom}};
constexpr std::array kWhammyValues{
    Named<core::BendForm>{"dive", core::BendForm::Bend},
    Named<core::BendForm>{"dip", core::BendForm::BendRelease},
    Named<core::BendForm>{"predive", core::BendForm::PreBend},
    Named<core::BendForm>{"predive-return", core::BendForm::PreBendRelease},
    Named<core::BendForm>{kCustom, core::BendForm::Custom}};
constexpr std::array kSlideValues{Named<core::SlideOut>{"shift", core::SlideOut::Shift},
                                  Named<core::SlideOut>{"legato", core::SlideOut::Legato}};
constexpr std::array kSlideInValues{Named<core::SlideIn>{"below", core::SlideIn::FromBelow},
                                    Named<core::SlideIn>{"above", core::SlideIn::FromAbove}};
constexpr std::array kSlideOutValues{Named<core::SlideOut>{"down", core::SlideOut::Downwards},
                                     Named<core::SlideOut>{"up", core::SlideOut::Upwards}};
constexpr std::array kVibratoValues{Named<core::Vibrato>{"slight", core::Vibrato::Slight},
                                    Named<core::Vibrato>{"wide", core::Vibrato::Wide}};
// Of the whammy bar, no curve.
constexpr std::array kBarVibratoValues{
    Named<core::Vibrato>{"vibrato-slight", core::Vibrato::Slight},
    Named<core::Vibrato>{"vibrato", core::Vibrato::Wide}};
constexpr std::array kHarmonicValues{
    Named<core::HarmonicKind>{"natural", core::HarmonicKind::Natural},
    Named<core::HarmonicKind>{"artificial", core::HarmonicKind::Artificial},
    Named<core::HarmonicKind>{"pinch", core::HarmonicKind::Pinch},
    Named<core::HarmonicKind>{"tapped", core::HarmonicKind::Tapped},
    Named<core::HarmonicKind>{"semi", core::HarmonicKind::Semi}};
// How much of the palm is on; any other percent is of one that opens or closes.
constexpr std::array kPalmValues{Named<core::PalmMute>{kOn, core::PalmMute(true)},
                                 Named<core::PalmMute>{"75", core::PalmMute::of(75)},
                                 Named<core::PalmMute>{"50", core::PalmMute::of(50)},
                                 Named<core::PalmMute>{"25", core::PalmMute::of(25)}};
constexpr std::array kWahValues{Named<core::Wah>{"open", core::Wah::Open},
                                Named<core::Wah>{"closed", core::Wah::Closed}};
constexpr std::array kFermataValues{Named<core::Fermata>{"short", core::Fermata::Short},
                                    Named<core::Fermata>{"normal", core::Fermata::Normal},
                                    Named<core::Fermata>{"long", core::Fermata::Long}};
constexpr std::array kPickValues{Named<core::PickStroke>{"down", core::PickStroke::Down},
                                 Named<core::PickStroke>{"up", core::PickStroke::Up}};
// A strum down goes from the low notes to the high ones, a chord rolled up.
constexpr std::array kStrumValues{Named<core::Strum>{"down", core::Strum::Down},
                                  Named<core::Strum>{"up", core::Strum::Up}};
constexpr std::array kArpeggioValues{Named<core::Strum>{"up", core::Strum::Down},
                                     Named<core::Strum>{"down", core::Strum::Up}};
constexpr std::array kFadeValues{Named<core::Fade>{"in", core::Fade::In},
                                 Named<core::Fade>{"out", core::Fade::Out},
                                 Named<core::Fade>{"swell", core::Fade::Swell}};
constexpr std::array kStressValues{Named<core::Stress>{"sf", core::Stress::Sforzando},
                                   Named<core::Stress>{"sfz", core::Stress::Sforzato},
                                   Named<core::Stress>{"fp", core::Stress::Fortepiano}};
constexpr std::array kScrapeValues{Named<core::PickScrape>{"down", core::PickScrape::Down},
                                   Named<core::PickScrape>{"up", core::PickScrape::Up}};
constexpr std::array kTapValues{Named<core::BassTechnique>{kOn, core::BassTechnique::Tap},
                                Named<core::BassTechnique>{"left", core::BassTechnique::LeftTap}};
constexpr std::array kStickingValues{Named<core::Sticking>{"right", core::Sticking::Right},
                                     Named<core::Sticking>{"left", core::Sticking::Left}};
constexpr std::array kPizzicatoValues{
    Named<core::Pizzicato>{"pizzicato", core::Pizzicato::Pizzicato},
    Named<core::Pizzicato>{"arco", core::Pizzicato::Arco}};
constexpr std::string_view kBuzz = "buzz"; // a roll whose strokes are not counted
constexpr std::array kTremoloValues{Named<core::NoteValue>{"8", core::NoteValue::Eighth},
                                    Named<core::NoteValue>{"16", core::NoteValue::Sixteenth},
                                    Named<core::NoteValue>{"32", core::NoteValue::ThirtySecond}};
constexpr std::array kPedalValues{Named<core::Pedal>{"down", core::Pedal::Down},
                                  Named<core::Pedal>{"change", core::Pedal::Change}};
constexpr std::array kJumpValues{
    Named<std::pair<core::JumpTo, core::JumpThen>>{"dc",
                                                   {core::JumpTo::Start, core::JumpThen::End}},
    Named<std::pair<core::JumpTo, core::JumpThen>>{"dc-fine",
                                                   {core::JumpTo::Start, core::JumpThen::Fine}},
    Named<std::pair<core::JumpTo, core::JumpThen>>{"dc-coda",
                                                   {core::JumpTo::Start, core::JumpThen::Coda}},
    Named<std::pair<core::JumpTo, core::JumpThen>>{"ds",
                                                   {core::JumpTo::Segno, core::JumpThen::End}},
    Named<std::pair<core::JumpTo, core::JumpThen>>{"ds-fine",
                                                   {core::JumpTo::Segno, core::JumpThen::Fine}},
    Named<std::pair<core::JumpTo, core::JumpThen>>{"ds-coda",
                                                   {core::JumpTo::Segno, core::JumpThen::Coda}}};
constexpr std::string_view kToCoda = "to-coda";
constexpr std::string_view kFine = "fine";

constexpr int kClosedHat = 42;
constexpr int kOpenHat = 46;
constexpr int kHalfOpenHat = 92;
constexpr int kSnareDrum = 38;
constexpr int kSideStick = 37;
constexpr int kRimshot = 91;
constexpr int kRide = 51;
constexpr int kRideBell = 53;

template <typename Value, std::size_t Count>
std::string_view nameOf(const std::array<Named<Value>, Count>& names, const Value& value) {
    const auto found = std::ranges::find(names, value, &Named<Value>::second);
    return found == names.end() ? std::string_view{} : found->first;
}

// The value `form` names; `none` for "", what takes the symbol off.
template <typename Value, std::size_t Count>
Value valueOf(const std::array<Named<Value>, Count>& names, std::string_view form, Value none) {
    const auto found = std::ranges::find(names, form, &Named<Value>::first);
    return found == names.end() ? none : found->second;
}

// The finger whose written name is `form` as `write` writes it.
template <typename Write>
core::Finger fingerOf(std::string_view form, Write write) {
    for (const core::Finger finger : core::enumValues<core::Finger>()) {
        if (!form.empty() && write(finger) == form) {
            return finger;
        }
    }
    return core::Finger::None;
}

// The stroke of the drum `piece` that `form` names; the plain one for "".
int strokeOf(Symbol symbol, std::string_view form, int piece) {
    if (symbol == Symbol::HiHat) {
        return form == "open" ? kOpenHat : form == "half" ? kHalfOpenHat : kClosedHat;
    }
    if (symbol == Symbol::Snare) {
        return form == "side" ? kSideStick : form == "rim" ? kRimshot : kSnareDrum;
    }
    if (form == "bell") {
        return kRideBell;
    }
    if (form == "choke") {
        for (int digit = 1; digit <= 4; ++digit) {
            if (const int id = core::drumChoice(piece, digit); core::drumChoke(id)) {
                return id;
            }
        }
    }
    return piece;
}

QString said(const char* text) {
    return symbolText(text);
}

QString chordNeeded() {
    return said(
        QT_TRANSLATE_NOOP("EffectsPalette", "It needs a chord: two notes or more at once."));
}

Entry nothing(const Caret& caret) {
    return Entry{.command = nullptr, .caret = caret};
}

using Edit = std::function<Entry(const Song&)>;

// `edits` one after another as one undo step called as the last of them is,
// the caret staying at `caret`. The first refused stops them all.
Entry inTurn(const Song& song, const Caret& caret, std::span<const Edit> edits) {
    if (edits.size() == 1) {
        return edits.front()(song);
    }
    Song scratch = song; // shares its measures with `song`
    std::vector<std::unique_ptr<core::Command>> commands;
    std::string name;
    for (const Edit& edit : edits) {
        Entry entry = edit(scratch);
        if (entry.refused) {
            return Entry{.command = nullptr, .caret = caret, .refused = entry.refused};
        }
        if (entry.command) {
            name = entry.command->name();
            entry.command->apply(scratch);
            commands.push_back(std::move(entry.command));
        }
    }
    if (commands.empty()) {
        return nothing(caret);
    }
    // Applied to the scratch song only to see what comes next: undone, so that
    // each command does its work again on the song itself.
    for (auto it = commands.rbegin(); it != commands.rend(); ++it) {
        (*it)->revert(scratch);
    }
    return Entry{.command =
                     std::make_unique<core::CommandGroup>(std::move(name), std::move(commands)),
                 .caret = caret};
}

} // namespace

std::optional<std::size_t> SymbolEntry::formNamed(std::string_view form) const noexcept {
    const auto found =
        std::ranges::find_if(forms, [form](const SymbolForm& at) { return form == at.id; });
    return found == forms.end() ? std::nullopt
                                : std::optional(static_cast<std::size_t>(found - forms.begin()));
}

const SymbolSet& symbolSet(SymbolPlayer player) noexcept {
    return kSets[static_cast<std::size_t>(player)];
}

SymbolEntry symbolEntry(Symbol symbol, SymbolPlayer player) noexcept {
    SymbolEntry entry = kSymbols[static_cast<std::size_t>(symbol)];
    const auto called = std::ranges::find_if(
        kCalled, [&](const Called& at) { return at.player == player && at.symbol == symbol; });
    if (called != kCalled.end()) {
        entry.name = called->name;
        const std::string_view usual = entry.forms[entry.usual].id;
        entry.forms = called->forms;
        entry.usual = entry.formNamed(usual).value_or(0);
    }
    return entry;
}

std::optional<Symbol> symbolNamed(std::string_view id) noexcept {
    const auto found =
        std::ranges::find_if(kSymbols, [id](const SymbolEntry& at) { return id == at.id; });
    return found == kSymbols.end() ? std::nullopt : std::optional(found->symbol);
}

bool hasSymbol(SymbolPlayer player, Symbol symbol, bool rare) noexcept {
    const SymbolSet& set = symbolSet(player);
    return std::ranges::any_of(set.groups,
                               [symbol](const SymbolGroup& group) {
                                   return std::ranges::contains(group.symbols, symbol);
                               }) ||
           (rare && std::ranges::contains(set.rare, symbol));
}

SymbolPlayer symbolPlayer(const core::Track& track) {
    const core::Instrument& instrument = track.instrument();
    switch (instrument.kind) {
    case core::InstrumentKind::Percussion:
        return SymbolPlayer::Drums;
    case core::InstrumentKind::Keyboard:
        return SymbolPlayer::Keys;
    case core::InstrumentKind::Fretted:
        // General MIDI's basses are 32 to 39, from 0.
        return instrument.midiProgram / 8 == 4 ? SymbolPlayer::Bass : SymbolPlayer::Guitar;
    case core::InstrumentKind::Pitched:
        break;
    }
    // The families of General MIDI, eight programs each: pianos, chromatic
    // percussion, organs, guitars, basses, strings, ensembles, brass, reeds,
    // pipes, leads, pads...
    constexpr int kFirstVoice = 52; // Choir Aahs, Voice Oohs, Synth Voice
    constexpr int kLastVoice = 54;
    constexpr int kFirstPlucked = 45; // pizzicato, harp and timpani: not bowed
    constexpr int kLastPlucked = 47;
    const int program = instrument.midiProgram;
    if (program >= kFirstVoice && program <= kLastVoice) {
        return SymbolPlayer::Voice;
    }
    if (program == kFirstPlucked + 1 || program == kLastPlucked) {
        return SymbolPlayer::Keys;
    }
    switch (program / 8) {
    case 5:
    case 6:
        return SymbolPlayer::Bowed;
    case 7:
    case 8:
    case 9:
        return SymbolPlayer::Wind;
    default:
        return SymbolPlayer::Keys;
    }
}

bool isPalmRamp(Symbol symbol, std::string_view form) noexcept {
    return symbol == Symbol::PalmMute && (form == "opening" || form == "closing");
}

core::Entry rampedPalm(const core::Song& song, std::span<const core::Caret> places,
                       std::string_view form) {
    const bool opening = form == "opening";
    return core::rampPalmMute(song, places, core::PalmMute(opening), core::PalmMute(!opening));
}

QString symbolText(const char* source) {
    return QCoreApplication::translate("EffectsPalette", source);
}

std::vector<std::vector<Symbol>> symbolsOf(notation::SymbolKind kind) {
    using enum Symbol;
    using notation::SymbolKind;
    switch (kind) {
    case SymbolKind::Vibrato:
        return {{Vibrato}};
    case SymbolKind::Bend:
        return {{Bend}};
    case SymbolKind::Whammy:
        return {{Whammy}};
    case SymbolKind::Legato:
        return {{Legato}, {Slur}};
    case SymbolKind::Slide:
        return {{SlideIn}, {Slide, SlideOut}};
    case SymbolKind::Tie:
        return {{Tie}};
    case SymbolKind::Ornament:
        return {{Trill}, {Mordent, UpperMordent, Turn, InvertedTurn}};
    case SymbolKind::PalmMute:
        return {{PalmMute}};
    case SymbolKind::LetRing:
        return {{LetRing}};
    case SymbolKind::Harmonic:
        return {{Harmonic}};
    case SymbolKind::Articulation:
        return {{Accent, Marcato, Staccato, Staccatissimo, Tenuto}, {Breath, Caesura}};
    case SymbolKind::Stroke:
        return {{PickStroke}, {Strum, Arpeggio, Rasgueado},
                {PickScrape}, {Golpe},
                {Fade},       {Pizzicato},
                {Tremolo},    {Tap, Slap, Pop},
                {Wah}};
    }
    return {};
}

CaretSymbols::CaretSymbols(const Song& song, const Caret& caret, core::LayoutScope scope)
    : song_(song), caret_(core::clampCaret(song, caret)), scope_(scope) {
    const core::Track& track = song_.track(caret_.track);
    const core::Staff& staff = track.staff(caret_.staff);
    player_ = symbolPlayer(track);
    fretted_ = staff.isFretted();
    const auto& beats = staff.measure(caret_.measure).voices.at(caret_.voice).beats;
    if (caret_.beat >= beats.size()) {
        return;
    }
    beat_ = &beats[caret_.beat];
    note_ = core::noteAtCaret(song_, caret_);
    noteEffects_ = core::noteEffectsAt(song_, caret_);
    beatEffects_ = core::beatEffectsAt(song_, caret_);
    before_ = neighbour(false);
    after_ = neighbour(true);
}

CaretSymbols::Near CaretSymbols::neighbour(bool after) const {
    const core::Staff& staff = song_.track(caret_.track).staff(caret_.staff);
    const core::TieChains chains(song_, staff, caret_.voice);
    Near near{.caret = caret_};
    near.beat = after ? chains.beatAfter(caret_.measure, caret_.beat)
                      : chains.beatBefore(caret_.measure, caret_.beat);
    if (near.beat == nullptr) {
        return near;
    }
    const auto& beats = staff.measure(caret_.measure).voices.at(caret_.voice).beats;
    if (after && caret_.beat + 1 == beats.size()) {
        near.caret.beat = 0;
        ++near.caret.measure;
    } else if (!after && caret_.beat == 0) {
        --near.caret.measure;
        near.caret.beat =
            staff.measure(near.caret.measure).voices.at(caret_.voice).beats.size() - 1;
    } else {
        near.caret.beat = after ? caret_.beat + 1 : caret_.beat - 1;
    }
    near.note = core::noteAtCaret(song_, near.caret);
    return near;
}

const core::MeasureHeader& CaretSymbols::header() const {
    return song_.measureHeader(caret_.measure);
}

CaretSymbols::Mark CaretSymbols::mark(Symbol symbol) const {
    const auto on = [](bool has) {
        return Mark{.form = has ? kOn : std::string_view{}};
    };
    const auto curve = [](std::string_view form, int cents) {
        return Mark{.form = form, .amount = std::abs(cents)};
    };
    const auto ornament = [&](core::Ornament kind) {
        return on(noteEffects_.ornament == kind);
    };
    const auto technique = [&](core::BassTechnique kind) {
        return on(beatEffects_.bassTechnique == kind);
    };
    const int stroke =
        note_ != nullptr && player_ == SymbolPlayer::Drums ? core::drumId(*note_) : -1;
    switch (symbol) {
    case Symbol::Tie:
        return on(noteEffects_.tiedFromPrevious);
    case Symbol::Legato:
        return on(noteEffects_.legatoFromPrevious);
    case Symbol::Slide:
        return {.form = nameOf(kSlideValues, noteEffects_.slideOut)};
    case Symbol::SlideIn:
        return {.form = nameOf(kSlideInValues, noteEffects_.slideIn)};
    case Symbol::SlideOut:
        return {.form = nameOf(kSlideOutValues, noteEffects_.slideOut)};
    case Symbol::Slur:
        return on(beatEffects_.slur);
    case Symbol::Bend:
        return curve(nameOf(kBendValues, core::bendForm(noteEffects_.bend)),
                     noteEffects_.bend.maxCents());
    case Symbol::Vibrato:
        return {.form = nameOf(kVibratoValues, noteEffects_.vibrato)};
    case Symbol::Whammy: {
        if (beatEffects_.whammyBar.isEmpty()) {
            return {.form = nameOf(kBarVibratoValues, beatEffects_.barVibrato)};
        }
        // A bar pulled up is no dive: a curve of one's own.
        const int cents = core::whammyCents(beatEffects_.whammyBar);
        const core::BendForm form = core::whammyForm(beatEffects_.whammyBar);
        return curve(cents > 0 ? kCustom : nameOf(kWhammyValues, form), cents);
    }
    case Symbol::PalmMute:
        if (const std::string_view form = nameOf(kPalmValues, noteEffects_.palmMute);
            !form.empty() || !noteEffects_.palmMute) {
            return {.form = form};
        }
        return {.form = "opening"};
    case Symbol::DeadNote:
        return on(noteEffects_.deadNote);
    case Symbol::LetRing:
        return on(noteEffects_.letRing);
    case Symbol::Ghost:
        return on(noteEffects_.ghost);
    case Symbol::Harmonic:
        return {.form = nameOf(kHarmonicValues, noteEffects_.harmonic.kind)};
    case Symbol::Wah:
        return {.form = nameOf(kWahValues, beatEffects_.wah)};
    case Symbol::Accent:
        return on(noteEffects_.accent == core::Accent::Accent);
    case Symbol::Marcato:
        return on(noteEffects_.accent == core::Accent::Marcato);
    case Symbol::Staccato:
        return on(noteEffects_.staccato);
    case Symbol::Staccatissimo:
        return on(noteEffects_.staccatissimo);
    case Symbol::Tenuto:
        return on(noteEffects_.tenuto);
    case Symbol::Fermata:
        return {.form = nameOf(kFermataValues, beatEffects_.fermata)};
    case Symbol::Breath:
        return on(beatEffects_.breath == core::Breath::Comma);
    case Symbol::Caesura:
        return on(beatEffects_.breath == core::Breath::Caesura);
    case Symbol::Dynamic:
        return {.form = beat_ == nullptr ? std::string_view{}
                                         : core::nameOf(core::dynamicAt(song_, caret_))};
    case Symbol::Crescendo:
        return on(beatEffects_.hairpin == core::Hairpin::Crescendo);
    case Symbol::Diminuendo:
        return on(beatEffects_.hairpin == core::Hairpin::Diminuendo);
    case Symbol::PickStroke:
        return {.form = nameOf(kPickValues, beatEffects_.pickStroke)};
    case Symbol::Strum:
        return {.form = strummed(core::StrumStyle::Brush) ? nameOf(kStrumValues, beatEffects_.strum)
                                                          : std::string_view{}};
    case Symbol::Arpeggio:
        return {.form = strummed(core::StrumStyle::Arpeggio)
                            ? nameOf(kArpeggioValues, beatEffects_.strum)
                            : std::string_view{}};
    case Symbol::Rasgueado:
        return {.form = strummed(core::StrumStyle::Rasgueado)
                            ? nameOf(kStrumValues, beatEffects_.strum)
                            : std::string_view{}};
    case Symbol::PickScrape:
        return {.form = nameOf(kScrapeValues, beatEffects_.pickScrape)};
    case Symbol::Golpe:
        return on(beatEffects_.golpe);
    case Symbol::Fade:
        return {.form = nameOf(kFadeValues, beatEffects_.fade)};
    case Symbol::Stress:
        return {.form = nameOf(kStressValues, beatEffects_.stress)};
    case Symbol::Pizzicato:
        return {.form = nameOf(kPizzicatoValues, beatEffects_.pizzicato)};
    case Symbol::Sticking:
        return {.form = nameOf(kStickingValues, noteEffects_.sticking)};
    case Symbol::Tremolo:
        if (beatEffects_.buzzRoll) {
            return {.form = kBuzz};
        }
        return {.form = beatEffects_.tremoloPicking
                            ? nameOf(kTremoloValues, *beatEffects_.tremoloPicking)
                            : std::string_view{}};
    case Symbol::Tap:
        return {.form = nameOf(kTapValues, beatEffects_.bassTechnique)};
    case Symbol::Slap:
        return technique(core::BassTechnique::Slap);
    case Symbol::Pop:
        return technique(core::BassTechnique::Pop);
    case Symbol::Grace: {
        if (beat_ == nullptr || beat_->graces.empty()) {
            return {};
        }
        if (player_ == SymbolPlayer::Drums) {
            return {.form = beat_->graces.size() > 1 ? "drag" : "before"};
        }
        return {.form = beat_->graces.back().onBeat ? kOn : "before"};
    }
    case Symbol::Trill:
        // One downwards goes no way up.
        return {.form = noteEffects_.trill.isTrill() ? kOn : std::string_view{},
                .amount = std::max(0, noteEffects_.trill.semitones * kSemitoneCents)};
    case Symbol::Mordent:
        return ornament(core::Ornament::Mordent);
    case Symbol::UpperMordent:
        return ornament(core::Ornament::UpperMordent);
    case Symbol::Turn:
        return ornament(core::Ornament::Turn);
    case Symbol::InvertedTurn:
        return ornament(core::Ornament::InvertedTurn);
    case Symbol::Ottava:
        return {.form = beatEffects_.ottava == core::Ottava::None
                            ? std::string_view{}
                            : core::nameOf(beatEffects_.ottava)};
    case Symbol::Pedal:
        return {.form = nameOf(kPedalValues, beatEffects_.pedal)};
    case Symbol::Fingering:
        return {.form = core::fingeringText(noteEffects_.fingering, fretted_)};
    case Symbol::Pluck:
        return {.form = core::pluckText(noteEffects_.pluck)};
    case Symbol::RepeatStart:
        return on(header().repeatStart);
    case Symbol::RepeatEnd:
        return on(header().repeatEnd());
    case Symbol::DoubleBarline:
        return on(header().doubleBar);
    case Symbol::Ending: {
        constexpr std::array<std::string_view, core::MeasureHeader::kMaxEnding> kTimes{
            "1", "2", "3", "4", "5", "6", "7", "8"};
        for (int time = 1; time <= core::MeasureHeader::kMaxEnding; ++time) {
            if ((header().alternateEndings & core::endingBit(time)) != 0) {
                return {.form = kTimes[static_cast<std::size_t>(time - 1)]};
            }
        }
        return {};
    }
    case Symbol::Simile: {
        const std::size_t measures = core::measureRepeatAt(song_, caret_);
        return {.form = measures == 0 ? "" : measures == 1 ? "1" : "2"};
    }
    case Symbol::Sign: {
        const core::NavigationMarks marks = core::navigationOf(header());
        return {.form = marks.has(core::NavigationSign::Segno)  ? "segno"
                        : marks.has(core::NavigationSign::Coda) ? "coda"
                                                                : ""};
    }
    case Symbol::Jump: {
        const core::NavigationMarks marks = core::navigationOf(header());
        if (marks.jump != core::JumpTo::None) {
            return {.form = nameOf(kJumpValues, std::pair{marks.jump, marks.jumpThen})};
        }
        return {.form = marks.has(core::NavigationSign::ToCoda) ? kToCoda
                        : marks.has(core::NavigationSign::Fine) ? kFine
                                                                : std::string_view{}};
    }
    case Symbol::SystemBreak:
    case Symbol::PageBreak:
    case Symbol::KeepWith: {
        const core::Break kind = symbol == Symbol::SystemBreak ? core::Break::System
                                 : symbol == Symbol::PageBreak ? core::Break::Page
                                                               : core::Break::Keep;
        return on(caret_.measure > 0 &&
                  song_.measureLayout(scope_, caret_.measure).breakBefore == kind);
    }
    case Symbol::HiHat:
        return {.form = stroke == kClosedHat     ? "closed"
                        : stroke == kHalfOpenHat ? "half"
                        : stroke == kOpenHat     ? "open"
                                                 : ""};
    case Symbol::Snare:
        return {.form = stroke == kSideStick ? "side" : stroke == kRimshot ? "rim" : ""};
    case Symbol::Cymbal:
        return {.form = stroke == kRideBell                      ? "bell"
                        : stroke >= 0 && core::drumChoke(stroke) ? "choke"
                                                                 : ""};
    case Symbol::Text:
    case Symbol::Lyrics:
    case Symbol::Chord:
    case Symbol::Measure:
    case Symbol::Section:
    case Symbol::MeasureBefore:
    case Symbol::MeasureAfter:
    case Symbol::RemoveMeasure:
        break;
    }
    return {};
}

QString CaretSymbols::refusal(Symbol symbol, std::string_view form) const {
    const SymbolEntry& entry = kSymbols[static_cast<std::size_t>(symbol)];
    const char* const first =
        QT_TRANSLATE_NOOP("EffectsPalette", "It is the first measure: there is nothing before it.");
    // What the measure or the song refuses.
    switch (symbol) {
    case Symbol::Simile:
        if (caret_.measure == 0) {
            return said(first);
        }
        if (form == "2" && caret_.measure < 2) {
            return said(QT_TRANSLATE_NOOP("EffectsPalette", "It needs two measures before it."));
        }
        return form == "2" && caret_.measure + 2 > song_.measureCount()
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette",
                                            "It takes two measures and this is the last."))
                   : QString();
    case Symbol::SystemBreak:
    case Symbol::PageBreak:
    case Symbol::KeepWith:
        return caret_.measure == 0 ? said(first) : QString();
    case Symbol::RemoveMeasure:
        return song_.measureCount() < 2
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "It is the only measure."))
                   : QString();
    default:
        break;
    }
    if (entry.scope == SymbolScope::Measure || entry.scope == SymbolScope::Action) {
        return {};
    }
    // What a rest may have, as core keeps it: the rest is for notes.
    constexpr std::array kOnRests{Symbol::Fermata, Symbol::Crescendo, Symbol::Diminuendo,
                                  Symbol::Slur,    Symbol::Ottava,    Symbol::Pedal,
                                  Symbol::Wah};
    const bool rest = beat_ != nullptr && beat_->notes.empty();
    if (beat_ == nullptr || (rest && !std::ranges::contains(kOnRests, symbol)) ||
        (entry.scope == SymbolScope::Note && symbol != Symbol::Dynamic && note_ == nullptr)) {
        return said(QT_TRANSLATE_NOOP("EffectsPalette", "There is no note here."));
    }
    const int fret = fretted_ && note_ != nullptr ? note_->position->fret : -1;
    const char* const open =
        QT_TRANSLATE_NOOP("EffectsPalette", "An open string has no lower frets.");
    switch (symbol) {
    case Symbol::Tie: {
        if (noteEffects_.tiedFromPrevious) {
            return {};
        }
        return core::toggleEffect(song_, caret_, core::NoteEffect::Tie).refused
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "It needs a note right before it."))
                   : QString();
    }
    case Symbol::Legato:
        return before_.note == nullptr || before_.note->position == note_->position
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette",
                                            "It needs another note right before it on the string."))
                   : QString();
    case Symbol::Slide:
        if (after_.note != nullptr &&
            after_.note->pitch.midiNumber() != note_->pitch.midiNumber()) {
            return {};
        }
        return fretted_
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette",
                                            "It needs another note right after it on the string."))
                   : said(QT_TRANSLATE_NOOP("EffectsPalette",
                                            "It needs another note right after it."));
    case Symbol::SlideIn:
        return fret == 0 && form == "below" ? said(open) : QString();
    case Symbol::SlideOut:
        return fret == 0 && form == "down" ? said(open) : QString();
    case Symbol::Slur:
        return after_.beat == nullptr
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "It needs another note after it."))
                   : QString();
    case Symbol::Harmonic:
        if (form != "natural" || core::naturalHarmonicSemitones(fret)) {
            return {};
        }
        return fret == 0 ? said(QT_TRANSLATE_NOOP("EffectsPalette",
                                                  "An open string is not touched at any fret."))
                         : said(QT_TRANSLATE_NOOP("EffectsPalette",
                                                  "There is no natural harmonic at fret %1."))
                               .arg(fret);
    case Symbol::Strum:
    case Symbol::Arpeggio:
    case Symbol::Rasgueado:
        return beat_->notes.size() < 2 ? chordNeeded() : QString();
    case Symbol::Tremolo: {
        if (form == kBuzz) {
            return {};
        }
        const core::NoteValue speed = valueOf(kTremoloValues, form, core::NoteValue::Eighth);
        return core::Duration(speed).length() >= beat_->duration.length()
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette",
                                            "The note is too short for two strokes."))
                   : QString();
    }
    case Symbol::Tap:
        return fret == 0 && std::ranges::all_of(beat_->notes,
                                                [](const core::Note& note) {
                                                    return note.position &&
                                                           note.position->fret == 0;
                                                })
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "An open string has no fret to tap."))
                   : QString();
    case Symbol::Fingering:
        return fret == 0
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "No finger holds an open string."))
                   : QString();
    case Symbol::Pizzicato:
        // Only they write and play it (ADR-0478).
        return core::isBowed(song_.track(caret_.track).instrument())
                   ? QString()
                   : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on a bowed string."));
    case Symbol::LetRing:
    case Symbol::HiHat:
    case Symbol::Snare:
    case Symbol::Cymbal:
    case Symbol::Sticking:
        break;
    default:
        return {};
    }
    if (player_ != SymbolPlayer::Drums) {
        return {};
    }
    using core::DrumGroup;
    const core::DrumSound hit = core::drumSound(core::drumId(*note_));
    constexpr std::array kCymbals{DrumGroup::Ride, DrumGroup::Crashes, DrumGroup::Splash,
                                  DrumGroup::China};
    switch (symbol) {
    case Symbol::LetRing:
        return std::ranges::contains(kCymbals, hit.group) || hit.group == DrumGroup::Hats
                   ? QString()
                   : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on a cymbal."));
    case Symbol::Sticking:
        return hit.group == DrumGroup::Kick
                   ? said(QT_TRANSLATE_NOOP("EffectsPalette", "The foot plays the bass drum."))
                   : QString();
    case Symbol::HiHat:
        return hit.piece == kClosedHat
                   ? QString()
                   : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on the hi-hat."));
    case Symbol::Snare:
        return hit.piece == kSnareDrum
                   ? QString()
                   : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on the snare."));
    default:
        if (form == "bell") {
            return hit.piece == kRide
                       ? QString()
                       : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on the ride."));
        }
        return core::drumChoke(strokeOf(symbol, form, hit.piece))
                   ? QString()
                   : said(QT_TRANSLATE_NOOP("EffectsPalette", "Only on a crash or the ride."));
    }
}

// What cannot stay beside `symbol`: its notes cannot be joined in two ways, nor
// have two ornaments, nor a barline two ends.
std::vector<CaretSymbols::Clash> CaretSymbols::clashes(Symbol symbol) const {
    std::vector<Clash> found;
    const auto here = [&](Symbol other) {
        if (const Mark at = mark(other)) {
            found.push_back({.symbol = other, .caret = caret_, .form = at.form});
        }
    };
    const auto leaving = [&](bool slides) { // the note before
        if (before_.note == nullptr || !slides) {
            return;
        }
        const core::SlideOut out = before_.note->effects.slideOut;
        if (const auto to = nameOf(kSlideValues, out); !to.empty()) {
            found.push_back({.symbol = Symbol::Slide, .caret = before_.caret, .form = to});
        } else if (const auto off = nameOf(kSlideOutValues, out); !off.empty()) {
            found.push_back({.symbol = Symbol::SlideOut, .caret = before_.caret, .form = off});
        }
    };
    const auto arriving = [&](bool slidesIn) { // the note after
        if (after_.note == nullptr) {
            return;
        }
        const NoteEffects& next = after_.note->effects;
        if (next.legatoFromPrevious) {
            found.push_back({.symbol = Symbol::Legato, .caret = after_.caret, .form = kOn});
        }
        if (next.tiedFromPrevious) {
            found.push_back({.symbol = Symbol::Tie, .caret = after_.caret, .form = kOn});
        }
        if (slidesIn && next.slideIn != core::SlideIn::None) {
            found.push_back({.symbol = Symbol::SlideIn,
                             .caret = after_.caret,
                             .form = nameOf(kSlideInValues, next.slideIn)});
        }
    };
    switch (symbol) {
    case Symbol::PickScrape:
        // The edge of the pick is on the string: nothing bends or joins it.
        for (const Symbol other :
             {Symbol::Vibrato, Symbol::Bend, Symbol::Slide, Symbol::SlideOut, Symbol::Whammy}) {
            here(other);
        }
        arriving(false);
        break;
    case Symbol::Vibrato:
    case Symbol::Bend:
    case Symbol::Whammy:
        here(Symbol::PickScrape);
        break;
    case Symbol::Slide:
        here(Symbol::PickScrape);
        arriving(true);
        break;
    case Symbol::SlideOut:
        here(Symbol::PickScrape);
        if (!fretted_) {
            here(Symbol::Slur);
        }
        arriving(false);
        break;
    case Symbol::Slur:
        if (!fretted_) {
            here(Symbol::SlideOut);
        }
        break;
    case Symbol::SlideIn:
        here(Symbol::Legato);
        here(Symbol::Tie);
        if (before_.note != nullptr &&
            !nameOf(kSlideValues, before_.note->effects.slideOut).empty()) {
            leaving(true);
        }
        break;
    case Symbol::Legato:
        leaving(true);
        here(Symbol::SlideIn);
        here(Symbol::Tie);
        break;
    case Symbol::Tie:
        leaving(true);
        here(Symbol::SlideIn);
        here(Symbol::Legato);
        break;
    case Symbol::Trill:
        for (const Symbol other :
             {Symbol::Mordent, Symbol::UpperMordent, Symbol::Turn, Symbol::InvertedTurn}) {
            here(other);
        }
        break;
    case Symbol::Mordent:
    case Symbol::UpperMordent:
    case Symbol::Turn:
    case Symbol::InvertedTurn:
        here(Symbol::Trill);
        break;
    case Symbol::RepeatEnd:
        here(Symbol::DoubleBarline);
        break;
    case Symbol::DoubleBarline:
        here(Symbol::RepeatEnd);
        break;
    default:
        break;
    }
    return found;
}

std::optional<CaretSymbols::Replaced> CaretSymbols::replaced(Symbol symbol,
                                                             std::string_view form) const {
    if (symbol == Symbol::Dynamic) {
        return std::nullopt;
    }
    if (const Mark now = mark(symbol)) {
        return now.form == form ? std::nullopt
                                : std::optional(Replaced{.symbol = symbol, .form = now.form});
    }
    // The symbols that share a place in the song, one at a time.
    constexpr std::array<std::array<Symbol, 4>, 10> kEither{
        {{Symbol::Slide, Symbol::SlideOut, Symbol::Slide, Symbol::Slide},
         {Symbol::Accent, Symbol::Marcato, Symbol::Accent, Symbol::Accent},
         {Symbol::Staccato, Symbol::Staccatissimo, Symbol::Staccato, Symbol::Staccato},
         {Symbol::Breath, Symbol::Caesura, Symbol::Breath, Symbol::Breath},
         {Symbol::Crescendo, Symbol::Diminuendo, Symbol::Crescendo, Symbol::Crescendo},
         {Symbol::Tap, Symbol::Slap, Symbol::Pop, Symbol::Tap},
         {Symbol::Strum, Symbol::Arpeggio, Symbol::Rasgueado, Symbol::Strum},
         {Symbol::Mordent, Symbol::UpperMordent, Symbol::Turn, Symbol::InvertedTurn},
         {Symbol::SystemBreak, Symbol::PageBreak, Symbol::KeepWith, Symbol::SystemBreak},
         {Symbol::HiHat, Symbol::HiHat, Symbol::HiHat, Symbol::HiHat}}};
    for (const auto& either : kEither) {
        if (!std::ranges::contains(either, symbol)) {
            continue;
        }
        for (const Symbol other : either) {
            if (other == symbol) {
                continue;
            }
            if (const Mark now = mark(other)) {
                return Replaced{.symbol = other, .form = now.form};
            }
        }
    }
    const std::vector<Clash> gone = clashes(symbol);
    return gone.empty()
               ? std::nullopt
               : std::optional(Replaced{.symbol = gone.front().symbol, .form = gone.front().form});
}

Entry CaretSymbols::replacing(Symbol symbol,
                              const std::function<Entry(const CaretSymbols&)>& edit) const {
    std::vector<Edit> edits;
    if (!mark(symbol)) {
        for (const Clash& clash : clashes(symbol)) {
            edits.emplace_back([this, clash](const Song& song) {
                return CaretSymbols(song, clash.caret, scope_).remove(clash.symbol);
            });
        }
    }
    edits.emplace_back([&](const Song& song) {
        return &song == &song_ ? edit(*this) : edit(CaretSymbols(song, caret_, scope_));
    });
    return inTurn(song_, caret_, edits);
}

core::BendCurve CaretSymbols::curve(Symbol symbol, std::string_view form, int amount) const {
    const auto up = [](const core::BendCurve& down) {
        std::vector<core::BendPoint> points = down.points();
        for (core::BendPoint& point : points) {
            point.cents = std::max(0, -point.cents);
        }
        return core::BendCurve(std::move(points));
    };
    if (symbol == Symbol::Bend) {
        return mark(symbol)
                   ? noteEffects_.bend
                   : core::bendCurve(valueOf(kBendValues, form, core::BendForm::Bend), amount);
    }
    return !beatEffects_.whammyBar.isEmpty()
               ? up(beatEffects_.whammyBar)
               : up(core::whammyCurve(valueOf(kWhammyValues, form, core::BendForm::Bend), -amount));
}

Entry CaretSymbols::putCurve(Symbol symbol, const core::BendCurve& curve) const {
    return replacing(symbol, [&](const CaretSymbols& at) {
        if (symbol == Symbol::Bend) {
            return core::setBend(at.song_, at.caret_, curve);
        }
        std::vector<core::BendPoint> points = curve.points();
        for (core::BendPoint& point : points) {
            point.cents = -point.cents;
        }
        return at.changeBar(core::BendCurve(std::move(points)), core::Vibrato::None);
    });
}

Entry CaretSymbols::put(Symbol symbol, std::string_view form, int amount) const {
    Entry entry =
        replacing(symbol, [&](const CaretSymbols& at) { return at.change(symbol, form, amount); });
    if (kSymbols[static_cast<std::size_t>(symbol)].scope == SymbolScope::Measure &&
        symbol != Symbol::Simile) {
        entry.caret = caret_;
    }
    return entry;
}

Entry CaretSymbols::remove(Symbol symbol) const {
    return mark(symbol) ? change(symbol, {}, 0) : nothing(caret_);
}

bool CaretSymbols::strummed(core::StrumStyle style) const {
    // Off strings a chord can only be rolled, whatever its style says.
    return beatEffects_.strum != core::Strum::None &&
           (fretted_ ? beatEffects_.strumStyle == style : style == core::StrumStyle::Arpeggio);
}

CaretSymbols::StrumWay CaretSymbols::strumOr(Symbol symbol, std::string_view form) const {
    if (beatEffects_.strum != core::Strum::None) {
        return {.way = beatEffects_.strum, .style = beatEffects_.strumStyle};
    }
    switch (symbol) {
    case Symbol::Arpeggio:
        return {.way = valueOf(kArpeggioValues, form, core::Strum::Down),
                .style = core::StrumStyle::Arpeggio};
    case Symbol::Rasgueado:
        return {.way = valueOf(kStrumValues, form, core::Strum::Down),
                .style = core::StrumStyle::Rasgueado};
    default:
        return {.way = valueOf(kStrumValues, form, core::Strum::Down),
                .style = core::StrumStyle::Brush};
    }
}

std::optional<CaretSymbols::Spread> CaretSymbols::spread(Symbol symbol,
                                                         std::string_view form) const {
    if (beat_ == nullptr || beat_->notes.size() < 2) {
        return std::nullopt;
    }
    const StrumWay strum = strumOr(symbol, form);
    const core::Fraction length = beat_->duration.length();
    Spread spread{.on = beatEffects_.strum != core::Strum::None,
                  .lowFirst = strum.way == core::Strum::Down,
                  .ticks = beatEffects_.strumTiming.ticksOf(strum.style),
                  .before = beatEffects_.strumTiming.before};
    for (const core::Note& note : beat_->notes) {
        spread.notes.push_back(&note);
    }
    std::ranges::sort(spread.notes, [](const core::Note* a, const core::Note* b) {
        return a->position && b->position ? a->position->string < b->position->string
                                          : a->pitch.midiNumber() > b->pitch.midiNumber();
    });
    // No more than half the note, as it is played.
    const double ticks = length.toDouble() * core::NoteTiming::kTicksPerWhole;
    spread.most = std::clamp(static_cast<int>(ticks / 2.0), 1, core::StrumTiming::kMaxTicks);
    if (spread.ticks == 0) {
        const double seconds = song_.tempoAt(caret_.measure, {}).secondsFor(length);
        spread.ticks =
            std::max(1, static_cast<int>(std::lround(core::StrumTiming::kBrushStep *
                                                     static_cast<double>(spread.notes.size() - 1) *
                                                     ticks / seconds)));
    }
    spread.ticks = std::min(spread.ticks, spread.most);
    return spread;
}

Entry CaretSymbols::putSpread(Symbol symbol, std::string_view form,
                              core::StrumTiming timing) const {
    const StrumWay strum = strumOr(symbol, form);
    return core::setStrum(song_, caret_, strum.way, strum.style, timing);
}

Entry CaretSymbols::changeBar(const core::BendCurve& curve, core::Vibrato vibrato) const {
    BeatEffects effects = beatEffects_;
    effects.whammyBar = curve;
    effects.barVibrato = vibrato;
    return core::setBeatEffects(song_, caret_, effects);
}

Entry CaretSymbols::change(Symbol symbol, std::string_view form, int amount) const {
    const auto toggled = [&](core::NoteEffect effect) {
        return mark(symbol).form == form ? nothing(caret_)
                                         : core::toggleEffect(song_, caret_, effect);
    };
    const auto ofBeat = [&](auto field, auto value) {
        return core::setBeatEffect(song_, caret_, field, value);
    };
    const auto ornament = [&](core::Ornament kind) {
        return core::setOrnament(song_, caret_, form.empty() ? core::Ornament::None : kind);
    };
    // Another way keeps when the strings sound: only how the hand goes changes.
    const auto strum = [&](core::Strum way, core::StrumStyle style) {
        return core::setStrum(song_, caret_, way, style, beatEffects_.strumTiming);
    };
    const int cents = amount > 0 ? amount : kSymbols[static_cast<std::size_t>(symbol)].amount;
    switch (symbol) {
    case Symbol::Tie:
        return toggled(core::NoteEffect::Tie);
    case Symbol::Legato:
        return toggled(core::NoteEffect::Legato);
    case Symbol::PalmMute:
        return core::setPalmMute(
            song_, caret_,
            valueOf(kPalmValues, form, form.empty() ? core::PalmMute{} : core::PalmMute(true)));
    case Symbol::DeadNote:
        return toggled(core::NoteEffect::DeadNote);
    case Symbol::LetRing:
        return toggled(core::NoteEffect::LetRing);
    case Symbol::Ghost:
        return toggled(core::NoteEffect::Ghost);
    case Symbol::Staccato:
        return toggled(core::NoteEffect::Staccato);
    case Symbol::Staccatissimo:
        return toggled(core::NoteEffect::Staccatissimo);
    case Symbol::Tenuto:
        return toggled(core::NoteEffect::Tenuto);
    case Symbol::Slide:
        return core::setSlideOut(song_, caret_, valueOf(kSlideValues, form, core::SlideOut::None));
    case Symbol::SlideOut:
        return core::setSlideOut(song_, caret_,
                                 valueOf(kSlideOutValues, form, core::SlideOut::None));
    case Symbol::SlideIn:
        return core::setSlideIn(song_, caret_, valueOf(kSlideInValues, form, core::SlideIn::None));
    case Symbol::Slur:
        return ofBeat(&BeatEffects::slur, !form.empty());
    case Symbol::Bend: {
        const core::BendForm kind = valueOf(kBendValues, form, core::BendForm::None);
        if (kind == core::BendForm::Custom) {
            // Drawn from the bend there is, or up, back and up again.
            const core::BendCurve now = core::bendAtCaret(song_, caret_);
            return core::setBend(song_, caret_,
                                 !now.isEmpty()
                                     ? now
                                     : core::BendCurve({{.position = 0, .cents = 0},
                                                        {.position = 25, .cents = cents},
                                                        {.position = 45, .cents = cents},
                                                        {.position = 65, .cents = 0},
                                                        {.position = 85, .cents = cents}}));
        }
        return core::setBend(song_, caret_,
                             kind == core::BendForm::None ? core::BendCurve{}
                                                          : core::bendCurve(kind, cents));
    }
    case Symbol::Whammy: {
        if (const core::Vibrato vibrato = valueOf(kBarVibratoValues, form, core::Vibrato::None);
            vibrato != core::Vibrato::None) {
            return changeBar({}, vibrato);
        }
        const core::BendForm kind = valueOf(kWhammyValues, form, core::BendForm::None);
        if (kind == core::BendForm::Custom) {
            return changeBar(!beatEffects_.whammyBar.isEmpty()
                                 ? beatEffects_.whammyBar
                                 : core::BendCurve({{.position = 0, .cents = 0},
                                                    {.position = 25, .cents = -cents},
                                                    {.position = 45, .cents = 0},
                                                    {.position = 70, .cents = -cents},
                                                    {.position = 90, .cents = 0}}),
                             core::Vibrato::None);
        }
        return changeBar(kind == core::BendForm::None ? core::BendCurve{}
                                                      : core::whammyCurve(kind, -cents),
                         core::Vibrato::None);
    }
    case Symbol::Vibrato:
        return core::setVibrato(song_, caret_, valueOf(kVibratoValues, form, core::Vibrato::None));
    case Symbol::Harmonic:
        return core::setHarmonic(song_, caret_,
                                 valueOf(kHarmonicValues, form, core::HarmonicKind::None));
    case Symbol::Wah:
        return ofBeat(&BeatEffects::wah, valueOf(kWahValues, form, core::Wah::None));
    case Symbol::Accent:
        return core::setAccent(song_, caret_,
                               form.empty() ? core::Accent::None : core::Accent::Accent);
    case Symbol::Marcato:
        return core::setAccent(song_, caret_,
                               form.empty() ? core::Accent::None : core::Accent::Marcato);
    case Symbol::Fermata:
        return ofBeat(&BeatEffects::fermata, valueOf(kFermataValues, form, core::Fermata::None));
    case Symbol::Breath:
        return ofBeat(&BeatEffects::breath,
                      form.empty() ? core::Breath::None : core::Breath::Comma);
    case Symbol::Caesura:
        return ofBeat(&BeatEffects::breath,
                      form.empty() ? core::Breath::None : core::Breath::Caesura);
    case Symbol::Dynamic: {
        const std::optional<core::Dynamic> dynamic = core::parseName<core::Dynamic>(form);
        return dynamic ? core::setDynamic(song_, caret_, *dynamic) : nothing(caret_);
    }
    case Symbol::Crescendo:
        return ofBeat(&BeatEffects::hairpin,
                      form.empty() ? core::Hairpin::None : core::Hairpin::Crescendo);
    case Symbol::Diminuendo:
        return ofBeat(&BeatEffects::hairpin,
                      form.empty() ? core::Hairpin::None : core::Hairpin::Diminuendo);
    case Symbol::PickStroke:
        return ofBeat(&BeatEffects::pickStroke, valueOf(kPickValues, form, core::PickStroke::None));
    case Symbol::Strum:
        return strum(valueOf(kStrumValues, form, core::Strum::None), core::StrumStyle::Brush);
    case Symbol::Arpeggio:
        return strum(valueOf(kArpeggioValues, form, core::Strum::None), core::StrumStyle::Arpeggio);
    case Symbol::Rasgueado:
        return strum(valueOf(kStrumValues, form, core::Strum::None), core::StrumStyle::Rasgueado);
    case Symbol::PickScrape:
        return ofBeat(&BeatEffects::pickScrape,
                      valueOf(kScrapeValues, form, core::PickScrape::None));
    case Symbol::Golpe:
        return ofBeat(&BeatEffects::golpe, !form.empty());
    case Symbol::Fade:
        return ofBeat(&BeatEffects::fade, valueOf(kFadeValues, form, core::Fade::None));
    case Symbol::Stress:
        return ofBeat(&BeatEffects::stress, valueOf(kStressValues, form, core::Stress::None));
    case Symbol::Pizzicato:
        return ofBeat(&BeatEffects::pizzicato,
                      valueOf(kPizzicatoValues, form, core::Pizzicato::None));
    case Symbol::Sticking:
        return core::setSticking(song_, caret_,
                                 valueOf(kStickingValues, form, core::Sticking::None));
    case Symbol::Tremolo: {
        BeatEffects effects = beatEffects_;
        effects.buzzRoll = form == kBuzz;
        effects.tremoloPicking =
            form.empty() || effects.buzzRoll
                ? std::nullopt
                : std::optional(valueOf(kTremoloValues, form, core::NoteValue::Sixteenth));
        return core::setBeatEffects(song_, caret_, effects);
    }
    case Symbol::Tap:
        return ofBeat(&BeatEffects::bassTechnique,
                      valueOf(kTapValues, form, core::BassTechnique::None));
    case Symbol::Slap:
        return ofBeat(&BeatEffects::bassTechnique,
                      form.empty() ? core::BassTechnique::None : core::BassTechnique::Slap);
    case Symbol::Pop:
        return ofBeat(&BeatEffects::bassTechnique,
                      form.empty() ? core::BassTechnique::None : core::BassTechnique::Pop);
    case Symbol::Grace: {
        if (form.empty()) {
            return core::removeGraceNotes(song_, caret_);
        }
        const bool drag = form == "drag";
        const auto from = [&](int semitones) {
            return core::setGraceNotes(
                song_, caret_, drag ? 2 : 1, semitones,
                core::Duration(drag ? core::NoteValue::Sixteenth : core::NoteValue::Eighth),
                form == kOn);
        };
        Entry below = from(-2);
        return below.refused == core::Refusal::OffTheNeck ||
                       below.refused == core::Refusal::OutOfRange
                   ? from(2)
                   : std::move(below);
    }
    case Symbol::Trill: {
        if (form.empty()) {
            return core::setTrill(song_, caret_, core::Trill{});
        }
        if (amount <= 0) {
            return core::setTrillToNextStep(song_, caret_, core::NoteValue::ThirtySecond);
        }
        core::Trill trill = noteEffects_.trill; // as fast as it was
        trill.semitones = static_cast<std::int8_t>(amount / kSemitoneCents);
        return core::setTrill(song_, caret_, trill);
    }
    case Symbol::Mordent:
        return ornament(core::Ornament::Mordent);
    case Symbol::UpperMordent:
        return ornament(core::Ornament::UpperMordent);
    case Symbol::Turn:
        return ornament(core::Ornament::Turn);
    case Symbol::InvertedTurn:
        return ornament(core::Ornament::InvertedTurn);
    case Symbol::Ottava:
        return ofBeat(&BeatEffects::ottava,
                      core::parseName<core::Ottava>(form).value_or(core::Ottava::None));
    case Symbol::Pedal:
        return ofBeat(&BeatEffects::pedal, valueOf(kPedalValues, form, core::Pedal::None));
    case Symbol::Fingering: {
        const core::Finger finger = fingerOf(
            form, [this](core::Finger each) { return core::fingeringText(each, fretted_); });
        return core::setFingering(song_, caret_, std::span(&finger, 1));
    }
    case Symbol::Pluck:
        return core::setPluck(song_, caret_, fingerOf(form, &core::pluckText));
    case Symbol::HiHat:
    case Symbol::Snare:
    case Symbol::Cymbal: {
        if (note_ == nullptr || player_ != SymbolPlayer::Drums) {
            return Entry{
                .command = nullptr, .caret = caret_, .refused = core::Refusal::NothingAtCaret};
        }
        const int piece = core::drumSound(core::drumId(*note_)).piece;
        return core::enterDrum(song_, caret_, beat_->duration, strokeOf(symbol, form, piece),
                               false);
    }
    default:
        return changeMeasure(symbol, form);
    }
}

Entry CaretSymbols::changeMeasure(Symbol symbol, std::string_view form) const {
    const std::size_t measure = caret_.measure;
    const auto entry = [this](std::unique_ptr<core::Command> command) {
        return Entry{.command = std::move(command), .caret = caret_};
    };
    core::RepeatMarks repeats = core::repeatsOf(header());
    core::NavigationMarks marks = core::navigationOf(header());
    switch (symbol) {
    case Symbol::RepeatStart:
        repeats.start = !form.empty();
        return entry(core::changeRepeats(song_, measure, repeats));
    case Symbol::RepeatEnd:
        repeats.times = form.empty() ? 0 : 2;
        return entry(core::changeRepeats(song_, measure, repeats));
    case Symbol::Ending:
        repeats.endings =
            form.empty() ? std::uint8_t{0} : core::endingBit(static_cast<int>(form.front() - '0'));
        return entry(core::changeRepeats(song_, measure, repeats));
    case Symbol::DoubleBarline:
        return entry(core::changeBarline(song_, measure, !form.empty()));
    case Symbol::Simile:
        return core::setMeasureRepeat(song_, caret_, form.empty() ? 0 : form == "1" ? 1 : 2);
    case Symbol::Sign:
        marks.set(core::NavigationSign::Segno, form == "segno");
        marks.set(core::NavigationSign::Coda, form == "coda");
        return entry(core::changeNavigation(song_, measure, marks));
    case Symbol::Jump: {
        const auto [to, then] =
            valueOf(kJumpValues, form, std::pair{core::JumpTo::None, core::JumpThen::End});
        marks.jump = to;
        marks.jumpThen = then;
        marks.set(core::NavigationSign::ToCoda, form == kToCoda);
        marks.set(core::NavigationSign::Fine, form == kFine);
        return entry(core::changeNavigation(song_, measure, marks));
    }
    case Symbol::SystemBreak:
    case Symbol::PageBreak:
    case Symbol::KeepWith: {
        if (measure == 0) {
            return nothing(caret_);
        }
        const core::Break kind = form.empty()                    ? core::Break::Auto
                                 : symbol == Symbol::SystemBreak ? core::Break::System
                                 : symbol == Symbol::PageBreak   ? core::Break::Page
                                                                 : core::Break::Keep;
        const std::pair<std::size_t, core::Break> change{measure, kind};
        return entry(core::changeBreaks(song_, scope_, std::span(&change, 1)));
    }
    default:
        return nothing(caret_);
    }
}

namespace {

// Lower case without accents, and "p.m." as one word.
QString plain(const QString& text) {
    static const QRegularExpression kDots(QStringLiteral("\\b([a-z])\\.([a-z])\\b\\.?"));
    QString bare;
    for (const QChar letter : text.normalized(QString::NormalizationForm_D)) {
        if (letter.category() != QChar::Mark_NonSpacing) {
            bare.append(letter.toLower());
        }
    }
    return bare.replace(kDots, QStringLiteral("\\1\\2"));
}

QStringList wordsOf(const QString& text) {
    static const QRegularExpression kBreaks(QStringLiteral("[^\\p{L}\\p{N}]+"));
    return plain(text).split(kBreaks, Qt::SkipEmptyParts);
}

// Whether the words are one slip apart: a letter wrong, missing or too many, or
// two that changed places.
bool nearly(const QString& a, const QString& b) {
    if (a.size() < 4 || std::abs(a.size() - b.size()) > 1) {
        return false;
    }
    qsizetype i = 0;
    qsizetype j = 0;
    int wrong = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i] == b[j]) {
            ++i;
            ++j;
            continue;
        }
        if (++wrong > 1) {
            return false;
        }
        if (a.size() == b.size() && i + 1 < a.size() && a[i] == b[j + 1] && a[i + 1] == b[j]) {
            i += 2;
            j += 2;
            continue;
        }
        i += a.size() >= b.size() ? 1 : 0;
        j += b.size() >= a.size() ? 1 : 0;
    }
    return wrong + (a.size() - i) + (b.size() - j) <= 1;
}

// The amount `text` asks for, in cents, taken out of it; 0 for none.
int takeAmount(QString& text) {
    struct Said {
        QRegularExpression how;
        int cents;
    };
    // The longest first: "a step and a half" is not a half.
    static const std::array kSaid{
        Said{QRegularExpression(QStringLiteral(
                 "(1 1/2|1½|(un )?tono y medio|(a |one )?(whole )?(step|tone) and a half)")),
             300},
        Said{QRegularExpression(
                 QStringLiteral("(\\b1/4|¼|cuarto( de tono)?|(a )?quarter[ -]?(step|tone))")),
             50},
        Said{QRegularExpression(
                 QStringLiteral("(\\b1/2|½|medio tono|semitono|semitone|half[ -]?(step|tone)|"
                                "\\bmedio\\b|\\bhalf\\b)")),
             100},
        Said{QRegularExpression(QStringLiteral("(\\b2\\b|dos tonos|two (steps|tones))")), 400},
        Said{QRegularExpression(QStringLiteral(
                 "(\\b1\\b|un tono|\\btono\\b|\\bfull\\b|(a |one )?whole (step|tone))")),
             200}};
    for (const Said& said : kSaid) {
        if (said.how.match(text).hasMatch()) {
            text.replace(said.how, QStringLiteral(" "));
            text = text.trimmed();
            return said.cents;
        }
    }
    return 0;
}

// Words that say nothing beside another, in the languages of the window.
bool isFiller(const QString& word) {
    static const QSet<QString> kFillers{
        QStringLiteral("de"),  QStringLiteral("la"),   QStringLiteral("el"),  QStringLiteral("los"),
        QStringLiteral("las"), QStringLiteral("un"),   QStringLiteral("una"), QStringLiteral("con"),
        QStringLiteral("y"),   QStringLiteral("en"),   QStringLiteral("que"), QStringLiteral("del"),
        QStringLiteral("al"),  QStringLiteral("para"), QStringLiteral("por"), QStringLiteral("lo"),
        QStringLiteral("se"),  QStringLiteral("the"),  QStringLiteral("of"),  QStringLiteral("to"),
        QStringLiteral("and"), QStringLiteral("with"), QStringLiteral("on"),  QStringLiteral("in")};
    return kFillers.contains(word);
}

} // namespace

SymbolSearch::SymbolSearch(SymbolPlayer player) {
    const auto index = [](Symbol symbol, SymbolPlayer from, std::vector<Indexed>& into) {
        const SymbolEntry entry = symbolEntry(symbol, from);
        const QString name = symbolText(entry.name);
        for (std::size_t form = 0; form < entry.forms.size(); ++form) {
            const SymbolForm& at = entry.forms[form];
            const QString called = symbolText(at.name);
            Indexed indexed{.symbol = symbol,
                            .form = form,
                            .usual = form == entry.usual,
                            .amounts = !entry.amounts.empty(),
                            .drawn = at.id == kCustom,
                            .name = wordsOf(called == name ? called : called + u' ' + name),
                            .words = plain(symbolText(at.words)).split(u' ', Qt::SkipEmptyParts),
                            .does = wordsOf(symbolText(at.does))};
            indexed.starts = {wordsOf(called).value(0), wordsOf(name).value(0)};
            indexed.does.removeIf([](const QString& word) { return word.size() < 3; });
            into.push_back(std::move(indexed));
        }
    };
    for (const SymbolEntry& entry : kSymbols) {
        if (hasSymbol(player, entry.symbol)) {
            index(entry.symbol, player, own_);
            continue;
        }
        for (std::size_t other = 0; other < kSymbolPlayerCount; ++other) {
            if (const auto from = static_cast<SymbolPlayer>(other);
                hasSymbol(from, entry.symbol, false)) {
                index(entry.symbol, from, others_);
                break;
            }
        }
    }
}

std::vector<SymbolFound> SymbolSearch::run(const std::vector<Indexed>& among, const QString& text) {
    // What a word is worth: found in the name, in the other words or in what
    // the symbol does.
    static constexpr double kName = 10.0;
    static constexpr double kWords = 7.0;
    static constexpr double kDoes = 2.0;
    QString asked = plain(text);
    asked.remove(QRegularExpression(QStringLiteral("[(),«»“”]")));
    static const QRegularExpression kSlash(QStringLiteral("([a-z])/([a-z])"));
    asked.replace(kSlash, QStringLiteral("\\1 \\2"));
    asked = asked.simplified();
    const auto found = [&among](const QString& looked, int amount, bool misspelt) {
        std::vector<SymbolFound> hits;
        QStringList words = looked.split(u' ', Qt::SkipEmptyParts);
        if (words.size() > 1) {
            words.removeIf(&isFiller);
        }
        if (words.empty()) {
            return hits;
        }
        for (const Indexed& at : among) {
            if (amount > 0 && !at.amounts) {
                continue;
            }
            SymbolFound hit{.symbol = at.symbol, .form = at.form, .amount = amount};
            for (const QString& word : words) {
                double best = 0.0;
                for (const auto& [worth, list] :
                     {std::pair{kName, &at.name}, std::pair{kWords, &at.words},
                      std::pair{kDoes, &at.does}}) {
                    for (const QString& candidate : *list) {
                        double score = 0.0;
                        if (candidate == word) {
                            // A short sign, "tr" or "pm", is exactly that.
                            score = worth == kWords && word.size() < 4 ? 14.0 : worth + 3.0;
                        } else if (candidate.startsWith(word) &&
                                   word.size() > (worth == kDoes ? 3 : 0)) {
                            score = worth;
                        } else if (misspelt && worth > kDoes && nearly(word, candidate)) {
                            score = worth - 4.0;
                        }
                        if (score > best) {
                            best = score;
                            hit.by = worth == kName    ? QString()
                                     : worth == kWords ? candidate
                                                       : hit.by;
                        }
                    }
                }
                if (std::ranges::any_of(at.starts, [&word](const QString& start) {
                        return start.startsWith(word);
                    })) {
                    best += 2.0;
                }
                if (best == 0.0) {
                    hit.score = 0.0;
                    break;
                }
                hit.score += best;
            }
            if (hit.score > 0.0) {
                hit.score += (at.usual ? 0.0 : -0.5) + (at.amounts ? 0.2 : 0.0);
                if (at.drawn) {
                    hit.score -= 3.0;
                }
                hits.push_back(std::move(hit));
            }
        }
        return hits;
    };
    // As written, or a slip away when nothing is.
    std::vector<SymbolFound> hits;
    for (const bool misspelt : {false, true}) {
        QString rest = asked;
        if (const int amount = takeAmount(rest); amount > 0) {
            hits = found(rest.isEmpty() ? QStringLiteral("bend") : rest, amount, misspelt);
        }
        for (SymbolFound& hit : found(asked, 0, misspelt)) {
            hits.push_back(std::move(hit));
        }
        if (!hits.empty()) {
            break;
        }
    }
    std::ranges::stable_sort(hits, std::greater{}, [](const SymbolFound& hit) {
        return hit.score + (hit.amount > 0 ? 20.0 : 0.0);
    });
    // The same form once, with the amount asked for.
    std::vector<SymbolFound> once;
    for (SymbolFound& hit : hits) {
        if (std::ranges::none_of(once, [&hit](const SymbolFound& at) {
                return at.symbol == hit.symbol && at.form == hit.form;
            })) {
            once.push_back(std::move(hit));
        }
        if (once.size() == kMost) {
            break;
        }
    }
    return once;
}

std::vector<SymbolFound> SymbolSearch::find(const QString& text) const {
    return run(own_, text);
}

std::vector<Symbol> SymbolSearch::foreign(const QString& text, std::size_t most) const {
    constexpr double kByName = 9.0;
    std::vector<Symbol> found;
    for (const SymbolFound& hit : run(others_, text)) {
        if (found.size() == most) {
            break;
        }
        if (hit.score >= kByName && !std::ranges::contains(found, hit.symbol)) {
            found.push_back(hit.symbol);
        }
    }
    return found;
}

} // namespace ghostnote::app
