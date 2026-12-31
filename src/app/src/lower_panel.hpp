// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's time axis, the marks of its ruler and grid, and its lanes
// (ADR-0265), apart from QML so that they are tested.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantAnimation>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio {
class Sequence;
struct PlayedMeasure;
} // namespace ghostnote::audio

namespace ghostnote::core {
class Song;
} // namespace ghostnote::core

namespace ghostnote::app {

/// What the lower panel shows of the song as it is played: `width` pixels from
/// `start`, `pixelsPerSecond` a second. Its seconds are at the written tempo:
/// the sequence's own times its speed, so that the practice speed does not
/// stretch the panel.
struct TimeWindow {
    double start = 0.0;
    double pixelsPerSecond = 40.0;
    double width = 0.0;

    [[nodiscard]] double x(double seconds) const noexcept {
        return (seconds - start) * pixelsPerSecond;
    }
    [[nodiscard]] double seconds(double x) const noexcept { return start + x / pixelsPerSecond; }
    [[nodiscard]] double end() const noexcept { return seconds(width); }
};

/// Where a played measure or one of its beats starts in a time window: a line
/// of the grid under the lanes and a tick of the ruler.
struct TimeMark {
    float x = 0.0f;
    std::uint32_t measure = 0; ///< the written measure, from 0
    std::uint16_t beat = 0;    ///< 0 at the measure's start, else its beat from 1
    bool numbered = false;     ///< the ruler writes the measure's number here
    bool section = false;      ///< the measure's section (its header's) starts here
    friend bool operator==(const TimeMark&, const TimeMark&) = default;
};

/// The song as a sequence plays it, seen through a time window: the sequence,
/// the song it was built from (ADR-0284), and every conversion between the
/// window's pixels and the sequence's own seconds (ADR-0405). The lanes draw
/// from it and turn their gestures into places in the music with it, so that a
/// played note's written place is always read in the song that placed it.
/// It refers to the sequence and the song and copies neither: it is made for
/// one paint or one gesture (`TimeAxis::played()`), never kept.
class PlayedTime {
public:
    PlayedTime(const audio::Sequence& sequence, const core::Song& song,
               const TimeWindow& window) noexcept;

