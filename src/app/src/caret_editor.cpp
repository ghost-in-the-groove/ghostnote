// SPDX-License-Identifier: AGPL-3.0-or-later
#include "caret_editor.hpp"

#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/voice_dynamic.hpp>

#include "failure_text.hpp"
#include "score_common.hpp"
#include <QChar>
#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

// The context the editor's names are translated in: its own.
constexpr char kContext[] = "ghostnote::app::CaretEditor";

// The note effects, in core::NoteEffect order, and their keys (ADR-0038):
// letters A to G type note names, so the effects take others.
struct EffectKey {
    const char* name;
    char16_t key;
    // English words that also find it, whatever the language of its name.
    const char* words;
};
constexpr std::array<EffectKey, CaretEditor::kEffectCount> kEffects{{
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Tie"), u'T', "tie"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Hammer-on or pull-off"), u'H',
     "hammer-on pull-off H/P legato"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Slide"), u'S', "slide"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Bend"), u'U', "bend"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Vibrato"), u'V', "vibrato"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Palm mute"), u'P', "palm mute P.M."},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Dead note"), u'X', "dead note muted x"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Let ring"), u'L', "let ring"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Natural harmonic"), u'N',
     "natural harmonic N.H."},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Ghost note"), u'O',
     "ghost note parentheses"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Accent"), u'>', "accent"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Staccato"), u'\'', "staccato"},
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Tenuto"), u'_', "tenuto"}, // ADR-0088
    {QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Staccatissimo"), u'"',
     "staccatissimo"}, // ADR-0094
}};
static_assert(std::ranges::none_of(kEffects,
                                   [](const EffectKey& effect) { return effect.name == nullptr; }),
              "every core::NoteEffect needs a name and a key here");

