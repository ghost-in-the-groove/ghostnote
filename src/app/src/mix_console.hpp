// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "score_document.hpp"
#include <QPointer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <map>
#include <optional>
#include <vector>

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
    [[nodiscard]] bool canPaste() const { return clipboard_.has_value(); }
    Q_INVOKABLE void copyEffect(int channel, int id);
    Q_INVOKABLE bool pasteEffect(int channel);
    Q_INVOKABLE void bypass(int channel, bool bypassed);
    Q_INVOKABLE void mix(int channel, const QVariantList& linked, const QString& field,
                         double value);
    Q_INVOKABLE QVariantList senders(int channel) const;
    Q_INVOKABLE bool toggleSolos();
    Q_INVOKABLE double returnGain(int channel) const;
    Q_INVOKABLE void setReturnGain(int channel, double db);
signals:
    void changed();
    void clipboardChanged();

private:
    void reset();
    QPointer<ScoreDocument> document_;
    std::optional<core::Effect> clipboard_;
    std::vector<std::size_t> recalledSolos_;
    std::size_t recalledCount_ = 0;
    std::map<int, std::vector<core::EffectId>> disabled_;
};
} // namespace ghostnote::app
