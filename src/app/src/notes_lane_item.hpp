// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's piano roll notes lane and left keyboard/drum header:
// NotesLaneView computes rows, initial scroll, and visible note bars once,
// while PitchHeaderView reads the exact same rows, rowHeight, and scrollY for
// pixel-for-pixel vertical alignment.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tuning.hpp>

#include "lane_item.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "painted_item.hpp"
#include <QColor>
#include <QFont>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QSize>
#include <QTransform>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

class QFocusEvent;
class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

class RollGuideView;
class ScoreDocument;

/// How far a bend of `cents` goes, in the words of the tablature: "full", "\u00BD".
[[nodiscard]] QString bendText(int cents);

/// A sign drawn beside the notes that takes the pointer (ADR-0487): what it is
/// and the bars it is about, as NotesLaneGeometry counts them.
struct NotesSign {
    enum class Kind : std::uint8_t { HammerOn, PullOff, Slide, Bend, BendPoint };
    QRectF box{};
    Kind kind = Kind::Bend;
    std::size_t bar = 0;
    std::size_t other = 0; ///< the note it joins, or which point of the bend
};

/// The note a click would write, as it is drawn under the pointer.
struct GhostNote {
    NotesLanePlace place{};
    double x = 0.0;
    double width = 0.0;
    int row = 0;
    int key = 60;
    int string = 0; ///< 0 on a staff without strings
    int fret = 0;
    friend bool operator==(const GhostNote&, const GhostNote&) = default;
};