// The kit pieces of drum entry, by their names in ghostnote_core.
constexpr std::array kDrumPieceNames{
    Translation{"Crash cymbal", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Crash cymbal")},
    Translation{"Closed hi-hat", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Closed hi-hat")},
    Translation{"Open hi-hat", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Open hi-hat")},
    Translation{"Ride cymbal", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Ride cymbal")},
    Translation{"Ride bell", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Ride bell")},
    Translation{"High tom", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "High tom")},
    Translation{"Mid tom", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Mid tom")},
    Translation{"Snare", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Snare")},
    Translation{"Side stick", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Side stick")},
    Translation{"Floor tom", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Floor tom")},
    Translation{"Bass drum", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Bass drum")},
    Translation{"Hi-hat pedal", QT_TRANSLATE_NOOP("ghostnote::app::CaretEditor", "Hi-hat pedal")},
};

} // namespace

CaretEditor::CaretEditor(QObject* parent) : QObject(parent) {}

void CaretEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        // The document says so when the caret moves and when the song under
        // it changes: either way, what is at the caret may be something else.
        connect(document_, &ScoreDocument::caretChanged, this, &CaretEditor::caretChanged);
    }
    emit documentChanged();
    emit caretChanged();
}

QString CaretEditor::caretStatus() const {
    if (!editing()) {
        return {};
    }
    const core::Song& song = edited();
    QStringList parts;
    if (document_->session().hasSelection()) {
        const int first = document_->selectionFirst() + 1;
        const int last = document_->selectionLast() + 1;
        parts.append(first == last ? tr("Measure %1 selected").arg(first)
                                   : tr("Measures %1-%2 selected").arg(first).arg(last));
    }
    parts.append(tr("Measure %1").arg(where().measure + 1));
    const core::Measure& measure =
        song.track(where().track).staff(where().staff).measure(where().measure);
    int occupiedVoices = 0;
    for (const core::Voice& voice : measure.voices) {
        if (!voice.isEmpty()) {
            ++occupiedVoices;
        }
    }
    if (where().voice > 0 || occupiedVoices > 1) {
        parts.append(tr("Voice %1").arg(where().voice + 1));
    }
    parts.append(core::onFreeSlot(song, where()) ? tr("New beat")
                                                 : tr("Beat %1").arg(where().beat + 1));
    if (const QString chord = caretChord(); !chord.isEmpty()) {
        parts.append(tr("Chord %1").arg(chord)); // the beat's, before its notes
    }
    if (const QString text = caretText(); !text.isEmpty()) {
        parts.append(tr("\u201C%1\u201D").arg(text));
    }
    if (caretFretted()) {
        parts.append(tr("String %1").arg(where().string));
        if (const auto fret = fretAtCaret()) {
            parts.append(tr("Fret %1").arg(*fret));
        }
    }
    if (caretOnDrums()) {
        parts.append(laneName(where().string));
    }
    QStringList names;
    for (const core::Pitch& pitch : pitchesAtCaret()) {
        names.append(pitchText(pitch));
    }
    if (!names.isEmpty() && caretPitched()) {
        parts.append(names.join(QLatin1Char(' ')));
    }
    const int effects = caretEffects();
    const core::NoteEffects fx = noteEffectsAtCaret();
    if (fx.slideIn != core::SlideIn::None) {
        parts.append(slideInName(static_cast<int>(fx.slideIn)));
    }
    for (int effect = 0; effect < kEffectCount; ++effect) {
        if ((effects & (1 << effect)) == 0) {
            continue;
        }
        // Effects of several kinds say which (ADR-0055, ADR-0058).
        switch (static_cast<core::NoteEffect>(effect)) {
        case core::NoteEffect::Bend:
            parts.append(bendName(caretBendForm(), caretBendCents()));
            break;
        case core::NoteEffect::Slide:
            parts.append(slideOutName(static_cast<int>(fx.slideOut)));
            break;
        case core::NoteEffect::Harmonic:
            parts.append(harmonicName(static_cast<int>(fx.harmonic.kind)));
            break;
        case core::NoteEffect::Vibrato:
            parts.append(fx.vibrato == core::Vibrato::Wide ? tr("Wide vibrato")
                                                           : effectName(effect));
            break;
        case core::NoteEffect::Accent:
            parts.append(fx.accent == core::Accent::Marcato ? tr("Marcato") : effectName(effect));
            break;
        default:
            parts.append(effectName(effect));
            break;
        }
    }
    if (fx.trill.isTrill()) {
        parts.append(tr("Trill"));
    }
    switch (fx.ornament) {
    case core::Ornament::Mordent:
        parts.append(tr("Mordent"));
        break;
    case core::Ornament::UpperMordent:
        parts.append(tr("Upper mordent"));
        break;
    case core::Ornament::Turn:
        parts.append(tr("Turn"));
        break;
    case core::Ornament::InvertedTurn:
        parts.append(tr("Inverted turn"));
        break;
    case core::Ornament::None:
        break;
    }
    const auto latin = [](std::string_view text) {
        return QLatin1StringView(text.data(), static_cast<qsizetype>(text.size()));
    };
    if (fx.fingering != core::Finger::None) {
        parts.append(tr("Finger %1").arg(latin(core::fingeringText(fx.fingering, caretFretted()))));
    }
    if (fx.pluck != core::Finger::None) {
        parts.append(tr("Plucked with %1").arg(latin(core::pluckText(fx.pluck))));
    }
    if (fx.sticking != core::Sticking::None) {
        parts.append(fx.sticking == core::Sticking::Right ? tr("Right hand") : tr("Left hand"));
    }
    // Then the beat's own effects.
    const core::BeatEffects beat = beatEffectsAtCaret();
    if (beat.strum != core::Strum::None) {
        const bool down = beat.strum == core::Strum::Down;
        switch (beat.strumStyle) {
        case core::StrumStyle::Brush:
            parts.append(down ? tr("Strum down") : tr("Strum up"));
            break;
        case core::StrumStyle::Arpeggio: // named for where the notes go
            parts.append(down ? tr("Arpeggio up") : tr("Arpeggio down"));
            break;
        case core::StrumStyle::Rasgueado:
            parts.append(tr("Rasgueado"));
            break;
        }
    }
    switch (beat.pickScrape) {
    case core::PickScrape::Down:
        parts.append(tr("Pick scrape down"));
        break;
    case core::PickScrape::Up:
        parts.append(tr("Pick scrape up"));
        break;
    case core::PickScrape::None:
        break;
    }
    if (beat.golpe) {
        parts.append(tr("Golpe"));
    }
    if (beat.buzzRoll) {
        parts.append(tr("Buzz roll"));
    }
    if (beat.pizzicato != core::Pizzicato::None) {
        parts.append(beat.pizzicato == core::Pizzicato::Pizzicato ? tr("Pizzicato") : tr("Arco"));
    }
    if (beat.barVibrato != core::Vibrato::None) {
        parts.append(tr("Vibrato with the whammy bar"));
    }
    switch (beat.fade) {
    case core::Fade::In:
        parts.append(tr("Fade in"));
        break;
    case core::Fade::Out:
        parts.append(tr("Fade out"));
        break;
    case core::Fade::Swell:
        parts.append(tr("Volume swell"));
        break;
    case core::Fade::None:
        break;
    }
    if (beat.stress != core::Stress::None) {
        parts.append(latin(core::nameOf(beat.stress))); // "sf", "sfz" or "fp"
    }
    if (const int stroke = caretPickStroke(); stroke != 0) {
        parts.append(stroke == 1 ? tr("Down stroke") : tr("Up stroke"));
    }
    if (const int tremolo = caretTremolo(); tremolo != 0) {
        parts.append(tr("Tremolo picking 1/%1").arg(tremolo));
    }
    if (const int whammy = caretWhammyForm(); whammy != 0) {
        parts.append(whammyName(whammy, caretWhammyCents()));
    }
    if (const int technique = caretBassTechnique(); technique != 0) {
        parts.append(bassTechniqueName(technique));
    }
    if (const int hairpin = caretHairpin(); hairpin != 0) {
        parts.append(hairpin == static_cast<int>(core::Hairpin::Crescendo) ? tr("Crescendo")
                                                                           : tr("Diminuendo"));
    }
    switch (static_cast<core::Fermata>(caretFermata())) {
    case core::Fermata::Short:
        parts.append(tr("Short fermata"));
        break;
    case core::Fermata::Normal:
        parts.append(tr("Fermata"));
        break;
    case core::Fermata::Long:
        parts.append(tr("Long fermata"));
        break;
    case core::Fermata::None:
        break;
    }
    if (const auto ottava = core::enumFromIndex<core::Ottava>(caretOttava());
        ottava && *ottava != core::Ottava::None) {
        parts.append(tr("Octave line %1").arg(latin(core::nameOf(*ottava)))); // "8va"...
    }
    if (caretSlur()) {
        parts.append(tr("Slur"));
    }
    if (const int pedal = caretPedal(); pedal != 0) {
        parts.append(pedal == static_cast<int>(core::Pedal::Change) ? tr("Pedal change")
                                                                    : tr("Sustain pedal"));
    }
    if (const int breath = caretBreath(); breath != 0) {
        parts.append(breath == static_cast<int>(core::Breath::Caesura) ? tr("Caesura")
                                                                       : tr("Breath mark"));
    }
    if (const int wah = caretWah(); wah != 0) {
        parts.append(wah == static_cast<int>(core::Wah::Open) ? tr("Wah open") : tr("Wah closed"));
    }
    if (caretGraceNotes() > 0) {
        parts.append(tr("Grace notes"));
    }
    return parts.join(QStringLiteral(" · "));
}

bool CaretEditor::caretFretted() const {
    return editedSong() != nullptr && onStrings(edited(), where());
}

std::optional<int> CaretEditor::fretAtCaret() const {
    if (!editing() || core::onFreeSlot(edited(), where())) {
        return std::nullopt;
    }
    const core::Beat& beat = edited()
                                 .track(where().track)
                                 .staff(where().staff)
                                 .measure(where().measure)
                                 .voices.at(where().voice)
                                 .beats.at(where().beat);
    for (const core::Note& note : beat.notes) {
        if (note.position && note.position->string == where().string) {
            return note.position->fret;
        }
    }
    return std::nullopt;
}

std::vector<core::Pitch> CaretEditor::pitchesAtCaret() const {
    std::vector<core::Pitch> pitches;
    if (!editing() || core::onFreeSlot(edited(), where())) {
        return pitches;
    }
    const bool fretted = caretFretted();
    const core::Beat& beat = edited()
                                 .track(where().track)
                                 .staff(where().staff)
                                 .measure(where().measure)
                                 .voices.at(where().voice)
                                 .beats.at(where().beat);
    for (const core::Note& note : beat.notes) {
        if (!fretted || (note.position && note.position->string == where().string)) {
            pitches.push_back(note.pitch);
        }
    }
    std::ranges::sort(pitches, {}, &core::Pitch::midiNumber);
    return pitches;
}

bool CaretEditor::caretPitched() const {
    if (editedSong() == nullptr || where().track >= edited().trackCount()) {
        return false;
    }
    const core::Track& track = edited().track(where().track);
    return track.instrument().kind != core::InstrumentKind::Percussion &&
           where().staff < track.staffCount() &&
           track.staff(where().staff).clef() != core::Clef::Percussion;
}

bool CaretEditor::caretOnDrums() const {
    return editedSong() != nullptr && onDrumStaff(edited(), where());
}

QString CaretEditor::pitchText(const core::Pitch& pitch) {
    constexpr std::string_view kLetters = "CDEFGAB";
    QString text(QChar::fromLatin1(kLetters[static_cast<std::size_t>(pitch.step())]));
    for (int i = 0; i < pitch.alter(); ++i) {
        text += QChar(0x266F);
    }
    for (int i = 0; i > pitch.alter(); --i) {
        text += QChar(0x266D);
    }
    return text + QString::number(pitch.octave());
}

QString CaretEditor::laneName(int lane) {
    const auto pieces = core::drumPieces();
    if (lane < 1 || lane > static_cast<int>(pieces.size())) {
        return {};
    }
    const std::string_view name = pieces[static_cast<std::size_t>(lane - 1)].name;
    return translated(kContext, kDrumPieceNames, name, name);
}

void CaretEditor::deleteAtCaret() {
    runEntry([this](const core::Song& song) { return core::deleteAtCaret(song, where()); });
}

void CaretEditor::deleteBeat() {
    runEntry([this](const core::Song& song) { return core::deleteBeat(song, where()); });
}

void CaretEditor::insertRest() {
    runEntry([this](const core::Song& song) {
        return core::insertRest(song, where(), inputDuration());
    });
}

void CaretEditor::typeNoteName(int step, bool addToChord) {
    if (step < 0 || step > 6) {
        return;
    }
    runEntry([this, step, addToChord](const core::Song& song) {
        return core::enterPitch(song, where(), static_cast<core::Step>(step), inputDuration(),
                                addToChord ? core::PitchMode::AddToChord : core::PitchMode::Replace,
                                document_->session().typing());
    });
}

void CaretEditor::putWritten(int written, bool addToChord) {
    runEntry([this, written, addToChord](const core::Song& song) {
        return core::enterWritten(song, where(), written, inputDuration(),
                                  addToChord ? core::PitchMode::AddToChord
                                             : core::PitchMode::Replace,
                                  document_->session().typing());
    });
}

void CaretEditor::shiftPitch(int semitones) {
    runEntry([this, semitones](const core::Song& song) {
        return core::shiftPitch(song, where(), semitones);
    });
}

void CaretEditor::moveToString(bool up) {
    runEntry([this, up](const core::Song& song) {
        return core::moveToString(song, where(),
                                  up ? core::CaretMove::StringUp : core::CaretMove::StringDown);
    });
}

void CaretEditor::toggleDrum() {
    runEntry([this](const core::Song& song) {
        return core::toggleDrum(song, where(), inputDuration());
    });
}

void CaretEditor::toggleInstrumentNote(int string, int fret, int midi) {
    runEntry([this, string, fret, midi](const core::Song& song) -> core::Entry {
        core::Caret caret = core::clampCaret(song, where());
        const core::Track& track = song.track(caret.track);
        if (track.instrument().kind == core::InstrumentKind::Percussion) {
            return core::Entry{.command = nullptr, .caret = caret};
        }
        const core::Staff& staff = track.staff(caret.staff);
        if (staff.clef() == core::Clef::Percussion ||
            staff.measure(caret.measure).repeat != core::MeasureRepeat::None) {
            return core::Entry{.command = nullptr, .caret = caret};
        }

        core::Measure updatedMeasure = staff.measure(caret.measure);
        std::vector<core::Beat>& beats = updatedMeasure.voices.at(caret.voice).beats;
        const bool onFree = caret.beat >= beats.size();
        const core::KeySignature& key = song.measureHeader(caret.measure).keySignature;

        auto clearNextTie = [&](int targetString, int targetMidi, bool fretted) {
            if (onFree || caret.beat + 1 >= beats.size()) {
                return;
            }
            for (core::Note& nextNote : beats[caret.beat + 1].notes) {
                if (fretted) {
                    if (nextNote.position && nextNote.position->string == targetString) {
                        nextNote.effects.tiedFromPrevious = false;
                    }
                } else if (nextNote.pitch.midiNumber() == targetMidi) {
                    nextNote.effects.tiedFromPrevious = false;
                }
            }
        };

        if (staff.isFretted()) {
            const core::Tuning* tuning = staff.tuningAt(caret.measure);
            if (tuning == nullptr || string < 1 || string > tuning->stringCount() || fret < 0 ||
                staff.capo() + fret > core::Tuning::kMaxFret) {
                return core::Entry{.command = nullptr, .caret = caret};
            }
            caret.string = string;

            if (!onFree) {
                std::vector<core::Note>& notes = beats[caret.beat].notes;
                const auto exact = std::ranges::find_if(notes, [&](const core::Note& existing) {
                    return existing.position && existing.position->string == string &&
                           existing.position->fret == fret;
                });
                if (exact != notes.end()) {
                    const int removedMidi = exact->pitch.midiNumber();
                    notes.erase(exact);
                    clearNextTie(string, removedMidi, true);
                    return core::Entry{.command = std::make_unique<core::ReplaceMeasure>(
                                           caret.track, caret.staff, caret.measure,
                                           std::move(updatedMeasure), "Delete note"),
                                       .caret = caret};
                }
                const auto sameString =
                    std::ranges::find_if(notes, [&](const core::Note& existing) {
                        return existing.position && existing.position->string == string;
                    });
                if (sameString != notes.end()) {
                    const int removedMidi = sameString->pitch.midiNumber();
                    notes.erase(sameString);
                    clearNextTie(string, removedMidi, true);
                }
            }

            core::Note added = staff.frettedNoteAt(caret.measure, string, fret);
            added.pitch = key.spell(added.pitch.midiNumber());
            added.effects.dynamic = core::dynamicAt(song, caret);
            if (onFree) {
                beats.push_back(
                    core::Beat{.duration = inputDuration(), .notes = {std::move(added)}});
            } else {
                std::vector<core::Note>& notes = beats[caret.beat].notes;
                const auto lower = std::ranges::find_if(notes, [&](const core::Note& existing) {
                    return existing.position && existing.position->string > string;
                });
                notes.insert(lower, std::move(added));
            }
            return core::Entry{
                .command = std::make_unique<core::ReplaceMeasure>(
                    caret.track, caret.staff, caret.measure, std::move(updatedMeasure), "Add note"),
                .caret = caret};
        }

        if (!core::isMidi(midi)) {
            return core::Entry{.command = nullptr, .caret = caret};
        }
        if (!onFree) {
            std::vector<core::Note>& notes = beats[caret.beat].notes;
            const auto exact = std::ranges::find_if(notes, [&](const core::Note& existing) {
                return existing.pitch.midiNumber() == midi;
            });
            if (exact != notes.end()) {
                notes.erase(exact);
                clearNextTie(0, midi, false);
                return core::Entry{.command = std::make_unique<core::ReplaceMeasure>(
                                       caret.track, caret.staff, caret.measure,
                                       std::move(updatedMeasure), "Delete note"),
                                   .caret = caret};
            }
        }

        core::Note added{.pitch = key.spell(midi)};
        added.effects.dynamic = core::dynamicAt(song, caret);
        if (onFree) {
            beats.push_back(core::Beat{.duration = inputDuration(), .notes = {std::move(added)}});
        } else {
            std::vector<core::Note>& notes = beats[caret.beat].notes;
            const auto lower = std::ranges::find_if(notes, [&](const core::Note& existing) {
                return existing.pitch.midiNumber() < midi;
            });
            notes.insert(lower, std::move(added));
        }
        return core::Entry{
            .command = std::make_unique<core::ReplaceMeasure>(
                caret.track, caret.staff, caret.measure, std::move(updatedMeasure), "Add note"),
            .caret = caret};
    });
}

void CaretEditor::toggleEffect(int effect) {
    if (effect < 0 || effect >= kEffectCount) {
        return;
    }
    changeNoteEffects([effect](const core::Song& song, const core::Caret& caret) {
        return core::toggleEffect(song, caret, static_cast<core::NoteEffect>(effect));
    });
}

int CaretEditor::caretEffects() const {
    if (!editing()) {
        return 0;
    }
    int effects = 0;
    for (int effect = 0; effect < kEffectCount; ++effect) {
        if (core::hasEffectAtCaret(edited(), where(), static_cast<core::NoteEffect>(effect))) {
            effects |= 1 << effect;
        }
    }
    return effects;
}

QString CaretEditor::effectName(int effect) const {
    if (effect < 0 || effect >= kEffectCount) {
        return {};
    }
    return tr(kEffects.at(static_cast<std::size_t>(effect)).name);
}

QString CaretEditor::effectKey(int effect) const {
    if (effect < 0 || effect >= kEffectCount) {
        return {};
    }
    return QString(QChar(kEffects.at(static_cast<std::size_t>(effect)).key));
}

QString CaretEditor::effectWords(int effect) const {
    if (effect < 0 || effect >= kEffectCount) {
        return {};
    }
    return QString::fromLatin1(kEffects.at(static_cast<std::size_t>(effect)).words);
}

bool CaretEditor::effectNeedsStrings(int effect) const {
    return effect >= 0 && effect < kEffectCount &&
           core::needsStrings(static_cast<core::NoteEffect>(effect));
}

int CaretEditor::effectForKey(const QString& text) const {
    if (text.size() != 1) {
        return -1;
    }
    const char16_t key = text.front().toUpper().unicode();
    const auto found =
        std::ranges::find_if(kEffects, [key](const EffectKey& entry) { return entry.key == key; });
    return found == kEffects.end() ? -1 : static_cast<int>(found - kEffects.begin());
}

void CaretEditor::setBend(int form, int cents) {
    if (!editing() || form < 0 || form >= static_cast<int>(core::BendForm::Custom)) {
        return;
    }
    core::BendCurve curve;
    try {
        curve = core::bendCurve(static_cast<core::BendForm>(form), cents);
    } catch (const std::invalid_argument&) {
        return;
    }
    changeNoteEffects([curve = std::move(curve)](const core::Song& song, const core::Caret& caret) {
        return core::setBend(song, caret, curve);
    });
}

namespace {

// Whether `form` is a bend or dive form a choice can name (not none, not custom).
constexpr bool isChoosableForm(int form) {
    return form > static_cast<int>(core::BendForm::None) &&
           form < static_cast<int>(core::BendForm::Custom);
}

} // namespace

void CaretEditor::chooseBendForm(int form) {
    if (!isChoosableForm(form)) {
        return;
    }
    if (caretBendForm() == form) {
        setBend(0, 0);
        return;
    }
    const int cents = caretBendCents();
    setBend(form, cents > 0 ? cents : bendCents_);
}

void CaretEditor::chooseBendAmount(int cents) {
    if (std::exchange(bendCents_, cents) != cents) {
        emit amountsChanged();
    }
    const int form = caretBendForm();
    setBend(isChoosableForm(form) ? form : static_cast<int>(core::BendForm::Bend), cents);
}

void CaretEditor::chooseWhammyForm(int form) {
    if (!isChoosableForm(form)) {
        return;
    }
    const int cents = caretWhammyCents();
    const bool diving = cents < 0;
    if (diving && caretWhammyForm() == form) {
        setWhammy(0, 0);
        return;
    }
    setWhammy(form, diving ? cents : whammyCents_);
}

void CaretEditor::chooseWhammyAmount(int cents) {
    if (std::exchange(whammyCents_, cents) != cents) {
        emit amountsChanged();
    }
    const int form = caretWhammyForm();
    setWhammy(isChoosableForm(form) ? form : static_cast<int>(core::BendForm::Bend), cents);
}

core::BeatEffects CaretEditor::beatEffectsAtCaret() const {
    if (!editing()) {
        return {};
    }
    return core::beatEffectsAt(edited(), where());
}

template <typename Value>
void CaretEditor::setBeatEffect(Value core::BeatEffects::* field,
                                std::type_identity_t<Value> value) {
    if (!editing()) {
        return;
    }
    document_->endTyping();
    document_->enter(core::setBeatEffect(edited(), where(), field, std::move(value)));
}

void CaretEditor::setStrum(int direction) {
    if (const std::optional<core::Strum> strum = core::enumFromIndex<core::Strum>(direction)) {
        setBeatEffect(&core::BeatEffects::strum, *strum);
    }
}

void CaretEditor::setHairpin(int hairpin) {
    if (const std::optional<core::Hairpin> wedge = core::enumFromIndex<core::Hairpin>(hairpin)) {
        setBeatEffect(&core::BeatEffects::hairpin, *wedge);
    }
}

void CaretEditor::setSlur(bool slurred) {
    setBeatEffect(&core::BeatEffects::slur, slurred);
}

void CaretEditor::setFermata(int fermata) {
    if (const std::optional<core::Fermata> pause = core::enumFromIndex<core::Fermata>(fermata)) {
        setBeatEffect(&core::BeatEffects::fermata, *pause);
    }
}

void CaretEditor::setOttava(int ottava) {
    if (const std::optional<core::Ottava> line = core::enumFromIndex<core::Ottava>(ottava)) {
        setBeatEffect(&core::BeatEffects::ottava, *line);
    }
}

void CaretEditor::setPedal(int pedal) {
    if (const std::optional<core::Pedal> mark = core::enumFromIndex<core::Pedal>(pedal)) {
        setBeatEffect(&core::BeatEffects::pedal, *mark);
    }
}

void CaretEditor::setBreath(int breath) {
    if (const std::optional<core::Breath> mark = core::enumFromIndex<core::Breath>(breath)) {
        setBeatEffect(&core::BeatEffects::breath, *mark);
    }
}

void CaretEditor::setWah(int wah) {
    if (const std::optional<core::Wah> mark = core::enumFromIndex<core::Wah>(wah)) {
        setBeatEffect(&core::BeatEffects::wah, *mark);
    }
}

void CaretEditor::toggleGraceNote() {
    if (caretGraceNotes() > 0) {
        runEntry([this](const core::Song& song) { return core::removeGraceNotes(song, where()); });
        return;
    }
    runEntry([this](const core::Song& song) {
        const core::Duration eighth(core::NoteValue::Eighth);
        core::Entry below = core::addGraceNote(song, where(), -2, eighth, false);
        if (below.refused == core::Refusal::OffTheNeck ||
            below.refused == core::Refusal::OutOfRange) {
            return core::addGraceNote(song, where(), 2, eighth, false); // from above
        }
        return below;
    });
}

void CaretEditor::setChordSymbol(const QString& name) {
    runEntry([this, text = name.toStdString()](const core::Song& song) {
        return core::setChordSymbol(song, where(), text);
    });
}

namespace {

std::optional<core::ChordSymbolInsertRequest>
buildChordInsertRequest(const core::Song& song, const core::Caret& caret, const QString& name,
                        bool withDiagram, const QString& shapeText, int baseFret,
                        bool allowReplaceExisting, QString& errorCode, QString& errorMessage) {
    core::ChordSymbolInsertRequest req;
    req.name = name.toStdString();
    req.mode = withDiagram ? core::ChordSymbolInsertMode::SymbolWithDiagram
                           : core::ChordSymbolInsertMode::SymbolOnly;
    if (baseFret > 0) {
        req.baseFret = baseFret;
    }
    req.allowReplaceExisting = allowReplaceExisting;

    const std::string shapeUtf8 = shapeText.trimmed().toStdString();
    if (!shapeUtf8.empty()) {
        std::optional<std::vector<int>> parsed;
        if (caret.track < song.trackCount() && caret.staff < song.track(caret.track).staffCount()) {
            const core::Staff& staff = song.track(caret.track).staff(caret.staff);
            const core::Tuning* tuning =
                caret.measure < staff.measureCount() ? staff.tuningAt(caret.measure) : nullptr;
            if (tuning != nullptr) {
                parsed = core::parseFretShape(shapeUtf8, tuning->stringCount());
            } else {
                for (int strings = 1; strings <= core::Tuning::kMaxStrings; ++strings) {
                    if (const auto attempt = core::parseFretShape(shapeUtf8, strings)) {
                        parsed = *attempt;
                        break;
                    }
                }
            }
        }
        if (!parsed) {
            errorCode = QStringLiteral("invalid-shape");
            errorMessage = QStringLiteral("Invalid fretboard shape text.");
            return std::nullopt;
        }
        req.relativeFrets = std::move(parsed);
    }
    return req;
}

QVariantMap insertPreviewToMap(const core::ChordSymbolInsertPreview& preview, bool applied) {
    QVariantMap out;
    out.insert(QStringLiteral("valid"), preview.valid);
    out.insert(QStringLiteral("applied"), applied);
    out.insert(QStringLiteral("code"), QString::fromStdString(preview.code));
    out.insert(QStringLiteral("message"), QString::fromStdString(preview.message));
    out.insert(QStringLiteral("isEmptyBeat"), preview.isEmptyBeat);
    out.insert(QStringLiteral("hasExistingSymbol"), preview.hasExistingSymbol);
    out.insert(QStringLiteral("existingLabel"), QString::fromStdString(preview.existingLabel));
    out.insert(QStringLiteral("hasExistingDiagram"), preview.hasExistingDiagram);
    out.insert(QStringLiteral("requiresReplaceConfirmation"), preview.requiresReplaceConfirmation);
    if (preview.resultingSymbol && preview.resultingSymbol->diagram) {
        out.insert(QStringLiteral("hasDiagram"), true);
        out.insert(QStringLiteral("baseFret"),
                   static_cast<int>(preview.resultingSymbol->diagram->firstFret));
    } else {
        out.insert(QStringLiteral("hasDiagram"), false);
        out.insert(QStringLiteral("baseFret"), 0);
    }
    return out;
}

} // namespace

QVariantMap CaretEditor::previewChordSymbolInsert(const QString& name, bool withDiagram,
                                                  const QString& shapeText, int baseFret,
                                                  bool allowReplaceExisting) const {
    if (!editing()) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("applied"), false},
            {QStringLiteral("code"), QStringLiteral("no-document")},
            {QStringLiteral("message"), QStringLiteral("No open score document.")},
        };
    }
    QString errCode;
    QString errMsg;
    const auto req = buildChordInsertRequest(edited(), where(), name, withDiagram, shapeText,
                                             baseFret, allowReplaceExisting, errCode, errMsg);
    if (!req) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("applied"), false},
            {QStringLiteral("code"), errCode},
            {QStringLiteral("message"), errMsg},
        };
    }
    return insertPreviewToMap(core::previewChordSymbolInsert(edited(), where(), *req), false);
}

