// SPDX-License-Identifier: AGPL-3.0-or-later
// The caret on a staff of notation (ADR-0491, ADR-0503).
#pragma once

#include <ghostnote/core/string_choice.hpp>

#include "caret_editor.hpp"
#include "score_document.hpp"
#include "writing_aids.hpp"
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// While it is on the notation, the caret marks a note to write there: a step
/// of the staff at the document's caret beat. On a tablature the document's
/// caret marks a string and this one is not active. Where one presses, one
/// writes: the view tells it the clicks and the keys first, and what it does
/// not take goes on to the document's.
///
/// On a staff with strings it says which string the note marked would go on
/// (core::planWritten()) and takes another before the note is written: a digit,
/// Ctrl and an arrow, or a click on the string, which leaves the note waiting
/// there (`onString`) until Enter or a second click writes it.
class StaffCaret : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(ghostnote::app::CaretEditor* editor MEMBER editor_ NOTIFY documentChanged)
    Q_PROPERTY(ghostnote::app::WritingAids aids READ aids WRITE setAids NOTIFY documentChanged)
    /// Whether writing past the end of the song adds a measure to it.
    Q_PROPERTY(bool addsMeasures MEMBER addsMeasures_ NOTIFY documentChanged)
    /// Whether the caret marks a note of the notation.
    Q_PROPERTY(bool active READ active NOTIFY changed)
    /// Whether the note marked waits on a string the pointer or the arrows
    /// chose: there a digit is a fret, which takes its place.
    Q_PROPERTY(bool onString READ onString NOTIFY changed)
    /// The note it marks, empty while it marks none on the page: "x" and "y"
    /// (the centre of its notehead), "top" and "bottom" (the staff's outer
    /// lines), "space" (its line space), "name" ("F♯5") and "there" (whether
    /// the beat has it already).
    Q_PROPERTY(QVariantMap place READ place NOTIFY changed)
    /// What writing the note would leave on the tablature: "x", "y" (the middle
    /// of a number), "space", "fret" and "kind", which is "new", "moved" (a note
    /// of the chord on another string), "gone" (one that goes) or "offered" (the
    /// string under the pointer); "far" for one that is hard to play.
    Q_PROPERTY(QVariantList numbers READ numbers NOTIFY changed)
    /// The note the caret is on, on the other view of its staff: round its
    /// number while the caret is on the notation, round its head on a tablature.
    Q_PROPERTY(QRectF twin READ twin NOTIFY changed)
    /// What to tell by the note: "text" and "level", "refused", "warning" or
    /// "info"; empty for nothing.
    Q_PROPERTY(QVariantMap notice READ notice NOTIFY changed)
    /// Where the caret is, for the status bar; empty on a tablature.
    Q_PROPERTY(QString status READ status NOTIFY changed)
    /// The keys that do something with the note marked, not written yet: "keys"
    /// and "does", as few as there are.
    Q_PROPERTY(QVariantList keys READ keys NOTIFY changed)

public:
    explicit StaffCaret(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] const WritingAids& aids() const { return aids_; }
    void setAids(const WritingAids& aids);
    [[nodiscard]] bool active() const { return active_; }
    [[nodiscard]] bool onString() const { return onString_; }
    [[nodiscard]] const QVariantMap& place() const { return shown_.place; }
    [[nodiscard]] const QVariantList& numbers() const { return shown_.numbers; }
    [[nodiscard]] QRectF twin() const { return shown_.twin; }
    [[nodiscard]] const QVariantMap& notice() const { return shown_.notice; }
    [[nodiscard]] const QString& status() const { return shown_.status; }
    [[nodiscard]] const QVariantList& keys() const { return shown_.keys; }

    /// A click where the note waits already, at (x, y) of page `page` in staff
    /// spaces, puts it. Whether it did.
    Q_INVOKABLE bool write(int page, double x, double y);
    /// A click on a string of the beat, with a note marked on the notation: asks
    /// for that string. Whether the click was one.
    Q_INVOKABLE bool pick(int page, double x, double y);
    /// The pointer is over (x, y): offers the string there. Whether there is one.
    Q_INVOKABLE bool over(int page, double x, double y);
    /// The document's caret was put where (x, y) is: this one marks the note
    /// there on a staff of notation, the beat's nearest one with `onNote`, and
    /// lets go on any other.
    Q_INVOKABLE void mark(int page, double x, double y, bool onNote);
    /// Whether the room between the notation and its tablature is the
    /// notation's: while the caret is there.
    Q_INVOKABLE [[nodiscard]] bool holdsGap() const { return active_ && !onString_; }
    /// Carries out a key pressed with `modifiers`, typing `text`; false when
    /// it is not this caret's. Up on the first string goes to the notation and
    /// down past its lowest note back to the tablature.
    Q_INVOKABLE bool press(int key, int modifiers, const QString& text);
    /// The caret's note was moved to another pitch: marks it there.
    Q_INVOKABLE void follow();
    /// Back to the tablature.
    Q_INVOKABLE void leave();

