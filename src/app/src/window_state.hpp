// SPDX-License-Identifier: AGPL-3.0-or-later
// The window as it was when the app last quit: its place and size, its
// panels, its zoom, its page and its view (ADR-0137).
#pragma once

#include <ghostnote/notation/score_style.hpp>

#include "preferences.hpp"
#include "writing_aids.hpp"
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>

#include <span>

namespace ghostnote::app {

/// What the window looked like when the app last quit, kept in the settings
/// for the next start while `remember` is on (off for checks and screenshots,
/// which leave the person's window alone). The state is read when `remember`
/// turns on, which also puts `appWindow` back where it was, and written as
/// the app quits (`save()`).
///
/// The place and size are followed here, from `appWindow`: they are kept
/// once they have settled and only while the window is neither maximized nor
/// full screen, so that a maximized window comes back maximized over the
/// place it had before.
///
/// The lower panel's height, the continuous view, the layout marks, the
/// second digit and the dimmed voices are held here only: the window binds to
/// them and writes them as the person changes them (ADR-0403). The values
/// another module owns and decides (where the panels are and which show, the
/// themes, the lanes, the zoom) are written in as they change, with
/// `stateChanged`.
class WindowState : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    /// Keeps the state in this INI file instead of the app's settings
    /// (tests and `--window-state`). Set before `remember` turns on.
    Q_PROPERTY(
        QString settingsFile READ settingsFile WRITE setSettingsFile NOTIFY settingsFileChanged)
    /// Whether the settings held a state when `remember` turned on.
    Q_PROPERTY(bool restored READ restored NOTIFY rememberChanged)
    /// The window it puts back and follows.
    Q_PROPERTY(QWindow* appWindow READ appWindow WRITE setAppWindow NOTIFY appWindowChanged)
    /// The window's place and size the last time it was neither maximized
    /// nor full screen; invalid until it is known.
    Q_PROPERTY(QRect geometry READ geometry NOTIFY geometryChanged)
    /// Whether the window was maximized.
    Q_PROPERTY(bool maximized READ maximized NOTIFY geometryChanged)
    /// Where the panels dock, which ones show and which are in a window of
    /// their own (PanelLayout::state, ADR-0421).
    Q_PROPERTY(QString panels MEMBER panels_ NOTIFY stateChanged)
    /// The height of the panels under the score (ADR-0265), in pixels
    /// (kLowerPanelHeight at first; read back within kLowestPanel and
    /// kHighestPanel), and the lower panel's lanes (LowerLanes::state()).
    Q_PROPERTY(int lowerPanelHeight READ lowerPanelHeight WRITE setLowerPanelHeight NOTIFY
                   lowerPanelHeightChanged)
    /// The lower panel spans the whole window, under the palette and the right
    /// dock (they end at its top), instead of the score's width.
    Q_PROPERTY(bool lowerPanelFullWidth MEMBER lowerPanelFullWidth_ NOTIFY stateChanged)
    /// Folded to its tabs, and how it marks the open one and folds (ADR-0488).
    Q_PROPERTY(bool lowerPanelFolded MEMBER lowerPanelFolded_ NOTIFY stateChanged)
    Q_PROPERTY(QString lowerTabStyle READ lowerTabStyle WRITE setLowerTabStyle NOTIFY
                   lowerPanelLookChanged)
    Q_PROPERTY(QString lowerFoldButton READ lowerFoldButton WRITE setLowerFoldButton NOTIFY
                   lowerPanelLookChanged)
    Q_PROPERTY(QString lowerLanes MEMBER lowerLanes_ NOTIFY stateChanged)
    /// The effect whose full view the Effects tab showed (ADR-0413), as
    /// EffectChainEditor::view writes it ("track:3"); empty for none.
    Q_PROPERTY(QString lowerEffect MEMBER lowerEffect_ NOTIFY stateChanged)
    Q_PROPERTY(QString lowerRig MEMBER lowerRig_ NOTIFY stateChanged)
    /// What the zoom follows: "page" (the page across the view up to the
    /// reading zoom, ADR-0133), "width", or "" for `zoom`, chosen by hand.
    Q_PROPERTY(QString zoomFit READ zoomFit WRITE setZoomFit NOTIFY stateChanged)
    Q_PROPERTY(double zoom MEMBER zoom_ NOTIFY stateChanged)
    Q_PROPERTY(
        int interfaceScale READ interfaceScale WRITE setInterfaceScale NOTIFY interfaceScaleChanged)
    /// The language of the interface, "system", "es" or "en": read as the app
    /// starts (kLanguageKey), so a change waits for the next start.
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY generalChanged)
    /// What shows when the app starts without a file: "welcome", "last" (the
    /// song of `lastSong`, at `lastMeasure`) or "new".
    Q_PROPERTY(QString startWith READ startWith WRITE setStartWith NOTIFY generalChanged)
    /// The file of the song shown last, as a URL, and its caret's measure.
    Q_PROPERTY(QString lastSong MEMBER lastSong_ NOTIFY lastSongChanged)
    Q_PROPERTY(int lastMeasure MEMBER lastMeasure_ NOTIFY lastSongChanged)
    /// The interface moves nothing by itself but the playback cursor.
    Q_PROPERTY(bool reduceMotion MEMBER reduceMotion_ NOTIFY generalChanged)
    /// A note sounds as it is written (AudioController::hearEntries).
    Q_PROPERTY(bool hearOnEntry MEMBER hearOnEntry_ NOTIFY generalChanged)
    /// How loud the clicks are (AudioController::clickVolume).
    Q_PROPERTY(
        int metronomeVolume READ metronomeVolume WRITE setMetronomeVolume NOTIFY generalChanged)
    /// Whether the window is light or dark (Themes::appearance, ADR-0288):
    /// "system", "light" or "dark"; anything else read back is "system".
    Q_PROPERTY(QString appearance READ appearance WRITE setAppearance NOTIFY stateChanged)
    /// The theme kept for a light window and for a dark one, by id; "" for
    /// the default. Themes takes only the ids it knows.
    Q_PROPERTY(QString lightTheme MEMBER lightTheme_ NOTIFY stateChanged)
    Q_PROPERTY(QString darkTheme MEMBER darkTheme_ NOTIFY stateChanged)
    /// The page in the light themes and in the dark ones (Themes, ADR-0289),
    /// by id; "" for each theme's own. Themes takes only the ids it knows.
    /// Kept before as the dark page in dark themes (ADR-0114): read back
    /// turned off, it is the white page in the dark themes.
    Q_PROPERTY(QString lightThemePage MEMBER lightThemePage_ NOTIFY stateChanged)
    Q_PROPERTY(QString darkThemePage MEMBER darkThemePage_ NOTIFY stateChanged)
    Q_PROPERTY(QString scoreStyle READ scoreStyle WRITE setScoreStyle NOTIFY engravingChanged)
    Q_PROPERTY(QString staffStroke READ staffStroke WRITE setStaffStroke NOTIFY engravingChanged)
    /// How the symbols of a guitar are drawn and coloured, as
    /// notation::SymbolDrawings and SymbolColours write them, and the palettes
    /// the reader kept (SymbolPreferences, ADR-0476); what cannot be read is
    /// as at first.
    Q_PROPERTY(QString symbolDrawings MEMBER symbolDrawings_ NOTIFY symbolsChanged)
    Q_PROPERTY(QString symbolColours MEMBER symbolColours_ NOTIFY symbolsChanged)
    Q_PROPERTY(QString symbolPalettes MEMBER symbolPalettes_ NOTIFY symbolsChanged)
    /// How the caret and its measure show ("soft", "filled" or "dim"), and the
    /// colours the reader gave the marks over the score, as MarkChoices keeps
    /// them (ADR-0491).
    Q_PROPERTY(QString caretLook READ caretLook WRITE setCaretLook NOTIFY scoreMarksChanged)
    Q_PROPERTY(QString scoreMarks MEMBER scoreMarks_ NOTIFY scoreMarksChanged)
    Q_PROPERTY(bool horizontalReading READ horizontalReading WRITE setHorizontalReading NOTIFY
                   horizontalReadingChanged)
    /// The continuous view (ADR-0057).
    Q_PROPERTY(bool continuous READ continuous WRITE setContinuous NOTIFY continuousChanged)
    /// The marks where the layout is adjusted (ADR-0152).
    Q_PROPERTY(bool layoutMarks READ layoutMarks WRITE setLayoutMarks NOTIFY layoutMarksChanged)
    /// Whether a note one clicks in the score shows its techniques beside it
    /// (ADR-0476).
    Q_PROPERTY(bool noteTechniques READ noteTechniques WRITE setNoteTechniques NOTIFY
                   noteTechniquesChanged)
    /// Whether the score shows the strokes each track's playing style decides
    /// (ADR-0495).
    Q_PROPERTY(bool playedStrokes MEMBER playedStrokes_ NOTIFY playedStrokesChanged)
    /// How wide the measures of a song that says none are, in percent
    /// (ScoreDocument::measureWidth, ADR-0505).
    Q_PROPERTY(int measureWidth READ measureWidth WRITE setMeasureWidth NOTIFY generalChanged)
    /// Softens voices other than the caret's on the score and Piano roll.
    Q_PROPERTY(bool dimInactiveVoices READ dimInactiveVoices WRITE setDimInactiveVoices NOTIFY
                   dimInactiveVoicesChanged)
    /// Whether voices 2 to 4 have a colour each while none is softened; off,
    /// all are in the ink of the notes.
    Q_PROPERTY(bool voiceColours MEMBER voiceColours_ NOTIFY voiceColoursChanged)
    /// Whether the caret says its voice's name over it, "V1", where a measure
    /// has several; its colour says it anyway.
    Q_PROPERTY(bool caretVoiceName MEMBER caretVoiceName_ NOTIFY caretVoiceNameChanged)
    Q_PROPERTY(bool extendOnWriteAdvance READ extendOnWriteAdvance WRITE setExtendOnWriteAdvance
                   NOTIFY extendOnWriteAdvanceChanged)
    Q_PROPERTY(
        bool showVoiceGaps READ showVoiceGaps WRITE setShowVoiceGaps NOTIFY showVoiceGapsChanged)
    /// How the score helps while one writes on it (ADR-0503): each choice, and
    /// all of them together for the score.
    Q_PROPERTY(bool mouseWriting READ mouseWriting WRITE setMouseWriting NOTIFY writingChanged)
    Q_PROPERTY(
        bool writingPreview READ writingPreview WRITE setWritingPreview NOTIFY writingChanged)
    Q_PROPERTY(bool writingKeys READ writingKeys WRITE setWritingKeys NOTIFY writingChanged)
    Q_PROPERTY(
        bool writingAdvance READ writingAdvance WRITE setWritingAdvance NOTIFY writingChanged)
    Q_PROPERTY(
        QString writingNotices READ writingNotices WRITE setWritingNotices NOTIFY writingChanged)
    Q_PROPERTY(QString noteDrag READ noteDrag WRITE setNoteDrag NOTIFY writingChanged)
    Q_PROPERTY(
        QString stringProposal READ stringProposal WRITE setStringProposal NOTIFY writingChanged)
    Q_PROPERTY(QString takenString READ takenString WRITE setTakenString NOTIFY writingChanged)
    Q_PROPERTY(QString overChord READ overChord WRITE setOverChord NOTIFY writingChanged)
    Q_PROPERTY(QString staffDigits READ staffDigits WRITE setStaffDigits NOTIFY writingChanged)
    Q_PROPERTY(ghostnote::app::WritingAids writing READ writing NOTIFY writingChanged)
    Q_PROPERTY(bool fillOnWriteAdvance READ fillOnWriteAdvance WRITE setFillOnWriteAdvance NOTIFY
                   fillOnWriteAdvanceChanged)
    Q_PROPERTY(QString masterPosition READ masterPosition WRITE setMasterPosition NOTIFY
                   masterPositionChanged)
    /// Height of each track row in the Tracks tab (kTracksRowHeight compact
    /// default, clamped within [kMinTracksRowHeight, kMaxTracksRowHeight]).
    Q_PROPERTY(int tracksRowHeight READ tracksRowHeight WRITE setTracksRowHeight NOTIFY
                   tracksRowHeightChanged)
    /// How long after a digit, in milliseconds, a second one makes a
    /// two-digit fret: 700 or 1500, or 0 for until another key; a time read
    /// back that is none of these is the default.
    Q_PROPERTY(int secondDigit READ secondDigit WRITE setSecondDigit NOTIFY secondDigitChanged)

