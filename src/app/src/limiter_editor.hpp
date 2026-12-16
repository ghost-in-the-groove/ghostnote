// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter's full view as the window edits it (ADR-0413, ADR-0449): the
// ceiling is a line across the level history, dragged up and down on the one
// decibel scale; the gain into it, the release and the switches stay knobs.
#pragma once

#include "handle_editor.hpp"
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// The open limiter of an EffectEditor (QML `LimiterEditor`).
class LimiterEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The values as shown, in dB.
    Q_PROPERTY(double ceiling READ ceiling NOTIFY curveChanged)
    Q_PROPERTY(double gain READ gain NOTIFY curveChanged)
    /// Where the ceiling stands up the history, as a share, 0 at the top
    /// (the decibel scale's), 1 at the bottom.
    Q_PROPERTY(double ceilingY READ ceilingY NOTIFY curveChanged)
    /// Whether the peaks between samples are held (its `true peak` switch).
    Q_PROPERTY(bool truePeak READ truePeak NOTIFY curveChanged)

public:
    enum Handle : int { Ceiling = 0 };
    Q_ENUM(Handle)

    explicit LimiterEditor(QObject* parent = nullptr);

    [[nodiscard]] double ceiling() const noexcept;
    [[nodiscard]] double gain() const noexcept;
    [[nodiscard]] double ceilingY() const noexcept;
    [[nodiscard]] bool truePeak() const noexcept;

    /// Where `decibels` stands on the history's scale, 0 at the bottom, 1 at
    /// the top: the one decibel scale of every display (DecibelScale).
    Q_INVOKABLE [[nodiscard]] static double levelShare(double decibels) noexcept;

signals:
    void curveChanged();

protected:
    [[nodiscard]] bool hasHandle(int handle) const noexcept override { return handle == Ceiling; }
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override { emit curveChanged(); }
};

} // namespace ghostnote::app