/// Painted interactive piano roll notes lane in the lower panel.
/// Repaints only on view, song, track, caret, selection, fold, scroll, hover,
/// size, or colour changes — never on playback cursor ticks: LitNotesView draws
/// the notes that sound over it, when they change.
class NotesLaneView : public LaneItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(NotesLaneView)
    Q_MOC_INCLUDE("roll_guide_item.hpp")
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(bool folded READ folded WRITE setFolded NOTIFY foldedChanged)
    Q_PROPERTY(bool playedMode READ playedMode WRITE setPlayedMode NOTIFY playedModeChanged)
    Q_PROPERTY(int gridDenominator READ gridDenominator WRITE setGridDenominator NOTIFY gridChanged)
    Q_PROPERTY(double rowHeight READ rowHeight WRITE setRowHeight NOTIFY rowHeightChanged)
    Q_PROPERTY(double scrollY READ scrollY WRITE setScrollY NOTIFY scrollYChanged)
    Q_PROPERTY(double maxScrollY READ maxScrollY NOTIFY scrollRangeChanged)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY scrollRangeChanged)
    Q_PROPERTY(bool percussion READ percussion NOTIFY rowsChanged)
    Q_PROPERTY(QVariantList trackHues READ trackHues WRITE setTrackHues NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QColor keyShade READ keyShade WRITE setKeyShade NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(bool dimInactiveVoices READ dimInactiveVoices WRITE setDimInactiveVoices NOTIFY
                   dimInactiveVoicesChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)
    Q_PROPERTY(QVariantList drumKeys READ drumKeys WRITE setDrumKeys NOTIFY drumKeysChanged)
    // The aids for a fretted instrument (ADR-0487), and what of them is shown.
    Q_PROPERTY(bool guitar MEMBER guitar_ NOTIFY aidsChanged)
    Q_PROPERTY(bool byStrings MEMBER byStrings_ NOTIFY aidsChanged)
    /// Whether a click on a gap writes a note, shown before it is; off, only the
    /// menu writes one there.
    Q_PROPERTY(bool clickWrites MEMBER clickWrites_ NOTIFY looksChanged)
    /// By strings and drawn as a tablature: the score folded to a line over
    /// the piano roll, note over note.
    Q_PROPERTY(bool tablature MEMBER tablature_ NOTIFY aidsChanged)
    /// The other lane over the same time, the score's line of tablature or the
    /// piano roll: the note to come under the pointer in it shows here too.
    Q_PROPERTY(ghostnote::app::NotesLaneView* twin READ twin WRITE setTwin NOTIFY twinChanged)
    Q_PROPERTY(bool showLines MEMBER showLines_ NOTIFY looksChanged)
    Q_PROPERTY(bool showNames MEMBER showNames_ NOTIFY looksChanged)
    Q_PROPERTY(bool showOthers MEMBER showOthers_ NOTIFY looksChanged)
    Q_PROPERTY(bool colourByString MEMBER colourByString_ NOTIFY looksChanged)
    Q_PROPERTY(int soloString MEMBER soloString_ NOTIFY stringsLooked)
    Q_PROPERTY(int pointedString MEMBER pointedString_ NOTIFY stringsLooked)
    Q_PROPERTY(QVariantList stringHues MEMBER stringHues_ NOTIFY looksChanged)
    Q_PROPERTY(QColor beat MEMBER beat_ NOTIFY looksChanged)
    Q_PROPERTY(QColor warning MEMBER warning_ NOTIFY looksChanged)
    Q_PROPERTY(ghostnote::app::RollGuideView* guide READ guide WRITE setGuide NOTIFY guideChanged)
    /// Playback runs, so that the notes under the cursor are lit.
    Q_PROPERTY(bool running MEMBER running_ NOTIFY runningChanged)
    /// How much of its width shows, while it is drawn wider than its room; 0 for
    /// all of it.
    Q_PROPERTY(double room MEMBER room_ NOTIFY roomChanged)
    /// The caret's staff has strings, and so the aids can be shown.
    Q_PROPERTY(bool fretted READ fretted NOTIFY rowsChanged)
    /// How many strings it has; 0 for none.
    Q_PROPERTY(int stringCount READ stringCount NOTIFY rowsChanged)
    /// The rows are strings, not keys.
    Q_PROPERTY(bool stringRows READ showsStrings NOTIFY rowsChanged)
    /// The rows keep the height that suits the notes and the panel.
    Q_PROPERTY(bool fitted READ fitted NOTIFY rowHeightChanged)
    /// The notes in view that lie above and below the rows shown.
    Q_PROPERTY(int hiddenAbove READ hiddenAbove NOTIFY hiddenChanged)
    Q_PROPERTY(int hiddenBelow READ hiddenBelow NOTIFY hiddenChanged)
    /// What is under the pointer, for the line of help: "note", "edge",
    /// "free" (a click writes a note), "gap" (it does not), "taken", "clear" (a
    /// click lets the selection go), "bend", "join" or nothing; and its name.
    Q_PROPERTY(QString pointing READ pointing NOTIFY pointingChanged)
    Q_PROPERTY(QString pointedName READ pointedName NOTIFY pointingChanged)
    /// The notes selected, for the strip over the lane: "name" and "string",
    /// "fret" and "dead" of the first; with one of them, "places", where else
    /// it can be played ({string, fret, near}, near the closest to the hand);
    /// "chord", whether their beat has several notes, and its "strum" ("down",
    /// "up" or none).
    Q_PROPERTY(QVariantMap chosenNotes READ chosenNotes NOTIFY chosenNotesChanged)

public:
    explicit NotesLaneView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool folded() const noexcept { return folded_; }
    void setFolded(bool folded);
    [[nodiscard]] bool playedMode() const noexcept { return playedMode_; }
    void setPlayedMode(bool played);
    [[nodiscard]] int gridDenominator() const noexcept { return gridDenominator_; }
    void setGridDenominator(int denominator);
    [[nodiscard]] double rowHeight() const noexcept { return rowHeight_; }
    void setRowHeight(double rowHeight);
    [[nodiscard]] double scrollY() const noexcept { return scrollY_; }
    void setScrollY(double scrollY);
    [[nodiscard]] double maxScrollY() const noexcept;
    [[nodiscard]] double contentHeight() const noexcept;
    [[nodiscard]] bool percussion() const noexcept;
    /// The keys of the kit the drums play, as AudioController::drumKeys() tells
    /// them: a drum track has a row for each, and not for the pieces every kit has.
    [[nodiscard]] QVariantList drumKeys() const { return drumKeys_; }
    /// The rows of the kit where the track shown plays it, all of them.
    [[nodiscard]] std::span<const PitchRow> kitShown() const noexcept {
        return percussion() ? std::span<const PitchRow>(kit_) : std::span<const PitchRow>();
    }
    void setDrumKeys(const QVariantList& keys);

    [[nodiscard]] QVariantList trackHues() const { return trackHues_; }
    void setTrackHues(const QVariantList& trackHues);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);
    [[nodiscard]] QColor keyShade() const { return keyShade_; }
    void setKeyShade(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] bool dimInactiveVoices() const noexcept { return dimInactiveVoices_; }
    void setDimInactiveVoices(bool dim);
    [[nodiscard]] static int paints();
    /// Tells one drawing of the other tracks' notes from the next; 0 without any.
    [[nodiscard]] qint64 othersDrawn() const noexcept { return othersImage_.cacheKey(); }

    [[nodiscard]] const std::vector<PitchRow>& rows() const noexcept { return rows_; }
    [[nodiscard]] const std::vector<NoteBar>& bars() const noexcept { return geometry_.bars; }
    [[nodiscard]] const NotesLaneGeometry& geometry() const noexcept { return geometry_; }

    [[nodiscard]] bool fretted() const noexcept { return stringCount_ > 0; }
    [[nodiscard]] int stringCount() const noexcept { return stringCount_; }
    [[nodiscard]] bool aids() const noexcept { return guitar_ && fretted(); }
    /// The notes selected are marked; with none, the caret's beat, as the score does.
    [[nodiscard]] bool isMarked(bool selected, bool atCaret) const noexcept {
        return selected || (atCaret && selectedBars_ == 0);
    }
    [[nodiscard]] bool showsStrings() const noexcept {
        return !rows_.empty() && rows_.front().string > 0;
    }
    /// The keys of the open strings, from the first, with the aids on.
    [[nodiscard]] const std::vector<int>& openKeys() const noexcept { return openKeys_; }
    [[nodiscard]] bool fitted() const noexcept { return fitted_; }
    [[nodiscard]] int hiddenAbove() const noexcept { return hiddenAbove_; }
    [[nodiscard]] int hiddenBelow() const noexcept { return hiddenBelow_; }
    [[nodiscard]] const QString& pointing() const noexcept { return pointing_; }
    [[nodiscard]] const QString& pointedName() const noexcept { return pointedName_; }
    [[nodiscard]] QVariantMap chosenNotes() const;
    /// Plays the note selected on `string`, at the same pitch.
    Q_INVOKABLE void playOnString(int string);
    /// Strums the beat of the notes selected: down, then up, then neither.
    Q_INVOKABLE void turnStrum();
    [[nodiscard]] RollGuideView* guide() const;
    void setGuide(RollGuideView* guide);
    [[nodiscard]] const std::optional<GhostNote>& ghost() const noexcept { return ghost_; }
    [[nodiscard]] NotesLaneView* twin() const { return twin_; }
    void setTwin(NotesLaneView* twin);
    [[nodiscard]] const std::vector<NotesSign>& signs() const noexcept { return signs_; }
    /// The bars that sound, as geometry() counts them.
    [[nodiscard]] const std::vector<std::size_t>& lit() const noexcept { return lit_; }
    /// The key under the pointer, its note's or its row's; -1 for none.
    [[nodiscard]] int pointedKey() const noexcept;
    /// The string whose notes stand out; 0 for all of them.
    [[nodiscard]] int litString() const noexcept;
    [[nodiscard]] QColor stringHue(int string) const;
    /// How much lower a bar lies in its row, to leave room for the signs.
    [[nodiscard]] double drop() const noexcept;
    [[nodiscard]] double barHeight() const noexcept;

    void paint(QPainter* painter) override;
    /// Draws the notes that sound, over the others.
    void paintLit(QPainter* painter);

    /// Makes the rows `factor` times as tall, keeping what is at `y` where it is.
    Q_INVOKABLE void zoomRows(double factor, double y);
    /// Rows as tall as suits the panel, over the notes in view.
    Q_INVOKABLE void fitRows();
    /// Scrolls to the notes counted by hiddenAbove, or hiddenBelow.
    Q_INVOKABLE void showHidden(bool above);
    /// Scrolls by hand, to a share of the way.
    Q_INVOKABLE void scrollRowsTo(double share);
    Q_INVOKABLE void centreOnCaret();
    Q_INVOKABLE void scrollVerticalBy(double deltaY);
    Q_INVOKABLE void addContextNote();
    /// Pastes there, the notes copied or else the measures.
    Q_INVOKABLE void pasteAtContext();
    /// Copies the notes selected.
    Q_INVOKABLE void copyNotes();
    Q_INVOKABLE void moveSelectionByGrid(int steps);
    Q_INVOKABLE void resizeSelectionByGrid(int steps);

