// SPDX-License-Identifier: AGPL-3.0-or-later
#include "panel_sample.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "score_document.hpp"
#include "score_painter.hpp"
#include <QPainter>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using core::Beat;
using core::Note;
using core::NoteValue;
using notation::DisplayList;
using notation::Role;

// The measure shown, with what the symbol needs before it: a sign for two
// measures repeats two.
std::size_t shownMeasure(Symbol symbol, std::string_view form) {
    return symbol == Symbol::Simile && form == "2" ? 2 : 1;
}

bool isFretted(SymbolPlayer player) {
    return player == SymbolPlayer::Guitar || player == SymbolPlayer::Bass;
}

// What tablature does not write: shown on the five lines.
bool isOnStaffOnly(Symbol symbol) {
    constexpr std::array kOnStaff{Symbol::Slur, Symbol::Ottava, Symbol::Pedal, Symbol::Fingering,
                                  Symbol::Pluck};
    return std::ranges::contains(kOnStaff, symbol);
}

// Three strings are enough to show one: the numbers stay large.
const core::Tuning& threeStrings() {
    static const core::Tuning kThree{core::Pitch::fromMidi(64), core::Pitch::fromMidi(59),
                                     core::Pitch::fromMidi(55)};
    return kThree;
}

Note fretted(int string, int fret) {
    return Note{.pitch = core::Pitch::fromMidi(threeStrings().midiAt(string, fret)),
                .position = core::FretPosition{.string = static_cast<std::int8_t>(string),
                                               .fret = static_cast<std::int8_t>(fret)}};
}

struct Beats {
    std::vector<Beat> beats{};
    /// Which of them take the symbol, from the first to the last.
    std::size_t first = 0;
    std::size_t last = 0;
};

// The notes a symbol is shown on: one, two when it joins them, or a chord.
Beats beatsFor(Symbol symbol, std::string_view form, SymbolPlayer player) {
    const bool strings = isFretted(player);
    const auto beat = [&](std::vector<int> steps, NoteValue value = NoteValue::Quarter) {
        Beat made{.duration = core::Duration(value)};
        for (const int step : steps) {
            // On the staff the frets are semitones over the second string.
            made.notes.push_back(strings ? fretted(2, step)
                                         : Note{.pitch = core::Pitch::fromMidi(64 + step)});
        }
        return made;
    };
    const auto one = [&](std::vector<int> steps) {
        return Beats{.beats = {beat(std::move(steps), NoteValue::Half)}};
    };
    const auto many = [&](std::vector<int> steps, std::size_t first, std::size_t last) {
        Beats made{.first = first, .last = last};
        for (const int step : steps) {
            made.beats.push_back(beat({step}));
        }
        return made;
    };
    switch (symbol) {
    case Symbol::Tie:
        return many({7, 7}, 1, 1);
    case Symbol::Legato:
        return many({5, 7}, 1, 1);
    case Symbol::Slide:
        return many({5, 9}, 0, 0);
    case Symbol::Slur:
        return many({5, 7}, 0, 0);
    case Symbol::PalmMute:
        if (isPalmRamp(symbol, form)) {
            return Beats{.beats = std::vector<Beat>(4, beat({5}, NoteValue::Eighth)), .last = 3};
        }
        return many({5, 7}, 0, 1);
    case Symbol::LetRing:
    case Symbol::Crescendo:
    case Symbol::Diminuendo:
    case Symbol::Ottava:
        return many({5, 7}, 0, 1);
    case Symbol::Pedal:
        return form == "change" ? many({5, 7}, 1, 1) : many({5, 7}, 0, 0);
    case Symbol::Breath:
    case Symbol::Caesura:
        return many({5, 7}, 0, 0);
    case Symbol::Harmonic:
        return one({form == "natural" ? 12 : 7});
    case Symbol::Strum:
    case Symbol::Rasgueado:
    case Symbol::Arpeggio: {
        if (!strings) {
            return one({0, 3, 7});
        }
        Beat chord{.duration = core::Duration(NoteValue::Half)};
        chord.notes = {fretted(1, 5), fretted(2, 5), fretted(3, 5)};
        return {.beats = {std::move(chord)}};
    }
    default:
        return one({7});
    }
}