QVariantMap CaretEditor::insertChordSymbol(const QString& name, bool withDiagram,
                                           const QString& shapeText, int baseFret,
                                           bool allowReplaceExisting) {
    if (!editing()) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("applied"), false},
            {QStringLiteral("code"), QStringLiteral("no-document")},
            {QStringLiteral("message"), QStringLiteral("No open score document.")},
        };
    }
    QString errCode;
    QString errMsg;
    const auto req = buildChordInsertRequest(edited(), where(), name, withDiagram, shapeText,
                                             baseFret, allowReplaceExisting, errCode, errMsg);
    if (!req) {
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("applied"), false},
            {QStringLiteral("code"), errCode},
            {QStringLiteral("message"), errMsg},
        };
    }
    core::ChordSymbolInsertResult result = core::insertChordSymbol(edited(), where(), *req);
    if (!result.preview.valid || result.entry.command == nullptr) {
        return insertPreviewToMap(result.preview, false);
    }
    document_->endTyping();
    try {
        document_->enter(std::move(result.entry));
        return insertPreviewToMap(result.preview, true);
    } catch (const std::exception& error) {
        const QString said = failureText(error);
        document_->refuse(said);
        return {
            {QStringLiteral("valid"), false},
            {QStringLiteral("applied"), false},
            {QStringLiteral("code"), QStringLiteral("edit-failed")},
            {QStringLiteral("message"), said},
        };
    }
}

