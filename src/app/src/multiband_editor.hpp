// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's full view as the window edits it (ADR-0413, ADR-0450): the
// crossovers are vertical lines dragged across the spectrum, each band's gain
// a handle on its column dragged up and down, one drag one undo step as the
// knobs are. Which of the bands is picked (for its own knobs) is kept here.
#pragma once

#include "handle_editor.hpp"
#include "multiband_geometry.hpp"
#include <QList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <optional>

namespace ghostnote::app {

/// The open multiband of an EffectEditor (QML `MultibandEditor`).
class MultibandEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// How many bands are heard, 2 or 3; 0 while none is open.
    Q_PROPERTY(int bands READ bands NOTIFY curveChanged)
    /// The crossovers as shown, in Hz. With two bands the high one is not heard.
    Q_PROPERTY(double lowCrossover READ lowCrossover NOTIFY curveChanged)
    Q_PROPERTY(double highCrossover READ highCrossover NOTIFY curveChanged)
    /// Where the crossovers stand across the display, as shares of its width.
    Q_PROPERTY(double lowX READ lowX NOTIFY curveChanged)
    Q_PROPERTY(double highX READ highX NOTIFY curveChanged)
    /// The band picked, 0 (low) to bands - 1: the one whose knobs show.
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)

public:
    enum Handle : int {
        LowCrossover = 0,
        HighCrossover = 1,
        LowGain = 2,
        MidGain = 3,
        HighGain = 4,
    };
    Q_ENUM(Handle)

    explicit MultibandEditor(QObject* parent = nullptr);

    [[nodiscard]] int bands() const noexcept;
    [[nodiscard]] double lowCrossover() const noexcept;
    [[nodiscard]] double highCrossover() const noexcept;
    [[nodiscard]] double lowX() const noexcept;
    [[nodiscard]] double highX() const noexcept;
    [[nodiscard]] int selected() const noexcept { return selected_; }
    void setSelected(int band);

    /// Band `band`'s gain as shown, in dB.
    Q_INVOKABLE [[nodiscard]] double gain(int band) const noexcept;
    /// Where it stands down the display, as a share, 0 at the top.
    Q_INVOKABLE [[nodiscard]] double gainY(int band) const noexcept;
    /// The share of the width a band spans: where it begins and ends.
    Q_INVOKABLE [[nodiscard]] double bandLeft(int band) const noexcept;
    Q_INVOKABLE [[nodiscard]] double bandRight(int band) const noexcept;
    /// The band that holds the share `x` of the width.
    Q_INVOKABLE [[nodiscard]] int bandAt(double x) const noexcept;
    /// The place in the kind's parameters of the value `handle` moves, which
    /// the editor's formatValue() writes in its units; -1 for no such handle.
    Q_INVOKABLE [[nodiscard]] int placeOf(int handle) const noexcept;
    /// The place of band `band`'s gain.
    Q_INVOKABLE [[nodiscard]] static int gainPlace(int band) noexcept;
    /// The places of band `band`'s threshold and ratio, and of the depth.
    Q_INVOKABLE [[nodiscard]] static int thresholdPlace(int band) noexcept;
    Q_INVOKABLE [[nodiscard]] static int ratioPlace(int band) noexcept;
    Q_INVOKABLE [[nodiscard]] static int depthPlace() noexcept;
    /// Where `frequency` stands across the display, as a share of its width.
    Q_INVOKABLE [[nodiscard]] static double frequencyShare(double frequency) noexcept;
    /// The gain's share of the display for `decibels`, and the reverse, on
    /// the display's own axis (kBandGainRange either side of 0).
    Q_INVOKABLE [[nodiscard]] static double gainShare(double decibels) noexcept;
    /// The gains the grid marks, from the top down.
    Q_INVOKABLE [[nodiscard]] static QList<double> gridGains();

    /// The bands as the display draws them, from the values as shown.
    [[nodiscard]] BandSpans spans() const noexcept;
    /// The gains of the bands heard, as shown.
    [[nodiscard]] std::span<const double> gains() const noexcept { return gains_; }

signals:
    void curveChanged();
    void selectedChanged();

protected:
    [[nodiscard]] bool hasHandle(int handle) const noexcept override;
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override;

private:
    std::array<double, 3> gains_{};
    int selected_ = 0;
};

} // namespace ghostnote::app
