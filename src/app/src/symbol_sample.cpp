// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol_sample.hpp"

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using core::Beat;
using core::Note;
using core::NoteValue;
using notation::SymbolKind;

Note fretted(int string, int fret) {
    return Note{.pitch = core::Pitch::fromMidi(core::Tuning::standardGuitar().midiAt(string, fret)),
                .position = core::FretPosition{.string = static_cast<std::int8_t>(string),
                                               .fret = static_cast<std::int8_t>(fret)}};
}

Beat beatOf(Note note, NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = core::Duration(value), .notes = {std::move(note)}};
}

// A note of string `string` at `fret` with what `mark` gives its effects.
template <class Mark>
Beat marked(int string, int fret, Mark mark, NoteValue value = NoteValue::Quarter) {
    Note note = fretted(string, fret);
    mark(note.effects);
    return beatOf(std::move(note), value);
}

// Two quarters that show `kind`.
std::vector<Beat> beatsWith(SymbolKind kind) {
    using core::NoteEffects;
    switch (kind) {
    case SymbolKind::Vibrato:
        return {marked(
            2, 7, [](NoteEffects& note) { note.vibrato = core::Vibrato::Slight; },
            NoteValue::Half)};
    case SymbolKind::Bend:
        return {marked(2, 7, [](NoteEffects& note) { note.bend = core::BendCurve::bend(100); }),
                marked(2, 7, [](NoteEffects& note) { note.bend = core::BendCurve::bend(200); })};
    case SymbolKind::Whammy: {
        Beat dip = beatOf(fretted(3, 5), NoteValue::Half);
        dip.effects.whammyBar = core::whammyCurve(core::BendForm::BendRelease, -200);
        return {std::move(dip)};
    }
    case SymbolKind::Legato:
        return {beatOf(fretted(2, 5)),
                marked(2, 7, [](NoteEffects& note) { note.legatoFromPrevious = true; })};
    case SymbolKind::Slide:
        return {marked(
            2, 7,
            [](NoteEffects& note) {
                note.slideIn = core::SlideIn::FromBelow;
                note.slideOut = core::SlideOut::Downwards;
            },
            NoteValue::Half)};
    case SymbolKind::Tie:
        return {beatOf(fretted(2, 7)),
                marked(2, 7, [](NoteEffects& note) { note.tiedFromPrevious = true; })};
    case SymbolKind::Ornament:
        return {marked(2, 8, [](NoteEffects& note) { note.ornament = core::Ornament::Mordent; }),
                marked(2, 8, [](NoteEffects& note) { note.ornament = core::Ornament::Turn; })};
    case SymbolKind::PalmMute: {
        const Beat chug =
            marked(2, 0, [](NoteEffects& note) { note.palmMute = true; }, NoteValue::Eighth);
        return {chug, chug, chug, chug};
    }
    case SymbolKind::LetRing: {
        const auto ring = [](NoteEffects& note) {
            note.letRing = true;
        };
        return {marked(3, 2, ring, NoteValue::Eighth), marked(2, 1, ring, NoteValue::Eighth),
                marked(1, 0, ring)};
    }
    case SymbolKind::Harmonic:
        return {marked(
            2, 5,
            [](NoteEffects& note) {
                note.harmonic = core::Harmonic{.kind = core::HarmonicKind::Pinch};
            },
            NoteValue::Half)};
    case SymbolKind::Articulation:
        return {marked(2, 5, [](NoteEffects& note) { note.accent = core::Accent::Accent; }),
                marked(2, 7, [](NoteEffects& note) { note.staccato = true; })};
    case SymbolKind::Stroke: {
        Beat down = beatOf(fretted(2, 5));
        down.effects.pickStroke = core::PickStroke::Down;
        Beat up = beatOf(fretted(2, 7));
        up.effects.pickStroke = core::PickStroke::Up;
        return {std::move(down), std::move(up)};
    }
    }
    return {};
}

} // namespace

// Each symbol has a measure of its own, after an empty one that takes the tempo
// a song starts with.
core::Song symbolSong(std::string_view symbol) {
    core::Song song;
    std::vector<std::vector<Beat>> measures;
    for (const SymbolKind kind : notation::kSymbolKinds) {
        if (symbol.empty() || symbol == notation::symbolName(kind)) {
            measures.push_back(beatsWith(kind));
        }
    }
    song.appendMeasures(measures.size() + 1);
    song.addTrack(core::Track(
        "Guitar", core::Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
        {core::Staff(core::Clef::Treble8vb, core::Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.measureHeader(m + 1).timeSignature = core::TimeSignature(2, 4);
        song.track(0).staff(0).measure(m + 1).voices[0].beats = std::move(measures[m]);
    }
    return song;
}

SymbolSample symbolSample(std::string_view symbol, const notation::SymbolDrawings& drawings,
                          const notation::EngravingFont& font) {
    constexpr double kBefore = 1.6;      // staff spaces before the first number
    constexpr double kBeforeWords = 0.4; // and before the words of a symbol
    const core::Song song = symbolSong(symbol);
    const notation::StaffSelection staff{.view = notation::StaffView::Tablature,
                                         .tabRhythm = notation::TabRhythm::Hide,
                                         .drawings = drawings};
    SymbolSample sample{
        .list = notation::layoutSystem(song, std::span(&staff, 1), font, {.firstMeasure = 1})};
    // The words before the first note, "P.M.", are where the line's signs were.
    std::erase_if(sample.list.glyphs, [](const notation::GlyphItem& glyph) {
        return glyph.role == notation::Role::Clef || glyph.role == notation::Role::TimeSignature;
    });
    double first = sample.list.width;
    double last = 0.0;
    double words = sample.list.width;
    for (const notation::TextItem& text : sample.list.texts) {
        if (text.role == notation::Role::FretNumber) {
            first = std::min(first, text.origin.x);
            last = std::max(last, text.origin.x);
        } else if (notation::symbolKind(text.role) && text.align == notation::TextAlign::Left) {
            words = std::min(words, text.origin.x);
        }
    }
    sample.left = std::max(0.0, std::min(first - kBefore, words - kBeforeWords));
    // The line runs on past the edge: no barline to look at.
    sample.right = sample.list.width;
    for (const notation::LineItem& line : sample.list.lines) {
        if (line.role == notation::Role::Barline && line.from.x > last) {
            sample.right = std::min(sample.right, line.from.x - line.thickness);
        }
    }
    return sample;
}

} // namespace ghostnote::app
