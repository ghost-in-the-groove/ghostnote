// SPDX-License-Identifier: AGPL-3.0-or-later
// What a track's card shows of its sound at a glance (ADR-0413, PR 11): the
// sum of its equalisers' responses, whether it has dynamics, and what it sends
// to the reverb and delay buses, read from the song and kept until a value
// that matters changes.
#pragma once

#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "score_document.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ghostnote::app {

/// Whether `kind` takes gain off a sound the meters can read: a compressor, a
/// limiter, multiband dynamics or a gate.
[[nodiscard]] bool reducesGain(core::EffectKind kind) noexcept;

/// A track's card (QML `TrackCardReader`, read by TrackCard.qml): the curve of its equalisers that
/// are on added up, whether any effect of its chain reduces gain, and its sends.
///
/// The curve is core's own response (core::EqCurve, the very sections the
/// audio thread runs), kept one equaliser at a time and worked out again only
/// for the bands whose values changed: an edit that touches no equaliser
/// works nothing out, and a knob held on one (ScoreDocument::effectPreviewed)
/// moves its curve before the song does. It reads nothing while `active` is
/// false (the card is hidden or its panel closed) and catches up when it
/// becomes true. The gain reduction itself is not here: the card's meter asks
/// the window's MeterHub for the track's point while it shows (ChainReduction).
class TrackCard : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(TrackCardReader)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// The track the card shows; -1 for none.
    Q_PROPERTY(int track READ track WRITE setTrack NOTIFY trackChanged)
    /// Whether the card is in sight: false, it reads nothing and costs nothing.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    /// Whether the chain holds an equaliser that is on.
    Q_PROPERTY(bool hasCurve READ hasCurve NOTIFY changed)
    /// The identifier of the equaliser the curve opens; 0 for none.
    Q_PROPERTY(int equaliserId READ equaliserId NOTIFY changed)
    /// What the curve shows, in words.
    Q_PROPERTY(QString curveWords READ curveWords NOTIFY changed)
    /// The gain either side of 0 dB the curve is drawn over.
    Q_PROPERTY(double range READ range NOTIFY changed)
    /// Whether an effect of the chain that is on reduces gain.
    Q_PROPERTY(bool hasDynamics READ hasDynamics NOTIFY changed)
    /// The first such effect's identifier, which its door opens while none
    /// reduces more; 0 for none.
    Q_PROPERTY(int dynamicsId READ dynamicsId NOTIFY changed)
    /// The point the meter reads ("track:2"); empty without dynamics.
    Q_PROPERTY(QString reductionPoint READ reductionPoint NOTIFY changed)
    /// What the track sends to the reverb and the delay buses, 0 to 1.
    Q_PROPERTY(double reverbSend READ reverbSend NOTIFY changed)
    Q_PROPERTY(double delaySend READ delaySend NOTIFY changed)
    /// Whether the card has anything to show.
    Q_PROPERTY(bool shows READ shows NOTIFY changed)

public:
    /// The points of the curve, and the frequencies' sample rate.
    static constexpr std::size_t kPoints = 48;
    static constexpr double kSampleRate = 48000.0;

    explicit TrackCard(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] int track() const noexcept { return track_; }
    void setTrack(int track);
    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] bool hasCurve() const noexcept { return equaliserId_ != 0; }
    [[nodiscard]] int equaliserId() const noexcept { return equaliserId_; }
    [[nodiscard]] QString curveWords() const;
    [[nodiscard]] double range() const noexcept { return range_; }
    [[nodiscard]] bool hasDynamics() const noexcept { return dynamicsId_ != 0; }
    [[nodiscard]] int dynamicsId() const noexcept { return dynamicsId_; }
    [[nodiscard]] QString reductionPoint() const;
    [[nodiscard]] double reverbSend() const noexcept { return reverb_; }
    [[nodiscard]] double delaySend() const noexcept { return delay_; }
    [[nodiscard]] bool shows() const noexcept {
        return hasCurve() || hasDynamics() || reverb_ > 0.0 || delay_ > 0.0;
    }

    /// Gives the track the send to `bus` ("reverb" or "delay") of `value`, 0 to
    /// 1, as one undo step: "Change sends".
    Q_INVOKABLE void setSend(const QString& bus, double value);

    /// The curve: the equalisers that are on added up, in dB, at
    /// frequencies(); empty without one.
    [[nodiscard]] std::span<const float> curve() const noexcept { return sum_; }
    [[nodiscard]] std::span<const double> frequencies() const noexcept;
    /// How many times a band's response was worked out, for the tests and
    /// the benchmarks.
    [[nodiscard]] std::uint64_t works() const noexcept { return works_; }
    /// How many times the curve was added up again.
    [[nodiscard]] std::uint64_t sums() const noexcept { return sums_; }
    /// How many times the card read the song.
    [[nodiscard]] std::uint64_t reads() const noexcept { return reads_; }
    /// Bumps each time the curve changes: displays paint again.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

signals:
    void documentChanged();
    void trackChanged();
    void activeChanged();
    /// What the card shows changed.
    void changed();
    /// The curve changed (and `version()` with it).
    void curveChanged();

private:
    struct Held {
        core::EffectId id = 0;
        bool on = false;
        core::EqCurve curve;
    };

    void connectDocument();
    // Reads the song's chain of the track again.
    void sync();
    // A knob of one of the equalisers held at a value.
    void previewed();
    // Adds the curves that are on up and tells the displays.
    void add();
    void clear();
    [[nodiscard]] Held* heldWith(core::EffectId id) noexcept;

    QPointer<ScoreDocument> document_;
    int track_ = -1;
    bool active_ = false;
    bool dirty_ = true;
    std::vector<Held> held_;
    std::vector<float> sum_;
    std::vector<double> scratch_;
    int equaliserId_ = 0;
    int dynamicsId_ = 0;
    double range_ = 12.0;
    double reverb_ = 0.0;
    double delay_ = 0.0;
    std::uint64_t works_ = 0;
    std::uint64_t sums_ = 0;
    std::uint64_t reads_ = 0;
    std::uint64_t version_ = 0;
    QMetaObject::Connection songConnection_;
    QMetaObject::Connection previewConnection_;
};

} // namespace ghostnote::app