signals:
    void axisChanged();
    void documentChanged();
    void foldedChanged();
    void drumKeysChanged();
    void playedModeChanged();
    void gridChanged();
    void rowHeightChanged();
    void scrollYChanged();
    void scrollRangeChanged();
    void rowsChanged();
    void coloursChanged();
    void dimInactiveVoicesChanged();
    void aidsChanged();
    void looksChanged();
    void stringsLooked();
    void guideChanged();
    void runningChanged();
    void roomChanged();
    void litChanged();
    void hiddenChanged();
    void pointingChanged();
    void ghostChanged();
    void twinChanged();
    void chosenNotesChanged();
    void painted();
    void contextMenuRequested(qreal x, qreal y, bool onNote, bool fretted, bool canAddHere);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void updatePolish() override;
    void focusOutEvent(QFocusEvent* event) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    /// The notes the keys act on: those selected, else the one in focus.
    [[nodiscard]] std::vector<core::RollNoteRef> notesForKeys() const;
    /// Plays `notes` that many ticks later, and that many longer than they sound.
    void shiftPlayed(std::span<const core::RollNoteRef> notes, int startTicks, int lengthTicks);

    struct DragState {
        bool pressed = false;
        bool moved = false;
        bool selectionUpdatedOnPress = false;
        bool playedMode = false;
        NoteBarHitZone zone = NoteBarHitZone::Body;
        core::RollNoteRef anchorRef{};
        double anchorOrigX = 0.0;
        double anchorOrigWidth = 0.0;
        int anchorOrigRow = 0;
        double grabOffsetX = 0.0;
        QPointF pressPos{};
        NoteBar anchorBar{};
        std::optional<NotesLanePlace> targetPlace{};
        core::Fraction targetLength{};
        int targetStartDeltaTicks = 0;
        int targetLengthDeltaTicks = 0;
        int anchorOrigLengthTicks = 0;
        NotesLaneDrag preview{};
        bool empty = false; ///< it started on no note: it selects those it goes round
        std::vector<core::RollNoteRef> before{}; ///< selected already, and kept
        /// Where the notes would be: their strings and frets, as the edit that
        /// ends the drag puts them.
        std::vector<std::pair<core::RollNoteRef, core::FretPosition>> placed{};
        std::optional<std::pair<NotesLanePlace, int>> asked{}; ///< what `placed` answers
        int strings = 0; ///< how many strings down it goes, in the view by strings
        bool refused = false;
        std::size_t bendPoint = 0; ///< the point of a bend being moved; 0 for none
        std::vector<core::BendPoint> bend{};
    };
    [[nodiscard]] bool hasSongAndSequence() const noexcept;
    // The song as the axis's sequence plays it across this lane, with the song
    // it was built from: what the lane draws and places gestures by.
    [[nodiscard]] std::optional<PlayedTime> played() const;
    [[nodiscard]] int currentTrack() const noexcept;
    [[nodiscard]] core::KeySignature currentKey() const;
    /// At the caret; null on a staff without strings.
    [[nodiscard]] const core::Tuning* currentTuning() const;
    [[nodiscard]] QColor hueForTrack(std::uint32_t track) const;
    [[nodiscard]] std::optional<int> caretFocusKey() const;

    /// Whether the caret is on another track than when last asked, by the
    /// tracks' numbers, which no two songs share: then what was looked at on
    /// that one (a string, a time through a repeat, where it was scrolled to) is
    /// forgotten.
    bool followTrack();
    void invalidateRows();
    /// How the keys of the kit's own are written, on a drum track.
    [[nodiscard]] core::DrumKeys drumStrokes() const;
    void invalidateGeometry();
    void ensureRows();
    void ensureGeometry();
    void updateHover();
    void cancelDrag();
    void updateDragPreview(const QPointF& pos);
    void openContextAt(const QPointF& pos);
    void insertNote(const NotesLanePlace& place, int string = 0);
    [[nodiscard]] std::optional<GhostNote> askedAt(const QPointF& pos) const;
    [[nodiscard]] std::optional<GhostNote> ghostAt(const QPointF& pos) const;
    /// Where the hand is around `x`: the middle of the frets stopped near it,
    /// but for the notes selected.
    [[nodiscard]] std::optional<double> handNear(double x) const;
    /// The fret a click on `string` at `x` takes: that of the note before it
    /// there, or where the hand is.
    [[nodiscard]] int fretAt(int string, double x) const;
    [[nodiscard]] std::optional<std::size_t> signAt(const QPointF& pos) const;
    void pressSign(const NotesSign& sign, const QPointF& pos);
    void writeNoteAt(const QPointF& pos);
    void moveBand(const QPointF& pos);
    void moveBend(const QPointF& pos);
    void previewMove(const NotesLanePlace& to, int strings);
    void placeDragged();
    void point(const QString& kind, const QString& name);
    [[nodiscard]] QString noteName(const NoteBar& bar) const;
    [[nodiscard]] std::pair<double, double> rowLimits() const noexcept;
    void scrollRows(double scrollY);
    void followNotes();
    void countHidden();
    void updateLit();
    void countPaint();
    /// Whether some of the bar is in the time shown.
    [[nodiscard]] bool inTime(const NoteBar& bar) const {
        return static_cast<double>(bar.x) < (room_ > 0.0 ? room_ : width()) &&
               bar.x + bar.width > 0.0F;
    }
    [[nodiscard]] double middleOf(const NoteBar& bar) const noexcept;
    [[nodiscard]] double bendRise(double cents) const noexcept;
    [[nodiscard]] QString nameOf(const NoteBar& bar) const;
    [[nodiscard]] const NoteBar* twinOf(std::size_t index) const;
    [[nodiscard]] std::vector<QPointF> bendPoints(std::size_t index) const;
    [[nodiscard]] std::optional<QPointF> freeSpot(double w, double h,
                                                  std::initializer_list<QPointF> tries);
    [[nodiscard]] core::Fraction fixedStep() const noexcept;
    void ensureFocusedRowVisible();
    [[nodiscard]] core::Fraction currentGridStep() const noexcept;
    void clampScrollY();
    void drawRowBackgrounds(QPainter* painter) const;
    void drawSubdivisions(QPainter* painter) const;
    void drawDragLabel(QPainter* painter) const;
    void drawSelectionBand(QPainter* painter) const;
    void drawStringPaths(QPainter* painter) const;
    void drawCuts(QPainter* painter) const;
    void drawOthers(QPainter* painter);
    void dropOthers();
    void drawGhosts(QPainter& painter, const QTransform& toPixels) const;
    void drawPlainGhost(QPainter& painter, const NoteBar& bar, bool hovered) const;
    [[nodiscard]] QRect ghostPlace(const NoteBar& bar, const QTransform& toPixels) const;
    void drawBar(QPainter* painter, std::size_t index, bool lit);
    void drawTwins(QPainter* painter);
    void drawLegatoJoins(QPainter* painter) const;
    void drawPitchLines(QPainter* painter);
    void drawBendPoints(QPainter* painter, std::size_t index);
    void drawJoinSigns(QPainter* painter);
    void drawBendTexts(QPainter* painter);
    void drawPreview(QPainter* painter) const;
    void drawTablature(QPainter* painter) const;

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    bool folded_ = false;
    QVariantList drumKeys_;
    std::vector<PitchRow> kit_; ///< kitRows() of them
    bool playedMode_ = false;
    int gridDenominator_ = 0;
    double rowHeight_ = 14.0;
    double scrollY_ = 0.0;
    bool fitted_ = true;    ///< the rows are as tall as suits them
    bool scrolled_ = false; ///< by hand, so that they stay where they are
    bool followPending_ = true;
    bool pendingCentre_ = true;

    QVariantList trackHues_;
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor accent_{Qt::blue};
    QColor keyShade_{Qt::blue};
    QFont font_;

    std::uint64_t trackNumber_ = 0; ///< the caret's track (ScoreDocument::trackNumbers())
    core::KeySignature lastKey_{};
    std::shared_ptr<const audio::Sequence> cachedSequence_;
    double maxNoteDur_ = 0.0;

    std::vector<PitchRow> rows_;
    NotesLaneGeometry geometry_;
    /// The notes of the other tracks as last painted, and what they were painted
    /// from: most of a paint in a band, and the pointer changes none of them.
    struct Others {
        struct Bar {
            float x = 0.0F;
            float width = 0.0F;
            int row = 0;
            std::uint32_t track = 0;
            friend bool operator==(const Bar&, const Bar&) = default;
        };
        std::vector<Bar> bars{};
        double rowHeight = 0.0;
        double scrollY = 0.0;
        QVariantList hues{};
        QColor accent{};
        QTransform toPixels{};
        QSize size{};
        friend bool operator==(const Others&, const Others&) = default;
    };
    Others others_{};
    QImage othersImage_{};
    bool rowsDirty_ = true;
    bool geometryDirty_ = true;

    bool hovering_ = false;
    bool dimInactiveVoices_ = true;
    QPointF hoverPos_{};
    std::optional<GhostNote> ghost_{};
    std::optional<std::size_t> hoveredIndex_;
    std::optional<GhostNote> contextPlace_{}; ///< the note Add note would write
    DragState drag_{};

    bool guitar_ = false;
    bool byStrings_ = false;
    bool clickWrites_ = false;
    bool showLines_ = true;
    bool showNames_ = true;
    bool showOthers_ = true;
    bool colourByString_ = false;
    bool running_ = false;
    double room_ = 0.0;
    int soloString_ = 0;
    int pointedString_ = 0;
    bool tablature_ = false;
    QPointer<NotesLaneView> twin_;
    std::optional<core::Tuning> tuning_; ///< at the caret, when it has strings
    int stringCount_ = 0;                ///< of the caret's staff
    std::vector<int> openKeys_;
    QVariantList stringHues_;
    QColor beat_{Qt::cyan};
    QColor warning_{Qt::red};
    QPointer<RollGuideView> guide_;

    std::vector<std::size_t> lit_;
    std::vector<QRectF> occupied_; ///< by bars and signs, while painting
    std::vector<NotesSign> signs_;
    std::optional<std::size_t> pointedSign_;
    std::optional<std::uint32_t> selectedPass_; ///< the time through it was clicked
    std::size_t selectedBars_ = 0;              ///< how many written notes are selected
    std::uint32_t refusedStrings_ = 0;          ///< a bit for each string a drag does not reach
    QRectF band_{};
    QString dragText_;
    QString pointing_;
    QString pointedName_;
    int hiddenAbove_ = 0;
    int hiddenBelow_ = 0;
};