namespace {

constexpr qsizetype kOffered = 12; // words a popup offers

/// The different words `pick` finds on the song's beats (a pointer, null for
/// none) in the order they first appear, at most kOffered.
template <typename Pick>
QStringList wordsOf(const core::Song& song, Pick pick) {
    QStringList found;
    for (std::size_t m = 0; m < song.measureCount() && found.size() < kOffered; ++m) {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            const core::Track& track = song.track(t);
            for (std::size_t s = 0; s < track.staffCount(); ++s) {
                for (const core::Voice& voice : track.staff(s).measure(m).voices) {
                    for (const core::Beat& beat : voice.beats) {
                        const std::string* words = pick(beat);
                        if (words == nullptr || words->empty()) {
                            continue;
                        }
                        const QString text = qstring(*words);
                        if (!found.contains(text) && found.size() < kOffered) {
                            found.append(text);
                        }
                    }
                }
            }
        }
    }
    return found;
}

} // namespace

QStringList CaretEditor::songChords() const {
    if (editedSong() == nullptr) {
        return {};
    }
    return wordsOf(edited(), [](const core::Beat& beat) -> const std::string* {
        return beat.chord ? &beat.chord->name : nullptr;
    });
}

void CaretEditor::setBeatText(const QString& text) {
    runEntry([this, words = text.toStdString()](const core::Song& song) {
        return core::setBeatText(song, where(), words);
    });
}