public:
    /// Where the app's settings keep `language`.
    static constexpr const char* kLanguageKey = "window/language";
    /// How long the place and size must stay still to be kept: maximizing
    /// moves and resizes the window before it says it is maximized.
    static constexpr int kSettleMilliseconds = 250;
    /// Room left around a window placed again for its frame and title bar.
    static constexpr QSize kFrameRoom{16, 48};
    /// The lower panel's height at first, and the least and the most it may
    /// be, as the preferences table declares them (preferences.hpp).
    static constexpr int kLowerPanelHeight = preferences::get("lowerPanelHeight").defaultNumber;
    static constexpr int kLowestPanel = preferences::get("lowerPanelHeight").low;
    /// The least of a tab with a ruler and lanes, which stays that high while
    /// the Effects tab folds to a line (ADR-0484).
    static constexpr int kLowestLanes = 120;
    static constexpr int kHighestPanel = preferences::get("lowerPanelHeight").high;
    /// The height of a row of Tracks: 0, by the number of tracks; and its bounds.
    static constexpr int kTracksRowHeight = preferences::get("tracksRowHeight").defaultNumber;
    static constexpr int kMinTracksRowHeight = preferences::get("tracksRowHeight").low;
    static constexpr int kMaxTracksRowHeight = preferences::get("tracksRowHeight").high;

    explicit WindowState(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    [[nodiscard]] QString settingsFile() const { return settingsFile_; }
    void setSettingsFile(const QString& file);

    [[nodiscard]] bool restored() const noexcept { return restored_; }

    [[nodiscard]] QWindow* appWindow() const { return window_; }
    void setAppWindow(QWindow* window);

    [[nodiscard]] QRect geometry() const { return geometry_; }
    [[nodiscard]] bool maximized() const noexcept { return maximized_; }

    [[nodiscard]] QString panels() const { return panels_; }
    [[nodiscard]] int lowerPanelHeight() const noexcept { return lowerPanelHeight_; }
    void setLowerPanelHeight(int height);
    [[nodiscard]] QString lowerLanes() const { return lowerLanes_; }
    [[nodiscard]] QString lowerEffect() const { return lowerEffect_; }
    [[nodiscard]] QString lowerRig() const { return lowerRig_; }
    [[nodiscard]] QString zoomFit() const { return zoomFit_; }
    [[nodiscard]] int interfaceScale() const noexcept { return interfaceScale_; }
    void setInterfaceScale(int percent);
    void setZoomFit(const QString& fit);
    [[nodiscard]] double zoom() const noexcept { return zoom_; }
    [[nodiscard]] QString language() const { return language_; }
    void setLanguage(const QString& language);
    [[nodiscard]] QString startWith() const { return startWith_; }
    void setStartWith(const QString& what);
    [[nodiscard]] int metronomeVolume() const noexcept { return metronomeVolume_; }
    [[nodiscard]] int measureWidth() const noexcept { return measureWidth_; }
    void setMeasureWidth(int percent);
    void setMetronomeVolume(int volume);
    [[nodiscard]] QString appearance() const { return appearance_; }
    void setAppearance(const QString& appearance);
    [[nodiscard]] QString lightTheme() const { return lightTheme_; }
    [[nodiscard]] QString darkTheme() const { return darkTheme_; }
    [[nodiscard]] QString lightThemePage() const { return lightThemePage_; }
    [[nodiscard]] QString darkThemePage() const { return darkThemePage_; }
    [[nodiscard]] bool continuous() const noexcept { return continuous_; }
    [[nodiscard]] QString scoreStyle() const;
    [[nodiscard]] QString staffStroke() const;
    void setScoreStyle(const QString& name);
    void setStaffStroke(const QString& stroke);
    [[nodiscard]] QString symbolDrawings() const { return symbolDrawings_; }
    [[nodiscard]] QString symbolColours() const { return symbolColours_; }
    [[nodiscard]] QString symbolPalettes() const { return symbolPalettes_; }
    [[nodiscard]] QString caretLook() const { return caretLook_; }
    void setCaretLook(const QString& look);
    [[nodiscard]] bool horizontalReading() const noexcept { return horizontalReading_; }
    void setHorizontalReading(bool on);
    void setContinuous(bool on);
    [[nodiscard]] bool layoutMarks() const noexcept { return layoutMarks_; }
    void setLayoutMarks(bool on);
    [[nodiscard]] bool noteTechniques() const noexcept { return noteTechniques_; }
    void setNoteTechniques(bool on);
    [[nodiscard]] bool dimInactiveVoices() const noexcept { return dimInactiveVoices_; }
    void setDimInactiveVoices(bool on);
    [[nodiscard]] bool extendOnWriteAdvance() const noexcept { return extendOnWriteAdvance_; }
    void setExtendOnWriteAdvance(bool on);
    [[nodiscard]] bool showVoiceGaps() const noexcept { return showVoiceGaps_; }
    void setShowVoiceGaps(bool on);
    [[nodiscard]] bool mouseWriting() const noexcept { return writing_.mouse; }
    void setMouseWriting(bool on);
    [[nodiscard]] bool writingPreview() const noexcept { return writing_.preview; }
    void setWritingPreview(bool on);
    [[nodiscard]] bool writingKeys() const noexcept { return writing_.keys; }
    void setWritingKeys(bool on);
    [[nodiscard]] bool writingAdvance() const noexcept { return writing_.advance; }
    void setWritingAdvance(bool on);
    [[nodiscard]] QString writingNotices() const { return writing_.notices; }
    void setWritingNotices(const QString& notices);
    [[nodiscard]] QString noteDrag() const { return writing_.drag; }
    void setNoteDrag(const QString& drag);
    [[nodiscard]] QString stringProposal() const { return writing_.string; }
    void setStringProposal(const QString& string);
    [[nodiscard]] QString takenString() const { return writing_.taken; }
    void setTakenString(const QString& taken);
    [[nodiscard]] QString overChord() const { return writing_.chord; }
    void setOverChord(const QString& chord);
    [[nodiscard]] QString staffDigits() const { return writing_.digits; }
    void setStaffDigits(const QString& digits);
    [[nodiscard]] const WritingAids& writing() const noexcept { return writing_; }
    [[nodiscard]] bool fillOnWriteAdvance() const noexcept { return fillOnWriteAdvance_; }
    void setFillOnWriteAdvance(bool on);
    [[nodiscard]] QString masterPosition() const { return masterPosition_; }
    void setMasterPosition(const QString& position);
    [[nodiscard]] QString lowerTabStyle() const { return lowerTabStyle_; }
    void setLowerTabStyle(const QString& style);
    [[nodiscard]] QString lowerFoldButton() const { return lowerFoldButton_; }
    void setLowerFoldButton(const QString& look);
    [[nodiscard]] int tracksRowHeight() const noexcept { return tracksRowHeight_; }
    void setTracksRowHeight(int height);
    [[nodiscard]] int secondDigit() const noexcept { return secondDigit_; }
    void setSecondDigit(int milliseconds);

    /// Writes the state to the settings, while `remember` is on. Called as
    /// the app quits.
    Q_INVOKABLE void save();

    /// The preferences table for QML (preferences::describe): one preference
    /// by key, or an empty map when there is none, and all of them in order.
    /// The dialog and the menus read defaults, ranges and choices here.
    Q_INVOKABLE [[nodiscard]] static QVariantMap preference(const QString& key);
    Q_INVOKABLE [[nodiscard]] static QVariantList preferences();

    /// Where a window kept at `saved` opens on screens whose free areas
    /// (without task bars) are `screens`, the primary one first: where it
    /// was while all of it is still on them; otherwise centred on the screen
    /// that holds most of it (the primary one when none does), no larger than
    /// that screen leaves room for with `kFrameRoom`. Invalid when `saved` is
    /// or there is no screen.
    [[nodiscard]] static QRect placed(const QRect& saved, std::span<const QRect> screens);

signals:
    void rememberChanged();
    void settingsFileChanged();
    void appWindowChanged();
    void geometryChanged();
    /// Each value the window shows straight from here announces itself alone,
    /// so that the zoom changing every frame wakes none of them.
    void lowerPanelHeightChanged();
    /// The language, what the app starts with, the motion, the notes heard and
    /// the clicks: values that change by hand, in Settings alone.
    void generalChanged();
    void lastSongChanged();
    void engravingChanged();
    void symbolsChanged();
    void scoreMarksChanged();
    void horizontalReadingChanged();
    void continuousChanged();
    void layoutMarksChanged();
    void noteTechniquesChanged();
    void playedStrokesChanged();
    void interfaceScaleChanged();
    void dimInactiveVoicesChanged();
    void voiceColoursChanged();
    void caretVoiceNameChanged();
    void extendOnWriteAdvanceChanged();
    void showVoiceGapsChanged();
    void fillOnWriteAdvanceChanged();
    void writingChanged();
    void masterPositionChanged();
    void lowerPanelLookChanged();
    void tracksRowHeightChanged();
    void secondDigitChanged();
    /// The values other modules own (panels, themes, lanes, zoom), which the
    /// window copies in as they change.
    void stateChanged();

private:
    void read();
    void putBack();
    /// What is kept, by its key in the settings.
    [[nodiscard]] QVariantMap values() const;
    void follow();
    /// Hands the window's pages its engraving and the colours of its symbols.
    void style();
    void settled();
    template <typename T>
    void set(T& member, const T& value, void (WindowState::*changed)());
    /// Keeps what the preference accepts of `value`: a number clamped into
    /// its range or one of its numbers, a name it lists.
    void setNumber(int& member, std::string_view key, int value, void (WindowState::*changed)());
    void setName(QString& member, std::string_view key, const QString& value,
                 void (WindowState::*changed)());

    bool remember_ = false;
    bool restored_ = false;
    bool wentBack_ = false; ///< whether the window was put back where it was
    QString settingsFile_;
    QVariantMap kept_; ///< the values as last read from the settings or written
    QPointer<QWindow> window_;
    QTimer settle_;
    QRect geometry_;
    bool maximized_ = false;
    QString panels_;
    int lowerPanelHeight_ = kLowerPanelHeight;
    bool lowerPanelFullWidth_ = preferences::get("lowerPanelFullWidth").defaultFlag();
    bool lowerPanelFolded_ = preferences::get("lowerPanelFolded").defaultFlag();
    QString lowerTabStyle_ = preferences::defaultText("lowerTabStyle");
    QString lowerFoldButton_ = preferences::defaultText("lowerFoldButton");
    QString lowerLanes_;
    QString lowerEffect_;
    QString lowerRig_;
    QString zoomFit_ = preferences::defaultText("zoomFit");
    double zoom_ = 1.0;
    int interfaceScale_ = preferences::get("interfaceScale").defaultNumber;
    QString language_ = preferences::defaultText("language");
    QString startWith_ = preferences::defaultText("startWith");
    QString lastSong_;
    int lastMeasure_ = 0;
    bool reduceMotion_ = preferences::get("reduceMotion").defaultFlag();
    bool hearOnEntry_ = preferences::get("hearOnEntry").defaultFlag();
    int metronomeVolume_ = preferences::get("metronomeVolume").defaultNumber;
    int measureWidth_ = preferences::get("measureWidth").defaultNumber;
    QString appearance_ = preferences::defaultText("appearance");
    QString lightTheme_ = preferences::defaultText("lightTheme");
    QString darkTheme_ = preferences::defaultText("darkTheme");
    QString lightThemePage_ = preferences::defaultText("lightThemePage");
    QString darkThemePage_ = preferences::defaultText("darkThemePage");
    notation::ScoreStyle engraving_;
    QString symbolDrawings_;
    QString symbolColours_;
    QString symbolPalettes_;
    QString caretLook_ = preferences::defaultText("caretLook");
    QString scoreMarks_;
    bool horizontalReading_ = preferences::get("horizontalReading").defaultFlag();
    bool continuous_ = preferences::get("continuous").defaultFlag();
    bool layoutMarks_ = preferences::get("layoutMarks").defaultFlag();
    bool noteTechniques_ = preferences::get("noteTechniques").defaultFlag();
    bool playedStrokes_ = preferences::get("playedStrokes").defaultFlag();
    bool dimInactiveVoices_ = preferences::get("dimInactiveVoices").defaultFlag();
    bool voiceColours_ = preferences::get("voiceColours").defaultFlag();
    bool caretVoiceName_ = preferences::get("caretVoiceName").defaultFlag();
    bool extendOnWriteAdvance_ = preferences::get("extendOnWriteAdvance").defaultFlag();
    bool showVoiceGaps_ = preferences::get("showVoiceGaps").defaultFlag();
    WritingAids writing_; // its own defaults are the table's
    bool fillOnWriteAdvance_ = preferences::get("fillOnWriteAdvance").defaultFlag();
    QString masterPosition_ = preferences::defaultText("masterPosition");
    int tracksRowHeight_ = kTracksRowHeight;
    int secondDigit_ = preferences::get("secondDigit").defaultNumber;
};

} // namespace ghostnote::app