/// The notes that sound, lit over the lane: apart from it, so that playback
/// only repaints when they change, and only them.
class LitNotesView : public PaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(LitNotesView)
    Q_PROPERTY(ghostnote::app::NotesLaneView* lane READ lane WRITE setLane NOTIFY laneChanged)

public:
    using PaintedItem::PaintedItem;
    [[nodiscard]] NotesLaneView* lane() const { return lane_; }
    void setLane(NotesLaneView* lane);
    void paint(QPainter* painter) override;

signals:
    void laneChanged();

private:
    QPointer<NotesLaneView> lane_;
};

/// Left keyboard / drum piece header aligned 1:1 with `NotesLaneView`.
class PitchHeaderView : public PaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PitchHeaderView)
    Q_PROPERTY(ghostnote::app::NotesLaneView* notesLane READ notesLane WRITE setNotesLane NOTIFY
                   notesLaneChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft READ inkSoft WRITE setInkSoft NOTIFY coloursChanged)
    Q_PROPERTY(QColor keyShade READ keyShade WRITE setKeyShade NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    /// The keys that sound.
    Q_PROPERTY(QColor beat MEMBER beat_ NOTIFY coloursChanged)
    /// The string under the pointer; 0 for none.
    Q_PROPERTY(int pointedString READ pointedString NOTIFY pointedStringChanged)
    /// How wide the header is with the longest name of a kit whole; 0 with no kit.
    Q_PROPERTY(double namesWidth READ namesWidth NOTIFY namesWidthChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)

public:
    explicit PitchHeaderView(QQuickItem* parent = nullptr);

    [[nodiscard]] NotesLaneView* notesLane() const { return notesLane_; }
    void setNotesLane(NotesLaneView* notesLane);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor inkSoft() const { return inkSoft_; }
    void setInkSoft(const QColor& colour);
    [[nodiscard]] QColor keyShade() const { return keyShade_; }
    void setKeyShade(const QColor& colour);
    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] static int paints();

    [[nodiscard]] int pointedString() const noexcept { return pointed_; }
    [[nodiscard]] double namesWidth() const noexcept { return namesWidth_; }

    void paint(QPainter* painter) override;