int drumFor(Symbol symbol, std::string_view form) {
    constexpr int kHat = 42;
    constexpr int kSnareDrum = 38;
    constexpr int kRide = 51;
    constexpr int kCrash = 49;
    switch (symbol) {
    case Symbol::HiHat:
        return kHat;
    case Symbol::Cymbal:
        return form == "bell" ? kRide : kCrash;
    case Symbol::LetRing:
        return kCrash;
    default:
        return kSnareDrum;
    }
}

// The lane of the first note at `caret`, for its symbols to be on.
int laneOf(const Beat& beat) {
    const auto pieces = core::drumPieces();
    const auto found =
        std::ranges::find(pieces, core::drumLaneKey(beat.notes.front()), &core::DrumPiece::key);
    return found == pieces.end() ? 1 : static_cast<int>(found - pieces.begin()) + 1;
}

// What the notes are made of; the rest is the symbol. When the symbol changes
// the note itself, a number in brackets or another head, that is it.
bool isOfNotes(Role role, Symbol symbol) {
    switch (role) {
    case Role::FretNumber:
    case Role::Notehead:
        return symbol != Symbol::DeadNote && symbol != Symbol::Ghost &&
               symbol != Symbol::Harmonic && symbol != Symbol::HiHat && symbol != Symbol::Snare &&
               symbol != Symbol::Cymbal;
    case Role::LedgerLine:
    case Role::Accidental:
    case Role::Dot:
    case Role::Stem:
    case Role::Flag:
    case Role::Beam:
    case Role::Barline:
        return true;
    default:
        return false;
    }
}

struct Window {
    double left = std::numeric_limits<double>::max();
    double right = std::numeric_limits<double>::lowest();
    double top = std::numeric_limits<double>::max();
    double bottom = std::numeric_limits<double>::lowest();

    void add(double x0, double y0, double x1, double y1) {
        left = std::min({left, x0, x1});
        right = std::max({right, x0, x1});
        top = std::min({top, y0, y1});
        bottom = std::max({bottom, y0, y1});
    }
    [[nodiscard]] bool isEmpty() const { return left > right; }
};

void addInk(Window& window, const DisplayList& list, const notation::EngravingFont& font) {
    for (const notation::GlyphItem& glyph : list.glyphs) {
        const notation::BoundingBox& box = font.metrics(glyph.glyph).box;
        window.add(glyph.origin.x + box.southWest.x * glyph.scale,
                   glyph.origin.y - box.southWest.y * glyph.scale,
                   glyph.origin.x + box.northEast.x * glyph.scale,
                   glyph.origin.y - box.northEast.y * glyph.scale);
    }
    for (const notation::LineItem& line : list.lines) {
        window.add(line.from.x, line.from.y, line.to.x, line.to.y);
    }
    for (const notation::TextItem& text : list.texts) {
        constexpr double kAscent = 0.75;
        constexpr double kDescent = 0.1;
        const double wide = notation::textWidth(text.text, text.size, text.face);
        const double left = text.origin.x - (text.align == notation::TextAlign::Left     ? 0.0
                                             : text.align == notation::TextAlign::Centre ? wide / 2
                                                                                         : wide);
        window.add(left, text.origin.y - text.size * kAscent, left + wide,
                   text.origin.y + text.size * kDescent);
    }
    for (const notation::CurveItem& curve : list.curves) {
        // A cubic reaches three quarters of the way to its controls.
        const auto middle = [](double a, double b, double c, double d) {
            return (a + 3 * b + 3 * c + d) / 8;
        };
        window.add(curve.from.x, curve.from.y, curve.to.x, curve.to.y);
        const double y = middle(curve.from.y, curve.control1.y, curve.control2.y, curve.to.y);
        window.add(curve.from.x, y, curve.to.x, y);
    }
    for (const notation::PolygonItem& polygon : list.polygons) {
        for (const notation::Point& point : polygon.points) {
            window.add(point.x, point.y, point.x, point.y);
        }
    }
}

} // namespace