QStringList CaretEditor::songTexts() const {
    if (editedSong() == nullptr) {
        return {};
    }
    return wordsOf(edited(), [](const core::Beat& beat) -> const std::string* {
        return beat.text ? &*beat.text : nullptr;
    });
}

int CaretEditor::caretVerseCount() const {
    if (!editing()) {
        return 0;
    }
    const core::Song& song = edited();
    const core::Caret caret = core::clampCaret(song, where());
    return static_cast<int>(core::verseCount(song.track(caret.track).staff(caret.staff)));
}

QVariantMap CaretEditor::caretVerse(int verse) const {
    core::VerseText typed;
    if (editing() && verse >= 0) {
        typed = core::verseAt(edited(), where(), static_cast<std::size_t>(verse));
    }
    return {{QStringLiteral("first"), static_cast<int>(typed.first)},
            {QStringLiteral("text"), qstring(typed.text)}};
}

int CaretEditor::setVerse(int verse, int first, const QString& text) {
    if (verse < 0 || verse >= ScoreDocument::maxVerses() || first < 0) {
        return 0;
    }
    std::size_t leftover = 0;
    runEntry([&](const core::Song& song) {
        core::VerseEntry typed =
            core::setVerse(song, where(), static_cast<std::size_t>(verse),
                           static_cast<std::size_t>(first), text.toStdString());
        leftover = typed.leftover;
        return std::move(typed.entry);
    });
    return static_cast<int>(leftover);
}

