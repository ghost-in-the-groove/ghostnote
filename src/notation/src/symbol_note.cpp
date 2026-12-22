// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <string_view>

namespace ghostnote::notation {

namespace {

// How many beats before a mark the note it is written for is looked for: a
// line runs on over the notes tied to its own.
constexpr int kLookBack = 16;

// Whether the arc of a symbol starts on the note before the one it is
// written on.
constexpr bool startsBefore(SymbolKind kind) {
    return kind == SymbolKind::Tie || kind == SymbolKind::Legato;
}

const std::vector<core::Beat>& beatsAt(const core::Song& song, const core::Caret& caret) {
    return song.track(caret.track)
        .staff(caret.staff)
        .measure(caret.measure)
        .voices.at(caret.voice)
        .beats;
}

// The beat of voice `voice` that sounds where the caret's beat starts.
std::optional<core::Caret> inVoice(const core::Song& song, const core::Caret& caret,
                                   std::size_t voice) {
    if (voice == caret.voice) {
        return caret;
    }
    core::Fraction start;
    const std::vector<core::Beat>& own = beatsAt(song, caret);
    for (std::size_t b = 0; b < caret.beat && b < own.size(); ++b) {
        start += own[b].duration.length();
    }
    core::Caret there = caret;
    there.voice = voice;
    const std::vector<core::Beat>& beats = beatsAt(song, there);
    core::Fraction end;
    for (std::size_t b = 0; b < beats.size(); ++b) {
        end += beats[b].duration.length();
        if (start < end) {
            there.beat = b;
            return there;
        }
    }
    return std::nullopt;
}

bool toNext(const core::Song& song, core::Caret& caret) {
    if (caret.beat + 1 < beatsAt(song, caret).size()) {
        ++caret.beat;
        return true;
    }
    if (caret.measure + 1 >= song.measureCount()) {
        return false;
    }
    ++caret.measure;
    caret.beat = 0;
    return !beatsAt(song, caret).empty();
}

bool toPrevious(const core::Song& song, core::Caret& caret) {
    if (caret.beat > 0) {
        --caret.beat;
        return true;
    }
    if (caret.measure == 0) {
        return false;
    }
    --caret.measure;
    const std::size_t count = beatsAt(song, caret).size();
    if (count == 0) {
        return false;
    }
    caret.beat = count - 1;
    return true;
}

// The caret on the note of its beat that carries `kind`, the one on the
// nearest string.
std::optional<core::Caret> onBeat(const core::Song& song, const core::Caret& caret,
                                  SymbolKind kind) {
    const std::vector<core::Beat>& beats = beatsAt(song, caret);
    if (caret.beat >= beats.size()) {
        return std::nullopt;
    }
    const core::Beat& beat = beats[caret.beat];
    if (!song.track(caret.track).staff(caret.staff).isFretted() || beat.notes.empty()) {
        const std::vector<SymbolKind> here = symbolsAt(song, caret);
        return std::ranges::contains(here, kind) ? std::optional(caret) : std::nullopt;
    }
    std::optional<core::Caret> found;
    for (const core::Note& note : beat.notes) {
        if (note.position && carries(note.effects, beat.effects, kind) &&
            (!found || std::abs(note.position->string - caret.string) <
                           std::abs(found->string - caret.string))) {
            found = caret;
            found->string = note.position->string;
        }
    }
    return found;
}

// The caret and, for each other voice, the beat that sounds with it.
std::vector<core::Caret> inEveryVoice(const core::Song& song, const core::Caret& caret) {
    std::vector<core::Caret> all{caret};
    for (std::size_t voice = 0; voice < core::Measure::kMaxVoices; ++voice) {
        if (voice != caret.voice) {
            if (const auto there = inVoice(song, caret, voice)) {
                all.push_back(*there);
            }
        }
    }
    return all;
}

} // namespace

bool carries(const core::NoteEffects& note, const core::BeatEffects& beat,
             SymbolKind kind) noexcept {
    switch (kind) {
    case SymbolKind::Vibrato:
        return note.vibrato != core::Vibrato::None;
    case SymbolKind::Bend:
        return !note.bend.isEmpty();
    case SymbolKind::Whammy:
        return !beat.whammyBar.isEmpty() || beat.barVibrato != core::Vibrato::None;
    case SymbolKind::Legato:
        return note.legatoFromPrevious || beat.slur;
    case SymbolKind::Slide:
        return note.slideIn != core::SlideIn::None || note.slideOut != core::SlideOut::None;
    case SymbolKind::Tie:
        return note.tiedFromPrevious;
    case SymbolKind::Ornament:
        return note.trill != core::Trill{} || note.ornament != core::Ornament::None;
    case SymbolKind::PalmMute:
        return note.palmMute;
    case SymbolKind::LetRing:
        return note.letRing;
    case SymbolKind::Harmonic:
        return note.harmonic.kind != core::HarmonicKind::None;
    case SymbolKind::Articulation:
        return note.accent != core::Accent::None || note.staccato || note.staccatissimo ||
               note.tenuto || beat.breath != core::Breath::None;
    case SymbolKind::Stroke:
        return beat.pickStroke != core::PickStroke::None || beat.strum != core::Strum::None ||
               beat.tremoloPicking.has_value() || beat.bassTechnique != core::BassTechnique::None ||
               beat.wah != core::Wah::None || beat.fade != core::Fade::None || beat.golpe ||
               beat.pickScrape != core::PickScrape::None || beat.buzzRoll ||
               beat.pizzicato != core::Pizzicato::None;
    }
    return false;
}

std::vector<SymbolKind> symbolsAt(const core::Song& song, const core::Caret& caret) {
    const core::NoteEffects note = core::noteEffectsAt(song, caret);
    const core::BeatEffects beat = core::beatEffectsAt(song, caret);
    std::vector<SymbolKind> found;
    for (const SymbolKind kind : kSymbolKinds) {
        if (carries(note, beat, kind)) {
            found.push_back(kind);
        }
    }
    return found;
}

std::optional<core::Caret> caretUnder(const DisplayList& list, const core::Song& song,
                                      const Symbol& symbol, Point point, const core::Caret& current,
                                      const EngravingFont& font) {
    if (symbol.staff && *symbol.staff < list.staves.size()) {
        const StaffBox& staff = list.staves[*symbol.staff];
        point.y = std::clamp(point.y, staff.y, staff.y + staff.height);
    }
    auto caret = caretAt(list, song, point, current, font);
    if (!caret) {
        // Before the first measure of its line, as the label of a palm mute is.
        const auto measure = std::ranges::find(list.measures, symbol.measure, &MeasureBox::index);
        if (measure == list.measures.end()) {
            return std::nullopt;
        }
        point.x = std::clamp(point.x, measure->x, measure->x + measure->width);
        caret = caretAt(list, song, point, current, font);
    }
    // A symbol wider than its note, or with words before it ("w/bar"), may be
    // nearer the note before: of the notes under it, the first that carries it.
    const std::optional<SymbolKind> kind = symbolKind(symbol.role);
    if (!caret || !kind) {
        return caret;
    }
    const double end = symbol.box.x + symbol.box.width;
    core::Caret at = *caret;
    do {
        const std::optional<Rect> box = caretBox(list, song, at, font);
        if (!box || box->x > end) {
            break;
        }
        for (const core::Caret& each : inEveryVoice(song, at)) {
            if (const auto found = onBeat(song, each, *kind)) {
                return found;
            }
        }
    } while (toNext(song, at));
    return caret;
}

std::optional<core::Caret> symbolNote(const core::Song& song, const core::Caret& caret,
                                      SymbolKind kind) {
    // The caret's voice first, then the others at the same time.
    std::vector<core::Caret> from = inEveryVoice(song, caret);
    for (const core::Caret& at : from) {
        if (const auto found = onBeat(song, at, kind)) {
            return found;
        }
    }
    if (startsBefore(kind)) {
        for (core::Caret at : from) {
            if (toNext(song, at)) {
                if (const auto found = onBeat(song, at, kind)) {
                    return found;
                }
            }
        }
    }
    std::vector<bool> ended(from.size(), false);
    for (int back = 0; back < kLookBack; ++back) {
        for (std::size_t i = 0; i < from.size(); ++i) {
            ended[i] = ended[i] || !toPrevious(song, from[i]);
            if (!ended[i]) {
                if (const auto found = onBeat(song, from[i], kind)) {
                    return found;
                }
            }
        }
    }
    return std::nullopt;
}

core::Entry removeSymbol(const core::Song& song, const core::Caret& caret, SymbolKind kind) {
    namespace names = core::edit_names;
    if (const std::optional<core::NoteEffect> passage = passageEffect(kind)) {
        return core::removeEffectRun(song, caret, *passage);
    }
    const auto change = [&](std::string_view name, auto&& take) {
        return core::changeEffectsAt(song, caret, name, take);
    };
    using core::BeatEffects;
    using core::NoteEffects;
    switch (kind) {
    case SymbolKind::Vibrato:
        return change(names::kChangeVibrato, [](NoteEffects& note, BeatEffects& /*beat*/) {
            note.vibrato = core::Vibrato::None;
        });
    case SymbolKind::Bend:
        return change(names::kChangeBend,
                      [](NoteEffects& note, BeatEffects& /*beat*/) { note.bend = {}; });
    case SymbolKind::Whammy:
        return change(names::kChangeBeatEffects,
                      [](NoteEffects& /*note*/, BeatEffects& beat) {
                          beat.whammyBar = {};
                          beat.barVibrato = core::Vibrato::None;
                      });
    case SymbolKind::Legato:
        return change(names::kChangeEffect, [](NoteEffects& note, BeatEffects& beat) {
            if (note.legatoFromPrevious) {
                note.legatoFromPrevious = false;
            } else {
                beat.slur = false;
            }
        });
    case SymbolKind::Slide:
        return change(names::kChangeSlide, [](NoteEffects& note, BeatEffects& /*beat*/) {
            note.slideIn = core::SlideIn::None;
            note.slideOut = core::SlideOut::None;
        });
    case SymbolKind::Tie:
        return change(names::kChangeEffect, [](NoteEffects& note, BeatEffects& /*beat*/) {
            note.tiedFromPrevious = false;
        });
    case SymbolKind::Ornament:
        return change(names::kChangeOrnament, [](NoteEffects& note, BeatEffects& /*beat*/) {
            note.trill = {};
            note.ornament = core::Ornament::None;
        });
    case SymbolKind::Harmonic:
        return change(names::kChangeHarmonic,
                      [](NoteEffects& note, BeatEffects& /*beat*/) { note.harmonic = {}; });
    case SymbolKind::Articulation:
        return change(names::kChangeAccent, [](NoteEffects& note, BeatEffects& beat) {
            note.accent = core::Accent::None;
            note.staccato = false;
            note.staccatissimo = false;
            note.tenuto = false;
            beat.breath = core::Breath::None;
        });
    case SymbolKind::Stroke:
        return change(names::kChangeBeatEffects, [](NoteEffects& /*note*/, BeatEffects& beat) {
            beat.pickStroke = core::PickStroke::None;
            beat.strum = core::Strum::None;
            beat.strumStyle = core::StrumStyle::Brush;
            beat.strumTiming = {};
            beat.tremoloPicking.reset();
            beat.bassTechnique = core::BassTechnique::None;
            beat.wah = core::Wah::None;
            beat.fade = core::Fade::None;
            beat.golpe = false;
            beat.pickScrape = core::PickScrape::None;
            beat.buzzRoll = false;
            beat.pizzicato = core::Pizzicato::None;
        });
    case SymbolKind::PalmMute:
    case SymbolKind::LetRing:
        break; // a passage, above
    }
    return core::Entry{.command = nullptr, .caret = caret};
}

} // namespace ghostnote::notation