signals:
    void documentChanged();
    void changed();
    /// What was written took notes along, changed or moved them.
    void took(const QString& message);

private:
    /// How a note is asked for: a place pointed at, or the name of a note.
    enum class Way { Point, Letter };
    struct Notice {
        QString text;
        QString more{};
        QString level = QStringLiteral("refused");
        /// Whether it tells of a note not written, or of notes lost.
        bool important = true;
    };
    struct Shown {
        bool active = false;
        bool onString = false;
        QVariantMap place{};
        QVariantList numbers{};
        QRectF twin{};
        QVariantMap notice{};
        QString status{};
        QVariantList keys{};
        friend bool operator==(const Shown&, const Shown&) = default;
    };

    [[nodiscard]] std::vector<core::RollNoteRef> notes() const;
    /// The note of the beat written nearest to `step`.
    [[nodiscard]] std::optional<int> nearestNote(int step) const;
    /// The note of the beat written on `step`.
    [[nodiscard]] std::optional<core::RollNoteRef> noteOn(int step) const;
    /// The place of `written` on the page shown, if the staff's notation is.
    [[nodiscard]] std::optional<notation::NotePlace> placeOf(int written) const;
    [[nodiscard]] std::optional<notation::StaffBox> tablature() const;
    /// How many strings the caret's staff has, 0 for none.
    [[nodiscard]] int stringCount() const;
    /// "F♯5", as the staff writes the step with the key's accidental.
    [[nodiscard]] QString nameOf(int written) const;
    [[nodiscard]] QString nameOf(const core::Note& note) const;

    [[nodiscard]] core::PitchMode modeFor(Way way) const;
    [[nodiscard]] core::StringPlan plan(int written, core::PitchMode mode) const;
    /// The fret of the note marked on `string`, when it has one there.
    [[nodiscard]] std::optional<int> fretOn(int string) const;
    /// The nearest string past `from` that has the note marked, 0 for none.
    [[nodiscard]] int nextString(int from, bool up) const;
    [[nodiscard]] Notice refusal(const core::StringPlan& plan, int written) const;
    /// What is worth saying of a plan that can be written; no text for nothing.
    [[nodiscard]] Notice remark(const core::StringPlan& plan, core::PitchMode mode,
                                int written) const;
    /// Why `string` cannot take the note marked, and which ones can.
    [[nodiscard]] Notice unreached(int string) const;
    /// What writing by a plan did to the notes that were there, once done.
    [[nodiscard]] QString tookMessage(const core::StringPlan& plan, core::PitchMode mode,
                                      int written) const;
    [[nodiscard]] bool tells(const Notice& notice) const;
    [[nodiscard]] int stringUnder(int page, double x, double y) const;

    void set(bool active, int written);
    void put(int written, Way way, bool addToChord);
    void ask(int string);
    /// A digit on the notation: the string of the note marked, 0 for the one
    /// proposed.
    void askOrMove(int string);
    /// The entry that moves `note` to another string, made with the caret on it;
    /// `noString` when there is none.
    void moveNote(const core::RollNoteRef& note,
                  const std::function<core::Entry(const core::Caret&)>& make,
                  const Notice& noString);
    /// Ctrl and an arrow: the next string that has the note marked.
    bool toOtherString(bool up);
    /// Shift and an arrow: the next note of the chord joins the ones chosen.
    bool extendChord(bool up);
    void typeFret(int digit);
    /// The document's caret goes to `string` of its beat.
    void toString(int string);
    bool take(int key, Qt::KeyboardModifiers held, const QString& text);
    bool step(bool up);
    /// Chooses the beat's note that is marked, unless something is chosen
    /// already. Whether it did.
    bool chooseMarked();
    /// The document's caret or its page changed.
    void refresh();
    void show();
    void showNote(Shown& shown, const notation::NotePlace& place) const;
    void showNumbers(Shown& shown, const core::StringPlan& plan, core::PitchMode mode, double x,
                     double gap, const std::function<double(int)>& stringY) const;
    void showKeys(Shown& shown, const core::StringPlan& plan) const;
    [[nodiscard]] static QVariantMap keyHint(const QString& keys, const QString& does);

    QPointer<ScoreDocument> document_;
    CaretEditor* editor_ = nullptr;
    WritingAids aids_;
    bool addsMeasures_ = false;
    bool active_ = false;
    bool onString_ = false;
    int written_ = 0;
    /// The string asked for the note marked, and the fret that puts the hand
    /// at, which stays for other notes of the beat; 0 for none.
    int asked_ = 0;
    int handFret_ = 0;
    int offered_ = 0; ///< the string under the pointer
    std::optional<Notice> said_;
    /// The caret whose note it last marked.
    core::Caret at_;
    /// The beat last written and where the caret went on to from it.
    std::optional<core::Caret> last_;
    core::Caret after_;
    bool writing_ = false;
    Shown shown_;
};

} // namespace ghostnote::app