void CaretEditor::setPickStroke(int direction) {
    if (const std::optional<core::PickStroke> stroke =
            core::enumFromIndex<core::PickStroke>(direction)) {
        setBeatEffect(&core::BeatEffects::pickStroke, *stroke);
    }
}

void CaretEditor::setTremolo(int value) {
    std::optional<core::NoteValue> speed;
    for (const core::NoteValue candidate :
         {core::NoteValue::Eighth, core::NoteValue::Sixteenth, core::NoteValue::ThirtySecond}) {
        if (denominatorOf(candidate) == value) {
            speed = candidate;
        }
    }
    if (value != 0 && !speed) {
        return;
    }
    setBeatEffect(&core::BeatEffects::tremoloPicking, speed);
}

void CaretEditor::setWhammy(int form, int cents) {
    if (form < 0 || form >= static_cast<int>(core::BendForm::Custom)) {
        return;
    }
    core::BendCurve curve;
    try {
        curve = core::whammyCurve(static_cast<core::BendForm>(form), cents);
    } catch (const std::invalid_argument&) {
        return;
    }
    setBeatEffect(&core::BeatEffects::whammyBar, std::move(curve));
}

void CaretEditor::setBassTechnique(int technique) {
    if (const std::optional<core::BassTechnique> bass =
            core::enumFromIndex<core::BassTechnique>(technique)) {
        setBeatEffect(&core::BeatEffects::bassTechnique, *bass);
    }
}

QString CaretEditor::whammyAmount(int cents) const {
    constexpr int kStep = 200;
    const int depth = std::abs(cents);
    const QString steps = depth == kStep ? QStringLiteral("1") : bendAmount(depth);
    return (cents < 0 ? QStringLiteral("-") : QStringLiteral("+")) + steps;
}

QString CaretEditor::whammyName(int form, int cents) const {
    const QString amount = whammyAmount(cents);
    const bool dive = cents < 0;
    switch (static_cast<core::BendForm>(form)) {
    case core::BendForm::None:
        return {};
    case core::BendForm::Bend:
        return (dive ? tr("Dive %1") : tr("Pull-up %1")).arg(amount);
    case core::BendForm::BendRelease:
        return (dive ? tr("Dip %1") : tr("Inverted dip %1")).arg(amount);
    case core::BendForm::PreBend:
        return (dive ? tr("Pre-dive %1") : tr("Pre-pull-up %1")).arg(amount);
    case core::BendForm::PreBendRelease:
        return (dive ? tr("Pre-dive and return %1") : tr("Pre-pull-up and return %1")).arg(amount);
    case core::BendForm::Custom:
        break;
    }
    return tr("Whammy bar (custom curve)");
}

QString CaretEditor::bassTechniqueName(int technique) const {
    switch (static_cast<core::BassTechnique>(technique)) {
    case core::BassTechnique::None:
        return {};
    case core::BassTechnique::Tap:
        return tr("Tapping");
    case core::BassTechnique::Slap:
        return tr("Slap");
    case core::BassTechnique::Pop:
        return tr("Pop");
    case core::BassTechnique::LeftTap:
        return tr("Left-hand tapping");
    }
    return {};
}

core::NoteEffects CaretEditor::noteEffectsAtCaret() const {
    if (!editing()) {
        return {};
    }
    return core::noteEffectsAt(edited(), where());
}