    [[nodiscard]] const audio::Sequence& sequence() const noexcept { return *sequence_; }
    /// The song the sequence was built from.
    [[nodiscard]] const core::Song& song() const noexcept { return *song_; }
    /// The window, in seconds at the written tempo.
    [[nodiscard]] const TimeWindow& window() const noexcept { return window_; }
    [[nodiscard]] double width() const noexcept { return window_.width; }
    /// Whether the window shows anything: a width and a scale.
    [[nodiscard]] bool shows() const noexcept {
        return window_.width > 0.0 && window_.pixelsPerSecond > 0.0;
    }
    /// The sequence's speed: seconds at the written tempo a second of it.
    [[nodiscard]] double speed() const noexcept { return speed_; }
    /// The pixels a second of the sequence spans.
    [[nodiscard]] double pixelsPerSecond() const noexcept {
        return window_.pixelsPerSecond * speed_;
    }
    /// Where `seconds` of the sequence stand, in pixels from the left edge.
    [[nodiscard]] double x(double seconds) const noexcept { return window_.x(seconds * speed_); }
    /// The second of the sequence `x` pixels from the left edge.
    [[nodiscard]] double seconds(double x) const noexcept { return window_.seconds(x) / speed_; }
    /// The window's edges, in seconds of the sequence.
    [[nodiscard]] double from() const noexcept { return window_.start / speed_; }
    [[nodiscard]] double to() const noexcept { return window_.end() / speed_; }
    /// The played measures in the window, in play order: those that end after
    /// its left edge and start before its right one.
    [[nodiscard]] std::span<const audio::PlayedMeasure> measuresInView() const noexcept;
    /// The index in `sequence().measures()` of the first of measuresInView().
    [[nodiscard]] std::size_t firstInView() const noexcept;

private:
    const audio::Sequence* sequence_;
    const core::Song* song_;
    TimeWindow window_;
    double speed_;
};

/// The marks in `played`'s window (from its left edge to before its right
/// one) of the measures its sequence plays: each measure's start, then its
/// beats (its time signature's pulse) while they stand at least `beatRoom`
/// pixels apart, in order. A measure is numbered every 1, 2, 4... measures
/// from the first, the fewest that leave its narrowest measure in the window
/// `numberRoom` pixels for a number; a section is marked wherever its measure
/// starts, each time it plays. Only the measures played in the window are
/// visited.
[[nodiscard]] std::vector<TimeMark> timeMarks(const PlayedTime& played, double beatRoom,
                                              double numberRoom);

/// The lower panel's time axis (ADR-0265): the song as a sequence plays it,
/// in seconds at the written tempo, shown `pixelsPerSecond` a second from
/// `start` across `width` pixels. Everything on the panel that stands in time
/// reads it: the ruler and the grid its marks, worked out once for both, the
/// cursor where playback stands, the lanes their x. It makes every move of the
/// view: a zoom about a point, a scroll by hand, a time shown a third of the
/// way in, and following playback, which a scroll by hand holds for a moment.
/// Nothing else moves it: an edit, a new sequence or another speed leave the
/// view where it was.
///
/// Seconds at the written tempo are a sequence's own times its speed, so that
/// the practice speed never stretches the panel. Playback's position counts in
/// the sequence that plays, which is not always the one marked (another speed
/// is played once its sequence is made): it comes with that sequence's speed.
class TimeAxis : public QObject {
    Q_OBJECT
    /// The time at the left edge, in seconds at the written tempo.
    Q_PROPERTY(double start READ start NOTIFY viewChanged)
    Q_PROPERTY(double pixelsPerSecond READ pixelsPerSecond NOTIFY viewChanged)
    /// How wide the time shows, in pixels.
    Q_PROPERTY(double width READ width WRITE setWidth NOTIFY viewChanged)
    /// The seconds that show.
    Q_PROPERTY(double span READ span NOTIFY viewChanged)
    Q_PROPERTY(bool canZoomIn READ canZoomIn NOTIFY viewChanged)
    Q_PROPERTY(bool canZoomOut READ canZoomOut NOTIFY viewChanged)
    /// The song as it is played, in seconds at the written tempo.
    Q_PROPERTY(double duration READ duration NOTIFY timeChanged)
    /// Where playback stands, in seconds of the sequence that plays; negative
    /// for nowhere.
    Q_PROPERTY(double position READ position WRITE setPosition NOTIFY cursorChanged)
    /// The speed of the sequence `position` counts in.
    Q_PROPERTY(double positionSpeed READ positionSpeed WRITE setPositionSpeed NOTIFY cursorChanged)
    /// Whether the view follows playback: while it plays and the panel shows.
    Q_PROPERTY(bool following READ following WRITE setFollowing NOTIFY cursorChanged)
    /// Where playback stands, in pixels from the left edge, and whether that
    /// is in view.
    Q_PROPERTY(double cursorX READ cursorX NOTIFY cursorChanged)
    Q_PROPERTY(bool cursorShown READ cursorShown NOTIFY cursorChanged)

public:
    static constexpr double kMinPixelsPerSecond = 2.0;
    static constexpr double kMaxPixelsPerSecond = 1600.0;
    static constexpr double kFirstPixelsPerSecond = 60.0;
    /// Zoom in and Zoom out, each a step of this.
    static constexpr double kZoomStep = 1.5;
    /// Beats are marked while they stand this many pixels apart.
    static constexpr double kBeatRoom = 6.0;
    /// The cursor is followed once it comes this near the right edge.
    static constexpr double kFollowEdge = 16.0;
    /// A scroll by hand holds the view from following playback this long.
    static constexpr std::int64_t kHandHoldMs = 1500;
    /// The view turns to follow playback in this long.
    static constexpr int kTurnMs = 300;

    explicit TimeAxis(QObject* parent = nullptr);

    /// The sequence the panel marks and `song`, the song it was built from;
    /// the view stays where it is.
    void setSequence(std::shared_ptr<const audio::Sequence> sequence,
                     std::shared_ptr<const core::Song> song);
    [[nodiscard]] const std::shared_ptr<const audio::Sequence>& sequence() const {
        return sequence_;
    }
    [[nodiscard]] const std::shared_ptr<const core::Song>& song() const { return song_; }
    /// The song as the sequence plays it in a window `width` pixels wide (a
    /// lane's), with the song it was built from: what every lane draws.
    /// Nothing before a sequence is given.
    [[nodiscard]] std::optional<PlayedTime> played(double width) const;
    /// The pixels a measure's number needs to be written (the ruler's font).
    [[nodiscard]] double numberRoom() const noexcept { return numberRoom_; }
    void setNumberRoom(double pixels);
    /// The marks in view, worked out when the sequence, the song or the view
    /// changes (marksChanged() when they differ).
    [[nodiscard]] const std::vector<TimeMark>& marks() const { return marks_; }
    /// The clock a scroll by hand is held by, in milliseconds (tests set
    /// theirs).
    void setClock(std::function<std::int64_t()> now);
    /// Where the view is turning to follow playback, while it is.
    [[nodiscard]] std::optional<double> turningTo() const;

