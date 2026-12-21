// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's full view as the window edits it (ADR-0413, ADR-0450): the
// crossovers are vertical lines dragged across the spectrum, each band's gain
// a handle on its column dragged up and down, one drag one undo step as the
// knobs are. Which of the bands is picked (for its own knobs) is kept here.
#pragma once

#include "handle_editor.hpp"
#include <QList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>

namespace ghostnote::app {

/// The open multiband of an EffectEditor (QML `MultibandEditor`).
class MultibandEditor : public BandSplitEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The crossovers as shown, in Hz. With two bands the high one is not heard.
    Q_PROPERTY(double lowCrossover READ lowCrossover NOTIFY curveChanged)
    Q_PROPERTY(double highCrossover READ highCrossover NOTIFY curveChanged)

public:
    enum Handle : int {
        LowCrossover = kLowHandle,
        HighCrossover = kHighHandle,
        LowGain = 2,
        MidGain = 3,
        HighGain = 4,
    };
    Q_ENUM(Handle)

    explicit MultibandEditor(QObject* parent = nullptr);

    [[nodiscard]] double lowCrossover() const noexcept { return lowFrequency(); }
    [[nodiscard]] double highCrossover() const noexcept { return highFrequency(); }

    /// Band `band`'s gain as shown, in dB.
    Q_INVOKABLE [[nodiscard]] double gain(int band) const noexcept;
    /// Where it stands down the display, as a share, 0 at the top.
    Q_INVOKABLE [[nodiscard]] double gainY(int band) const noexcept;
    /// The place of band `band`'s gain.
    Q_INVOKABLE [[nodiscard]] static int gainPlace(int band) noexcept;
    /// The places of band `band`'s threshold and ratio, and of the depth.
    Q_INVOKABLE [[nodiscard]] static int thresholdPlace(int band) noexcept;
    Q_INVOKABLE [[nodiscard]] static int ratioPlace(int band) noexcept;
    Q_INVOKABLE [[nodiscard]] static int depthPlace() noexcept;
    /// The gain's share of the display for `decibels`, and the reverse, on
    /// the display's own axis (kBandGainRange either side of 0).
    Q_INVOKABLE [[nodiscard]] static double gainShare(double decibels) noexcept;
    /// The gains the grid marks, from the top down.
    Q_INVOKABLE [[nodiscard]] static QList<double> gridGains();

    /// The gains of the bands heard, as shown.
    [[nodiscard]] std::span<const double> gains() const noexcept { return gains_; }

signals:
    void curveChanged();

protected:
    [[nodiscard]] std::size_t bandCount(std::span<const double> values) const noexcept override;
    void emitSplitChanged() override { emit curveChanged(); }
    [[nodiscard]] bool hasHandle(int handle) const noexcept override;
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override;

private:
    std::array<double, 3> gains_{};
};

} // namespace ghostnote::app
