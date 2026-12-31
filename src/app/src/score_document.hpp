// SPDX-License-Identifier: AGPL-3.0-or-later
// The score shown in the window: opened and laid out on worker threads
// (ADR-0015).
#pragma once

#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/text_tab.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/symbol_handles.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include "job_lane.hpp"
#include "layout_memories.hpp"
#include "notes_lane.hpp"
#include "page_bands.hpp"
#include "played_measures.hpp"
#include "recovery_store.hpp"
#include "score_painter.hpp"
#include "song_states.hpp"
#include "text_readings.hpp"
#include "track_list.hpp"
#include "track_numbers.hpp"
#include <QColor>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ghostnote::app {

struct ScoreLayout;
struct TextReading;

/// A song opened from a file, or new, and laid out on A4 pages. Opening and
/// laying out run on worker threads; the window keeps showing the previous
/// pages until the new ones are ready. Pages are immutable once laid out, so
/// page views paint them on worker threads too.
///
/// The song is edited through core::Document's commands, so every edit can be
/// undone; each edit lays the score out again. Saving writes the native format.
///
/// It has the editing session (ADR-0127): the caret, the input duration, the
/// selection and the measures copied, and what moves them. What is at the
/// caret, the notes and their effects, is CaretEditor's to read and edit
/// (ADR-0128).
class ScoreDocument : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QUrl source READ source NOTIFY sourceChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString title READ title NOTIFY songChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY songChanged)
    // Every line of the credits, in the order of ghostnote::core::Credit (ADR-0059).
    Q_PROPERTY(QStringList credits READ credits NOTIFY songChanged)
    Q_PROPERTY(QStringList trackNames READ trackNames NOTIFY songChanged)
    Q_PROPERTY(QStringList importWarnings READ importWarnings NOTIFY importWarningsChanged)
    Q_PROPERTY(bool readable READ readable NOTIFY readingChanged)
    Q_PROPERTY(QVariantMap readingOptions READ readingOptions NOTIFY readingChanged)
    Q_PROPERTY(QVariantList beatColumnChoices READ beatColumnChoices CONSTANT)
    Q_PROPERTY(int measureCount READ measureCount NOTIFY songChanged)
    /// The song's named loops (ADR-0197): each {name, first, last}, measures
    /// counted from 0, in the order of their measures.
    Q_PROPERTY(QVariantList loops READ loops NOTIFY songChanged)
    Q_PROPERTY(double duration READ duration NOTIFY sequenceChanged)
    /// Where each named section first plays (ADR-0062), in song order: maps
    /// with "name" and "seconds". A section that never plays is left out.
    Q_PROPERTY(QVariantList sectionMarks READ sectionMarks NOTIFY sequenceChanged)
    /// The sections as they are played, repeats unrolled, for the song line:
    /// sectionsAsPlayed() of the sequence's measures.
    Q_PROPERTY(
        QVariantList playedSectionMarks READ playedSectionMarks NOTIFY playedSectionMarksChanged)
    /// The measures as they are played, repeats unrolled, and when each one
    /// plays. It changes when those do, not with every edit of the notes.
    Q_PROPERTY(ghostnote::app::PlayedMeasures playedMeasures READ playedMeasures NOTIFY
                   playedMeasuresChanged)
    Q_PROPERTY(int track READ track WRITE setTrack NOTIFY trackChanged)
    Q_PROPERTY(bool multiTrack READ multiTrack WRITE setMultiTrack NOTIFY trackChanged)
    Q_PROPERTY(int visibleTrackCount READ visibleTrackCount NOTIFY trackVisibilityChanged)
    /// How every track shows: setting it sets each track's view (ADR-0418).
    /// While the tracks with tablature differ, `mixedViews` is true and it
    /// reads as the caret's track.
    Q_PROPERTY(View view READ view WRITE setView NOTIFY viewChanged)
    Q_PROPERTY(bool mixedViews READ mixedViews NOTIFY viewChanged)
    /// How rhythm is shown under tablature (SE-21): setting it sets every
    /// track's choice. While the tracks with tablature differ,
    /// `mixedTabRhythms` is true and it reads as the first track with
    /// tablature.
    Q_PROPERTY(TabRhythm tabRhythm READ tabRhythm WRITE setTabRhythm NOTIFY tabRhythmChanged)
    Q_PROPERTY(bool mixedTabRhythms READ mixedTabRhythms NOTIFY tabRhythmChanged)
    Q_PROPERTY(bool hasTablature READ hasTablature NOTIFY layoutChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY layoutChanged)
    Q_PROPERTY(QSizeF pageSize READ pageSize NOTIFY layoutChanged)
    Q_PROPERTY(bool continuous READ continuous WRITE setContinuous NOTIFY continuousChanged)
    Q_PROPERTY(QString symbolDrawings READ symbolDrawings WRITE setSymbolDrawings NOTIFY
                   symbolDrawingsChanged)
    Q_PROPERTY(
        bool playedStrokes READ playedStrokes WRITE setPlayedStrokes NOTIFY playedStrokesChanged)
    /// How wide the measures of a song that says none are, in percent: the
    /// window's choice, on screen and in the PDF, not part of the song (ADR-0505).
    Q_PROPERTY(int measureWidth READ measureWidth WRITE setMeasureWidth NOTIFY measureWidthChanged)
    Q_PROPERTY(QVariantMap retuned READ retuned NOTIFY retunedChanged)
    /// Whether typing a fret or a note name on a beat inserts a new beat
    /// before it instead of changing it (core::TypingMode::Insert); off for a
    /// new document.
    Q_PROPERTY(bool insertMode READ insertMode WRITE setInsertMode NOTIFY insertModeChanged)
    /// How long after a digit, in milliseconds, a second one makes a
    /// two-digit fret; 0 for no time: until another key
    /// (core::EditSession::twoDigitWindow()). kTwoDigitMilliseconds at first.
    Q_PROPERTY(int secondDigitTime READ secondDigitTime WRITE setSecondDigitTime NOTIFY
                   secondDigitTimeChanged)
    Q_PROPERTY(bool showsStrips READ showsStrips NOTIFY layoutChanged)
    Q_PROPERTY(QList<qreal> pageTops READ pageTops NOTIFY layoutChanged)
    Q_PROPERTY(QList<int> pageRevisions READ pageRevisions NOTIFY layoutChanged)
    Q_PROPERTY(double staffSpace READ staffSpace NOTIFY layoutChanged)
    Q_PROPERTY(int layoutIssueCount READ layoutIssueCount NOTIFY layoutIssuesChanged)
    /// How many voices of the tracks shown do not fill their measure, short
    /// or long; found on the layout worker, again only in the measures an
    /// edit replaced (core::voiceLengthIssues()).
    Q_PROPERTY(int measureIssueCount READ measureIssueCount NOTIFY measureIssuesChanged)
    Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT)
    // Editing.
    Q_PROPERTY(QString songTitle READ songTitle NOTIFY songChanged)
    Q_PROPERTY(double tempo READ tempo NOTIFY songChanged)
    /// The song's layout settings (ADR-0153): "paperWidth", "paperHeight",
    /// "staffSpace" and "margin" in millimetres, "density" in percent (0 when
    /// the song leaves it to measureWidth),
    /// "staffDistance", "staffInkGap", "systemDistance" and "systemInkGap" in
    /// staff spaces, and "lastSystemFill" from 0 to 1.
    Q_PROPERTY(QVariantMap layoutSettings READ layoutSettings NOTIFY songChanged)
    /// The room before the caret's column in quarter staff spaces, as the
    /// staves shown read it (ADR-0152).
    Q_PROPERTY(int caretRoom READ caretRoom NOTIFY caretChanged)
    /// The spacing of the caret's measure in percent of its ideal spaces, and
    /// the break before it (a Break), in the measure layouts of the staves
    /// shown (ADR-0152).
    Q_PROPERTY(int caretSpacing READ caretSpacing NOTIFY caretChanged)
    Q_PROPERTY(int caretBreak READ caretBreak NOTIFY caretChanged)
    /// The grips of the caret's measure on the caret's page (ADR-0152), which
    /// a drag moves: one per column, then one at the closing barline. Each is
    /// a map with its `kind` ("room" or "spacing"), `x` (the column, or the
    /// end of the measure), `top` (its system's ink) and `value` (the room in
    /// quarter staff spaces, or the spacing in percent); a column's has its
    /// `column` (from 0, in time order), the barline's the measure's `left`.
    /// `bandY` and `bandHeight` are its system's staves, which are lit over
    /// what a grip moves. In staff spaces from the page's top-left corner;
    /// empty while the caret is on no page shown.
    Q_PROPERTY(QVariantList caretGrips READ caretGrips NOTIFY caretPlaced)
    Q_PROPERTY(int timeNumerator READ timeNumerator NOTIFY songChanged)
    Q_PROPERTY(int timeDenominator READ timeDenominator NOTIFY songChanged)
    Q_PROPERTY(int keyFifths READ keyFifths NOTIFY songChanged)
    Q_PROPERTY(bool keyMinor READ keyMinor NOTIFY songChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY songChanged)
    /// Each track's colour as the song keeps it (ADR-0419); Themes shows it
    /// in the theme's terms.
    Q_PROPERTY(QList<QColor> trackColours READ trackColours NOTIFY songChanged)
    Q_PROPERTY(QAbstractItemModel* trackList READ trackList CONSTANT)
    /// The General MIDI sounds by family, for the menus that change a
    /// track's (ADR-0206): [{name, programs: [{program, name}]}].
    Q_PROPERTY(QVariantList generalMidiSounds READ generalMidiSounds CONSTANT)
    Q_PROPERTY(QVariantList tuningPresets READ tuningPresets CONSTANT)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoName READ undoName NOTIFY historyChanged)
    Q_PROPERTY(QString redoName READ redoName NOTIFY historyChanged)
    Q_PROPERTY(bool modified READ modified NOTIFY historyChanged)
    Q_PROPERTY(bool savesInPlace READ savesInPlace NOTIFY sourceChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(bool audioExporting READ audioExporting NOTIFY audioExportChanged)
    Q_PROPERTY(bool audioExportCanStop READ audioExportCanStop NOTIFY audioExportChanged)
    Q_PROPERTY(double audioExportProgress READ audioExportProgress NOTIFY audioExportChanged)
    Q_PROPERTY(QString audioExportName READ audioExportName NOTIFY audioExportChanged)
    /// Where the song is copied while it has unsaved changes (ADR-0106); no
    /// copies are written while it is empty.
    Q_PROPERTY(QString recoveryFolder READ recoveryFolder WRITE setRecoveryFolder NOTIFY
                   recoveryFolderChanged)
    // Keyboard entry (ADR-0021).
    Q_PROPERTY(int caretPage READ caretPage NOTIFY caretPlaced)
    Q_PROPERTY(QRectF caretRect READ caretRect NOTIFY caretPlaced)
    Q_PROPERTY(QRectF caretColumn READ caretColumn NOTIFY caretPlaced)
    Q_PROPERTY(int inputValue READ inputValue NOTIFY inputChanged)
    Q_PROPERTY(bool inputDotted READ inputDotted NOTIFY inputChanged)
    Q_PROPERTY(int inputTuplet READ inputTuplet NOTIFY inputChanged)
    // The caret's measure.
    /// The caret's track, from 0; -1 without a caret (the lower panel shows it,
    /// ADR-0265).
    Q_PROPERTY(int caretTrack READ caretTrack NOTIFY caretChanged)
    Q_PROPERTY(bool canExtendWriting READ canExtendWriting NOTIFY caretChanged)
    Q_PROPERTY(int caretMeasure READ caretMeasure NOTIFY caretChanged)
    Q_PROPERTY(int caretVoice READ caretVoice NOTIFY caretChanged)
    Q_PROPERTY(int caretOccupiedVoices READ caretOccupiedVoices NOTIFY caretChanged)
    Q_PROPERTY(int caretMeasureVoiceCount READ caretMeasureVoiceCount NOTIFY caretChanged)
    Q_PROPERTY(int caretTimeNumerator READ caretTimeNumerator NOTIFY caretChanged)
    Q_PROPERTY(int caretTimeDenominator READ caretTimeDenominator NOTIFY caretChanged)
    Q_PROPERTY(int caretKeyFifths READ caretKeyFifths NOTIFY caretChanged)
    Q_PROPERTY(bool caretKeyMinor READ caretKeyMinor NOTIFY caretChanged)
    Q_PROPERTY(QString caretKeyName READ caretKeyName NOTIFY caretChanged)
    Q_PROPERTY(QVariantMap caretNavigation READ caretNavigation NOTIFY caretChanged)
    Q_PROPERTY(QVariantMap caretRepeats READ caretRepeats NOTIFY caretChanged)
    Q_PROPERTY(QVariantMap caretTempo READ caretTempo NOTIFY caretChanged)
    Q_PROPERTY(int caretTripletFeel READ caretTripletFeel NOTIFY caretChanged)
    Q_PROPERTY(QString caretSection READ caretSection NOTIFY caretChanged)
    /// The tuning in force at the caret's measure (ADR-0201); see tuningAt().
    Q_PROPERTY(QVariantMap caretTuning READ caretTuning NOTIFY caretChanged)
    /// The volume and pan at the caret's beat (ADR-0193); see caretMix().
    Q_PROPERTY(QVariantMap caretMix READ caretMix NOTIFY caretChanged)
    // Selected measures (ADR-0036).
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    Q_PROPERTY(int selectionFirst READ selectionFirst NOTIFY selectionChanged)
    Q_PROPERTY(int selectionLast READ selectionLast NOTIFY selectionChanged)
    Q_PROPERTY(int selectionRevision READ selectionRevision NOTIFY selectionChanged)
    Q_PROPERTY(bool hasHighlights READ hasHighlights NOTIFY highlightsChanged)
    // Piano roll note selection (ADR-0302).
    Q_PROPERTY(bool hasRollSelection READ hasRollSelection NOTIFY selectionChanged)
    Q_PROPERTY(int rollSelectionCount READ rollSelectionCount NOTIFY selectionChanged)
    Q_PROPERTY(
        bool hasCustomSelectedVelocity READ hasCustomSelectedVelocity NOTIFY customVelocityChanged)
    Q_PROPERTY(bool hasCustomSelectedTiming READ hasCustomSelectedTiming NOTIFY customTimingChanged)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    /// Notes were copied, and no measures since.
    Q_PROPERTY(bool canPasteNotes READ canPasteNotes NOTIFY clipboardChanged)
    // Practice (ADR-0024): how playback plays the song, whatever song it is.
    Q_PROPERTY(int speed READ speed WRITE setSpeed NOTIFY practiceChanged)
    Q_PROPERTY(bool metronome READ metronome WRITE setMetronome NOTIFY practiceChanged)
    /// Where the window last showed the song, in pages from the top of the
    /// first (the view's centre); negative before it was shown. The window
    /// keeps it while another song is shown (ADR-0160).
    Q_PROPERTY(double viewCentre MEMBER viewCentre_ NOTIFY viewCentreChanged)

public:
    enum class Status : quint8 { Empty, Loading, Ready, Error };
    Q_ENUM(Status)
    /// How a track is drawn (notation::TrackView): each track has its own
    /// (ADR-0418).
    enum class View : quint8 { Standard, Tablature, Both };
    Q_ENUM(View)
    /// Whether rhythm is shown under tablature (notation::TabRhythm, SE-21):
    /// each track has its own, kept while the song is open (ADR-0418).
    enum class TabRhythm : quint8 { TabRhythmAuto, TabRhythmShow, TabRhythmHide };
    Q_ENUM(TabRhythm)
    /// The caret's moves (core::CaretMove): the arrow keys.
    enum class CaretMove : quint8 {
        NextBeat,
        PreviousBeat,
        NextMeasure,
        PreviousMeasure,
        StringUp,
        StringDown
    };
    Q_ENUM(CaretMove)
    /// The break before a measure (core::Break).
    enum class Break : quint8 { Auto, System, Page, Keep };
    Q_ENUM(Break)
    /// Navigation direction for navigateRollNote().
    enum class RollDirection : quint8 { Left, Right, Up, Down };
    Q_ENUM(RollDirection)

    /// How long after a digit a second one makes a two-digit fret.
    static constexpr int kTwoDigitMilliseconds =
        static_cast<int>(core::EditSession::kTwoDigitWindow.count());

    /// `track` for every track of the song at once.
    static constexpr int kAllTracks = -1;

    /// How long after the first unsaved change the recovery copy is written,
    /// and how often while the song goes on changing: what a crash can lose.
    static constexpr int kRecoveryMilliseconds = 5000;

    explicit ScoreDocument(QObject* parent = nullptr);
    /// Removes the recovery copy: the window closes once the changes are
    /// saved or discarded.
    ~ScoreDocument() override;
    ScoreDocument(const ScoreDocument&) = delete;
    ScoreDocument& operator=(const ScoreDocument&) = delete;
    ScoreDocument(ScoreDocument&&) = delete;
    ScoreDocument& operator=(ScoreDocument&&) = delete;

    [[nodiscard]] QUrl source() const { return source_; }
    [[nodiscard]] Status status() const { return status_; }
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }
    /// Whether a file is being opened, or the score laid out or sequenced.
    [[nodiscard]] bool busy() const;
    /// What laying out and sequencing did so far (ADR-0110): the smoke test
    /// prints it.
    [[nodiscard]] LaneWork layoutWork() const;
    [[nodiscard]] LaneWork sequenceWork() const;
    [[nodiscard]] QString title() const;
    [[nodiscard]] QString artist() const;
    /// The song's credits, one line per ghostnote::core::Credit; empty lines when
    /// no song is open.
    [[nodiscard]] QStringList credits() const;
    [[nodiscard]] QStringList trackNames() const;
    /// What opening the song's file approximated or dropped, one line each
    /// ("Drums: volume changes dropped (measure 2)"); empty for a new song
    /// and once another file is opened without any.
    [[nodiscard]] QStringList importWarnings() const { return importWarnings_; }
    /// Whether the song was read from text tablature, pasted or a .txt file,
    /// whose text it keeps to read again with other reading options
    /// (ADR-0256). False for a new song and any other file.
    [[nodiscard]] bool readable() const { return readings_.readable(); }
    /// What the text tablature is read with, as asked last (so that a change
    /// made while a read runs builds on the one before): "tunings", one {"strings",
    /// "tuning"} for each size of staff read, the tuning a preset id or open
    /// strings from the lowest, empty when the text says it; "numerator" and
    /// "denominator", 0 when the text says the meter; "beatColumns", 0 when
    /// the rhythm is guessed from the spacing.
    [[nodiscard]] QVariantMap readingOptions() const;
    /// The columns a beat may take, 0 (guessed) first.
    [[nodiscard]] static QVariantList beatColumnChoices();
    [[nodiscard]] int measureCount() const;
    /// Seconds the song lasts when played, repeats included.
    [[nodiscard]] double duration() const;
    [[nodiscard]] int track() const { return track_; }
    void setTrack(int track);
    [[nodiscard]] bool multiTrack() const noexcept { return track_ == kAllTracks; }
    void setMultiTrack(bool on);
    [[nodiscard]] int visibleTrackCount() const;
    Q_INVOKABLE [[nodiscard]] bool trackVisible(int track) const;
    Q_INVOKABLE void setTrackVisible(int track, bool visible);
    Q_INVOKABLE void toggleTrackVisible(int track);
    Q_INVOKABLE void showAllTracks();
    /// Shows only `track`; asked again, the tracks shown before it.
    Q_INVOKABLE void showOnlyTrack(int track);
    /// Shows every track; with all of them shown, those shown before, or the
    /// caret's when that is not known.
    Q_INVOKABLE void toggleAllTracks();
    Q_INVOKABLE void focusTrack(int track);
    [[nodiscard]] View view() const;
    /// Sets the view of every track of the song.
    void setView(View view);
    [[nodiscard]] bool mixedViews() const;
    /// How `track` is drawn: notation, tablature or both (ADR-0418). A track
    /// without a tuning shows notation whatever its view. View state, kept
    /// while the song is open, as which tracks are shown is.
    Q_INVOKABLE [[nodiscard]] View trackView(int track) const;
    /// Ignored for a track the song does not have.
    Q_INVOKABLE void setTrackView(int track, View view);
    [[nodiscard]] TabRhythm tabRhythm() const;
    /// Sets the tablature rhythm choice of every track of the song.
    void setTabRhythm(TabRhythm rhythm);
    [[nodiscard]] bool mixedTabRhythms() const;
    /// Whether `track` draws rhythm under tablature (SE-21). View state, kept
    /// while the song is open, as `trackView()` is (ADR-0418).
    Q_INVOKABLE [[nodiscard]] TabRhythm trackTabRhythm(int track) const;
    /// Ignored for a track the song does not have.
    Q_INVOKABLE void setTrackTabRhythm(int track, TabRhythm rhythm);
    [[nodiscard]] std::vector<std::size_t> visibleTrackIndices(const core::Song& song) const;
    [[nodiscard]] bool hasTablature() const { return hasTablature_; }
    [[nodiscard]] int pageCount() const;
    /// The page size in staff spaces.
    [[nodiscard]] QSizeF pageSize() const;
    /// Whether the music is laid out on one endless page cut into strips
    /// between systems, shown one under the other, instead of on pages
    /// (ADR-0057).
    [[nodiscard]] bool continuous() const { return continuous_; }
    void setContinuous(bool continuous);
    /// How the symbols of a guitar are drawn, as notation::SymbolDrawings
    /// writes them (ADR-0476): the window's choice, not part of the song. What
    /// it cannot read is as at first.
    [[nodiscard]] QString symbolDrawings() const;
    void setSymbolDrawings(const QString& drawings);
    /// Whether the strokes that each track's playing style decides show, faint
    /// (ADR-0495): the window's choice, never exported.
    [[nodiscard]] bool playedStrokes() const noexcept { return drawings_.playedStrokes; }
    void setPlayedStrokes(bool shown);
    [[nodiscard]] int measureWidth() const noexcept { return measureWidth_; }
    void setMeasureWidth(int percent);
    [[nodiscard]] bool insertMode() const noexcept {
        return session_.typing() == core::TypingMode::Insert;
    }
    void setInsertMode(bool insert);
    [[nodiscard]] int secondDigitTime() const noexcept {
        return static_cast<int>(session_.twoDigitWindow().count());
    }
    void setSecondDigitTime(int milliseconds);
    /// Whether the pages shown are such strips: the layout asked for by
    /// setContinuous() once it is done.
    [[nodiscard]] bool showsStrips() const { return showsStrips_; }
    /// Where each page (or strip) starts, in staff spaces from the top of the
    /// first, stacked without gaps, and where the last one ends.
    [[nodiscard]] QList<qreal> pageTops() const { return pageTops_; }
    /// A number from 1 on for each page: another once a layout changes the
    /// page, the same while layouts hand it back as it was, and never that of
    /// another page or another document. What is read off page() alone and
    /// needs reading again only then follows it.
    [[nodiscard]] QList<int> pageRevisions() const { return pageRevisions_; }
    /// Millimetres per staff space on paper: smaller as more staves are shown
    /// at once, so that two systems fit a page (ADR-0171). It follows the
    /// layout; pageSize() is in these staff spaces.
    [[nodiscard]] double staffSpace() const;
    /// Whose measure layouts the staves shown read (notation::layoutScope()).
    [[nodiscard]] core::LayoutScope shownScope() const;
    /// How many times a view shown before came back with the pages it had,
    /// nothing laid out again (ADR-0175).
    [[nodiscard]] int layoutsKept() const noexcept { return layoutsKept_; }
    /// How many layout issues the pages shown have (ADR-0150): what the
    /// layout could not keep from overlapping or within the margins.
    [[nodiscard]] int layoutIssueCount() const { return layoutIssueCount_; }
    /// The layout issues of each page shown, found on the layout worker for
    /// the pages a layout changed; a page left as it was keeps its list.
    [[nodiscard]] const std::vector<PageIssues>& pageIssues() const { return pageIssues_; }
    /// The layout issues, one line each, page by page ("Measure 12 is wider
    /// than the page").
    Q_INVOKABLE QStringList layoutIssueList() const;
    /// Puts the caret on the measure of issue `index` of layoutIssueList(),
    /// on the staff whose ink it is.
    Q_INVOKABLE void showLayoutIssue(int index);
    [[nodiscard]] int measureIssueCount() const {
        return measureIssues_ ? static_cast<int>(measureIssues_->size()) : 0;
    }
    /// The voices that do not fill their measure, one line each, in the order
    /// of the song ("Measure 3, Guitar: 5/8 short").
    Q_INVOKABLE QStringList measureIssueList() const;
    /// Puts the caret in the voice of issue `index` of measureIssueList():
    /// after its last beat when it is short, so that typing goes on there, and
    /// on its first beat when it is long.
    Q_INVOKABLE void showMeasureIssue(int index);
    /// File dialog filters for the files open() reads.
    [[nodiscard]] static QStringList nameFilters();

    /// Opens a file (a file: URL) and lays out its first track.
    Q_INVOKABLE void open(const QUrl& file);
    /// Reads `text` as text tablature (ADR-0209) and lays out its first track,
    /// as open() does a file: the import warnings say what was guessed, and
    /// the song, held by no file, is unsaved until it is saved as one.
    Q_INVOKABLE void openText(const QString& text);
    /// Reads the song's text tablature again with `options`, as
    /// readingOptions() gives them, on a worker: the song read replaces this
    /// one as one undo step ("Reading options"), and the import warnings
    /// become what that reading guessed; undo gives back the song, the
    /// options and the warnings before. The same options change nothing; a
    /// tuning or a time signature not understood is refused through
    /// editFailed().
    Q_INVOKABLE void readAgain(const QVariantMap& options);

    // ---- Recovery copies (ADR-0106) -------------------------------------------

    [[nodiscard]] QString recoveryFolder() const;
    void setRecoveryFolder(const QString& folder);
    /// The copies in recoveryFolder(); null while it is empty.
    [[nodiscard]] const RecoveryStore* recovery() const { return recovery_.get(); }
    /// Writes the recovery copy of the song on a worker now, when it has
    /// unsaved changes the copy does not hold yet; recoveryWritten() follows.
    /// The copy is otherwise written recoveryDelay() after a change.
    void writeRecovery();
    /// The recovery copy `copied` written to `store`, or not.
    void recoveryCopyEnded(const std::shared_ptr<RecoveryStore>& store,
                           const SongStates::State& copied, const QUrl& source, bool written);
    /// How long after the first change since the copy was written it is
    /// written again: kRecoveryMilliseconds unless set otherwise, as the tests
    /// set it to see the copy written.
    [[nodiscard]] std::chrono::milliseconds recoveryDelay() const;
    void setRecoveryDelay(std::chrono::milliseconds delay);
    /// The copies an earlier run of the app left behind, the newest first:
    /// maps of `file`, `title`, `source` (the song's own file, an empty URL
    /// for a song never saved) and `written` (a date).
    Q_INVOKABLE QVariantList recoverable();
    /// Opens a copy recoverable() offered as the song it was, with unsaved
    /// changes and its own file, if any, to save to. The copy goes once this
    /// run's own copy of the song is written.
    Q_INVOKABLE bool recover(const QString& file);
    /// Removes a copy recoverable() offered.
    Q_INVOKABLE void discardRecovery(const QString& file);
    /// Lays out the score again (after a track or view change).
    Q_INVOKABLE void relayout();

    /// Where the playback cursor stands `seconds` into the song: "page", and
    /// "x", "y" and "height" in staff spaces on it; empty when no page shows
    /// the measure played then.
    Q_INVOKABLE QVariantMap cursorAt(double seconds) const;
    /// When playback would start for a click at (`x`, `y`) staff spaces on
    /// page `page`: on the column of notes there, the first time its measure
    /// plays; negative away from every measure.
    Q_INVOKABLE double secondsAt(int page, double x, double y) const;
    /// The measure playing `seconds` into the song, from 0; negative before a
    /// song is sequenced and past its end.
    Q_INVOKABLE int measureAt(double seconds) const;
    /// The measure playback goes to after the one playing `seconds` into the
    /// song, from 0, when it leaves the order of the page there: a repeat going
    /// back, an ending skipped, a sign (audio::Sequence::jumpAfter(),
    /// ADR-0198); -1 when the measure written next follows, or before a song
    /// is sequenced.
    Q_INVOKABLE int jumpAt(double seconds) const;
    /// When measure `measure`, from 0, starts the first time it plays, in
    /// seconds; negative before a song is sequenced and for a measure that
    /// never plays.
    Q_INVOKABLE double measureStart(int measure) const;
    /// When the caret's beat first plays, in seconds: where playback starts
    /// while it is stopped; 0 before a song is sequenced and for a measure
    /// that never plays.
    [[nodiscard]] double caretPlaysAt() const;
    [[nodiscard]] QVariantList sectionMarks() const;
    [[nodiscard]] QVariantList playedSectionMarks() const { return playedSectionMarks_; }
    [[nodiscard]] PlayedMeasures playedMeasures() const { return playedMeasures_; }
    /// When each played measure starts, listed on each call: the smoke run's.
    [[nodiscard]] QVariantList measureStarts() const { return playedMeasures_.startsEvery(1); }

    /// The song as the last edit, undo or redo left it, and the sequence it
    /// plays as; null before a song is open. After an edit that changes the
    /// sound the sequence is built on a worker of its own, beside the layout,
    /// so typing never waits for it (ADR-0111).
    [[nodiscard]] std::shared_ptr<const core::Song> song() const { return states_.song(); }
    [[nodiscard]] std::shared_ptr<const audio::Sequence> sequence() const { return sequence_; }
    /// The song sequence() plays: what playback loads with it. The song now
    /// while no edit since the sequence was built changed the sound
    /// (ADR-0284).
    [[nodiscard]] std::shared_ptr<const core::Song> sequenceSong() const {
        return states_.followed(SongStates::Follower::Sequence);
    }

    /// Playback speed, in percent of the written tempo (25 to 200), and the
    /// metronome. Kept when another song is opened; changing either builds the
    /// sequence again, and playback keeps its place in the music.
    [[nodiscard]] int speed() const noexcept;
    void setSpeed(int percent);
    /// Playback took `sequence`, built from `song` at another speed (the
    /// speed trainer's next pass, ADR-0195): the speed and the sequence become
    /// its, without sequencing the song again. When the song heard is no
    /// longer `song` (an edit is being sequenced), the speed is set as
    /// setSpeed() sets it.
    void takeSequence(const std::shared_ptr<const core::Song>& song,
                      std::shared_ptr<const audio::Sequence> sequence);
    [[nodiscard]] bool metronome() const noexcept { return practice_.metronome; }
    void setMetronome(bool on);
    /// What every sequence is built with.
    [[nodiscard]] audio::SequenceOptions practice() const noexcept { return practice_; }

    // ---- Editing ------------------------------------------------------------

    /// The title as written in the song; empty when it has none.
    [[nodiscard]] QString songTitle() const;
    /// The tempo the first measure plays, in beats per minute of the beat the
    /// song counts in there (ADR-0042); setTempo() changes it.
    [[nodiscard]] double tempo() const;
    /// The first measure's time and key signatures.
    [[nodiscard]] int timeNumerator() const;
    [[nodiscard]] int timeDenominator() const;
    [[nodiscard]] int keyFifths() const;
    [[nodiscard]] bool keyMinor() const;
    /// One map per track: name, instrument, detail (strings and tuning, or the
    /// kind of instrument), icon (the instrument silhouette key) and its mix:
    /// volume (0 to 1), pan (-1 to 1), mute, solo, and audible when it sounds
    /// (ADR-0039).
    /// The tracks: name, detail, icon, mix ("volume", "pan", "mute", "solo",
    /// "audible"), tuning ("fretted", "tuning", "tuningPreset", "capo", as
    /// trackTuning() names them "fretted", "notes", "preset" and "capo") and,
    /// for a track whose volume or pan changes during the song, "mixLane"
    /// (mixLanes(), ADR-0193).
    /// Built once for each state of the song, however many read it.
    [[nodiscard]] QVariantList tracks() const;
    /// How many times tracks() was built so far: once per state of the song.
    [[nodiscard]] int trackListBuilds() const noexcept { return trackListBuilds_; }
    /// tracks() as a model the song panel keeps its rows in: what changes
    /// changes only its rows. Follows songChanged.
    [[nodiscard]] QAbstractItemModel* trackList() { return &trackList_; }
    [[nodiscard]] static QVariantList generalMidiSounds();
    /// The tuning presets (ADR-0046): id, name and notes, the open strings
    /// from the lowest ("E2 A2 D3 G3 B3 E4").
    [[nodiscard]] static QVariantList tuningPresets();
    [[nodiscard]] bool canUndo() const { return document_ && document_->canUndo(); }
    [[nodiscard]] bool canRedo() const { return document_ && document_->canRedo(); }
    /// What undo() or redo() would change, e.g. "Add track"; empty when nothing.
    [[nodiscard]] QString undoName() const;
    [[nodiscard]] QString redoName() const;
    /// Whether the song changed since it was opened or saved.
    [[nodiscard]] bool modified() const { return document_ && document_->isModified(); }
    /// Whether save() can write back to the file the song came from (.ghost).
    [[nodiscard]] bool savesInPlace() const;

    /// Starts a new song: one track of the instrument preset `presetId`, eight
    /// empty measures of 4/4 in C major at 120 quarter notes per minute.
    Q_INVOKABLE void newSong(const QString& presetId);
    Q_INVOKABLE void setSongTitle(const QString& title);
    Q_INVOKABLE void setArtist(const QString& artist);
    /// Sets line `line` (a ghostnote::core::Credit) of the credits to `text`, as
    /// one edit; empty text clears it.
    Q_INVOKABLE void setCredit(int line, const QString& text);
    Q_INVOKABLE void setTempo(double bpm);
    [[nodiscard]] QVariantMap layoutSettings() const;
    /// Changes the layout settings named in `settings`, keyed as
    /// layoutSettings() gives them, as one undo step ("Change layout
    /// settings"); nothing when the song has them already. False, changing
    /// nothing, for an unknown name or a value out of range.
    Q_INVOKABLE bool setLayoutSettings(const QVariantMap& settings);

    // ---- Layout adjustments (ADR-0152) --------------------------------------
    // Each is one undo step in the measure layouts of the staves shown: the
    // track's when one track is shown, the song's when every track is.
    [[nodiscard]] int caretRoom() const;
    [[nodiscard]] int caretSpacing() const;
    [[nodiscard]] int caretBreak() const;
    /// Gives the caret's column `quarters` quarter staff spaces more room
    /// (fewer when negative), within what a beat takes, on the beat
    /// core::setColumnRoom() picks, clearing the column's other room.
    Q_INVOKABLE void changeRoom(int quarters);
    /// Takes the caret's column's room away.
    Q_INVOKABLE void removeRoom();
    /// Spaces the selected measures, or the caret's, `percent` more (less when
    /// negative), each from its own spacing and within what a measure takes.
    Q_INVOKABLE void changeMeasureSpacing(int percent);
    /// Spaces the selected measures, or the caret's, as the others.
    Q_INVOKABLE void resetMeasureSpacing();
    /// Gives the caret's measure the break `kind` (a Break) before it; nothing
    /// on the first measure.
    Q_INVOKABLE void setCaretBreak(int kind);
    /// Locks the system breaks of the selected measures, or of every measure,
    /// as the pages shown have them; nothing while they are being laid out.
    Q_INVOKABLE void lockBreaks();
    /// Lets the system breaks of the selected measures, or of every measure,
    /// fall where the layout puts them again; page breaks stay.
    Q_INVOKABLE void unlockBreaks();
    /// How many layout adjustments the selected measures (or the caret's when
    /// none is selected) hold when `selected`, every measure otherwise: "room",
    /// "spacing", "breaks" and "total".
    Q_INVOKABLE QVariantMap layoutAdjustmentCount(bool selected) const;
    /// Clears what layoutAdjustmentCount() counts.
    Q_INVOKABLE void clearLayoutAdjustments(bool selected);
    /// Fills with rests the short voices of the tracks shown in the selected
    /// measures, or else in the caret's measure, as one undo step (core::
    /// fillRests()), and says how many it could not fill.
    Q_INVOKABLE void fillWithRests();
    /// Chooses strings and frets for the notes of the tracks shown in the
    /// selected measures, or else in the caret's measure, so that the
    /// fretting hand jumps least (core::chooseFrets(), ADR-0196), as one undo
    /// step, and says how many notes moved and how the hand's shifts changed.
    Q_INVOKABLE void chooseFrets();
    [[nodiscard]] QVariantList caretGrips() const;
    /// Gives column `column` of the caret's measure (caretGrips()) `quarters`
    /// quarter staff spaces of room, as one undo step (core::setColumnRoom()).
    Q_INVOKABLE void setColumnRoom(int column, int quarters);
    /// Spaces the caret's measure `percent`, as one undo step.
    Q_INVOKABLE void setMeasureSpacing(int percent);
    Q_INVOKABLE int spacingAt(int measure) const;
    Q_INVOKABLE void setSpacingAt(int measure, int percent);
    Q_INVOKABLE void previewSpacingAt(int measure, int percent);
    /// Shows column `column` of the caret's measure with `quarters` quarter
    /// staff spaces of room, or the caret's measure spaced `percent`, without
    /// editing the song: a copy of it that shares every measure but the one
    /// changed is laid out through the layout lane, which runs only the newest
    /// request (ADR-0110). The same value again asks for nothing.
    Q_INVOKABLE void previewRoom(int column, int quarters);
    Q_INVOKABLE void previewSpacing(int percent);
    /// Makes what was shown last by previewRoom() or previewSpacing() one
    /// undo step; its layout reuses what the preview laid out.
    Q_INVOKABLE void commitPreview();
    /// Lays out the song as it is again after a preview. Any edit, undo or redo
    /// does so too, and another song.
    Q_INVOKABLE void cancelPreview();
    /// While `held`, editPlaceChanged() waits and comes once at the end: a drag
    /// that selects changes the place at every frame, and the panels that show
    /// it follow when it is let go of (ADR-0504).
    Q_INVOKABLE void holdEditPlace(bool held);
    /// The width in hundredths the pages show for the measure previewed: a step
    /// behind the one last asked for while its layout is made.
    Q_PROPERTY(int previewShown READ previewShown NOTIFY layoutChanged)
    [[nodiscard]] int previewShown() const { return previewShown_; }
    /// Whether a preview is shown in place of the song.
    [[nodiscard]] bool previewing() const noexcept { return preview_.has_value(); }
    /// Shows the score as `command` would leave it, what it draws that the
    /// score does not have in the ink of ScorePage::triedInk (ADR-0477), without
    /// editing the song: nothing of it is heard, saved or undone. Another
    /// command takes its place; null, any edit, any other layout and any move
    /// of the caret end it.
    /// Nothing is shown while the pages wait for an edit or a drag.
    void tryOut(std::unique_ptr<core::Command> command);
    /// Lays out the song as it is again after tryOut().
    void endTryOut();
    [[nodiscard]] bool tryingOut() const noexcept { return triedOver_ != nullptr; }
    /// Change the signature from the first measure until its next change.
    Q_INVOKABLE void setTimeSignature(int numerator, int denominator);
    Q_INVOKABLE void setKeySignature(int fifths, bool minor);
    /// Change the signature from `measure` (0-based) until its next change.
    Q_INVOKABLE void setTimeSignatureFrom(int measure, int numerator, int denominator);
    Q_INVOKABLE void setKeySignatureFrom(int measure, int fifths, bool minor);
    /// The signs and jumps of `measure` (ADR-0049): the flags "segno",
    /// "segnoSegno", "coda", "doubleCoda", "fine", "toCoda" and "toDoubleCoda",
    /// "jump" (0 none, 1 da capo, 2 dal segno, 3 dal segno segno) and
    /// "jumpThen" (0 to the end, 1 al Fine, 2 al Coda, 3 al Double Coda).
    Q_INVOKABLE QVariantMap navigationAt(int measure) const;
    /// Changes the marks of `measure` named in `marks`, keyed as navigationAt()
    /// gives them, as one undo step ("Change navigation marks",
    /// core::changeNavigation()); taking the jump away also resets how it ends.
    Q_INVOKABLE void setNavigation(int measure, const QVariantMap& marks);
    /// The repeats of `measure` (ADR-0016): "start" (it opens a repeated
    /// section), "times" (how often the section it closes plays, 2 to 255, or
    /// 0 when it closes none) and "endings" (the times through the repeat that
    /// play it, 1 to 8, in order), and "doubleBar" (a double barline closes
    /// it, ADR-0103).
    Q_INVOKABLE QVariantMap repeatsAt(int measure) const;
    /// Changes the repeats of `measure` named in `repeats`, keyed as
    /// repeatsAt() gives them: the repeats and endings as one undo step
    /// ("Change repeats", core::changeRepeats()), the double barline as
    /// another ("Change barline", core::changeBarline()). Times or endings out
    /// of range change nothing and say so through editFailed().
    Q_INVOKABLE void setRepeats(int measure, const QVariantMap& repeats);
    /// The tempo `measure` starts with (ADR-0042): "bpm", in beats per minute of
    /// the beat the song counts in there, "beat" (1 whole, 2 half, 4 quarter,
    /// 8 eighth...) and "dotted"; "own" when the measure starts a tempo
    /// change, "gradual" when that change moves to the next one's tempo
    /// (ADR-0082), and "first" for the first measure, whose tempo is the song's.
    Q_INVOKABLE QVariantMap tempoAt(int measure) const;
    /// Sets the tempo from `measure` until the next change as one undo step
    /// ("Change tempo"), or with a bpm of 0 takes the measure's change away. On
    /// the first measure it sets the song's tempo.
    Q_INVOKABLE void setTempoFrom(int measure, double bpm);
    /// Makes the tempo change that starts `measure` gradual or sudden again, as
    /// one undo step ("Change tempo"), on any measure (ADR-0082).
    Q_INVOKABLE void setTempoGradual(int measure, bool gradual);
    /// The triplet feel of `measure` (ADR-0104), numbered as the measure popup
    /// offers it: 0 none, 1 triplet eighths, 2 triplet sixteenths, 3 dotted
    /// eighths, 4 dotted sixteenths, 5 Scottish eighths, 6 Scottish sixteenths
    /// (core::TripletFeel); 0 for a missing measure.
    Q_INVOKABLE int tripletFeelAt(int measure) const;
    /// Changes the triplet feel from `measure` until the next change of it,
    /// numbered as tripletFeelAt(), as one undo step ("Change triplet feel").
    Q_INVOKABLE void setTripletFeelFrom(int measure, int feel);
    /// The name of the section that starts at `measure` (ADR-0062), empty when
    /// none does.
    Q_INVOKABLE QString sectionAt(int measure) const;
    /// Names the section that starts at `measure`, trimmed, as one undo step
    /// ("Change section"); an empty name takes it off.
    Q_INVOKABLE QVariantMap sectionPassage() const;
    Q_INVOKABLE bool namePassage(const QString& name, bool replace);
    Q_INVOKABLE void setSection(int measure, const QString& name);
    /// Saves measures `first` to `last` as the loop `name`, trimmed, in place
    /// of one of that name (core::saveLoop(), ADR-0197), as one undo step
    /// ("Save loop"), and says so; an empty name or measures outside the song
    /// are refused.
    Q_INVOKABLE void saveLoop(const QString& name, int first, int last);
    /// Takes away the loop `name`, as one undo step ("Remove loop").
    Q_INVOKABLE void removeLoop(const QString& name);
    /// When measures `first` to `last` play as a loop, in seconds of the
    /// sequence playback plays: [from, to], from the first time `first` plays
    /// (audio::Sequence::passage()); empty when they never do, or before the
    /// song is sequenced.
    /// The timeline indexes occurrences in playback order, including repeats.
    Q_INVOKABLE [[nodiscard]] QVariantList playedLoopSpan(int first, int last) const;
    Q_INVOKABLE [[nodiscard]] QVariantList loopSpan(int first, int last) const;
    /// Adds or removes measures at the end of the song.
    Q_INVOKABLE void setMeasureCount(int count);
    /// Adds a track of an instrument preset at the end and shows it.
    Q_INVOKABLE void addTrack(const QString& presetId, const QString& icon = {});
    /// Adds `track` at the end as one undo step, shown as `view`, and goes to
    /// it. Its place, or -1 when the song has no room for it, told by
    /// editFailed().
    int appendTrack(core::Track track, notation::TrackView view);
    /// Removes a track; the last track of a song cannot be removed.
    Q_INVOKABLE void removeTrack(int index);
    /// Gives a track another name, with the spaces round it taken off, as one
    /// undo step ("Rename track"). An empty name leaves the track without one.
    Q_INVOKABLE void setTrackName(int track, const QString& name, bool abbreviated = false);
    /// Only the current instrument's alternatives or an empty key (automatic).
    Q_INVOKABLE void setTrackIcon(int track, const QString& key);
    /// Has a track of plucked strings played in `style`, a core::PlayingStyle by
    /// name, one of its row's "playingStyles", as one undo step ("Change playing
    /// style"). Its instrument's usual one follows the instrument.
    Q_INVOKABLE void setPlayingStyle(int track, const QString& style);
    /// Whether a track's repeated notes vary, its row's "variedTakes", as one
    /// undo step ("Change repeated notes").
    Q_INVOKABLE void setVariedTakes(int track, bool varied);
    /// Whether a track plays takes of its own, its row's "doubled", as one undo
    /// step ("Change doubled track").
    Q_INVOKABLE void setDoubled(int track, bool on);
    /// Whether a track is played as a person plays it, its row's "humanTouch",
    /// as one undo step ("Change human touch"). Its row's "hasPlayer" says
    /// whether a person plays its instrument.
    Q_INVOKABLE void setHumanTouch(int track, bool on);
    /// Whether the player chooses the articulations the score leaves open, its
    /// row's "smartArticulations", as one undo step ("Change smart
    /// articulations"). Its row's "choosesArticulations" says whether there are
    /// any to choose.
    Q_INVOKABLE void setSmartArticulations(int track, bool on);
    /// Gives a track `colour`, one undo step; an invalid colour changes nothing.
    Q_INVOKABLE void setTrackColour(int track, const QColor& colour);
    [[nodiscard]] QList<QColor> trackColours() const;
    /// Gives a track another General MIDI program, the sound it plays with
    /// (ADR-0206), as one undo step ("Change sound"); its notes, staves and
    /// tuning stay. A drum track, which plays the kit, refuses it through
    /// editFailed().
    Q_INVOKABLE void setTrackProgram(int track, int program);
    /// Sets a track's mix as one undo step ("Change mix"); playback carries on
    /// with it (ADR-0039).
    void setTrackMix(int track, double volume, double pan, bool mute, bool solo);
    /// Whether a track's two sides are heard as one, its row's "mono", as one
    /// undo step ("Change mix").
    Q_INVOKABLE void setMono(int track, bool mono);
    /// Every track heard: no mutes and no solos, as one undo step.
    Q_INVOKABLE void clearMutesAndSolos();
    /// Lets playback hear tracks' volume and pan while a hand moves them, without
    /// changing the song: each of `changes`, a track and its mix, over the song's
    /// mixes. None takes back what was heard. An edit keeps them (ChannelMix).
    void previewTrackMixes(std::span<const std::pair<std::size_t, core::TrackMix>> changes);
    /// The tuning of a track's first staff: "fretted" (false without strings),
    /// "notes" (its open strings from the lowest), "preset" (the id of the
    /// preset it matches, else empty) and "capo".
    Q_INVOKABLE [[nodiscard]] QVariantMap trackTuning(int track) const;
    /// Retunes a track's first staff (ADR-0046) to `tuning`, a preset id or open
    /// strings from the lowest ("D2 A2 D3 G3 B3 E4"), with a capo at `capo`,
    /// keeping its pitches or, with `keepFrets`, its frets: one undo step,
    /// "Change tuning". A tuning that cannot play every note is refused through
    /// editFailed(). Both tuning calls return -1 for a refused edit. A preview
    /// returns the changed note count without editing, a commit returns zero.
    Q_INVOKABLE int setTrackTuning(int track, const QString& tuning, int capo, bool keepFrets,
                                   bool preview = false);
    /// Retunes as setTrackTuning() does, as the tuning is tried step by step:
    /// while nothing else is edited, one after another is one undo step, each
    /// from the notes as they were before the first (ADR-0495). False when it
    /// is refused, and then nothing changes.
    Q_INVOKABLE bool retune(int track, const QString& tuning, int capo, bool keepFrets);
    /// retune() with string `string`, 1 the highest, `semitones` higher. False
    /// too for one past what a string takes (TrackDraft::kLowestString).
    Q_INVOKABLE bool turnString(int track, int string, int semitones, bool keepFrets);
    /// What the last retune() did, until something else is edited: "track" and
    /// "moved", how many notes changed their place or their pitch. Empty for
    /// none.
    [[nodiscard]] QVariantMap retuned() const;
    /// The tuning in force on a staff at a measure (ADR-0201): "fretted"
    /// (false without strings), "notes" (its open strings from the lowest),
    /// "preset" (the id of the preset it matches, else empty), "strings",
    /// "own" (the measure changes the tuning; never the first) and "first"
    /// (the first measure, where it is the staff's own).
    Q_INVOKABLE [[nodiscard]] QVariantMap tuningAt(int track, int staff, int measure) const;
    [[nodiscard]] QVariantMap caretTuning() const;
    /// Retunes the caret's staff from the caret's measure until the next
    /// change (ADR-0201) to `tuning`, a preset id or open strings from the
    /// lowest, keeping its pitches or, with `keepFrets`, its frets; an empty
    /// `tuning` takes the measure's change away. On the first measure it is
    /// the staff's own tuning, the capo kept. One undo step, "Change tuning";
    /// a tuning that cannot be refused through editFailed().
    Q_INVOKABLE int setCaretTuning(const QString& tuning, bool keepFrets, bool preview = false);
    /// The mixes previewTrackMixes() last made, one per track.
    [[nodiscard]] std::span<const core::TrackMix> previewMixes() const { return previewMixes_; }

    /// One value of one effect, heard while a knob is dragged (ADR-0413).
    struct EffectPreview {
        core::ChainPlace place{};
        core::EffectId id = 0; ///< the effect's identifier in its chain (ADR-0415)
        std::size_t parameter = 0;
        double value = 0.0;
    };
    /// Hands `preview` to playback at once, without an undo step and without
    /// touching the song, as previewTrackMixes() does for a fader: what a knob
    /// being dragged does. effectPreviewed() tells it; effectPreview() holds it.
    void previewEffect(const EffectPreview& preview);
    /// What previewEffect() handed last.
    [[nodiscard]] const EffectPreview& effectPreview() const noexcept { return effectPreview_; }

    /// A knob of a track's rig held at a value while it is dragged, or let go
    /// with none (ADR-0441).
    struct RigPreview {
        audio::RigKnob knob{};
        std::optional<double> value{};
    };
    /// Hands `preview` to playback at once, without an undo step and without
    /// touching the song: what a knob of a rig being dragged does, heard over
    /// the lane a snapshot, a macro or a change moves it along. Unlike
    /// previewEffect(), it holds until it is let go, so every drag ends with
    /// one preview of no value: after its edit, when it makes one (playback
    /// then goes from the held value to the edited song's without falling
    /// back in between), or alone when the drag is given up. rigPreviewed()
    /// tells it; rigPreview() holds it.
    void previewRig(const RigPreview& preview);
    /// What previewRig() handed last.
    [[nodiscard]] const RigPreview& rigPreview() const noexcept { return rigPreview_; }

    /// One part of one effect heard alone (an equaliser's band while its
    /// node is held, ADR-0424), or none.
    struct EffectSolo {
        core::ChainPlace place{};
        core::EffectId id = 0;
        std::optional<std::size_t> part;
    };
    /// Hands `solo` to playback at once, never to the song: effectSoloed()
    /// tells it; effectSolo() holds it.
    void soloEffect(const EffectSolo& solo);
    [[nodiscard]] const EffectSolo& effectSolo() const noexcept { return effectSolo_; }

    // ---- Volume and pan during the song at the caret (ADR-0191, ADR-0193) ----

    /// The volume and pan at the caret's beat, of the caret's track: "track"
    /// (its index) and "trackName", "measure" (from 1), "room" (false on a
    /// beat at or past the end of its measure, which holds no change), and
    /// "volume" and "pan", each
    /// a map of "value" (the beat's change's, else the value in force at the
    /// beat's start, mixValueAt()), "here" (the beat holds a change of it,
    /// mixChangeIn()) and "gradual" (that change moves on to the next one).
    /// "program" is the sound played from the beat on (ADR-0208): "value"
    /// (the General MIDI program, from 0; -1 on a drum track, which plays the
    /// kit), "name" (as the menus name it) and "here" (the beat changes the
    /// sound). Empty without a song.
    [[nodiscard]] QVariantMap caretMix() const;
    /// Sets `parameter` ("volume" or "pan") at the caret's beat to `value`, as
    /// one undo step ("Change mix changes", core::SetMixChanges): the beat's
    /// change keeps its place and whether it is gradual, a beat without one
    /// gets a sudden one at its start (withMixAt()). Nothing where there is no
    /// room or the value is the change's already.
    Q_INVOKABLE void setCaretMix(const QString& parameter, double value);
    /// Makes the change of `parameter` at the caret's beat gradual, moving on
    /// to the next change, or sudden, as one undo step; nothing without one.
    Q_INVOKABLE void setCaretMixGradual(const QString& parameter, bool gradual);
    /// Takes the change of `parameter` at the caret's beat away, as one undo
    /// step; nothing without one.
    Q_INVOKABLE void removeCaretMix(const QString& parameter);
    /// Makes the caret's track play General MIDI program `program` from the
    /// caret's beat on (ADR-0208), as one undo step ("Change mix changes",
    /// withSoundAt()); the pages name the sound there. The program in force
    /// before the beat takes the beat's change away. A drum track, which
    /// plays the kit, refuses it through editFailed().
    Q_INVOKABLE void setCaretSound(int program);
    /// Takes the sound change at the caret's beat away, as one undo step;
    /// nothing without one.
    Q_INVOKABLE void removeCaretSound();
    /// Puts the caret on the beat that holds change `index` of track `track`'s
    /// mix changes, showing that track when one other track is shown.
    Q_INVOKABLE void caretToMixChange(int track, int index);
    /// Sets a volume or pan change at `measure` (0-based), `offsetNum`/`offsetDen`
    /// whole notes into the measure, as one undo step; nothing when unchanged.
    Q_INVOKABLE void setMixPoint(int track, const QString& parameter, int measure, int offsetNum,
                                 int offsetDen, double value, bool gradual);
    /// Atomically moves a volume or pan change from (`fromMeasure`, `fromNum`/`fromDen`)
    /// to (`toMeasure`, `toNum`/`toDen`) with `value` and `gradual` as one undo step;
    /// nothing when unchanged.
    Q_INVOKABLE void moveMixPoint(int track, const QString& parameter, int fromMeasure, int fromNum,
                                  int fromDen, int toMeasure, int toNum, int toDen, double value,
                                  bool gradual);
    /// Removes the volume or pan change at (`measure`, `offsetNum`/`offsetDen`) as
    /// one undo step; nothing when no such change exists.
    Q_INVOKABLE void removeMixPoint(int track, const QString& parameter, int measure, int offsetNum,
                                    int offsetDen);
    /// Sets an effect parameter automation change at (`measure`,
    /// `offsetNum`/`offsetDen`) on `track`'s effect whose identifier is
    /// `effectId` (ADR-0415), wherever its chain puts it, as one undo step
    /// ("Change effect changes"); nothing when unchanged or it has no such
    /// effect. So do moveEffectPoint() and removeEffectPoint().
    Q_INVOKABLE void setEffectPoint(int track, int effectId, const QString& paramName, int measure,
                                    int offsetNum, int offsetDen, double value, bool gradual);
    /// Atomically moves an effect parameter automation change from
    /// (`fromMeasure`, `fromNum`/`fromDen`) to (`toMeasure`, `toNum`/`toDen`)
    /// with `value` and `gradual` as one undo step; nothing when unchanged.
    Q_INVOKABLE void moveEffectPoint(int track, int effectId, const QString& paramName,
                                     int fromMeasure, int fromNum, int fromDen, int toMeasure,
                                     int toNum, int toDen, double value, bool gradual);
    /// Removes the effect parameter automation change at (`measure`,
    /// `offsetNum`/`offsetDen`) as one undo step; nothing when absent.
    Q_INVOKABLE void removeEffectPoint(int track, int effectId, const QString& paramName,
                                       int measure, int offsetNum, int offsetDen);
    /// Effect chains and automatable parameter descriptors for `track`,
    /// marking active vs inactive repeated groups and existing automation;
    /// each effect's `effectIndex` (its place now) and `effectId` (ADR-0415).
    /// A menu's list: a map for each parameter, so not for every edit.
    Q_INVOKABLE [[nodiscard]] QVariantList trackEffectParameters(int track) const;
    /// How many times trackEffectParameters() listed a track so far.
    [[nodiscard]] int effectListBuilds() const noexcept { return effectListBuilds_; }
    /// Moves the caret to `track`, switching the shown track when viewing a single
    /// other track and keeping all tracks shown otherwise.
    Q_INVOKABLE void setCaretTrack(int track);
    /// Puts the caret on the note at (`track`, `staff`, `measure`, `voice`,
    /// `beat`, `string`), switching single-track view to `track` when needed.
    Q_INVOKABLE void caretToNote(int track, int staff, int measure, int voice, int beat,
                                 int string);
    /// Sets the written dynamic passage starting at (`track`, `staff`,
    /// `measure`, `voice`, `beat`) to `dynamic` (a core::Dynamic index) as one
    /// undo step ("Change dynamic"); nothing when unchanged or indices invalid.
    Q_INVOKABLE void setDynamicAt(int track, int staff, int measure, int voice, int beat,
                                  int dynamic);
    /// Sets BeatEffects::hairpin to `hairpin` (a core::Hairpin index) across
    /// beats in `voice` of (`track`, `staff`) from (`firstMeasure`, `firstBeat`)
    /// through (`lastMeasure`, `lastBeat`) inclusive as one undo step ("Change
    /// beat effects"); nothing when unchanged or indices invalid.
    Q_INVOKABLE void setHairpinRange(int track, int staff, int voice, int firstMeasure,
                                     int firstBeat, int lastMeasure, int lastBeat, int hairpin);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    /// Saves the song as a .ghost file (the extension is added when missing)
    /// on a worker, so that the window goes on while it is written
    /// (ADR-0107). The state saved is the one the song is in now: edits made
    /// while it is written stay unsaved. saveFinished() follows, after
    /// editFailed() with the reason when it could not be saved. Saves are
    /// written one after the other, in the order asked.
    Q_INVOKABLE void save(const QUrl& file);
    /// Whether a save is being written.
    [[nodiscard]] bool saving() const noexcept { return saving_ > 0; }
    /// Writes the song as the score shows it (its track or all of them, in its
    /// view) on A4 pages to `file`, a PDF document (".pdf" is added when
    /// missing; ADR-0074). The pages are laid out again, so the continuous
    /// view prints as pages too. Laid out and written on a worker (ADR-0107);
    /// exportFinished() follows, after notice() or editFailed().
    Q_INVOKABLE void exportPdf(const QUrl& file);
    /// Writes the song as MusicXML to `file`: compressed for ".mxl", text for
    /// ".musicxml" or ".xml" (".musicxml" is added when it has none of them).
    /// Written on the export queue's worker, as a PDF is (ADR-0107), with the
    /// song as it is now: report() tells what MusicXML left out, or
    /// editFailed() why it could not be written, then exportFinished().
    Q_INVOKABLE void exportMusicXml(const QUrl& file);
    /// Writes the song as a Standard MIDI File to `file` (".mid" is added when
    /// it ends in neither ".mid" nor ".midi"), as it plays; with
    /// `stringChannels`, each fretted track's strings on a channel of their
    /// own, as MIDI guitars send them (ADR-0258); with `asItSounds`, the notes
    /// as playback plays them, for a DAW (ADR-0440). On the export queue as
    /// exportMusicXml(): report() tells what MIDI left out, or editFailed()
    /// why it could not be written, then exportFinished().
    Q_INVOKABLE void exportMidi(const QUrl& file, bool stringChannels = false,
                                bool asItSounds = false);
    /// The file an export or Save as suggests for `extension` ("ghost",
    /// "pdf", "musicxml", "mid"): the song's file with that extension, or the
    /// song's title (or "Untitled") in the documents folder for a song without
    /// a file.
    Q_INVOKABLE [[nodiscard]] QUrl exportFile(const QString& extension) const;
    /// Opens the bank a song plays through, on a worker; back early, with what
    /// it has, once the flag is raised.
    using OpenSounds = std::function<std::shared_ptr<const audio::SoundBank>(
        const core::Song& song, const std::shared_ptr<const std::atomic<bool>>& stop)>;
    /// Renders the song into `file` (the extension of `request`'s format is
    /// added when it names none), as audio::runExport() does: as written, its
    /// tracks as the mixer has them, through `request.bank` (the built-in
    /// synthesizer when null), as `request` says (ADR-0252, ADR-0401;
    /// `request.out` is `file`'s). On the export queue's worker a second at
    /// a time (ADR-0210, ADR-0250), the window going on: audioExportProgress()
    /// tells how far it got, and stopAudioExport() stops it, leaving no
    /// file. report() when it is written, with each file a track and the gain
    /// normalising took, notice() when stopped, editFailed() when it was
    /// refused (a loop the song has not) or could not be written, then
    /// exportFinished(). One at a time: another asked for while one is
    /// rendered fails. `sounds`, when given, opens the bank instead, on the
    /// worker before it renders, for a song whose sounds are still being read:
    /// the export is under way meanwhile and can be stopped.
    void exportAudio(const QUrl& file, audio::ExportRequest request = {}, OpenSounds sounds = {});
    /// Shares with the window's other songs which of them exports as audio:
    /// one does at a time (ADR-0250).
    void shareAudioExport(std::shared_ptr<QPointer<ScoreDocument>> exporter);
    /// Stops the audio export being rendered, after the second it is on, or
    /// before it starts when it waits behind another export.
    Q_INVOKABLE void stopAudioExport();
    /// Whether an audio export is being rendered or waits to be.
    [[nodiscard]] bool audioExporting() const noexcept { return audioExport_ != nullptr; }
    /// How far the audio export got, from 0 to 1; 0 when none is rendered.
    [[nodiscard]] bool audioExportCanStop() const noexcept;
    [[nodiscard]] double audioExportProgress() const noexcept;
    /// The name of the file the audio export writes, without its folder.
    [[nodiscard]] QString audioExportName() const { return audioExportName_; }

    // ---- Keyboard entry -----------------------------------------------------

    /// The page showing the caret, or -1 when no page shows it (its track is
    /// hidden, or there is no song).
    [[nodiscard]] int caretPage() const { return caretPage_; }
    /// The caret on its page, in staff spaces from the page's top-left corner.
    [[nodiscard]] QRectF caretRect() const { return caretRect_; }
    /// The caret's beat across its staff on that page, the notation and the
    /// tablature when both are shown (notation::caretColumn): the band the
    /// caret's box stands in.
    [[nodiscard]] QRectF caretColumn() const { return caretColumn_; }
    /// The duration typing uses: 1 a whole note, 2 a half note... 64.
    [[nodiscard]] int inputValue() const;
    [[nodiscard]] bool inputDotted() const { return session_.input().dots() > 0; }
    /// The actual notes of the input duration's tuplet (3 for a triplet), 0
    /// when it has none.
    [[nodiscard]] int inputTuplet() const {
        return session_.input().tuplet().isNone() ? 0 : session_.input().tuplet().actual();
    }
    /// The caret in the song being edited.
    [[nodiscard]] core::Caret caret() const { return session_.caret(); }

    Q_INVOKABLE void moveCaret(CaretMove move);
    /// The voice typing goes into, 1 to 4 (the core's voice plus one).
    [[nodiscard]] int caretVoice() const { return static_cast<int>(session_.caret().voice) + 1; }
    /// Moves the caret to voice `voice` (1 to 4) of its measure, at its beat or
    /// the nearest one that voice has; typing then goes there.
    Q_INVOKABLE void setCaretVoice(int voice);
    /// Swaps voices `voiceA` and `voiceB` (1 to 4) in the caret's measure.
    Q_INVOKABLE void swapVoices(int voiceA, int voiceB);
    /// Moves the caret's voice into `voice` (1 to 4) in the caret's measure and clears the source.
    Q_INVOKABLE void moveCaretVoiceTo(int voice);
    /// Clears all beats of the caret's current voice in its measure.
    Q_INVOKABLE void clearCaretVoice();
    /// Puts the caret where a click at (x, y) on page `index` points, in staff
    /// spaces from the page's top-left corner. Returns whether it moved there.
    /// With `onNotation` the room between a notation staff and its tablature
    /// is the notation's, for a caret that is writing there (ADR-0503).
    Q_INVOKABLE bool placeCaret(int index, double x, double y, bool onNotation = false);
    /// Notes by click (ADR-0200): the note a click at `x`, `y` (staff spaces)
    /// on page `index` puts on a standard staff, as {"written" (steps from
    /// C0), "name" ("E5"), "x" and "y" (the centre of its notehead), "top"
    /// and "bottom" (the staff's outer lines), "space" (its line space)};
    /// empty on tablature, a drum staff, away from the music or while the
    /// page is behind the song.
    /// `onNotation` is as for placeCaret().
    Q_INVOKABLE [[nodiscard]] QVariantMap notePlaceAt(int index, double x, double y,
                                                      bool onNotation = false) const;
    /// Puts the caret on the first beat of `measure` (from 0), on its track,
    /// staff, voice and string: a measure past the song's end is its last.
    [[nodiscard]] bool canExtendWriting() const;
    Q_INVOKABLE bool fillGap(int track, int staff, int measure, int voice);
    Q_INVOKABLE QString advanceGapPreview(bool append) const;
    Q_INVOKABLE bool fillAndAdvance(bool append);
    Q_INVOKABLE bool extendWriting(bool clicked);
    Q_INVOKABLE void caretToMeasure(int measure);
    /// Types a digit: a fret on the caret's string. A second digit within
    /// kTwoDigitMilliseconds on the same caret makes a two-digit fret, as one
    /// undo step.
    Q_INVOKABLE void typeDigit(int digit);
    /// typeDigit() as if the key were pressed at `at`: what the window between
    /// two digits measures, whatever time the first one's layout took.
    void typeDigit(int digit, core::EditSession::Clock::time_point at);
    /// The input duration (1, 2, 4... 64), also given to the caret's beat. With
    /// notes chosen on other beats it goes to every beat of theirs instead, as
    /// one undo step, each keeping its own dots and tuplet; so do the dot and
    /// the tuplet, which come off when all of them have it. The caret then goes
    /// on the first.
    Q_INVOKABLE void setInputValue(int value);
    Q_INVOKABLE void toggleDot();
    /// Makes the input duration a tuplet of `actual` notes (ADR-0050): 2, 3,
    /// 4, 5, 6, 7 or 9, in the time of 3, 2, 3, 4, 4, 4 and 8. It goes back to
    /// no tuplet when it already is that one or `actual` is 0. The caret's
    /// beat takes it, as setInputValue().
    Q_INVOKABLE void setInputTuplet(int actual);
    /// The next longer or shorter note value, as setInputValue(); with several
    /// notes chosen, each of them as much longer or shorter from its own length
    /// (resizeRollSelectionBy()).
    Q_INVOKABLE void longerDuration();
    Q_INVOKABLE void shorterDuration();

    /// The caret's measure, 0-based, and its signatures.
    [[nodiscard]] int caretMeasure() const { return static_cast<int>(session_.caret().measure); }
    /// What the text of an effect's value is read with: the tempo of the caret's measure.
    [[nodiscard]] core::ValueReading valueReading() const;
    [[nodiscard]] int caretTrack() const;
    /// Four-bit mask of non-empty voices (bit v set when voice v+1 has beats) in the caret's
    /// measure.
    [[nodiscard]] int caretOccupiedVoices() const;
    /// How many voices have beats in the caret's measure (0 to 4).
    [[nodiscard]] int caretMeasureVoiceCount() const;
    [[nodiscard]] int caretTimeNumerator() const;
    [[nodiscard]] int caretTimeDenominator() const;
    [[nodiscard]] int caretKeyFifths() const;
    [[nodiscard]] bool caretKeyMinor() const;
    [[nodiscard]] QString caretKeyName() const;
    [[nodiscard]] QVariantMap caretNavigation() const {
        return navigationAt(static_cast<int>(session_.caret().measure));
    }
    [[nodiscard]] QVariantMap caretRepeats() const {
        return repeatsAt(static_cast<int>(session_.caret().measure));
    }
    [[nodiscard]] QVariantMap caretTempo() const {
        return tempoAt(static_cast<int>(session_.caret().measure));
    }
    [[nodiscard]] int caretTripletFeel() const {
        return tripletFeelAt(static_cast<int>(session_.caret().measure));
    }
    [[nodiscard]] QString caretSection() const {
        return sectionAt(static_cast<int>(session_.caret().measure));
    }
    /// Inserts an empty measure before the caret's measure, or after it, with
    /// the signatures of the measure before it; the caret goes to it.
    /// Modes in the batch dialog are insert before, insert after, duplicate last and repeat
    /// selection.
    Q_INVOKABLE int measureBatchTotal(int mode, int count) const;
    Q_INVOKABLE bool applyMeasureBatch(int mode, int count);
    Q_INVOKABLE void insertMeasure(bool after);
    /// Removes the caret's measure; the last measure of a song stays.
    Q_INVOKABLE void removeMeasure();

    /// Selected measures (ADR-0036): from an anchor, where the selection
    /// started, to the caret's measure. 0-based; -1 without a selection.
    [[nodiscard]] bool hasSelection() const { return session_.hasSelection(); }
    [[nodiscard]] QVariantList loops() const;
    [[nodiscard]] int selectionFirst() const;
    [[nodiscard]] int selectionLast() const;
    /// Changes whenever the selection or its place on the pages does.
    [[nodiscard]] int selectionRevision() const { return selectionRevision_; }
    /// Just the measures an action changed (ADR-0452), separate from the
    /// player's selection. Ranges are inclusive, sorted and disjoint.
    using Highlights = std::vector<steps::MeasureSpan>;
    void highlight(std::shared_ptr<const Highlights> ranges);
    [[nodiscard]] bool hasHighlights() const { return highlights_ && !highlights_->empty(); }
    Q_INVOKABLE QVariantList highlightBoxes(int index) const;
    Q_INVOKABLE void clearHighlights();
    /// Where measure `measure` (from 0) is on page `index`, across its system,
    /// in staff spaces from the page's top-left corner; an empty rectangle when
    /// the page does not show it.
    Q_INVOKABLE [[nodiscard]] QRectF measureBox(int index, int measure) const;
    /// Where measures `first` to `last` (from 0) are on page `index`: one
    /// rectangle per system, from the first of them on it to the last, as
    /// high as the system (the A-B loop, ADR-0172).
    Q_INVOKABLE [[nodiscard]] QVariantList measureSpans(int index, int first, int last) const;
    /// Where page `index` holds layout adjustments (notation::layoutMarks(),
    /// ADR-0152), for the marks the view draws over it: a map per mark with
    /// its `kind` ("room", "spacing", "systemBreak", "pageBreak", "keep"),
    /// `measure`, `x` and `y` in staff spaces from the page's top-left corner,
    /// and `value` (a room's quarter staff spaces, a spacing's percent). Read
    /// from the page's boxes and the song it shows: nothing is laid out.
    Q_INVOKABLE [[nodiscard]] QVariantList layoutMarks(int index) const;
    /// Where the short voices of the tracks shown leave a gap on page `index`
    /// (notation::gapMarks(), ADR-0021), for the marks the view draws over it:
    /// each its track, staff, measure, voice (1 to 4) and box ({x, y, width,
    /// height} in staff spaces, across the staff), from the free slot after
    /// the voice's last beat to the barline.
    Q_INVOKABLE [[nodiscard]] QVariantList gapMarks(int index) const;
    /// Moves the caret `measures` measures on (back when negative), selecting
    /// from where it was.
    Q_INVOKABLE void extendSelection(int measures);
    /// Selects every measure, with the caret on the first.
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    /// The notes selected, in the score or the piano roll: those of the edit
    /// session (core::EditSession::notes(), ADR-0302).
    [[nodiscard]] bool hasRollSelection() const noexcept { return !rollSelection().empty(); }
    [[nodiscard]] int rollSelectionCount() const noexcept {
        return static_cast<int>(rollSelection().size());
    }
    [[nodiscard]] bool hasCustomSelectedVelocity() const;
    [[nodiscard]] bool hasCustomSelectedTiming() const;
    [[nodiscard]] const std::vector<core::RollNoteRef>& rollSelection() const noexcept {
        return session_.notes();
    }
    [[nodiscard]] std::optional<core::RollNoteRef> resolveRollFocusRef() const;
    [[nodiscard]] std::vector<int>
    effectivePlayedLengthTicks(std::span<const core::RollNoteRef> refs) const;
    /// Selects `notes`, the caret on `focus` when there is one
    /// (core::EditSession::selectNotes()).
    void setRollSelection(std::vector<core::RollNoteRef> notes,
                          const std::optional<core::RollNoteRef>& focus = std::nullopt,
                          const std::optional<core::RollNoteRef>& anchor = std::nullopt);
    /// Read once when opening a note menu. Never change selection to obtain a sample.
    Q_INVOKABLE QVariantMap selectedNotePreview() const;
    Q_INVOKABLE void clearRollSelection();
    Q_INVOKABLE void selectRollNote(int track, int staff, int measure, int voice, int beat,
                                    int noteIndex, bool extendSelection = false,
                                    bool toggleSelection = false);
    [[nodiscard]] core::Duration rollLastDuration() const noexcept { return rollLastDuration_; }
    Q_INVOKABLE void addRollNoteAt(int track, int staff, int measure, int voice, int offsetNum,
                                   int offsetDen, int midiKey, int gridDenominator = 0,
                                   int string = 0, int stroke = 0);
    /// How long addRollNoteAt() makes a note on a grid of `gridDenominator`: the
    /// last length used without one, and a triplet of eighths or sixteenths on
    /// a grid of 12 or 24.
    [[nodiscard]] core::Duration rollDurationFor(int gridDenominator) const;
    /// core::changeEffectsAt() the note at `ref`, wherever the caret is. By
    /// value: `ref` may be of the selection, which the edit lets go.
    void changeEffectsOf(core::RollNoteRef ref, std::string_view name,
                         const std::function<void(core::NoteEffects&, core::BeatEffects&)>& change);
    /// Gives the note at `ref` another curve to its bend.
    void setNoteBend(core::RollNoteRef ref, const core::BendCurve& curve);
    /// Plays the notes edited with the one at `ref` `strings` further from
    /// string 1, at the same pitches.
    void playAcross(const core::RollNoteRef& ref, int strings);
    Q_INVOKABLE void moveRollNote(int track, int staff, int measure, int voice, int beat,
                                  int noteIndex, int toMeasure, int toOffsetNum, int toOffsetDen,
                                  int toMidiKey, int strings = 0,
                                  const ghostnote::core::DrumKeys& strokes = {});
    Q_INVOKABLE void resizeRollNote(int track, int staff, int measure, int voice, int beat,
                                    int noteIndex, int lengthNum, int lengthDen);
    Q_INVOKABLE void removeRollSelection();
    /// Takes every note out of the selected measures, of the tracks in view
    /// (ADR-0036).
    void emptySelectedMeasures();
    Q_INVOKABLE void setRollNoteVelocity(int track, int staff, int measure, int voice, int beat,
                                         int noteIndex, int velocity);
    Q_INVOKABLE void resetSelectedVelocities();
    Q_INVOKABLE void resetNoteVelocityAt(int track, int staff, int measure, int voice, int beat,
                                         int noteIndex);
    Q_INVOKABLE void scaleSelectedVelocities(double percent);
    Q_INVOKABLE void offsetSelectedVelocities(int delta);
    void applyRollVelocities(std::span<const std::pair<core::RollNoteRef, int>> updates,
                             const QString& editName);
    /// How far open each hi-hat is struck (ADR-0508), from 1, shut, to 127
    /// (hatOpeningFrom()); below 0, as its stroke has it.
    void setRollHatOpenings(std::span<const std::pair<core::RollNoteRef, int>> updates,
                            bool sayRefusal = false);
    /// The hi-hat `ref` opened to `opening`, and those edited with it by as much.
    void moveHatOpening(const core::RollNoteRef& ref, int opening);
    /// The pedal of `ref`, and of the hi-hats chosen with it, goes to `pedal`
    /// while they ring (ADR-0511); below 0, it stays.
    void moveHatWhileItRings(const core::RollNoteRef& ref, int pedal);
    /// The hi-hats chosen, or the caret's, opened `by` more or less.
    void nudgeHatOpenings(int by);
    /// applyRollVelocities() of a line drawn over notes, given as they play,
    /// that goes up by `rise`: the score gets its hairpin in the same undo
    /// step, or loses those there when the line is level (ADR-0487).
    void drawVelocityLine(std::span<const std::pair<core::RollNoteRef, int>> updates, int rise);
    void applyRollTimings(std::span<const std::pair<core::RollNoteRef, core::NoteTiming>> updates,
                          const QString& editName);
    Q_INVOKABLE void resetSelectedTiming();
    Q_INVOKABLE void quantizePlayedStarts(int gridNum, int gridDen, double strength, double swing);
    Q_INVOKABLE void humanizeSelectedNotes(double amount, quint64 seed = 0);
    Q_INVOKABLE void shiftRollString(bool up);
    Q_INVOKABLE void moveRollSelectionTime(int steps, int stepNum = 0, int stepDen = 0);
    Q_INVOKABLE void resizeRollSelectionBy(int steps, int stepNum = 0, int stepDen = 0);
    Q_INVOKABLE void navigateRollNote(int direction, bool extendSelection = false);
    /// Copies the selected measures, or the caret's, of the shown track (of
    /// every track when several are shown, the hidden ones between them too).
    Q_INVOKABLE void copy();
    [[nodiscard]] bool canPaste() const { return session_.canPaste(); }
    /// Copies the notes selected, and not their measures; `cut` takes them away
    /// too (ADR-0487).
    void copyNotes(bool cut = false);
    [[nodiscard]] bool canPasteNotes() const noexcept {
        return session_.clipboard()->notes() != nullptr;
    }
    /// Pastes the notes copied at `at`; without it right after those pasted or
    /// copied last, or at the caret when it has moved since.
    void pasteNotes(std::optional<core::RollPlace> at = std::nullopt);
    /// Copies into, and pastes from, `clipboard`, which the other songs open
    /// share (ADR-0160); a null one is one of its own.
    void shareClipboard(std::shared_ptr<core::Clipboard> clipboard);
    /// Pastes the copied measures at the first selected measure, or the
    /// caret's, over the measures there, of the tracks in view, or into new ones
    /// before it; the pasted measures are selected.
    Q_INVOKABLE void paste(bool insert);
    /// Transposes the selected measures, or the caret's, of the tracks in view
    /// by `semitones`.
    Q_INVOKABLE void transposeSelection(int semitones);

    /// Page `index`, shared with the painting threads; null when out of range.
    [[nodiscard]] std::shared_ptr<const notation::DisplayList> page(int index) const;
    /// The bands page `index` is painted in (ADR-0248), shared with the
    /// painting threads; null when out of range. They are cut when first asked
    /// for, once for each page laid out: a page a relayout left as it was keeps
    /// them while a band of it is shown (`ScorePage` holds them), and those of
    /// the others go once the events turn after the next relayout or page cut.
    [[nodiscard]] std::shared_ptr<const PageBands> bands(int index) const;
    /// Where the bands of page `index` lie: the top and the bottom of each, in
    /// staff spaces from the top of the page, top to bottom (ADR-0248).
    Q_INVOKABLE QList<qreal> bandEdges(int index) const;
    /// The painter of every page.
    [[nodiscard]] static const ScorePainter& painter();

    // ---- Symbols edited where they are drawn (ADR-0130) -----------------------

    /// The symbol drawn at (x, y) on page `index`, in staff spaces from the
    /// page's top-left corner, among those a click edits; an empty map
    /// where there is none. "kind" is "clef", "key", "time", "tempo",
    /// "section", "chord" or "text"; "rect" is the box round it on the page;
    /// "shown" is the measure it is drawn in and "measure" the one its value
    /// starts at, which is the one to change: a key signature written again at
    /// the start of a system is the one set some measures before. "track" and
    /// "staff" are the staff it is on.
    Q_INVOKABLE [[nodiscard]] QVariantMap symbolAt(int index, double x, double y) const;
    /// The symbol of a guitar drawn at (x, y) on page `index` (ADR-0476), the
    /// caret going to the note it is written for: "kind", its name
    /// (notation::symbolName()), and "rect", the box round it on the page. An
    /// empty map, the caret staying, where there is none.
    Q_INVOKABLE QVariantMap pickGuitarSymbol(int index, double x, double y);
    /// Where the symbols of the note at the caret are taken hold of on page
    /// caretPage() (notation::symbolHandles()); none while the pages are behind
    /// the song or show one tried out.
    [[nodiscard]] std::vector<notation::SymbolHandle> caretHandles() const;
    /// The beat of the caret's voice and string a click at (x, y) on page
    /// `index` would pick, the caret staying; none away from every measure.
    [[nodiscard]] std::optional<core::Caret> beatUnder(int index, double x, double y) const;
    /// A measure's time and key signatures: "numerator", "denominator",
    /// "fifths" and "minor"; empty for a measure the song lacks.
    Q_INVOKABLE [[nodiscard]] QVariantMap signatureAt(int measure) const;

    /// The external recording attached to the current song, if any.
    [[nodiscard]] std::optional<audio::RecordingSettings> songRecording() const;
    /// Retains a path verified by the recording loader for the current attachment.
    void rememberRecordingLocation(const std::string& storedPath, std::string resolvedPath,
                                   std::array<std::uint8_t, 32> contentHash);
    /// Sets, updates, or clears the song's attached recording as one undo step.
    void setSongRecording(std::optional<audio::RecordingSettings> recording,
                          const QString& undoName = {});

    // ---- For CaretEditor (ADR-0128) -------------------------------------------
    // What the editor of what is at the caret needs of the document. QML does
    // not call these.

    /// The song being edited; null before one is open.
    [[nodiscard]] const core::Song* editedSong() const {
        return document_ ? &document_->song() : nullptr;
    }
    /// The caret, the input duration and the selection.
    [[nodiscard]] const core::EditSession& session() const noexcept { return session_; }
    /// The notes a duration or an effect goes to: those chosen, or with measures
    /// selected those of the caret's track in them; none for the caret's. Held
    /// until the next edit or selection.
    [[nodiscard]] const std::vector<core::RollNoteRef>& notesGiven() const;
    /// Where one that goes on `scope` goes, in a song with a caret: those notes or
    /// their beats, or the caret (core::effectPlaces()).
    [[nodiscard]] std::vector<core::Caret> places(core::EffectScope scope) const {
        return core::effectPlaces(document_->song(), session_.caret(), notesGiven(), scope);
    }
    /// The metrics used to lay out this song, including for edits that lock breaks.
    [[nodiscard]] static const notation::EngravingFont* musicFont();
    /// A revision is unique within one document, not across songs opened here.
    [[nodiscard]] std::uint64_t documentNumber() const noexcept { return documentsMade_; }
    /// A number for each track of the song, its own while the song is open, by
    /// which what the window keeps of a track beside the song follows it
    /// through edits, undo and redo.
    [[nodiscard]] const TrackNumbers& trackNumbers() const noexcept { return numbers_; }
    [[nodiscard]] std::uint64_t editRevision() const noexcept { return states_.now().revision; }
    /// Ends the wait for a second digit, as an edit at the caret does before
    /// it is made (core::EditSession::endTyping()).
    void endTyping() noexcept { session_.endTyping(); }
    /// Enters an edit at the caret and shows what it did: the edited song, or
    /// only the caret. Reports through editFailed() why the song refuses it
    /// (refusalText()). Returns whether the song changed. Only with a song
    /// open.
    bool enter(core::Entry entry);
    /// enter() for what is typed at the caret, a note, a drum or a rest: once
    /// taken it lets go of the measures selected, so that the duration or
    /// effect given next is its own (ADR-0036).
    bool enterTyped(core::Entry entry);
    /// Why no drum moves by semitones: its keys are drums, not pitches.
    [[nodiscard]] static QString drumPitchText();
    /// Reports through editFailed() an edit that cannot be made.
    void refuse(const QString& message) { emit editFailed(message); }
    /// What the window says for an edit refused for `why` (ADR-0180).
    [[nodiscard]] static QString refusalText(core::Refusal why);
    /// What the window says for a retuning of `track` that `error` refused.
    [[nodiscard]] static QString retuneFailure(const QString& track, bool keepFrets,
                                               const std::invalid_argument& error);
    /// The note a tuning cannot play, and why, in the interface's language.
    [[nodiscard]] static QString misfitText(const core::NoteMisfit& misfit);

    /// The notes an edit of the one at `note` reaches, that one first: all those
    /// selected when it is one of them, else it alone.
    [[nodiscard]] std::vector<core::RollNoteRef>
    notesEditedWith(const core::RollNoteRef& note) const;
    /// Takes an edit of a group of notes, one of core's, as one undo step: they
    /// stay selected where they are after it, with the caret on the first, and
    /// one refused is told in words through editFailed(). Returns whether it
    /// was taken.
    bool takeNotes(core::NoteGroupEdit edit);

    /// Makes the edit `make` answers for the song, one that moves no note: the
    /// caret and what is selected stay. One refused, or that throws, is told
    /// through editFailed() unless `sayRefusal` is false. Returns whether the
    /// song changed.
    bool change(const std::function<core::Entry(const core::Song&)>& make, bool sayRefusal = true);

    /// Runs `command`, one of core's edits of the song, as one undo step and
    /// shows what it did; an edit that fails is told through editFailed().
    /// Returns whether the song changed. For the editors of what the song
    /// holds beside its measures, such as its chains of effects
    /// (EffectChainEditor, ADR-0413).
    bool executeEdit(std::unique_ptr<core::Command> command) { return execute(std::move(command)); }
    /// What goes with the next edit of the song: `follow` is called with true
    /// as that edit is done, and redone, and with false as it is undone, so
    /// that something the window keeps beside the song moves with it (an
    /// effect's A/B side, ADR-0413). An empty one takes back what waits.
    void followNextEdit(std::function<void(bool done)> follow) { follow_ = std::move(follow); }

    /// A run of edits with a common intention, split at intervening edits or
    /// the history limit. Keep the revision before notifying the window.
    struct EditRun {
        std::uint64_t revision = 0;
        bool split = false;
        core::IndexMove measures{};
    };
    bool executeEdit(std::unique_ptr<core::Command> command, EditRun& run) {
        return execute(std::move(command), &run);
    }