    [[nodiscard]] double start() const noexcept { return window_.start; }
    [[nodiscard]] double pixelsPerSecond() const noexcept { return window_.pixelsPerSecond; }
    [[nodiscard]] double width() const noexcept { return window_.width; }
    void setWidth(double width);
    [[nodiscard]] double span() const noexcept;
    [[nodiscard]] bool canZoomIn() const noexcept;
    [[nodiscard]] bool canZoomOut() const noexcept;
    [[nodiscard]] double duration() const noexcept;
    [[nodiscard]] double position() const noexcept { return position_; }
    void setPosition(double seconds);
    [[nodiscard]] double positionSpeed() const noexcept { return positionSpeed_; }
    void setPositionSpeed(double speed);
    [[nodiscard]] bool following() const noexcept { return following_; }
    void setFollowing(bool following);
    [[nodiscard]] double cursorX() const noexcept;
    [[nodiscard]] bool cursorShown() const noexcept;
    /// Where playback stands in seconds of the axis's sequence, whatever speed
    /// the sequence that plays counts its position at; negative for nowhere or
    /// before a sequence is given.
    [[nodiscard]] double cursorSeconds() const noexcept;

    /// Zooms by `factor`, the time `x` pixels in staying there.
    Q_INVOKABLE void zoomAround(double factor, double x);
    /// A step in or out, about the cursor while it shows, else the middle.
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    /// The whole song across the width, from its start.
    Q_INVOKABLE void showWholeSong();
    /// Updates the width and fits the whole song at once, avoiding transient
    /// intermediate spans while resizing.
    Q_INVOKABLE void fitToWidth(double width);
    /// Shows `seconds` (at the written tempo) a third of the way in.
    Q_INVOKABLE void showAt(double seconds);
    /// Shows where written `measure` first plays, a third of the way in.
    Q_INVOKABLE void showMeasure(int measure);
    /// Scrolls by `seconds` (at the written tempo), or to start at `start`,
    /// by hand: following playback waits a moment.
    Q_INVOKABLE void scrollBy(double seconds);
    Q_INVOKABLE void scrollTo(double start);
    /// Where playback goes for a click `x` pixels in: seconds of the sequence
    /// that plays, within the song.
    Q_INVOKABLE [[nodiscard]] double seekAt(double x) const;

signals:
    void viewChanged();
    void timeChanged();
    void cursorChanged();
    void marksChanged();

private:
    // The cursor in seconds at the written tempo; negative for nowhere.
    [[nodiscard]] double cursor() const noexcept;
    // `seconds` as a start that keeps the song in view.
    [[nodiscard]] double startAt(double seconds) const noexcept;
    // Puts the view at `start` and `pixelsPerSecond`, marking it again.
    void place(double start, double pixelsPerSecond);
    // Turns the view so that the cursor stands a third of the way in, when
    // playback runs out of view and no scroll by hand holds it.
    void follow();
    void stopTurning();
    void mark();

