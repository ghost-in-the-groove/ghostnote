// SPDX-License-Identifier: AGPL-3.0-or-later
// The track being set up before it is in the song (ADR-0485).
#pragma once

#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQmlIntegration>

#include <optional>

namespace ghostnote::app {

/// `tuning` with string `string`, 1 the highest, `semitones` higher; nullopt when
/// there is no such string or it takes no such note (TrackDraft::kLowestString).
[[nodiscard]] std::optional<core::Tuning> turnedString(const core::Tuning& tuning, int string,
                                                       int semitones);

/// A track of an instrument, or of a bare General MIDI sound, as it would be
/// added: what the Add track window shows, changes and plays. Nothing reaches
/// the document until add().
///
/// The name, its abbreviation and the colour follow the instrument and the song
/// until they are given: then they stay, whatever instrument is chosen, until
/// the track is added.
class TrackDraft : public QObject {
    Q_OBJECT
    QML_ELEMENT
    /// Where it is added; its tracks say which names and colours are taken.
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Whether there is an instrument.
    Q_PROPERTY(bool ready READ isReady NOTIFY changed)
    Q_PROPERTY(QString preset READ preset NOTIFY changed)
    Q_PROPERTY(QString instrument READ instrument NOTIFY changed)
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY changed)
    Q_PROPERTY(QString shortName READ shortName WRITE setShortName NOTIFY changed)
    Q_PROPERTY(QColor colour READ colour WRITE setColour NOTIFY changed)
    /// The key of its drawing, and those it may have instead, that one first.
    Q_PROPERTY(QString icon READ icon WRITE setIcon NOTIFY changed)
    Q_PROPERTY(QStringList icons READ icons NOTIFY changed)
    /// "fretted", "percussion", "keyboard" or "pitched".
    Q_PROPERTY(QString kind READ kind NOTIFY changed)
    Q_PROPERTY(int program READ program WRITE setProgram NOTIFY changed)
    Q_PROPERTY(QString sound READ soundName NOTIFY changed)
    /// Notation, tablature or both: ScoreDocument::View.
    Q_PROPERTY(int view READ view WRITE setView NOTIFY changed)
    Q_PROPERTY(bool fretted READ isFretted NOTIFY changed)
    /// How many strings it has, and may have: none when there is no choice.
    Q_PROPERTY(int strings READ strings WRITE setStrings NOTIFY changed)
    Q_PROPERTY(QVariantList stringChoices READ stringChoices NOTIFY changed)
    /// The fret of the capo, 0 without one; basses take none.
    Q_PROPERTY(int capo READ capo WRITE setCapo NOTIFY changed)
    Q_PROPERTY(bool takesCapo READ takesCapo NOTIFY changed)
    /// The open strings from the lowest, "E2 A2 D3 G3 B3 E4", what that tuning
    /// is called, and the tunings known for that many strings: [{id, name,
    /// notes}].
    Q_PROPERTY(QString tuning READ tuning NOTIFY changed)
    Q_PROPERTY(QString tuningName READ tuningName NOTIFY changed)
    Q_PROPERTY(QVariantList tunings READ tunings NOTIFY changed)
    /// Each open string from the highest, as "E4".
    Q_PROPERTY(QStringList openStrings READ openStrings NOTIFY changed)
    /// One staff or two, where the instrument may be written on either.
    Q_PROPERTY(int staves READ staves WRITE setStaves NOTIFY changed)
    Q_PROPERTY(bool choosesStaves READ choosesStaves NOTIFY changed)
    /// "Sounds a tone lower than written"; "" when it sounds as it is written.
    Q_PROPERTY(QString transposition READ transposition NOTIFY changed)

public:
    static constexpr int kMaxCapo = 12;
    /// The notes a string may be turned to.
    static constexpr int kLowestString = 16;
    static constexpr int kHighestString = 88;

    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] bool isReady() const noexcept { return preset_ != nullptr; }
    [[nodiscard]] QString preset() const;
    [[nodiscard]] QString instrument() const;
    [[nodiscard]] QString name() const;
    void setName(const QString& name);
    [[nodiscard]] QString shortName() const;
    void setShortName(const QString& name);
    [[nodiscard]] QColor colour() const;
    void setColour(const QColor& colour);
    [[nodiscard]] QString icon() const;
    void setIcon(const QString& key);
    [[nodiscard]] QStringList icons() const;
    [[nodiscard]] QString kind() const;
    [[nodiscard]] int program() const noexcept { return program_; }
    void setProgram(int program);
    [[nodiscard]] QString soundName() const;
    [[nodiscard]] int view() const noexcept { return static_cast<int>(view_); }
    void setView(int view);
    [[nodiscard]] bool isFretted() const noexcept { return tuning_.has_value(); }
    [[nodiscard]] int strings() const noexcept { return tuning_ ? tuning_->stringCount() : 0; }
    void setStrings(int count);
    [[nodiscard]] QVariantList stringChoices() const;
    [[nodiscard]] int capo() const noexcept { return capo_; }
    void setCapo(int fret);
    [[nodiscard]] bool takesCapo() const;
    [[nodiscard]] QString tuning() const;
    [[nodiscard]] QString tuningName() const;
    [[nodiscard]] QVariantList tunings() const;
    [[nodiscard]] QStringList openStrings() const;
    [[nodiscard]] int staves() const noexcept { return staves_; }
    void setStaves(int count);
    [[nodiscard]] bool choosesStaves() const;
    [[nodiscard]] QString transposition() const;

    /// What it sounds and is written as, without a name or a colour.
    [[nodiscard]] core::Track sound() const;
    /// The whole track. Needs isReady().
    [[nodiscard]] core::Track track() const;

    /// Starts again with the instrument `preset`, in `tuning` when it is given,
    /// keeping the name, abbreviation and colour given.
    Q_INVOKABLE void choose(const QString& preset, const QString& tuning = {});
    /// Forgets the name, abbreviation and colour given.
    Q_INVOKABLE void forget();
    /// Tunes its strings to a preset's id or to notes from the lowest, as many as
    /// it has. What is wrong with `text`, or "" once done.
    Q_INVOKABLE QString tune(const QString& text);
    /// Turns `string`, 1 the highest, by `semitones`, within what a string takes.
    Q_INVOKABLE void turn(int string, int semitones);
    /// Adds it to the document, in one undo step. Its place there, or -1; what
    /// was given is forgotten once it is in.
    Q_INVOKABLE int add();

signals:
    void documentChanged();
    void changed();

private:
    [[nodiscard]] QString freeName() const;
    [[nodiscard]] bool isBass() const;

    QPointer<ScoreDocument> document_;
    const core::InstrumentPreset* preset_ = nullptr;
    std::optional<QString> name_; ///< given; so are the next two
    std::optional<QString> shortName_;
    std::optional<QColor> colour_;
    QString icon_; ///< chosen, or "" for the instrument's
    int program_ = 0;
    ScoreDocument::View view_ = ScoreDocument::View::Standard;
    std::optional<core::Tuning> tuning_;
    int capo_ = 0;
    int staves_ = 1;
};

} // namespace ghostnote::app
