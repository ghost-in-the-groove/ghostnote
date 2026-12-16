// SPDX-License-Identifier: AGPL-3.0-or-later
// The utility's full view as the window edits it (ADR-0413, ADR-0449): the
// stereo image with the width as a handle on its edge, and the frequency
// below which the lows are mono as a handle on a logarithmic axis, both dragged
// across to set them as the knobs do.
#pragma once

#include "handle_editor.hpp"
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// The open utility of an EffectEditor (QML `UtilityEditor`).
class UtilityEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The values as shown: the width in percent, the lows' limit in Hz (0 for
    /// none), the gain in dB.
    Q_PROPERTY(double width READ width NOTIFY curveChanged)
    Q_PROPERTY(double lows READ lows NOTIFY curveChanged)
    Q_PROPERTY(double gain READ gain NOTIFY curveChanged)
    Q_PROPERTY(bool phase READ phase NOTIFY curveChanged)
    Q_PROPERTY(bool swap READ swap NOTIFY curveChanged)
    Q_PROPERTY(bool mono READ mono NOTIFY curveChanged)
    /// Where the handles stand across their displays, as shares: the width's
    /// at the image's right edge (the centre is 0.5), the lows' on the axis.
    Q_PROPERTY(double widthX READ widthX NOTIFY curveChanged)
    Q_PROPERTY(double lowsX READ lowsX NOTIFY curveChanged)

public:
    enum Handle : int { Width = 0, Lows = 1 };
    Q_ENUM(Handle)

    /// The lows axis, from the lowest frequency it shows to the highest.
    static constexpr double kLowestHz = 20.0;
    static constexpr double kHighestHz = 500.0;

    explicit UtilityEditor(QObject* parent = nullptr);

    [[nodiscard]] double width() const noexcept;
    [[nodiscard]] double lows() const noexcept;
    [[nodiscard]] double gain() const noexcept;
    [[nodiscard]] bool phase() const noexcept;
    [[nodiscard]] bool swap() const noexcept;
    [[nodiscard]] bool mono() const noexcept;
    [[nodiscard]] double widthX() const noexcept;
    [[nodiscard]] double lowsX() const noexcept;

    /// Where `hertz` stands on the lows axis, 0 to 1; 0 for none (0 Hz).
    Q_INVOKABLE [[nodiscard]] static double lowsShare(double hertz) noexcept;
    /// The frequency at `share` of the lows axis: 0 when it is at the very
    /// start, which is none.
    Q_INVOKABLE [[nodiscard]] static double lowsAt(double share) noexcept;
    /// Where the correlation `value` (-1 to 1) stands across its strip, 0 to 1.
    Q_INVOKABLE [[nodiscard]] static double correlationShare(double value) noexcept;

signals:
    void curveChanged();

protected:
    [[nodiscard]] bool hasHandle(int handle) const noexcept override {
        return handle == Width || handle == Lows;
    }
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override { emit curveChanged(); }
};

} // namespace ghostnote::app