    std::shared_ptr<const audio::Sequence> sequence_;
    std::shared_ptr<const core::Song> song_;
    TimeWindow window_{.pixelsPerSecond = kFirstPixelsPerSecond};
    double numberRoom_ = 0.0;
    std::vector<TimeMark> marks_;
    double position_ = -1.0;
    double positionSpeed_ = 1.0;
    bool following_ = false;
    std::function<std::int64_t()> now_;
    std::int64_t scrolledByHandAt_;
    QVariantAnimation turn_;
};

/// The lanes stacked under the lower panel's ruler (ADR-0265), in their order:
/// each named by an id that stays ("notes", "dynamics", "volume", "pan",
/// "recording", "hihat"), shown or hidden, as tall as the player made it. Kept with the
/// window as one text (`state`), read back as far as it can be: a lane it does
/// not mention, or mentions in a way it cannot read, is as it first is.
class LowerLanes : public QAbstractListModel {
    Q_OBJECT
    /// The lanes as one text: "notes 1 200,dynamics 1 64,...", id, shown (1)
    /// or hidden (0) and height in pixels. Empty or unread, the lanes as they
    /// first are.
    Q_PROPERTY(QString state READ state WRITE setState NOTIFY changed)
    /// The heights of the lanes shown, together.
    Q_PROPERTY(int shownHeight READ shownHeight NOTIFY changed)
    /// The ids of the lanes shown, in their order.
    Q_PROPERTY(QStringList shownLanes READ shownLanes NOTIFY changed)
    /// Whether the piano roll notes lane edits played start/length (`true`)
    /// rather than written notation (`false`).
    Q_PROPERTY(bool playedMode READ playedMode WRITE setPlayedMode NOTIFY playedModeChanged)
    /// Quantize blending strength (`0..1`), swing (`0..1`), and grid
    /// denominator (`4`, `8`, `12`, `16`, `24`, `32`), plus humanize amount
    /// (`0..1`), persisted in `state()` when non-default.
    Q_PROPERTY(double quantizeStrength READ quantizeStrength WRITE setQuantizeStrength NOTIFY
                   quantizeStrengthChanged)
    Q_PROPERTY(
        double quantizeSwing READ quantizeSwing WRITE setQuantizeSwing NOTIFY quantizeSwingChanged)
    Q_PROPERTY(int quantizeGridDen READ quantizeGridDen WRITE setQuantizeGridDen NOTIFY
                   quantizeGridDenChanged)
    Q_PROPERTY(double humanizeAmount READ humanizeAmount WRITE setHumanizeAmount NOTIFY
                   humanizeAmountChanged)
    Q_PROPERTY(QString instrumentOptions READ instrumentOptions WRITE setInstrumentOptions NOTIFY
                   instrumentOptionsChanged)
    /// What of the piano roll is shown, and folded (ADR-0487), as words the
    /// panel reads: "view=strings hand=0 slim=map+volume". Kept as it is told,
    /// but for characters that would break `state`.
    Q_PROPERTY(QString rollOptions READ rollOptions WRITE setRollOptions NOTIFY rollOptionsChanged)
    Q_PROPERTY(bool hasHiddenLanes READ hasHiddenLanes NOTIFY changed)
    Q_PROPERTY(bool hasHiddenWithPoints READ hasHiddenWithPoints NOTIFY changed)
    Q_PROPERTY(QVariantList foldedLanesWithPoints READ foldedLanesWithPoints NOTIFY changed)

public:
    enum Role : int {
        LaneRole = Qt::UserRole + 1, ///< the lane's id
        NameRole,                    ///< its name, in the interface's language
        CommandSuffixRole,           ///< command id suffix ("Notes", "Dynamics", ...)
        KindRole, ///< what draws the lane ("notes", "dynamics", "mix", "recording", "effect")
        ShownRole,
        SizeRole, ///< its height in pixels
        SmallestRole,
        HasPointsRole,   ///< whether the lane has automation points on the caret's track
        EffectIndexRole, ///< -1 for built-ins; an effect lane's effect's place now, -1 if none
        EffectParamRole, ///< parameter name for effect lanes, empty for built-ins
        RemovableRole,   ///< true for removable effect lanes
        EffectIdRole,    ///< 0 for built-ins; the effect's identifier (ADR-0415)
    };
    Q_ENUM(Role)

    /// How tall a lane is at first, and at the least and the most.
    static constexpr int kNotesHeight = 200;
    static constexpr int kLaneHeight = 64;
    static constexpr int kSmallestNotes = 64;
    static constexpr int kSmallest = 32;
    static constexpr int kTallest = 1200;
    static constexpr std::size_t kLaneCount = 6;
    static constexpr double kDefaultQuantizeStrength = 1.0;
    static constexpr double kDefaultQuantizeSwing = 0.0;
    static constexpr int kDefaultQuantizeGridDen = 16;
    static constexpr double kDefaultHumanizeAmount = 0.35;

