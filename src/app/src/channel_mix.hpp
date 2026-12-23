// SPDX-License-Identifier: AGPL-3.0-or-later
// The mix of one channel as a hand changes it (ADR-0039). The tracks pane, the
// track panel and the mixing console give it their gestures; what a gesture may
// hold, what it carries to linked tracks and its one undo step are here.
#pragma once

#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <utility>
#include <vector>

namespace ghostnote::app {

/// The mix of one channel: a track (0, 1, ...), the Reverb return (-1) or the
/// Delay return (-2). The master (-3) has no mix in the song, its volume being
/// the device's: only its fader law is answered.
///
/// A parameter is "volume" (the fader's position, 0 to 1), "pan" (-1 to 1),
/// "mute" or "solo" (0 or 1), "reverb" or "delay" (the sends, 0 to 1) of a
/// track, or "gain" (dB) of a return, kept in a Utility of its own in the
/// return's chain (core::isReturnFader()). A value out of range is held to it,
/// and a parameter the channel has not is ignored.
///
/// A gesture belongs to the channel it started on: when the channel, the
/// document or the song's tracks change, what playback heard and nothing kept
/// is taken back, and rebound() tells the controls to let go.
class ChannelMix : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(
        ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY rebound)
    Q_PROPERTY(int channel READ channel WRITE setChannel NOTIFY rebound)
    /// While the channel is one of these tracks, its volume, pan, mute and solo
    /// carry the others along.
    Q_PROPERTY(QVariantList linked READ linked WRITE setLinked NOTIFY linkedChanged)

public:
    static constexpr int kReverbReturn = -1;
    static constexpr int kDelayReturn = -2;
    static constexpr int kMaster = -3;

    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] int channel() const { return channel_; }
    void setChannel(int channel);
    [[nodiscard]] QVariantList linked() const { return linked_; }
    void setLinked(const QVariantList& linked);

    /// Heard at once and not kept: the volume and pan of a track and of the
    /// tracks linked to it.
    Q_INVOKABLE void preview(const QString& parameter, double value);
    /// Kept, as one undo step; ends the gesture.
    Q_INVOKABLE void commit(const QString& parameter, double value);
    /// Mute or solo the other way round.
    Q_INVOKABLE void toggle(const QString& parameter);
    /// Takes back what playback heard and nothing kept.
    Q_INVOKABLE void cancel();

    /// What a return is turned up or down by, in dB: the gain of the Utilities
    /// it is heard through, the fader's and the player's; 0 without one.
    Q_INVOKABLE [[nodiscard]] double returnGain(int channel) const;
    /// What the fader of `channel` reads at `position` (0 to 1), in dB, and the
    /// position that reads `db` (ADR-0020); a return's fader is linear over its
    /// Utility's range.
    Q_INVOKABLE static double decibels(int channel, double at);
    Q_INVOKABLE static double position(int channel, double db);

signals:
    /// The controls stand for another channel now.
    void rebound();
    void linkedChanged();

private:
    using Mixes = std::vector<std::pair<std::size_t, core::TrackMix>>;

    [[nodiscard]] const core::Song* song() const;
    [[nodiscard]] std::size_t trackCount() const;
    [[nodiscard]] bool onTrack() const;
    /// The mixes `parameter` at `value` makes: none unless it is a track's
    /// volume, pan, mute or solo.
    [[nodiscard]] Mixes moved(const QString& parameter, double value) const;
    bool keep(const QString& parameter, double value);
    bool keepReturnGain(double db);
    void letGo();

    QPointer<ScoreDocument> document_;
    int channel_ = kMaster;
    QVariantList linked_;
    std::size_t tracks_ = 0; ///< as last seen: a track added or removed moves the channels
    bool heard_ = false;     ///< playback hears a value the song has not
};

} // namespace ghostnote::app
