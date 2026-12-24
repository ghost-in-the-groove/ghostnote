// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "score_document.hpp"
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <vector>

namespace ghostnote::app {

// Tracks use their zero-based index. Negative channels name the two returns
// (-1, -2) and master (-3), independently of the number of tracks.
class MixConsole : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    /// Whether a track is heard alone, which silences the ones that are not.
    Q_PROPERTY(bool soloing READ soloing NOTIFY changed)
    Q_PROPERTY(
        ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY changed)
public:
    using QObject::QObject;
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    Q_INVOKABLE QVariantMap channelMix(int channel) const;
    Q_INVOKABLE QVariantList inserts(int channel) const;
    Q_INVOKABLE bool transfer(int from, int id, int to, int before, bool copy);
    /// Whether an effect of the song was copied. The copy, the inserts a chain
    /// switched off found off and the solos cleared stay with the song
    /// (SongMemory), so the console can be closed and made again.
    [[nodiscard]] bool canPaste() const;
    Q_INVOKABLE void copyEffect(int channel, int id);
    Q_INVOKABLE bool pasteEffect(int channel);
    Q_INVOKABLE void bypass(int channel, bool bypassed);
    /// The most each track sends to the return `channel`, in track order: what
    /// its mix holds, or a change of it as the song plays.
    [[nodiscard]] Q_INVOKABLE QVariantList sendsTo(int channel) const;
    [[nodiscard]] bool soloing() const;
    Q_INVOKABLE bool toggleSolos();
    /// How the console was left showing the song (SongMemory): `automating`,
    /// `mode`, `channel`, `order`, `hidden`, `linked`, `sides` and
    /// `sideEffects`, by where the tracks are now. Empty when nothing was kept.
    [[nodiscard]] Q_INVOKABLE QVariantMap keptView() const;
    /// Keeps it, in the same words. Not while tracks came, went or moved since
    /// the last tracksChanged(): `view` still tells them by their old places.
    Q_INVOKABLE void keepView(const QVariantMap& view);
signals:
    void changed();
    /// Another song, or its tracks are others or in other places.
    void tracksChanged();
    void clipboardChanged();

private:
    [[nodiscard]] std::vector<std::uint64_t> trackNumbers() const;
    void followTracks();

    QPointer<ScoreDocument> document_;
    std::vector<std::uint64_t> numbers_; // the tracks' as of the last tracksChanged()
};
} // namespace ghostnote::app
