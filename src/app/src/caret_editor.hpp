// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// What is at the caret of a document, read and edited (ADR-0128): the notes
/// of its beat, their effects, and the chord, text and lyrics over it.
///
/// The document has the caret; this is what the effects palette, the lyrics
/// popup, the entry bar and the keys ask of the place it is on. Every edit
/// here is one of core's edits at a caret (entry.hpp), entered through the
/// document, so it is undoable and lays the score out again. Without a
/// document, or before a song is open, the readers answer as on an empty
/// beat and the edits do nothing.
///
/// With notes chosen (ADR-0302) the effects go to every one of them, or of
/// their beats, as one undo step (core::effectPlaces()), and their readers
/// answer with what all of those have, or as without the effect when they
/// differ. What is written at one place stays at the caret: the names above
/// the staff, the lyrics, the clef and the dynamic of its voice; so does the
/// status line.
class CaretEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(QString caretStatus READ caretStatus NOTIFY caretChanged)
    Q_PROPERTY(bool caretOnDrums READ caretOnDrums NOTIFY caretChanged)
    Q_PROPERTY(bool caretFretted READ caretFretted NOTIFY caretChanged)
    Q_PROPERTY(int caretEffects READ caretEffects NOTIFY caretChanged)
    Q_PROPERTY(int effectCount READ effectCount CONSTANT)
    Q_PROPERTY(QString caretChord READ caretChord NOTIFY caretChanged)
    Q_PROPERTY(QString caretText READ caretText NOTIFY caretChanged)
    Q_PROPERTY(int caretVibrato READ caretVibrato NOTIFY caretChanged)
    Q_PROPERTY(int voiceDynamic READ voiceDynamic NOTIFY caretChanged)
    Q_PROPERTY(bool hasVoiceDynamic READ hasVoiceDynamic NOTIFY caretChanged)
    Q_PROPERTY(int caretClef READ caretClef NOTIFY caretChanged)
    Q_PROPERTY(int caretRepeat READ caretRepeat NOTIFY caretChanged)