void CaretEditor::changeNoteEffects(
    const std::function<core::Entry(const core::Song&, const core::Caret&)>& make) {
    if (!editing()) {
        return;
    }
    document_->endTyping();
    const std::vector<core::RollNoteRef>& selected = document_->rollSelection();
    if (selected.size() <= 1) {
        const core::Caret at = selected.empty() ? where() : core::caretOn(edited(), selected[0]);
        try {
            core::Entry entry = make(edited(), at);
            if (entry.refused) {
                document_->refuse(ScoreDocument::refusalText(*entry.refused));
            } else {
                document_->executeEdit(std::move(entry.command));
            }
        } catch (const std::exception& error) {
            document_->refuse(failureText(error));
        }
        return;
    }

    core::Song working = edited();
    std::vector<core::Caret> seenTargets;
    seenTargets.reserve(selected.size());
    std::optional<core::Refusal> firstRefusal;
    bool anyChanged = false;
    std::string undoLabel = "Change effect";
    for (const core::RollNoteRef& ref : selected) {
        if (ref.track >= working.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
            continue;
        }
        const core::Track& tr = working.track(ref.track);
        if (ref.staff >= tr.staffCount()) {
            continue;
        }
        const core::Staff& st = tr.staff(ref.staff);
        if (ref.measure >= st.measureCount()) {
            continue;
        }
        const core::Voice& vo = st.measure(ref.measure).voices[ref.voice];
        if (ref.beat >= vo.beats.size() || ref.note >= vo.beats[ref.beat].notes.size()) {
            continue;
        }
        const core::Note& note = vo.beats[ref.beat].notes[ref.note];
        int string = 1;
        if (st.isFretted() && note.position) {
            string = note.position->string;
        } else if (st.clef() == core::Clef::Percussion) {
            const int midi = note.pitch.midiNumber();
            const auto pieces = core::drumPieces();
            const auto found = std::ranges::find(pieces, midi, &core::DrumPiece::key);
            if (found != pieces.end()) {
                string = static_cast<int>(found - pieces.begin()) + 1;
            }
        }
        const core::Caret dedupKey{.track = ref.track,
                                   .staff = ref.staff,
                                   .measure = ref.measure,
                                   .voice = ref.voice,
                                   .beat = ref.beat,
                                   .string = st.isFretted() ? string : 0};
        if (std::ranges::find(seenTargets, dedupKey) != seenTargets.end()) {
            continue;
        }
        seenTargets.push_back(dedupKey);

        const core::Caret callCaret{.track = ref.track,
                                    .staff = ref.staff,
                                    .measure = ref.measure,
                                    .voice = ref.voice,
                                    .beat = ref.beat,
                                    .string = string};
        core::Entry entry;
        try {
            entry = make(working, callCaret);
        } catch (const std::exception& error) {
            document_->refuse(failureText(error));
            return;
        }
        if (entry.refused) {
            if (!firstRefusal) {
                firstRefusal = entry.refused;
            }
            continue;
        }
        if (entry.command) {
            if (!anyChanged && !entry.command->name().empty()) {
                undoLabel = std::string(entry.command->name());
            }
            entry.command->apply(working);
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        if (firstRefusal) {
            document_->refuse(ScoreDocument::refusalText(*firstRefusal));
        }
        return;
    }
    document_->executeEdit(core::replaceMeasures(edited(), working, undoLabel));
}

void CaretEditor::setSlideIn(int kind) {
    if (const std::optional<core::SlideIn> in = core::enumFromIndex<core::SlideIn>(kind)) {
        changeNoteEffects([in = *in](const core::Song& song, const core::Caret& caret) {
            return core::setSlideIn(song, caret, in);
        });
    }
}

void CaretEditor::setSlideOut(int kind) {
    if (const std::optional<core::SlideOut> out = core::enumFromIndex<core::SlideOut>(kind)) {
        changeNoteEffects([out = *out](const core::Song& song, const core::Caret& caret) {
            return core::setSlideOut(song, caret, out);
        });
    }
}

void CaretEditor::setVibrato(int kind) {
    if (const std::optional<core::Vibrato> vibrato = core::enumFromIndex<core::Vibrato>(kind)) {
        changeNoteEffects([vibrato = *vibrato](const core::Song& song, const core::Caret& caret) {
            return core::setVibrato(song, caret, vibrato);
        });
    }
}

void CaretEditor::setAccent(int kind) {
    if (const std::optional<core::Accent> accent = core::enumFromIndex<core::Accent>(kind)) {
        changeNoteEffects([accent = *accent](const core::Song& song, const core::Caret& caret) {
            return core::setAccent(song, caret, accent);
        });
    }
}

void CaretEditor::setHarmonic(int kind) {
    const std::optional<core::HarmonicKind> wanted = core::enumFromIndex<core::HarmonicKind>(kind);
    if (!wanted) {
        return;
    }
    changeNoteEffects([harmonic = *wanted](const core::Song& song, const core::Caret& caret) {
        return core::setHarmonic(song, caret, harmonic);
    });
}

int CaretEditor::caretSlideIn() const {
    return static_cast<int>(noteEffectsAtCaret().slideIn);
}

int CaretEditor::caretSlideOut() const {
    return static_cast<int>(noteEffectsAtCaret().slideOut);
}

int CaretEditor::caretVibrato() const {
    return static_cast<int>(noteEffectsAtCaret().vibrato);
}

int CaretEditor::caretAccent() const {
    return static_cast<int>(noteEffectsAtCaret().accent);
}

int CaretEditor::caretTrill() const {
    return noteEffectsAtCaret().trill.semitones;
}

int CaretEditor::caretOrnament() const {
    return static_cast<int>(noteEffectsAtCaret().ornament);
}

void CaretEditor::setOrnament(int kind) {
    if (const std::optional<core::Ornament> ornament = core::enumFromIndex<core::Ornament>(kind)) {
        changeNoteEffects([ornament = *ornament](const core::Song& song, const core::Caret& caret) {
            return core::setOrnament(song, caret, ornament);
        });
    }
}

int CaretEditor::caretFingering() const {
    return static_cast<int>(noteEffectsAtCaret().fingering);
}

int CaretEditor::caretPluck() const {
    return static_cast<int>(noteEffectsAtCaret().pluck);
}

void CaretEditor::setFingering(int finger) {
    if (const std::optional<core::Finger> chosen = core::enumFromIndex<core::Finger>(finger)) {
        changeNoteEffects([chosen = *chosen](const core::Song& song, const core::Caret& caret) {
            return core::setFingering(song, caret, std::span(&chosen, 1));
        });
    }
}

void CaretEditor::setPluck(int finger) {
    const std::optional<core::Finger> chosen = core::enumFromIndex<core::Finger>(finger);
    if (!chosen) {
        return;
    }
    changeNoteEffects([chosen = *chosen](const core::Song& song, const core::Caret& caret) {
        return core::setPluck(song, caret, chosen); // refused without strings
    });
}

QString CaretEditor::caretFingeringLabel() const {
    const bool fretted = caretFretted();
    const core::Finger finger = noteEffectsAtCaret().fingering;
    return qstring(core::fingeringText(
        finger == core::Finger::None ? core::nextFingering(finger, fretted) : finger, fretted));
}

QString CaretEditor::caretPluckLabel() const {
    const core::Finger finger = noteEffectsAtCaret().pluck;
    return qstring(
        core::pluckText(finger == core::Finger::None ? core::nextPluck(finger) : finger));
}

void CaretEditor::nextFingering() {
    setFingering(
        static_cast<int>(core::nextFingering(noteEffectsAtCaret().fingering, caretFretted())));
}

void CaretEditor::nextPluck() {
    setPluck(static_cast<int>(core::nextPluck(noteEffectsAtCaret().pluck)));
}

void CaretEditor::toggleTrill() {
    const bool on = caretTrill() == 0;
    changeNoteEffects([on](const core::Song& song, const core::Caret& caret) {
        return on ? core::setTrillToNextStep(song, caret, core::NoteValue::ThirtySecond)
                  : core::setTrill(song, caret, core::Trill{});
    });
}

int CaretEditor::voiceDynamic() const {
    return static_cast<int>(editing() ? core::voiceDynamicAt(edited(), where()).current
                                      : core::Dynamic::MF);
}

bool CaretEditor::hasVoiceDynamic() const {
    return editing() && core::voiceDynamicAt(edited(), where()).change;
}

void CaretEditor::setVoiceDynamic(int level) {
    const auto value = core::enumFromIndex<core::Dynamic>(level);
    if (editing() && value) {
        document_->endTyping();
        document_->enter(core::setVoiceDynamic(edited(), where(), *value));
    }
}

void CaretEditor::clearVoiceDynamic() {
    if (!editing()) {
        return;
    }
    const auto state = core::voiceDynamicAt(edited(), where());
    if (state.change) {
        setVoiceDynamic(static_cast<int>(state.previous));
    }
}

int CaretEditor::caretDynamic() const {
    if (!editing()) {
        return static_cast<int>(core::Dynamic::MF);
    }
    return static_cast<int>(core::dynamicAt(edited(), where()));
}

void CaretEditor::setDynamic(int dynamic) {
    const std::optional<core::Dynamic> wanted = core::enumFromIndex<core::Dynamic>(dynamic);
    if (!editing() || !wanted) {
        return;
    }
    document_->endTyping();
    document_->enter(core::setDynamic(edited(), where(), *wanted));
}

QString CaretEditor::dynamicName(int dynamic) const {
    const std::optional<core::Dynamic> value = core::enumFromIndex<core::Dynamic>(dynamic);
    if (!value) {
        return {};
    }
    const std::string_view name = core::nameOf(*value); // as it is written: "ppp" to "fff"
    return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

int CaretEditor::caretHarmonic() const {
    return static_cast<int>(noteEffectsAtCaret().harmonic.kind);
}

QString CaretEditor::slideInName(int kind) const {
    switch (static_cast<core::SlideIn>(kind)) {
    case core::SlideIn::FromBelow:
        return tr("Slide in from below");
    case core::SlideIn::FromAbove:
        return tr("Slide in from above");
    case core::SlideIn::None:
        break;
    }
    return {};
}

QString CaretEditor::slideOutName(int kind) const {
    switch (static_cast<core::SlideOut>(kind)) {
    case core::SlideOut::Shift:
        return tr("Shift slide");
    case core::SlideOut::Legato:
        return tr("Legato slide");
    case core::SlideOut::Downwards:
        return tr("Slide out downwards");
    case core::SlideOut::Upwards:
        return tr("Slide out upwards");
    case core::SlideOut::None:
        break;
    }
    return {};
}

QString CaretEditor::harmonicName(int kind) const {
    switch (static_cast<core::HarmonicKind>(kind)) {
    case core::HarmonicKind::Natural:
        return tr("Natural harmonic");
    case core::HarmonicKind::Artificial:
        return tr("Artificial harmonic");
    case core::HarmonicKind::Pinch:
        return tr("Pinch harmonic");
    case core::HarmonicKind::Tapped:
        return tr("Tapped harmonic");
    case core::HarmonicKind::Semi:
        return tr("Semi-harmonic");
    case core::HarmonicKind::None:
        break;
    }
    return {};
}

int CaretEditor::caretStrum() const {
    return static_cast<int>(beatEffectsAtCaret().strum);
}

int CaretEditor::caretHairpin() const {
    return static_cast<int>(beatEffectsAtCaret().hairpin);
}

int CaretEditor::caretFermata() const {
    return static_cast<int>(beatEffectsAtCaret().fermata);
}

int CaretEditor::caretOttava() const {
    return static_cast<int>(beatEffectsAtCaret().ottava);
}

int CaretEditor::caretPedal() const {
    return static_cast<int>(beatEffectsAtCaret().pedal);
}

int CaretEditor::caretBreath() const {
    return static_cast<int>(beatEffectsAtCaret().breath);
}

int CaretEditor::caretWah() const {
    return static_cast<int>(beatEffectsAtCaret().wah);
}

bool CaretEditor::caretSlur() const {
    return beatEffectsAtCaret().slur;
}

namespace {

// The clefs the measure popup offers, in its order (ADR-0087).
constexpr std::array kOfferedClefs{core::Clef::Treble, core::Clef::Bass, core::Clef::Alto,
                                   core::Clef::Tenor};

} // namespace

int CaretEditor::caretClef() const {
    if (!editing() || caretOnDrums()) {
        return -1;
    }
    const core::Caret caret = core::clampCaret(edited(), where());
    return clefAt(static_cast<int>(caret.track), static_cast<int>(caret.staff),
                  static_cast<int>(caret.measure));
}

int CaretEditor::clefAt(int track, int staff, int measure) const {
    const core::Song* song = editedSong();
    if (song == nullptr || track < 0 || staff < 0 || measure < 0 ||
        std::cmp_greater_equal(track, song->trackCount()) ||
        std::cmp_greater_equal(measure, song->measureCount()) ||
        std::cmp_greater_equal(staff, song->track(static_cast<std::size_t>(track)).staffCount())) {
        return -1;
    }
    switch (song->track(static_cast<std::size_t>(track))
                .staff(static_cast<std::size_t>(staff))
                .clefAt(static_cast<std::size_t>(measure))) {
    case core::Clef::Treble:
    case core::Clef::Treble8vb:
        return 0;
    case core::Clef::Bass:
    case core::Clef::Bass8vb:
        return 1;
    case core::Clef::Alto:
        return 2;
    case core::Clef::Tenor:
        return 3;
    case core::Clef::Percussion:
        break;
    }
    return -1;
}

void CaretEditor::setClef(int clef) {
    if (clef < 0 || std::cmp_greater_equal(clef, kOfferedClefs.size())) {
        return;
    }
    runEntry([this, chosen = kOfferedClefs.at(static_cast<std::size_t>(clef))](
                 const core::Song& song) { return core::setClef(song, where(), chosen); });
}

void CaretEditor::setClefFrom(int track, int staff, int measure, int clef) {
    if (!editing() || clefAt(track, staff, measure) < 0 || clef < 0 ||
        std::cmp_greater_equal(clef, kOfferedClefs.size())) {
        return;
    }
    const core::Caret at{.track = static_cast<std::size_t>(track),
                         .staff = static_cast<std::size_t>(staff),
                         .measure = static_cast<std::size_t>(measure)};
    document_->endTyping();
    try {
        core::Entry entry =
            core::setClef(edited(), at, kOfferedClefs.at(static_cast<std::size_t>(clef)));
        entry.caret = where(); // the edit is elsewhere: the caret stays
        document_->enter(std::move(entry));
    } catch (const std::exception& error) {
        document_->refuse(failureText(error));
    }
}

int CaretEditor::caretRepeat() const {
    if (!editing()) {
        return 0;
    }
    return static_cast<int>(core::measureRepeatAt(edited(), where()));
}

void CaretEditor::setMeasureRepeat(int measures) {
    if (measures < 0 || measures > 2) {
        return;
    }
    runEntry([this, measures](const core::Song& song) {
        return core::setMeasureRepeat(song, where(), static_cast<std::size_t>(measures));
    });
}

QString CaretEditor::caretText() const {
    if (!editing()) {
        return {};
    }
    return qstring(core::beatTextAt(edited(), where()));
}

QString CaretEditor::caretChord() const {
    if (!editing()) {
        return {};
    }
    return qstring(core::chordNameAt(edited(), where()));
}

int CaretEditor::caretGraceNotes() const {
    if (!editing()) {
        return 0;
    }
    return static_cast<int>(core::graceNotesAt(edited(), where()));
}

int CaretEditor::caretPickStroke() const {
    return static_cast<int>(beatEffectsAtCaret().pickStroke);
}

int CaretEditor::caretTremolo() const {
    const auto speed = beatEffectsAtCaret().tremoloPicking;
    return speed ? denominatorOf(*speed) : 0;
}

int CaretEditor::caretWhammyForm() const {
    return static_cast<int>(core::whammyForm(beatEffectsAtCaret().whammyBar));
}

int CaretEditor::caretWhammyCents() const {
    return core::whammyCents(beatEffectsAtCaret().whammyBar);
}

int CaretEditor::caretBassTechnique() const {
    return static_cast<int>(beatEffectsAtCaret().bassTechnique);
}

int CaretEditor::caretBendForm() const {
    if (!editing()) {
        return 0;
    }
    return static_cast<int>(core::bendForm(core::bendAtCaret(edited(), where())));
}

int CaretEditor::caretBendCents() const {
    if (!editing()) {
        return 0;
    }
    return core::bendAtCaret(edited(), where()).maxCents();
}

QString CaretEditor::bendAmount(int cents) const {
    constexpr int kStep = 200;   // cents in a full step
    constexpr int kQuarter = 50; // cents in a quarter step
    if (cents == kStep) {
        return tr("full");
    }
    if (cents <= 0 || cents % kQuarter != 0) {
        return tr("%1 cents").arg(cents);
    }
    static constexpr std::array<const char*, 4> kQuarters{"", "1/4", "1/2", "3/4"};
    const int steps = cents / kStep;
    const QString part =
        QLatin1StringView(kQuarters.at(static_cast<std::size_t>((cents % kStep) / kQuarter)));
    if (steps == 0) {
        return part;
    }
    return part.isEmpty() ? QString::number(steps) : QStringLiteral("%1 %2").arg(steps).arg(part);
}

QString CaretEditor::bendName(int form, int cents) const {
    switch (static_cast<core::BendForm>(form)) {
    case core::BendForm::None:
        return {};
    case core::BendForm::Bend:
        return tr("Bend %1").arg(bendAmount(cents));
    case core::BendForm::BendRelease:
        return tr("Bend and release %1").arg(bendAmount(cents));
    case core::BendForm::PreBend:
        return tr("Pre-bend %1").arg(bendAmount(cents));
    case core::BendForm::PreBendRelease:
        return tr("Pre-bend and release %1").arg(bendAmount(cents));
    case core::BendForm::Custom:
        break;
    }
    return tr("Bend (custom curve)");
}

void CaretEditor::runEntry(const std::function<core::Entry(const core::Song&)>& make) {
    if (!editing()) {
        return;
    }
    document_->endTyping();
    try {
        document_->enter(make(edited()));
    } catch (const std::exception& error) {
        document_->refuse(failureText(error));
    }
}

} // namespace ghostnote::app
