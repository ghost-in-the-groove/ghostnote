// SPDX-License-Identifier: AGPL-3.0-or-later
// The lyric sheet (ADR-0480) as the interface shows and edits it: the rows of
// core::LyricSheet for the staff at the caret, the row being written and the
// lyrics marked by ear. Every edit goes through the document.
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/lyric_sheet.hpp>
#include <ghostnote/core/syllables.hpp>

#include "lyric_row_geometry.hpp"
#include "score_document.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtQmlIntegration>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

/// The notes of a row, as its item draws them.
struct LyricRowMusic {
    struct Note {
        int pitch = 0;                            ///< the highest of its beat, a MIDI key
        std::vector<std::pair<int, int>> frets{}; ///< string from 0 at the top, and fret
        double part = 1.0; ///< how much of the time to the next note it sounds
        bool slurred = false;
    };
    std::vector<double> starts{}; ///< in whole notes from the first note
    double length = 0.0;
    std::vector<double> bars{};
    std::vector<Note> notes{};
    std::vector<std::pair<double, QString>> chords{};
    int strings = 0; ///< of a fretted staff, otherwise 0
};

/// The words of a row.
struct LyricRowWords {
    struct Part {
        int begin = 0; ///< in `text`, as QString counts
        int end = 0;
        bool wordStart = true;
        bool wordEnd = true;
    };
    QString text{};
    std::vector<Part> parts{};
    std::vector<std::size_t> notes{}; ///< the note of each part (core::LyricLine::notes)
    /// The words are those of the first verse, heard where the row has none.
    bool borrowed = false;
};

class LyricSheetModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Reads the song only while it is shown.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    /// Whether words are parted by the rules of Spanish, or only at hyphens.
    /// The words written say it at first and, without any, those pasted or the
    /// language of the interface; choosing parts every line again.
    Q_PROPERTY(bool spanish READ spanish WRITE setSpanish NOTIFY sheetChanged)
    Q_PROPERTY(bool fretted READ fretted NOTIFY sheetChanged)
    /// No row sings anything.
    Q_PROPERTY(bool empty READ empty NOTIFY sheetChanged)
    Q_PROPERTY(int count READ count NOTIFY sheetChanged)
    /// The row being written, or -1.
    Q_PROPERTY(int row READ row WRITE setRow NOTIFY rowChanged)
    /// What it says, as typed.
    Q_PROPERTY(QString text READ text NOTIFY textChanged)
    /// Whether its syllables are all where they go by themselves.
    Q_PROPERTY(bool settled READ settled NOTIFY sheetChanged)
    /// What there is to know of that row, or of what was just done.
    Q_PROPERTY(QString hint READ hint NOTIFY hintChanged)
    /// Lines pasted that the song has no notes for; not part of the song.
    Q_PROPERTY(QStringList unplaced READ unplaced NOTIFY unplacedChanged)
    /// Where playback is, in seconds, while the song plays; negative otherwise.
    Q_PROPERTY(double position READ position WRITE setPosition NOTIFY positionChanged)
    Q_PROPERTY(int playedRow READ playedRow NOTIFY playedChanged)
    /// Lyrics are being marked by ear.
    Q_PROPERTY(bool marking READ marking NOTIFY markingChanged)
    Q_PROPERTY(int marked READ marked NOTIFY markingChanged)
    /// The syllable the next tap marks.
    Q_PROPERTY(QString nextSyllable READ nextSyllable NOTIFY markingChanged)