public:
    explicit CaretEditor(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    /// How far a bend goes, as tablature writes it: "1/4", "1/2", "full", "1 1/2".
    [[nodiscard]] static QString bendAmount(int cents);

    /// Where the caret is, for a status line: "Measure 3 · Beat 2 · String 4 ·
    /// Fret 5 · A3", the beat's notes on a staff without strings, or the lane's
    /// kit piece on a drum staff ("Measure 1 · Beat 1 · Snare").
    [[nodiscard]] QString caretStatus() const;
    /// Whether the caret's staff has strings, so that digits type frets.
    [[nodiscard]] bool caretFretted() const;
    /// The fret of the note on the caret's string at its beat, if there is one.
    [[nodiscard]] std::optional<int> fretAtCaret() const;
    /// The notes the caret is on, low to high: the one on its string on a
    /// fretted staff, every note of the beat elsewhere.
    [[nodiscard]] std::vector<core::Pitch> pitchesAtCaret() const;
    /// Whether note names can be typed at the caret (its staff is not percussion).
    [[nodiscard]] bool caretPitched() const;
    /// Whether the caret is on a drum staff, where its string is a lane (ADR-0035).
    [[nodiscard]] bool caretOnDrums() const;
    /// The translated name of drum lane `lane` (1 at the top of the staff).
    [[nodiscard]] static QString laneName(int lane);
    /// A pitch with music signs and its octave: "C♯4", "B♭3".
    [[nodiscard]] static QString pitchText(const core::Pitch& pitch);

    /// Removes the caret's note, or the notes chosen.
    Q_INVOKABLE void deleteAtCaret();
    /// Removes the caret's beat, or every beat of the notes chosen.
    Q_INVOKABLE void deleteBeat();
    Q_INVOKABLE void insertRest();
    /// Types a note name, 0 for C to 6 for B (ADR-0034): in the octave nearest
    /// the previous note, replacing the beat's notes or added above them.
    Q_INVOKABLE void typeNoteName(int step, bool addToChord);
    /// Notes by click (ADR-0200): the note written `written` steps from C0
    /// (ScoreDocument::notePlaceAt()) at the caret, joining its beat's chord
    /// with `addToChord`.
    Q_INVOKABLE void putWritten(int written, bool addToChord);
    /// Moves the caret's note by `semitones` (12 for an octave), or the notes
    /// or the measures chosen.
    Q_INVOKABLE void shiftPitch(int semitones);
    /// Moves the caret's note to the nearest free string above (`up`) or
    /// below that plays its pitch, with the notes tied to it; the caret
    /// follows it (core::moveToString()). With notes chosen, moves them.
    Q_INVOKABLE void moveToString(bool up);
    /// On a drum staff, adds the lane's kit piece to the caret's beat or removes
    /// it when it is there (ADR-0035).
    Q_INVOKABLE void toggleDrum();
    /// Toggles a note from the interactive fretboard (`string >= 1`, `fret >= 0`)
    /// or keyboard (`midi` 0..127) at the caret's beat as a single undo step
    /// (ADR-0378).
    Q_INVOKABLE void toggleInstrumentNote(int string, int fret, int midi);
    /// The note effects typing toggles, numbered as core::NoteEffect
    /// (ADR-0037, ADR-0038).
    static constexpr int kEffectCount = static_cast<int>(core::kEnumCount<core::NoteEffect>);
    /// Toggles note effect `effect` on the caret's notes; on several chosen,
    /// takes it off when all have it and puts it on the rest otherwise.
    Q_INVOKABLE void toggleEffect(int effect);
    /// The effects the caret's notes all have: bit `effect` for each.
    [[nodiscard]] int caretEffects() const;
    [[nodiscard]] int effectCount() const { return kEffectCount; }
    /// An effect's name, translated, and the key that toggles it.
    Q_INVOKABLE QString effectName(int effect) const;
    Q_INVOKABLE static QString effectKey(int effect);
    /// The effect a typed character toggles, or -1.
    Q_INVOKABLE int effectForKey(const QString& text) const;
    /// Names the caret's beat with a chord symbol, its diagram from the beat's
    /// frets on a fretted staff; an empty name takes it away (ADR-0080).
    Q_INVOKABLE void setChordSymbol(const QString& name);
    /// Inspects inserting an explicit chord symbol or symbol+diagram at the
    /// caret without modifying the score (CH-11).
    Q_INVOKABLE [[nodiscard]] QVariantMap
    previewChordSymbolInsert(const QString& name, bool withDiagram, const QString& shapeText = {},
                             int baseFret = 0, bool allowReplaceExisting = false) const;
    /// Inserts or deliberately replaces a chord symbol or symbol+diagram at
    /// the caret while leaving notes, text, and lyrics intact (CH-11).
    Q_INVOKABLE QVariantMap insertChordSymbol(const QString& name, bool withDiagram,
                                              const QString& shapeText = {}, int baseFret = 0,
                                              bool allowReplaceExisting = false);
    /// The names of the song's chord symbols in the order they first appear,
    /// at most 12: what the chord popup offers.
    Q_INVOKABLE QStringList songChords() const;
    /// Writes a text above the caret's beat; an empty one takes it away
    /// (ADR-0081).
    Q_INVOKABLE void setBeatText(const QString& text);
    /// The song's beat texts in the order they first appear, at most 12: what
    /// the text popup offers.
    Q_INVOKABLE QStringList songTexts() const;
    /// How many verses the caret's staff sings (ADR-0084).
    Q_INVOKABLE int caretVerseCount() const;
    /// Verse `verse` (0 for the first) of the caret's staff as typed
    /// (ADR-0084): "first", the measure it starts at, and "text".
    Q_INVOKABLE QVariantMap caretVerse(int verse) const;
    /// Types verse `verse` of the caret's staff from measure `first` on, a
    /// syllable for each note of its first voice, as one undo step; an empty
    /// text takes the verse away (ADR-0084). Returns how many syllables after
    /// the last note were left out.
    Q_INVOKABLE int setVerse(int verse, int first, const QString& text);
    [[nodiscard]] QString caretChord() const;
    [[nodiscard]] QString caretText() const;
    /// The vibrato the caret's notes all have, numbered as core::Vibrato (0
    /// none), and the one setVibrato() gives them (ADR-0058).
    [[nodiscard]] int caretVibrato() const;
    Q_INVOKABLE void setVibrato(int kind);
    /// The dynamic at the caret (ADR-0047), numbered as core::Dynamic (0 ppp
    /// to 7 fff): the notes there, or the last ones struck before them.
    [[nodiscard]] int voiceDynamic() const;
    [[nodiscard]] bool hasVoiceDynamic() const;
    Q_INVOKABLE void setVoiceDynamic(int level);
    Q_INVOKABLE void clearVoiceDynamic();
    /// Sets the dynamic of the caret's note, or of each one chosen, and of no
    /// other: the note menu's.
    Q_INVOKABLE void setNoteDynamic(int dynamic);
    /// "ppp" to "fff", as the score writes them.
    Q_INVOKABLE QString dynamicName(int dynamic) const;

    /// The clef in force at the caret (ADR-0087) as the measure popup offers
    /// it: 0 treble, 1 bass, 2 alto, 3 tenor, the octave forms as the plain
    /// ones; -1 on a drum staff or without a caret.
    [[nodiscard]] int caretClef() const;
    /// Changes the clef of the caret's staff from the caret's measure on, `clef`
    /// numbered as caretClef(); the staff keeps its octave (ADR-0087).
    Q_INVOKABLE void setClef(int clef);
    /// The clef in force on staff `staff` of track `track` at `measure`,
    /// numbered as caretClef(); -1 on a drum staff or for a place the song
    /// does not have.
    Q_INVOKABLE [[nodiscard]] int clefAt(int track, int staff, int measure) const;
    /// Changes the clef of that staff from `measure` on, as setClef() does at
    /// the caret, the caret staying where it is: for a clef picked on the
    /// page (ADR-0130).
    Q_INVOKABLE void setClefFrom(int track, int staff, int measure, int clef);
    /// How many measures the sign on the caret's measure repeats: 0 without
    /// one, 1 or 2 (ADR-0102).
    [[nodiscard]] int caretRepeat() const;
    /// Makes the caret's measure repeat the measure before it (1), or it and
    /// the next the two before them (2); 0 takes the sign away, writing out
    /// what it played (ADR-0102).
    Q_INVOKABLE void setMeasureRepeat(int measures);

signals:
    void documentChanged();
    /// The caret moved, or what is at it changed.
    void caretChanged();

private:
    /// The song being edited; null without a document or before a song is open.
    [[nodiscard]] const core::Song* editedSong() const {
        return document_ ? document_->editedSong() : nullptr;
    }
    /// Whether there is a song with a place for the caret: what an edit at
    /// the caret needs.
    [[nodiscard]] bool editing() const {
        const core::Song* song = editedSong();
        return song != nullptr && core::hasCaret(*song);
    }
    /// The song being edited, its caret and the duration typing uses; only
    /// where editedSong() is not null.
    [[nodiscard]] const core::Song& edited() const { return *editedSong(); }
    [[nodiscard]] const core::Caret& where() const { return document_->session().caret(); }
    [[nodiscard]] core::Duration inputDuration() const { return document_->session().input(); }

    /// core::editPlaces() where an effect of a note goes: on the notes chosen,
    /// or on the caret's.
    void changeEach(const core::PlaceEdit& make);
    /// What `read(song, place)` answers at every one of those; a default value
    /// where they differ, and without a caret.
    template <typename Read>
    [[nodiscard]] auto shared(const Read& read) const;
    /// What caretStatus() calls the kinds of an effect, numbered as their enums
    /// in ghostnote_core, and how far a bend or the whammy bar goes, in cents:
    /// "Bend and release 1/2", "Dive -1", "Shift slide". Nothing for none.
    [[nodiscard]] QString bendName(int form, int cents) const;
    [[nodiscard]] QString whammyName(int form, int cents) const;
    [[nodiscard]] QString whammyAmount(int cents) const;
    [[nodiscard]] QString bassTechniqueName(int technique) const;
    [[nodiscard]] QString slideInName(int kind) const;
    [[nodiscard]] QString slideOutName(int kind) const;
    [[nodiscard]] QString harmonicName(int kind) const;
    /// Makes an entry from the song being edited and enters it, reporting
    /// what it throws through editFailed().
    void runEntry(const std::function<core::Entry(const core::Song&)>& make);
    QPointer<ScoreDocument> document_;
};

} // namespace ghostnote::app