bool hasSample(Symbol symbol) noexcept {
    switch (symbol) {
    case Symbol::SystemBreak:
    case Symbol::PageBreak:
    case Symbol::KeepWith:
    case Symbol::Text:
    case Symbol::Lyrics:
    case Symbol::Chord:
    case Symbol::Measure:
    case Symbol::Section:
    case Symbol::MeasureBefore:
    case Symbol::MeasureAfter:
    case Symbol::RemoveMeasure:
        return false;
    default:
        return true;
    }
}

core::Song panelSong(Symbol symbol, std::string_view form, int amount, SymbolPlayer player) {
    // General MIDI's program that makes the catalogue see the same player.
    constexpr std::array<int, kSymbolPlayerCount> kPrograms{25, 33, 0, 40, 73, 52, 0};
    const bool drums = player == SymbolPlayer::Drums;
    core::Song song;
    const std::size_t shown = shownMeasure(symbol, form);
    song.appendMeasures(shown + 2);
    core::Instrument instrument{.name = "", .midiProgram = 0};
    instrument.kind = drums                          ? core::InstrumentKind::Percussion
                      : isFretted(player)            ? core::InstrumentKind::Fretted
                      : player == SymbolPlayer::Keys ? core::InstrumentKind::Keyboard
                                                     : core::InstrumentKind::Pitched;
    instrument.midiProgram = kPrograms[static_cast<std::size_t>(player)];
    song.addTrack(core::Track(
        "", instrument,
        {isFretted(player) ? core::Staff(core::Clef::Treble, threeStrings())
                           : core::Staff(drums ? core::Clef::Percussion : core::Clef::Treble)}));
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.measureHeader(m).timeSignature = core::TimeSignature(2, 4);
    }
    const bool measure = kSymbolCount > static_cast<std::size_t>(symbol) &&
                         symbolEntry(symbol, player).scope == SymbolScope::Measure;
    Beats made = measure ? Beats{} : beatsFor(symbol, form, player);
    if (drums) {
        for (Beat& beat : made.beats) {
            beat.notes.clear();
        }
    }
    song.track(0).staff(0).measure(shown).voices[0].beats = std::move(made.beats);
    const auto run = [&song](core::Entry entry) {
        if (entry.command) {
            entry.command->apply(song);
        }
    };
    core::Caret caret{.measure = shown};
    caret.string = isFretted(player) ? 2 : 1;
    // Read anew each time: an edit writes the measure again.
    const auto beats = [&song, shown]() -> const std::vector<Beat>& {
        return song.track(0).staff(0).measure(shown).voices[0].beats;
    };
    if (drums && !measure) {
        for (caret.beat = 0; caret.beat < beats().size(); ++caret.beat) {
            run(core::enterDrum(song, caret, beats()[caret.beat].duration, drumFor(symbol, form),
                                false));
        }
    }
    if (symbol == Symbol::Dynamic) {
        // Only a change of loudness is written: the measure before is played otherwise.
        std::vector<Beat> before = beats();
        for (Beat& beat : before) {
            for (Note& note : beat.notes) {
                note.effects.dynamic = form == "p" ? core::Dynamic::F : core::Dynamic::P;
            }
        }
        song.track(0).staff(0).measure(shown - 1).voices[0].beats = std::move(before);
    }
    if (isPalmRamp(symbol, form)) {
        std::vector<core::Caret> over;
        for (caret.beat = made.first; caret.beat <= made.last; ++caret.beat) {
            over.push_back(caret);
        }
        run(rampedPalm(song, over, form));
        return song;
    }
    for (caret.beat = made.first; caret.beat <= made.last; ++caret.beat) {
        if (drums && !measure) {
            caret.string = laneOf(beats()[caret.beat]);
        }
        run(CaretSymbols(song, caret, core::LayoutScope{}).put(symbol, form, amount));
    }
    return song;
}