public:
    enum Role : int {
        HeadingRole = Qt::UserRole + 1, ///< of the stanza, on its first row
        PassRole,                       ///< which time it is sung, when there are several
        MeasureRole,                    ///< of the first note, from 1
        LeftoverRole,                   ///< syllables without a note
        RunsOnRole,                     ///< they can go on in the next row
        TextRole,
    };

    explicit LyricSheetModel(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] bool spanish() const noexcept;
    void setSpanish(bool spanish);
    [[nodiscard]] bool fretted() const noexcept;
    [[nodiscard]] bool empty() const;
    [[nodiscard]] int count() const noexcept;
    [[nodiscard]] int row() const noexcept { return row_; }
    void setRow(int row);
    [[nodiscard]] QString text() const;
    [[nodiscard]] bool settled() const;
    [[nodiscard]] QString hint() const;
    [[nodiscard]] QStringList unplaced() const { return unplaced_; }
    [[nodiscard]] double position() const noexcept { return position_; }
    void setPosition(double seconds);
    [[nodiscard]] int playedRow() const noexcept { return played_.row; }
    /// The last note of playedRow() played, or -1.
    [[nodiscard]] int playedNote() const noexcept { return played_.note; }
    /// Whether that note still sounds: a rest may follow it.
    [[nodiscard]] bool sounding() const noexcept { return played_.sounding; }
    [[nodiscard]] bool marking() const noexcept { return marking_.has_value(); }
    [[nodiscard]] int marked() const noexcept { return marking_ ? marking_->count : 0; }
    [[nodiscard]] QString nextSyllable() const;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// The row of the caret's beat, the first one when it is on none; -1
    /// without any.
    Q_INVOKABLE int rowAtCaret() const;
    /// Takes the caret of the score to the first note of a row.
    Q_INVOKABLE void caretToRow(int row);
    /// When a row is played, in seconds, or -1 when it never is.
    Q_INVOKABLE double secondsAt(int row) const;

    /// The highest pitch of a note of a row, a MIDI key.
    Q_INVOKABLE int pitchAt(int row, int note) const;

    /// The row being written says `text`.
    Q_INVOKABLE void type(const QString& text);
    /// Ends the line at `at` of its text: what follows goes to the next row,
    /// or, with `keep`, stays on its notes. Without anything after, the next
    /// row is the one written from now on.
    Q_INVOKABLE void breakLine(int at, bool keep);
    /// Joins the row to the one before it.
    Q_INVOKABLE void joinUp();
    /// Moves the syllable at `at` of the text `by` notes.
    Q_INVOKABLE void nudge(int at, int by);
    /// Puts the lines of `text` on the rows from the one being written on.
    Q_INVOKABLE void pour(const QString& text);
    /// Pours the text of the clipboard when it has several lines; false when
    /// it is for the row to paste.
    Q_INVOKABLE bool pasteLines();
    /// Moves a syllable of a row to a note.
    Q_INVOKABLE void moveSyllable(int row, int syllable, int note);
    /// Every syllable of the row being written goes where it falls by itself.
    Q_INVOKABLE void settle();
    /// Parts the longest note of a row for a syllable without one.
    Q_INVOKABLE void splitNote(int row);
    /// The syllables of a row without a note go on in the next one.
    Q_INVOKABLE void runOn(int row);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void dropUnplaced();

    /// Starts marking the lyrics by ear from the row being written, or the
    /// first with words from it on, and says when it is played; -1 without any.
    Q_INVOKABLE double startMarking();
    /// The next syllable is sung at `seconds`.
    Q_INVOKABLE void mark(double seconds);
    /// Ends marking and leaves what was marked, in one undo step.
    Q_INVOKABLE void finishMarking();

    // ---- For LyricRowItem -----------------------------------------------------

    [[nodiscard]] LyricRowMusic music(int row) const;
    /// The words of a row as typed or, while marking, as marked so far.
    [[nodiscard]] LyricRowWords words(int row) const;
    /// Where its syllables would be with one of them moved.
    [[nodiscard]] std::vector<std::size_t> moved(int row, int syllable, int note) const;

signals:
    void documentChanged();
    void activeChanged();
    void sheetChanged();
    void rowChanged();
    void textChanged();
    void hintChanged();
    void unplacedChanged();
    void positionChanged();
    void playedChanged();
    void markingChanged();
    /// The words or the notes of a row are others.
    void rowEdited(int row);
    /// The field must show text() with its cursor at `cursor`.
    void fieldReset(int cursor);

private:
    // When a note of a row sounds.
    struct Moment {
        double from = 0.0;
        double to = 0.0;
        int row = 0;
        int note = 0;
    };
    struct Played {
        int row = -1;
        int note = -1;
        bool sounding = false;
        friend bool operator==(const Played&, const Played&) = default;
    };
    struct Marking {
        std::vector<core::PlacedRow> rows{};
        std::size_t row = 0;
        std::size_t syllable = 0;
        int count = 0;
    };

    void songChanged();
    /// Forgets what was kept of the song shown before.
    void forgetSong();
    /// Reads the song anew: another song, staff or rule.
    void reload();
    /// Reads the song after an edit, the rows that stay keeping their place;
    /// `musicToo` when more than the lyrics may have changed.
    void rebuild(bool musicToo);
    [[nodiscard]] const core::LyricRow* rowOf(int row) const;
    [[nodiscard]] core::Caret caret() const;
    /// Runs `entry` and shows what it did. True when the song changed.
    bool edit(core::Entry entry, ScoreDocument::EditRun* run = nullptr);
    void keepStart(std::size_t row);
    void dropStart(std::size_t row);
    void writeAt(int row, int cursor);
    void say(const QString& what);
    [[nodiscard]] int syllableAt(int cursor) const;
    [[nodiscard]] const std::vector<Moment>& moments() const;
    void findPlayed();

    QPointer<ScoreDocument> document_;
    bool active_ = false;
    core::SyllableRule rule_ = core::SyllableRule::Spanish;
    bool ruleChosen_ = false;
    std::optional<core::LyricSheet> sheet_;
    int count_ = 0; ///< of the rows, as the views know them
    std::size_t track_ = 0;
    std::size_t staff_ = 0;
    int row_ = -1;
    /// What was typed in the row, when the song cannot say it: a space at its
    /// end, a hyphen just written.
    std::optional<QString> draft_;
    /// The notes where rows start without a line written before them.
    std::vector<core::LyricNote> starts_;
    ScoreDocument::EditRun typing_{};
    bool editing_ = false;
    QString said_;
    QStringList unplaced_;
    /// The words there were before the text those are of was poured.
    QString beforePour_;
    double position_ = -1.0;
    Played played_;
    mutable std::optional<std::vector<Moment>> moments_;
    std::optional<Marking> marking_;
};

} // namespace ghostnote::app