signals:
    void sourceChanged();
    void statusChanged();
    void busyChanged();
    void percussionRequested();
    void songChanged();
    /// Another song replaced the one being edited: a file was opened, or a new
    /// song made. Emitted before songChanged() and sequenceChanged(), with the
    /// new song and sequence in place; playback goes back to the start.
    void songReplaced();
    /// The sequence playback plays changed: a song was opened, or an edit
    /// sounds different and its layout is done.
    void sequenceChanged();
    /// sequenceSong() moved on to the song an edit left while sequence()
    /// stayed as it was: the edit changed what playback takes from the song
    /// beside its sequence, such as the mix or a chain of effects (ADR-0413).
    void sequenceSongChanged();
    void playedMeasuresChanged();
    void playedSectionMarksChanged();
    void trackChanged();
    void trackVisibilityChanged();
    void viewChanged();
    void tabRhythmChanged();
    void continuousChanged();
    void symbolDrawingsChanged();
    void playedStrokesChanged();
    void measureWidthChanged();
    void retunedChanged();
    void insertModeChanged();
    void secondDigitTimeChanged();
    void layoutChanged();
    /// The layout issues changed: a layout changed a page that had some, or
    /// found some on a page it changed.
    void layoutIssuesChanged();
    void measureIssuesChanged();
    void historyChanged();
    /// An undo or a redo was asked for and has not been applied yet: what a
    /// hand holds and has not kept is kept or dropped first.
    void historyStepping();
    /// An edit, an undo or a redo changed what the score shows (not only how
    /// the song sounds, as a fader does). Comes after songChanged() and
    /// historyChanged(), with the layout asked for.
    void scoreEdited();
    void caretChanged();
    /// With every caretChanged(), and alone when a drag of the room or the width
    /// lays the page out under a caret that stays on its beat (ADR-0504).
    void caretPlaced();
    /// A layout an edit, an undo or a redo caused moved the caret's staff
    /// `spaces` staff spaces down the pages, and `pages` pages on, while the
    /// caret stayed in the system it was in: the view scrolls as far, so that
    /// the staff stays where it was on screen. Comes just before caretChanged.
    void caretHeld(double spaces, int pages);
    void inputChanged();
    void selectionChanged();
    /// caretChanged() or selectionChanged(), once when both came together: for
    /// those that show what the next edit goes to, the notes chosen or the caret.
    void editPlaceChanged();
    void highlightsChanged();
    void customVelocityChanged();
    void customTimingChanged();
    void clipboardChanged();
    /// Something done that the window shows for a moment ("Copied measure 3.").
    void notice(const QString& message);
    /// Something done with details to read on demand, one per line: what an
    /// export left out ("Exported song.mid. MIDI left out 3 things.").
    void report(const QString& message, const QStringList& details);
    void importWarningsChanged();
    void readingChanged();
    /// An edit or a save that failed, with the reason to show.
    void editFailed(const QString& message);
    /// A note was written at the caret (a fret, a name, a place on the staff or
    /// a drum), not changed there nor put by another edit: what to hear.
    void noteEntered();
    /// previewTrackMixes() moved a fader: previewMixes() holds the new mixes.
    void mixPreviewed();
    /// previewEffect() moved a knob: effectPreview() holds what to hear.
    void effectPreviewed();
    /// previewRig() held a rig's knob or let it go: rigPreview() says which.
    void rigPreviewed();
    /// soloEffect() chose a part to hear alone, or none: effectSolo().
    void effectSoloed();
    void practiceChanged();
    void recoveryFolderChanged();
    void viewCentreChanged();
    /// The recovery copy of the song is on the disk.
    void recoveryWritten();
    void recoveryFinished(const QString& file, bool recovered);
    void savingChanged();
    /// A save() is done: `saved` tells whether `file` holds the song now.
    void saveFinished(const QUrl& file, bool saved);
    /// An export on a worker is done: `written` tells whether `file` was.
    void exportFinished(const QUrl& file, bool written);
    /// An audio export started or finished, or got further.
    void audioExportChanged();
    /// The song's attached recording or its sync anchors changed (edit, undo,
    /// redo, or song open/replace).
    void recordingAttachmentChanged();