    explicit LowerLanes(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// The lanes' ids, in their order.
    [[nodiscard]] static QStringList lanes();
    [[nodiscard]] QString state() const;
    void setState(const QString& state);
    [[nodiscard]] int shownHeight() const;
    [[nodiscard]] QStringList shownLanes() const;
    [[nodiscard]] bool hasHiddenLanes() const;
    [[nodiscard]] bool hasHiddenWithPoints() const;
    [[nodiscard]] QVariantList foldedLanesWithPoints() const;
    [[nodiscard]] bool playedMode() const noexcept { return playedMode_; }
    void setPlayedMode(bool played);
    [[nodiscard]] double quantizeStrength() const noexcept { return quantizeStrength_; }
    void setQuantizeStrength(double strength);
    [[nodiscard]] double quantizeSwing() const noexcept { return quantizeSwing_; }
    void setQuantizeSwing(double swing);
    [[nodiscard]] int quantizeGridDen() const noexcept { return quantizeGridDen_; }
    void setQuantizeGridDen(int denominator);
    [[nodiscard]] double humanizeAmount() const noexcept { return humanizeAmount_; }
    void setHumanizeAmount(double amount);
    [[nodiscard]] QString instrumentOptions() const { return instrumentOptions_; }
    void setInstrumentOptions(const QString& options);
    [[nodiscard]] QString rollOptions() const { return rollOptions_; }
    void setRollOptions(const QString& options);

    /// Synchronizes track effect lanes and `hasPoints` indicators with `song`
    /// and `caretTrack` without resetting unchanged rows.
    void syncWithSong(const core::Song* song, int caretTrack);
    /// How many times the names of a chain's parameters were listed so far:
    /// once for each chain synchronized with, however many edits leave its
    /// effects as they are.
    [[nodiscard]] int effectNameBuilds() const noexcept { return effectNameBuilds_; }
    /// Synchronizes with a ScoreDocument* (defined in score_document.cpp so
    /// ghostnote_app_view stays independent of ScoreDocument).
    Q_INVOKABLE void syncWithDocument(QObject* document);
    /// Opens the lane of parameter `paramName` of the caret's track's effect
    /// whose identifier is `effectId` (ADR-0415) if absent, or toggles its
    /// `shown` flag if already present on the caret track.
    Q_INVOKABLE void toggleEffectLane(int effectId, const QString& paramName);
    /// Removes an effect lane (`effect:<id>:<param>`) from active and saved
    /// state. A lane names its effect by identifier, so it follows the effect
    /// when it moves or another is removed (ADR-0415); one saved as
    /// `fx:<place>:<param>` reads as `effect:<place + 1>:<param>`.
    Q_INVOKABLE void removeEffectLane(const QString& laneId);

    Q_INVOKABLE [[nodiscard]] bool isShown(const QString& lane) const;
    Q_INVOKABLE [[nodiscard]] int height(const QString& lane) const;
    /// Shows or hides a lane; nothing for a lane there is not.
    Q_INVOKABLE void show(const QString& lane, bool shown);
    /// Makes a lane `height` pixels tall, within its bounds.
    Q_INVOKABLE void resize(const QString& lane, int height);

signals:
    void changed();
    void playedModeChanged();
    void quantizeStrengthChanged();
    void quantizeSwingChanged();
    void quantizeGridDenChanged();
    void humanizeAmountChanged();
    void instrumentOptionsChanged();
    void rollOptionsChanged();
    /// A hidden lane was asked for: the panel shows it open, not folded.
    void laneOpened(const QString& lane);

private:
    struct Lane {
        bool shown = false;
        int height = 0;
    };
    struct EffectLane {
        QString id;
        QString name;
        core::EffectId effectId = 0;
        int effectIndex = -1;
        QString paramName;
        bool shown = false;
        int height = kLaneHeight;
        bool hasPoints = false;
    };
    struct SavedEffect {
        QString id;
        bool shown = false;
        int height = kLaneHeight;
        bool manualShown = false;
    };
    struct TrackParamCache {
        QString name;
        QString label;
        bool hasPoints = false;
    };
    struct TrackEffectCache {
        core::EffectId id = 0;
        core::EffectKind kind{};
        QString title;
        std::vector<TrackParamCache> params{};
    };

    [[nodiscard]] static Lane first(std::size_t index);
    [[nodiscard]] static int smallest(std::size_t index);
    [[nodiscard]] static int builtinIndexOf(const QString& lane);
    [[nodiscard]] int effectRowIndexOf(const QString& lane) const;
    // Sets built-in lane `index`, telling the views when it changed.
    bool applyLane(std::size_t index, Lane lane);
    void set(std::size_t index, Lane lane);
    // Brings cachedTrackEffects_ up to date with the chain `effects`; whether
    // anything in it moved.
    bool readTrackEffects(std::span<const core::Effect> effects);
    bool reconcileEffectLanes();
    void upsertSavedEffect(const QString& id, bool shown, int height, bool manualShown);

    std::array<Lane, kLaneCount> lanes_;
    std::array<bool, kLaneCount> builtinHasPoints_{};
    std::array<bool, kLaneCount> builtinHasContent_{};
    std::array<bool, kLaneCount> manualBuiltins_{};
    std::vector<EffectLane> effectLanes_;
    std::vector<SavedEffect> persistedEffects_;
    /// The chain last synchronized with: its names are kept while its effects,
    /// by identifier and kind, stay in their places.
    std::vector<TrackEffectCache> cachedTrackEffects_;
    int effectNameBuilds_ = 0;
    bool hasSynced_ = false;
    bool playedMode_ = false;
    double quantizeStrength_ = kDefaultQuantizeStrength;
    double quantizeSwing_ = kDefaultQuantizeSwing;
    int quantizeGridDen_ = kDefaultQuantizeGridDen;
    double humanizeAmount_ = kDefaultHumanizeAmount;
    QString instrumentOptions_;
    QString rollOptions_;
};

} // namespace ghostnote::app
