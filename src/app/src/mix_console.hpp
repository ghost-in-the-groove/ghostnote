// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "score_document.hpp"
#include <QPointer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

// Tracks use their zero-based index. Negative channels name the two returns
// (-1, -2) and master (-3), independently of the number of tracks.
class MixConsole : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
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
    Q_INVOKABLE QVariantList senders(int channel) const;
    Q_INVOKABLE bool toggleSolos();
signals:
    void changed();
    void clipboardChanged();

private:
    QPointer<ScoreDocument> document_;
};
} // namespace ghostnote::app