private:
    /// Opens `file`, recovered from `recovered` when it is a recovery copy.
    void load(const QUrl& file, std::optional<RecoveryStore::Copy> recovered);
    /// Edits `song` as a new one, without a file.
    void startSong(core::Song song);
    [[nodiscard]] static QString nativeSavePath(const QUrl& file);
    /// Reports work on `file` that could not start: editFailed() with
    /// `problem`, then `finished` saying it failed, once the caller returns.
    void failLater(void (ScoreDocument::*finished)(const QUrl&, bool), const QString& file,
                   const QString& problem);
    /// Keeps the recovery copy in step with the history: written a while
    /// after an unsaved change, removed once there are none.
    void keepRecovery();
    bool execute(std::unique_ptr<core::Command> command, EditRun* run = nullptr);
    void syncRecordingState();
    /// The measures a lock, an unlock or a count of layout adjustments acts
    /// on, [first, last): the selected ones (the caret's when none is
    /// selected) when `selected`, every measure otherwise.
    [[nodiscard]] std::pair<std::size_t, std::size_t> adjustedMeasures(bool selected) const;
    /// Gives track `track` the mix changes `changes` as one undo step, unless
    /// it has them already.
    void changeMix(std::size_t track, std::vector<core::MixChange> changes);
    /// Writes the song to `local` with `write` (an io export to a file, which
    /// returns what `format` left out) on the export queue, then reports.
    void exportSong(
        const QString& local, const QString& format,
        std::function<std::vector<core::Loss>(const core::Song&, const std::filesystem::path&)>
            write);
    /// Tells that `local` was exported, and what its format left out.
    void exportFailed(const QString& local, const std::exception_ptr& failure);
    void reportExport(const QString& local, const std::vector<core::Loss>& warnings,
                      const QString& format);
    /// Tells what the audio export into `name` wrote.
    void reportAudio(const QString& name, const audio::ExportResult& written);
    void setImportWarnings(const QStringList& warnings);
    /// A song just opened: read from `text` when it is text tablature.
    void startReading(std::shared_ptr<const std::string> text);
    /// Puts the song read again in place, as one undo step.
    void readAgainDone(const TextReading& reading);
    void stepHistory(void (core::EditSession::*step)(core::Document&));
    /// After an undo or redo: the reading options and warnings of the state
    /// returned to, when a reading starts there.
    void restoreReading();
    /// Another song: the session starts on its track `track`.
    void startSession(std::size_t track);
    /// Tells inputChanged() when the input duration is no longer `before`.
    /// takeNotes() of what `build(song, notes)` answers for notesEditedWith(note).
    template <typename Build>
    bool editNotesWith(const core::RollNoteRef& note, Build&& build);
    void resizeRollNoteLength(const core::RollNoteRef& anchor, const core::Fraction& targetLen);
    // The next note put on the roll is as long as the focused one is now, when
    // one written value is.
    void keepRollLength();
    void resetRollNoteVelocities(std::span<const core::RollNoteRef> refs);
    void resetRollNoteTimings(std::span<const core::RollNoteRef> refs);
    [[nodiscard]] std::vector<core::RollNoteRef>
    resolveRollTargets(bool* fromCaret = nullptr) const;
    /// change() of `build(song, notes)` for resolveRollTargets().
    template <typename Build>
    void applyToRollTargets(Build&& build);
    template <typename Transform>
    void transformSelectedVelocities(const std::string& commandName, Transform&& transform);
    void setRollVelocities(std::span<const std::pair<core::RollNoteRef, int>> updates,
                           std::string_view name, bool sayRefusal);
    /// Whether `use(staff, measure's index, measure)` answers true for a
    /// measure selected of the caret's track; it is asked until it does.
    template <typename Use>
    bool inSelectedMeasures(Use&& use) const;
    /// An edit named `name`: `clear(effects)` for every note of the measures
    /// selected with one whose effects `is(effects)` holds for.
    template <typename Is, typename Clear>
    void resetSelectedMeasures(const std::string& name, const Is& is, const Clear& clear);
    void inputMaybeChanged(core::Duration before);
    /// Shows what an edit of the session did, the edited song or only the
    /// caret, and returns `changed`.
    bool showEdit(bool changed);
    /// The duration typing uses from now on, which the caret's beat takes too;
    /// reports through editFailed() a beat that cannot take it.
    void giveInput(core::Duration duration);
    /// The beats of notesGiven(), each once, when a duration goes to them: none
    /// without such notes, or with only the caret's beat among them.
    [[nodiscard]] std::vector<core::Caret> beatsGiven() const;
    /// Gives each of `beats` the duration `change` makes of its own, as one undo
    /// step; the notes stay chosen, with the caret on the first, or the measures.
    void giveEach(std::span<const core::Caret> beats,
                  const std::function<core::Duration(const core::Duration&)>& change);
    /// The note value `steps` further on in kInputValues (shorter), given as
    /// setInputValue(); nothing past the ends.
    void stepInputValue(int steps);
    /// Makes each of notesGiven() `steps` written values longer, or the caret's
    /// beat when they are not several.
    void stepLengths(int steps);
    /// The notes of `tracks` in the measures selected, in the order of the song.
    [[nodiscard]] std::vector<core::RollNoteRef>
    notesInSelectedMeasures(std::span<const std::size_t> tracks) const;
    /// Puts the caret on `caret`, or the nearest place the song has.
    void placeCaretAt(const core::Caret& caret);
    /// The caret back on the track shown and inside the song being edited.
    void clampCaret();
    /// Finds the caret on the pages shown; `trying`, on those of a step of a
    /// drag, which only caretPlaced() tells.
    void placeCaretBox(bool trying = false);
    void edited();
    /// After an edit, an undo or a redo: the tracks' numbers, the track shown
    /// and the one shown alone last follow the tracks `changes` moved, what
    /// each track shows goes with it, and the tracks shown stay inside the song
    /// (ADR-0400). Returns whether the tracks shown changed.
    bool followMoves(const core::Changes& changes);
    /// After a move of tracks: the lists the layout takes, made again from
    /// what is kept of each track.
    void showMovedTracks(const core::IndexMove& tracks);
    /// What the tracks of a song just put in show: as in a song just opened.
    void openShown();
    /// Keeps with each track whether the list of hidden tracks has it.
    void keepHidden();
    /// Shows `shown`, one track at least, side by side.
    void showTracks(const std::vector<std::size_t>& shown);
    void keepShown(const std::vector<std::size_t>& shown);
    /// Those keepShown() kept that the song still has; it keeps none then.
    [[nodiscard]] std::vector<std::size_t> takeShownBefore();
    /// Lays out the score again; `edit` when an edit, an undo or a redo asks.
    void requestLayout(bool edit);
    /// Takes in a layout; `preview` when it is the layout of a preview's song,
    /// which leaves the song being edited, its sequence and its view alone.
    void apply(const ScoreLayout& layout, bool edit, bool preview = false);
    /// Lets the cuts no band shown holds go once the events turn, when every
    /// band shown has taken the cut of its page: so the pages a layout changed
    /// are cut once, though each is cut before any of its bands holds it.
    void letBandsGo() const;
    /// Lays out `song`, a preview of the song being edited, as an edit's
    /// layout is laid out; what `over`, the pages of the song as it is, does not
    /// have in the measures `first` to `last`, and one each side, is marked as
    /// tried when they are given.
    void requestPreview(std::shared_ptr<const core::Song> song,
                        std::shared_ptr<const notation::SharedPages> over = nullptr,
                        std::size_t first = 0, std::size_t last = 0);
    /// The breaks that keep the line measure `measure` is on, and where the next
    /// begins, as the pages show them; none in the continuous view.
    [[nodiscard]] std::vector<std::pair<std::size_t, core::Break>>
    breaksOfLine(std::size_t measure) const;
    /// Lays out the song as `command` would leave it, without executing it.
    void preview(std::unique_ptr<core::Command> command);
    /// Where column `column` of the caret's measure starts, from the pages
    /// shown; none without it.
    [[nodiscard]] std::optional<core::Fraction> gripStart(int column) const;
    /// What `preview_` shows, made from the song being edited: null when it
    /// changes nothing.
    [[nodiscard]] std::unique_ptr<core::Command> previewCommand() const;
    void fail(const QString& message);
    void updateBusy();
    void resequence();
    /// The song the pages show: the song now while no edit since their layout
    /// changed the notation, a preview's while one is shown (ADR-0284).
    [[nodiscard]] const std::shared_ptr<const core::Song>& pagesSong() const noexcept {
        return states_.followed(SongStates::Follower::Pages);
    }
    /// The caret changed, or the song under it, and the selection did not.
    void caretMoved();
    /// The selection changed, or its place on the pages; the caret may have
    /// changed too, which caretChanged() has told by then.
    void selectionMoved();
    /// Tells editPlaceChanged(), or keeps it for the end of a hold.
    void editPlaceMoved();

    QUrl source_;
    QStringList importWarnings_;
    Status status_ = Status::Empty;
    QString errorMessage_;
    /// The song being edited, and which of its states the pages, the sequence
    /// and the recovery copy hold (ADR-0284).
    SongStates states_;
    std::shared_ptr<const audio::Sequence> sequence_; ///< sequenceSong() as playback plays it
    PlayedMeasures playedMeasures_;                   ///< the measures of sequence_
    QVariantList playedSectionMarks_;                 ///< sectionsAsPlayed() of them
    audio::SequenceOptions practice_;                 ///< speed() and metronome()
    std::vector<core::TrackMix> previewMixes_;        // previewTrackMixes()
    EffectPreview effectPreview_;                     // previewEffect()
    RigPreview rigPreview_;                           // previewRig()
    EffectSolo effectSolo_;                           // soloEffect()
    TrackList trackList_{this};                       ///< tracks(), kept up to date
    mutable QVariantList tracks_;                     ///< tracks() of tracksOf_
    /// The song tracks_ was built for.
    mutable std::weak_ptr<const core::Song> tracksOf_;
    mutable int tracksOfTrack_ = 0;
    mutable std::vector<std::size_t> tracksOfHidden_;
    mutable int trackListBuilds_ = 0;        ///< trackListBuilds()
    mutable int effectListBuilds_ = 0;       ///< effectListBuilds()
    std::optional<core::Document> document_; ///< the song being edited
    std::shared_ptr<const notation::SharedPages> pages_;
    /// The bands of each of pages_ cut so far (bands()).
    mutable std::vector<std::shared_ptr<const PageBands>> bands_;
    mutable bool bandsLetGo_ = false; ///< letBandsGo() is waiting for the events
    /// What the last layouts of each view shown laid out and found, so that an
    /// edit lays out and checks only what it changed (ADR-0052, ADR-0150) and
    /// a view shown before comes back as it was (ADR-0175); shared with the
    /// layouts running on workers.
    std::shared_ptr<LayoutMemories> layoutMemories_;
    std::vector<PageIssues> pageIssues_; ///< of each of pages_
    int layoutIssueCount_ = 0;
    /// The voices of the tracks shown that do not fill their measure, in
    /// pagesSong(); the same list while a layout finds nothing new.
    std::shared_ptr<const std::vector<core::Issue>> measureIssues_;
    /// The caret, the input duration, the digit waiting for a second one, the
    /// selection and the measures copied (ADR-0127).
    core::EditSession session_;
    int caretPage_ = -1;
    QRectF caretRect_;
    QRectF caretColumn_;
    core::Caret caretBoxCaret_;      ///< the caret when caretRect_ was found
    std::size_t caretBoxTracks_ = 0; ///< how many tracks the song had then
    /// The page that showed the caret before a layout an edit caused, where it
    /// started in staff spaces from the top of the first page, which one it
    /// was, the caret on it and how many tracks the song had.
    struct CaretAnchor {
        std::shared_ptr<const notation::DisplayList> shown;
        double top = 0.0;
        int page = 0;
        core::Caret caret{};
        std::size_t tracks = 0;
    };
    std::optional<CaretAnchor> anchor_;
    /// What a drag of a grip shows without editing the song: room before the
    /// column starting `start` into `measure`, the caret's, or the measure's
    /// spacing; `value` in quarter staff spaces or percent.
    struct LayoutPreview {
        bool spacing = false;
        std::size_t measure = 0;
        core::Fraction start{};
        int value = 0;
    };
    std::optional<LayoutPreview> preview_;
    /// The breaks that keep the lines round the measure previewed as they were
    /// when its drag began: only its own is laid out again (ADR-0504).
    std::vector<std::pair<std::size_t, core::Break>> previewBreaks_;
    int previewShown_ = 100;
    /// The pages of the song as it is while tryOut() shows it otherwise.
    std::shared_ptr<const notation::SharedPages> triedOver_;
    core::Caret triedAt_; ///< the caret when tryOut() was last called
    /// A layout asked for since the last one shown was not an edit's (a track,
    /// view or page change): the next layout holds nothing still.
    bool reshaped_ = false;
    bool editPlaceHeld_ = false;
    bool editPlaceStale_ = false; ///< it changed while held
    int selectionRevision_ = 0;
    std::shared_ptr<const Highlights> highlights_;
    core::Duration rollLastDuration_{};
    /// Where the notes copied here go next, while the caret stays at `caret`
    /// and nothing else is copied.
    struct NotesNext {
        std::uint64_t copy = 0; ///< the clipboard's revision
        core::RollPlace place{};
        core::Caret caret{};
        int pastes = 0; ///< of them, that an undo would take back
    };
    std::optional<NotesNext> notesNext_;
    std::uint64_t humanizeSeed_ = 1;
    int track_ = 0;
    int lastSingleTrack_ = 0;
    /// Whether a removal took the track shown, or the one shown alone last,
    /// so that undoing it shows that track again (followMoves()).
    bool trackLanded_ = false;
    bool lastSingleLanded_ = false;
    /// What the window shows of a track: how it is drawn (ADR-0418), whether
    /// rhythm goes under its tablature (SE-21) and whether it is hidden.
    struct TrackShown {
        notation::TrackView view = notation::TrackView::Standard;
        notation::TabRhythm rhythm = notation::TabRhythm::Auto;
        bool hidden = false;
    };
    [[nodiscard]] TrackShown& shownOf(std::size_t track) { return shown_[numbers_.of(track)]; }
    TrackNumbers numbers_;
    /// By the track's number, so that it stays the track's through edits, undo
    /// and redo, and comes back with a track that does.
    std::unordered_map<std::uint64_t, TrackShown> shown_;
    /// The numbers of the tracks shown before showOnlyTrack() or
    /// toggleAllTracks(), which go back to them.
    std::vector<std::uint64_t> shownBefore_;
    /// The view chosen for the track being added.
    std::optional<notation::TrackView> pendingAddedView_;
    // The same by index, as the layout takes it: the tracks hidden, none when
    // that would be all of them, and each track's view and rhythm.
    std::vector<std::size_t> hiddenTracks_;
    std::vector<notation::TrackView> trackViews_;
    std::vector<notation::TabRhythm> trackTabRhythms_;
    bool continuous_ = false;
    notation::SymbolDrawings drawings_;
    int measureWidth_ = core::LayoutSettings::kDefaultDensity;
    struct MadeRetune {
        std::unique_ptr<core::Command> command; ///< none when nothing changes
        int moved = 0;                          ///< notes given another place or pitch
    };
    /// What retunes `track` of `song`, or nullopt once editFailed() says why not.
    [[nodiscard]] std::optional<MadeRetune> makeTrackRetune(const core::Song& song, int track,
                                                            const QString& tuning, int capo,
                                                            bool keepFrets);
    /// The song before and after the last retune(), and what it moved.
    struct Retuned {
        std::shared_ptr<const core::Song> before;
        std::shared_ptr<const core::Song> after;
        int track = 0;
        int moved = 0;
    };
    std::optional<Retuned> retuned_;
    bool retuning_ = false; ///< its own edits do not end it
    bool showsStrips_ = false;
    QList<qreal> pageTops_;
    QList<int> pageRevisions_;
    bool hasTablature_ = false;
    double staffSpace_ = 1.75; ///< of the pages shown
    int layoutsKept_ = 0;
    bool busy_ = false;
    /// Opening and laying out: only the newest is shown (ADR-0110).
    std::unique_ptr<JobLane<ScoreLayout>> layouts_;
    /// Sequencing: only the newest is played.
    std::unique_ptr<JobLane<std::shared_ptr<const audio::Sequence>>> sequences_;
    /// Reading text tablature again (ADR-0256): only the newest is put in place.
    std::unique_ptr<JobLane<TextReading>> rereads_;
    /// The text the song was read from, when text tablature, with the
    /// options asked and read with, and those each state undo and redo
    /// return to (restoreReading()).
    TextReadings readings_;
    friend class DocumentSet;
    static QVariantList listRecovery(RecoveryStore* store);

    std::shared_ptr<RecoveryStore> recovery_; ///< shared with the write running
    QUrl recoverySource_;                     ///< the source recorded with the copy
    QTimer recoveryTimer_;                    ///< writes the copy when it fires
    bool recoveryWriting_ = false;            ///< a write is running on a worker
    QString recoveredFrom_;            ///< a recovered copy, to discard once this run's is written
    std::function<void(bool)> follow_; ///< followNextEdit()
    std::uint64_t documentsMade_ = 0;  ///< documents opened or made so far: a save knows its own
    /// notesGiven() of the measures selected, and what they were read for.
    mutable std::vector<core::RollNoteRef> given_;
    mutable std::tuple<std::uint64_t, std::uint64_t, std::size_t, std::size_t, std::size_t>
        givenOf_{};
    int saving_ = 0; ///< saves being written
    /// The audio export rendered or waiting, shared with its worker; null
    /// when there is none.
    std::shared_ptr<audio::ExportProgress> audioExport_;
    std::shared_ptr<std::atomic<bool>> audioExportStop_; ///< raised for its OpenSounds
    QString audioExportName_;                            ///< audioExportName()
    double audioExportShown_ = 0.0;
    bool audioExportStopShown_ = false; ///< the progress last told
    QTimer audioExportTimer_;           ///< reads its progress while it renders
    /// The song of the window that exported as audio last, shared by them all;
    /// null for a song of its own.
    std::shared_ptr<QPointer<ScoreDocument>> audioExporter_;
    double viewCentre_ = -1.0; ///< viewCentre()
    /// Saves run here, one at a time and in order; exports (PDF, MusicXML,
    /// MIDI, audio), one at a time, in the other. Destroyed with the document
    /// after the jobs left in them, an audio export stopped first.
    QThreadPool saveQueue_;
    QThreadPool exportQueue_;
    struct RecordingLocation {
        std::string storedPath;
        std::array<std::uint8_t, 32> storedHash;
        std::string resolvedPath;
        std::array<std::uint8_t, 32> contentHash;
    };
    [[nodiscard]] const RecordingLocation*
    recordingLocation(const std::optional<core::RecordingAttachment>& recording) const noexcept;
    std::optional<RecordingLocation> recordingLocation_;
    std::optional<core::RecordingAttachment> lastRecording_;
};

} // namespace ghostnote::app
