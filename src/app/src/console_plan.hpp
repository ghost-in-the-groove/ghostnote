// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixing console's layout as its QML reads it (console_layout.hpp): it
// follows the room, what is shown and the length of the song's chains, and
// tells of a change only when a measure came out different.
#pragma once

#include "console_layout.hpp"
#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

namespace ghostnote::app {

class ConsolePlan : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY asked)
    /// The channels as they stand side by side, and those of them with their
    /// effects beside: tracks from 0, -1 and -2 for the returns, -3 the master.
    Q_PROPERTY(QVariantList channels READ channels WRITE setChannels NOTIFY asked)
    Q_PROPERTY(QVariantList beside READ beside WRITE setBeside NOTIFY asked)
    Q_PROPERTY(double width READ width WRITE setWidth NOTIFY asked)
    Q_PROPERTY(double height READ height WRITE setHeight NOTIFY asked)
    Q_PROPERTY(double scale READ scale WRITE setScale NOTIFY asked)
    Q_PROPERTY(bool effects READ effects WRITE setEffects NOTIFY asked)
    Q_PROPERTY(bool sends READ sends WRITE setSends NOTIFY asked)
    Q_PROPERTY(bool mix READ mix WRITE setMix NOTIFY asked)
    Q_PROPERTY(bool inspecting READ inspecting WRITE setInspecting NOTIFY asked)
    /// The inspector's width as dragged, 0 for the one that suits the room.
    Q_PROPERTY(int inspectorWidth READ inspectorWidth WRITE setInspectorWidth NOTIFY asked)

    Q_PROPERTY(int columnWidth READ columnWidth NOTIFY changed)
    Q_PROPERTY(int besideWidth READ besideWidth NOTIFY changed)
    Q_PROPERTY(int headerHeight READ headerHeight NOTIFY changed)
    Q_PROPERTY(int footerHeight READ footerHeight NOTIFY changed)
    Q_PROPERTY(int mapHeight READ mapHeight NOTIFY changed)
    Q_PROPERTY(int effectsHeight READ effectsHeight NOTIFY changed)
    Q_PROPERTY(int sendsHeight READ sendsHeight NOTIFY changed)
    Q_PROPERTY(int mixHeight READ mixHeight NOTIFY changed)
    Q_PROPERTY(bool low READ low NOTIFY changed)
    Q_PROPERTY(bool icons READ icons NOTIFY changed)
    Q_PROPERTY(bool tall READ tall NOTIFY changed)
    Q_PROPERTY(bool roomy READ roomy NOTIFY changed)
    Q_PROPERTY(bool narrow READ narrow NOTIFY changed)
    /// The inspector: its width, 0 while it is shut, and how it lays itself out.
    Q_PROPERTY(int inspector READ inspector NOTIFY changed)
    Q_PROPERTY(bool canInspect READ canInspect NOTIFY changed)
    Q_PROPERTY(bool inspectorFull READ inspectorFull NOTIFY changed)
    Q_PROPERTY(bool inspectorWide READ inspectorWide NOTIFY changed)

public:
    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] QVariantList channels() const { return channels_; }
    void setChannels(const QVariantList& channels);
    [[nodiscard]] QVariantList beside() const { return beside_; }
    void setBeside(const QVariantList& beside);
    [[nodiscard]] double width() const { return room_.width; }
    void setWidth(double width) { ask(room_.width, width); }
    [[nodiscard]] double height() const { return room_.height; }
    void setHeight(double height) { ask(room_.height, height); }
    [[nodiscard]] double scale() const { return room_.scale; }
    void setScale(double scale) { ask(room_.scale, scale); }
    [[nodiscard]] bool effects() const { return room_.effects; }
    void setEffects(bool shown) { ask(room_.effects, shown); }
    [[nodiscard]] bool sends() const { return room_.sends; }
    void setSends(bool shown) { ask(room_.sends, shown); }
    [[nodiscard]] bool mix() const { return room_.mix; }
    void setMix(bool shown) { ask(room_.mix, shown); }
    [[nodiscard]] bool inspecting() const { return room_.inspecting; }
    void setInspecting(bool inspecting) { ask(room_.inspecting, inspecting); }
    [[nodiscard]] int inspectorWidth() const { return room_.inspectorWidth; }
    void setInspectorWidth(int width) { ask(room_.inspectorWidth, width); }

    [[nodiscard]] int columnWidth() const { return layout_.column; }
    [[nodiscard]] int besideWidth() const { return layout_.beside; }
    [[nodiscard]] int headerHeight() const { return layout_.header; }
    [[nodiscard]] int footerHeight() const { return layout_.footer; }
    [[nodiscard]] int mapHeight() const { return layout_.map; }
    [[nodiscard]] int effectsHeight() const { return layout_.effects; }
    [[nodiscard]] int sendsHeight() const { return layout_.sends; }
    [[nodiscard]] int mixHeight() const { return layout_.mix; }
    [[nodiscard]] bool low() const { return layout_.low; }
    [[nodiscard]] bool icons() const { return layout_.icons; }
    [[nodiscard]] bool tall() const { return layout_.tall; }
    [[nodiscard]] bool roomy() const { return layout_.roomy; }
    [[nodiscard]] bool narrow() const { return layout_.narrow; }
    [[nodiscard]] int inspector() const { return layout_.inspector; }
    [[nodiscard]] bool canInspect() const { return layout_.canInspect; }
    [[nodiscard]] bool inspectorFull() const { return layout_.inspectorFull; }
    [[nodiscard]] bool inspectorWide() const { return layout_.inspectorWide; }

    /// How a chain of `effects`, `curves` of them equalisers, goes into its
    /// column: row, gap, curve, plus, height, more, shown and quick
    /// (ConsoleChain). It holds until changed().
    Q_INVOKABLE [[nodiscard]] QVariantMap chain(int effects, int curves, bool quick) const;
    /// One track with its whole chain in the room given (TrackLayout), for a
    /// chain of `effects`; `kind` is "line", "low", "medium", "high" or "side".
    Q_INVOKABLE [[nodiscard]] QVariantMap track(double width, double height, int tracks, int buses,
                                                int effects, bool bus, bool side, bool tabs) const;

signals:
    void asked();
    void changed();

private:
    template <typename T>
    void ask(T& kept, T now) {
        if (kept != now) {
            kept = now;
            emit asked();
            update();
        }
    }
    /// The chains as the song has them, then the layout.
    void follow();
    void update();

    QPointer<ScoreDocument> document_;
    QVariantList channels_;
    QVariantList beside_;
    ConsoleRoom room_{.effects = true};
    ConsoleLayout layout_;
};

} // namespace ghostnote::app