Phrase panelPhrase(Symbol symbol, std::string_view form, int amount, SymbolPlayer player,
                   const core::Instrument& instrument) {
    constexpr double kBeats = 100.0; // a minute
    constexpr double kMeasure = 2 * 60.0 / kBeats;
    constexpr double kBefore = 0.3; // for what starts before the beat
    constexpr int kBassDown = 24;   // its drawing has a guitar's strings
    const core::Song drawn = panelSong(symbol, form, amount, player);
    core::Song song;
    song.appendMeasures(drawn.measureCount());
    song.setStartTempo(core::Tempo(kBeats));
    song.addTrack(core::Track("", instrument, {drawn.track(0).staff(0)}));
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.measureHeader(m) = drawn.measureHeader(m);
        if (player != SymbolPlayer::Bass) {
            continue;
        }
        const auto lower = [](std::vector<Note>& notes) {
            for (Note& note : notes) {
                note.pitch = core::Pitch::fromMidi(note.pitch.midiNumber() - kBassDown);
            }
        };
        for (Beat& beat : song.track(0).staff(0).measure(m).voices[0].beats) {
            lower(beat.notes);
            for (core::Grace& grace : beat.graces) {
                lower(grace.notes);
            }
        }
    }
    const auto shown = static_cast<double>(shownMeasure(symbol, form));
    // A sign that repeats what comes before it is heard after that.
    const double from = symbol == Symbol::Simile ? 0.0 : kMeasure * shown - kBefore;
    return {.song = std::make_shared<const core::Song>(std::move(song)),
            .from = from,
            .to = kMeasure * (shown + (symbol == Symbol::Simile && shown > 1 ? 2 : 1))};
}

std::optional<Phrase> beatPhrase(const core::Song& song, const core::Caret& caret, bool counted) {
    if (!core::hasCaret(song)) {
        return std::nullopt;
    }
    const core::Track& track = song.track(caret.track);
    const core::Staff& staff = track.staff(caret.staff);
    const std::vector<Beat>& beats = staff.measure(caret.measure).voices[caret.voice].beats;
    if (caret.beat >= beats.size() || beats[caret.beat].notes.empty()) {
        return std::nullopt;
    }
    Beat beat = beats[caret.beat];
    beat.graces.clear();
    for (Note& note : beat.notes) { // nothing comes before it here
        note.effects.tiedFromPrevious = false;
        note.effects.legatoFromPrevious = false;
    }
    const core::Tempo tempo = song.tempoAt(caret.measure);
    const double lasts = tempo.secondsFor(beat.duration.length());
    const double quarter = tempo.secondsFor(core::Fraction(1, 4));
    core::Song alone;
    alone.appendMeasures(4);
    alone.setStartTempo(tempo);
    alone.addTrack(core::Track("", track.instrument(),
                               {core::Staff(staff.clef(), staff.tuning(), staff.capo())}));
    alone.track(0).staff(0).measure(1).voices[0].beats = {std::move(beat)};
    const double start = 4 * quarter; // of the second measure, in 4/4
    return Phrase{.song = std::make_shared<const core::Song>(std::move(alone)),
                  .from = start - (counted ? quarter * 1.02 : 0.0),
                  .to = start + (counted ? std::max(lasts, quarter * 1.5) : lasts),
                  .counted = counted};
}

