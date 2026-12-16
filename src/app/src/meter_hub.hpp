// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's one reader of the player's meters (ADR-0413, section 4): every
// display of a level, a loudness or a gain reduction asks it for its point
// while it is shown, and it reads each point once a tick however many show
// it.
#pragma once

#include <ghostnote/audio/meters.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class AudioController;

namespace ghostnote::app {

/// A point as the window writes it: "master", "reverb", "delay" or
/// "track:<n>" (the song's track n, from 0), after its chain; any of those
/// followed by ":before:<id>" or ":after:<id>", before or after the effect
/// whose identifier is id in that chain (ADR-0424). In a rig of a track
/// (ADR-0448): "track:<n>:rig:<rig>:in" and ":out", its input and its output,
/// and "track:<n>:rig:<rig>:before:<block>" and ":after:<block>", around one
/// of its blocks, each by its identifier. None for anything else, an empty
/// text included.
[[nodiscard]] std::optional<audio::MeterPoint> meterPointOf(const QString& text);

/// What the hub read of a point at its last tick.
struct MeterLevels {
    audio::MeterReading reading;
    /// The identifiers of the effects whose reduction `reading` carries, place
    /// by place (Player::effectIds()), for its first `reading.effects`; at a
    /// rig's output, those of its blocks (audio::MeterReading::blocks).
    std::array<core::EffectId, audio::kMeteredEffects> ids{};
    /// Whether the hub reads the point: false before its first tick, and from
    /// the tick that stops it (playback paused and silent) on.
    bool live = false;
    /// Ticks the hub has made since it began; a display paints again when it
    /// changes.
    std::uint64_t tick = 0;
    /// The point's spectrum at that tick (audio::Meter::spectrum()), while a
    /// display asks for it (`spectral`); worked out for no point else.
    std::array<float, audio::kSpectrumBands> spectrum{};
    bool spectral = false;

    /// The most effect `id` took off since the tick before, in dB, band by
    /// band (one band for an effect without), written to `bands`; how many it
    /// has, 0 when the point's chain has no effect `id` (or it reduces
    /// nothing, not a dynamics kind).
    std::size_t reductionOf(core::EffectId id,
                            std::span<float, audio::kMeteredBands> bands) const noexcept;
};

/// The meters of the window (ADR-0413): one `audio::Meter` a point however
/// many displays show it, read on one timer of 30 Hz.
///
/// A display asks for its point while it shows (its tab shown, the panel
/// open, the window not minimised: MeterItem) and lets it go when hidden; the
/// hub counts who asks. It holds a meter of a point only while someone asks
/// and the song plays, or a tail still sounds after it (a reading above
/// kSilence): paused and silent, it lets every meter go, so that the audio
/// thread copies nothing, and stops its timer. Playing again makes them again:
/// loudness integrated and peaks held start over with each play.
///
/// The readings are worked out on this thread, in Meter::read() (ADR-0413:
/// a tick of four points with spectra was measured under 2 ms; past that,
/// the analysis moves to a worker). A point's spectrum is worked out only
/// while a display asks for it too, counted as the askers are (ADR-0424).
class MeterHub : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("audio_controller.hpp")
    /// The transport whose player it reads.
    Q_PROPERTY(AudioController* transport READ transport WRITE setTransport NOTIFY transportChanged)
    /// Whether its timer runs: a point is asked for, a player is there, and
    /// the song plays or a tail sounds.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    /// How many points are asked for.
    Q_PROPERTY(int asked READ asked NOTIFY askedChanged)

public:
    /// The tick, in milliseconds: 30 a second.
    static constexpr int kInterval = 33;
    /// A reading at or under this is silence (dBFS): the hub stops once every
    /// point it reads is silent while paused.
    static constexpr double kSilence = -100.0;

    explicit MeterHub(QObject* parent = nullptr);
    ~MeterHub() override;
    MeterHub(const MeterHub&) = delete;
    MeterHub& operator=(const MeterHub&) = delete;
    MeterHub(MeterHub&&) = delete;
    MeterHub& operator=(MeterHub&&) = delete;

    [[nodiscard]] AudioController* transport() const noexcept;
    void setTransport(AudioController* transport);
    [[nodiscard]] bool running() const noexcept { return timer_.isActive(); }
    [[nodiscard]] int asked() const noexcept { return static_cast<int>(points_.size()); }

    /// One more display shows `point`, and with `spectrum` its spectrum.
    void ask(const audio::MeterPoint& point, bool spectrum = false);
    /// One display of `point` less, as it asked (`spectrum` too or not); the
    /// point is let go with the last, its spectrum with the last that asked
    /// for it.
    void letGo(const audio::MeterPoint& point, bool spectrum = false);
    /// Has the readings of `point` carry a transient shaper's followers
    /// worked out with `settings` (audio::FollowerSettings, ADR-0449), or no
    /// longer for `std::nullopt`. One display sets it for a point: the last to
    /// set it wins, and it goes when the point is let go. Worked out on this
    /// thread from the frames the point already copies; nothing more runs on
    /// the audio thread.
    void listen(const audio::MeterPoint& point,
                const std::optional<audio::FollowerSettings>& settings);
    /// How many displays ask for `point`, and for its spectrum.
    [[nodiscard]] int askers(const audio::MeterPoint& point) const noexcept;
    [[nodiscard]] int spectrumAskers(const audio::MeterPoint& point) const noexcept;
    /// How many meters of the player it holds now.
    [[nodiscard]] int meters() const noexcept;
    /// What it read of `point` last; none while no display asks for it.
    [[nodiscard]] const MeterLevels* levels(const audio::MeterPoint& point) const noexcept;

    /// Reads every point once, as the timer does: for the tests and the
    /// benchmarks.
    void tick();
    /// How long the last tick took on this thread, and the longest since the
    /// hub was made.
    [[nodiscard]] std::chrono::nanoseconds lastTick() const noexcept { return lastTick_; }
    [[nodiscard]] std::chrono::nanoseconds longestTick() const noexcept { return longestTick_; }

signals:
    void transportChanged();
    void runningChanged();
    void askedChanged();
    /// It read its points again: displays paint their new levels.
    void ticked();

private:
    struct Point {
        audio::MeterPoint point;
        int askers = 0;
        int spectra = 0; // of the askers, those that want its spectrum
        std::optional<audio::Meter> meter;
        MeterLevels levels;
        int reads = 0; // of the meter, while the audio thread has not served it
        std::optional<audio::FollowerSettings> followers; // see listen()
    };
    // The ticks a new meter is given to be served before it counts as silent.
    static constexpr int kWaitTicks = 3;

    [[nodiscard]] Point* find(const audio::MeterPoint& point) noexcept;
    [[nodiscard]] const Point* find(const audio::MeterPoint& point) const noexcept;
    void playingChanged();
    void playerChanged();
    // Starts or stops the timer, making or letting go the meters with it.
    void follow();
    void stop();

    QPointer<AudioController> transport_;
    std::vector<Point> points_;
    QTimer timer_;
    bool tail_ = false; // paused, a tail may still sound
    std::uint64_t ticks_ = 0;
    std::chrono::nanoseconds lastTick_{0};
    std::chrono::nanoseconds longestTick_{0};
};

} // namespace ghostnote::app