signals:
    void pointedStringChanged();
    void namesWidthChanged();
    /// A key, or an open string, was clicked: it is heard.
    /// `drum`: the key is one of the drums' rows.
    void auditionRequested(int midi, bool drum = false);
    void notesLaneChanged();
    void coloursChanged();
    void painted();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;

private:
    /// Narrower than this, the keyboard is folded: short keys and names.
    static constexpr double kThinHeader = 90.0;
    /// Where the name of a drum begins, past its sign.
    static constexpr double kDrumName = 22.0;
    static constexpr int kDrumPixels = 11;

    [[nodiscard]] std::pair<int, int> rowsInView() const;
    [[nodiscard]] QFont sized(int pixels, QFont::Weight weight) const;
    void measureNames();
    [[nodiscard]] int stringAt(const QPointF& pos) const;
    void drawBadge(QPainter& painter, int string, double x, double y, double radius,
                   bool ringed) const;
    void drawStrings(QPainter& painter) const;
    void drawDrums(QPainter& painter, const std::vector<int>& lit) const;
    void drawKeys(QPainter& painter, const std::vector<int>& lit, std::uint32_t litStrings) const;

    int pointed_ = 0;
    double namesWidth_ = 0.0;
    QColor beat_{Qt::cyan};
    QPointer<NotesLaneView> notesLane_;
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor keyShade_{Qt::blue};
    QColor accent_{Qt::blue};
    QFont font_;
};

} // namespace ghostnote::app