PanelSample panelSample(Symbol symbol, std::string_view form, int amount, SymbolPlayer player,
                        const notation::EngravingFont& font) {
    // As the prototype of the panel measured them: a window this large on the
    // staff shows a note and what is over it.
    constexpr double kWidth = 11.0;
    constexpr double kHeight = 6.4;
    constexpr double kOverTab = 2.9; // of the window, over the first line
    constexpr double kOverStaff = 1.3;
    constexpr double kAir = 0.25;
    const core::Song song = panelSong(symbol, form, amount, player);
    const bool tablature = isFretted(player) && !isOnStaffOnly(symbol);
    const notation::StaffSelection view{.view = tablature ? notation::StaffView::Tablature
                                                          : notation::StaffView::Standard,
                                        .tabRhythm = notation::TabRhythm::Hide};
    DisplayList list = notation::layoutSystem(song, std::span(&view, 1), font);

    PanelSample sample;
    const notation::StaffBox& staff = list.staves.front();
    sample.lines = staff.lines;
    sample.lineGap = staff.lines > 1 ? staff.height / static_cast<double>(staff.lines - 1) : 1.0;
    for (const notation::LineItem& line : list.lines) {
        if (line.role == Role::StaffLine) {
            sample.lineThickness = line.thickness;
            break;
        }
    }
    const bool ofMeasure = symbolEntry(symbol, player).scope == SymbolScope::Measure;
    const std::size_t measureShown = shownMeasure(symbol, form);
    const notation::MeasureBox& box = list.measures.at(measureShown);
    const double boxRight = box.x + box.width;
    // A barline belongs to the measure it closes, a repeat that opens one is
    // drawn where the measure starts.
    const auto shown = [&](Role role, std::uint32_t measure, double x) {
        switch (role) {
        case Role::StaffLine:
        case Role::Clef:
        case Role::KeySignature:
        case Role::TimeSignature:
        case Role::Rest:
        case Role::MeasureNumber:
        case Role::TrackName:
            return false;
        case Role::Barline:
        case Role::Repeat:
            return ofMeasure && x > box.x - 2.0 && x < boxRight + 2.0;
        default:
            return measure == measureShown;
        }
    };
    // The bar a measure's symbol is on: the others are only its measure.
    const auto isMark = [&](Role role, double x) {
        if (role != Role::Barline) {
            return !isOfNotes(role, symbol);
        }
        return symbol == Symbol::RepeatStart                                    ? x < box.x + 1.0
               : symbol == Symbol::RepeatEnd || symbol == Symbol::DoubleBarline ? x > boxRight - 1.0
                                                                                : false;
    };
    const auto share = [&](auto& from, auto& notes, auto& marks, auto place, auto role,
                           auto isSmall) {
        for (auto& item : from) {
            if (!shown(role(item), item.measure, place(item))) {
                continue;
            }
            const bool grace = symbol == Symbol::Grace && isSmall(item);
            (grace || isMark(role(item), place(item)) ? marks : notes).push_back(std::move(item));
        }
    };
    const auto roleOf = [](const auto& item) {
        return item.role;
    };
    const auto never = [](const auto&) {
        return false;
    };
    share(
        list.glyphs, sample.notes.glyphs, sample.marks.glyphs,
        [](const notation::GlyphItem& at) { return at.origin.x; }, roleOf,
        [](const notation::GlyphItem& at) { return at.scale < 0.95; });
    double number = 0.0; // the size of a fret number; a grace's is smaller
    for (const notation::TextItem& text : list.texts) {
        if (text.role == Role::FretNumber) {
            number = std::max(number, text.size);
        }
    }
    share(
        list.texts, sample.notes.texts, sample.marks.texts,
        [](const notation::TextItem& at) { return at.origin.x; }, roleOf,
        [number](const notation::TextItem& at) { return at.size < number * 0.95; });
    share(
        list.lines, sample.notes.lines, sample.marks.lines,
        [](const notation::LineItem& at) { return at.from.x; }, roleOf, never);
    share(
        list.beams, sample.notes.beams, sample.marks.beams,
        [](const notation::BeamItem& at) { return at.left.x; },
        [](const notation::BeamItem&) { return Role::Beam; }, never);
    share(
        list.curves, sample.notes.curves, sample.marks.curves,
        [](const notation::CurveItem& at) { return at.from.x; }, roleOf, never);
    share(
        list.polygons, sample.notes.polygons, sample.marks.polygons,
        [](const notation::PolygonItem& at) {
            return at.points.empty() ? 0.0 : at.points.front().x;
        },
        roleOf, never);

    Window ink;
    addInk(ink, sample.marks, font);
    addInk(ink, sample.notes, font);
    if (ink.isEmpty()) {
        ink.add(box.x, 0.0, boxRight, staff.height);
    }
    const double middle = symbol == Symbol::RepeatStart ? box.x + kWidth / 5
                          : symbol == Symbol::RepeatEnd || symbol == Symbol::DoubleBarline
                              ? boxRight - kWidth / 5
                              : (ink.left + ink.right) / 2;
    sample.width = std::max(kWidth, ink.right - ink.left + 2 * kAir);
    sample.height = std::max(kHeight, ink.bottom - ink.top + 2 * kAir);
    sample.left = middle - sample.width / 2;
    sample.top = tablature ? -kOverTab : -kOverStaff;
    sample.top = std::max(sample.top, ink.bottom + kAir - sample.height);
    sample.top = std::min(sample.top, ink.top - kAir);
    // Past both sides, but where a repeat opens or closes the music.
    sample.lineLeft = symbol == Symbol::RepeatStart ? box.x - 0.8 : sample.left - kWidth;
    sample.lineRight =
        symbol == Symbol::RepeatEnd ? boxRight + 0.8 : sample.left + sample.width + kWidth;
    return sample;
}

PanelSampleItem::PanelSampleItem(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
}

void PanelSampleItem::redraw() {
    update();
    emit sampleChanged();
}

void PanelSampleItem::set(QColor& member, const QColor& value) {
    if (member != value) {
        member = value;
        update();
        emit coloursChanged();
    }
}

void PanelSampleItem::setSymbol(PanelSymbolState* symbol) {
    if (symbol_ == symbol) {
        return;
    }
    if (symbol_) {
        disconnect(symbol_, nullptr, this, nullptr);
    }
    symbol_ = symbol;
    if (symbol_) {
        // Another player draws it on another staff.
        connect(symbol_, &PanelSymbolState::described, this, &PanelSampleItem::redraw);
    }
    redraw();
}

void PanelSampleItem::setForm(const QString& form) {
    if (form_ != form) {
        form_ = form;
        redraw();
    }
}

void PanelSampleItem::setAmount(int amount) {
    if (amount_ != amount) {
        amount_ = amount;
        redraw();
    }
}

bool PanelSampleItem::draws(PanelSymbolState* symbol) {
    return symbol != nullptr && hasSample(symbol->symbol());
}

void PanelSampleItem::paint(QPainter* painter) {
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (font == nullptr || !draws(symbol_) || width() <= 0.0 || height() <= 0.0) {
        return;
    }
    const std::string form = form_.toStdString();
    if (!symbol_->entry().formNamed(form)) {
        return; // between two players, whose forms are not the same
    }
    const PanelSample sample =
        panelSample(symbol_->symbol(), form, amount_, symbol_->player(), *font);
    const double scale = std::min(width() / sample.width, height() / sample.height);
    painter->setClipRect(QRectF(0.0, 0.0, width(), height()));
    painter->translate((width() - sample.width * scale) / 2 - sample.left * scale,
                       (height() - sample.height * scale) / 2 - sample.top * scale);
    painter->setPen(Qt::NoPen);
    painter->setBrush(staff_);
    for (std::size_t line = 0; line < sample.lines; ++line) {
        const double y = static_cast<double>(line) * sample.lineGap;
        painter->drawRect(QRectF(sample.lineLeft * scale, (y - sample.lineThickness / 2) * scale,
                                 (sample.lineRight - sample.lineLeft) * scale,
                                 sample.lineThickness * scale));
    }
    ScoreDocument::painter().paint(*painter, sample.notes, scale,
                                   ScoreColours{.paper = paper_, .ink = notes_, .staff = staff_});
    ScoreDocument::painter().paint(*painter, sample.marks, scale,
                                   ScoreColours{.paper = paper_, .ink = mark_, .staff = mark_});
}

} // namespace ghostnote::app
