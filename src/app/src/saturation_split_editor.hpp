// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation view's band splits as the window edits them (ADR-0413,
// ADR-0465): the low and the high split are vertical lines dragged across the
// spectrum, as the multiband's crossovers are (ADR-0450), one drag one undo
// step, heard while dragged. Which band's curve the view shows is the view's
// own (`selected`), kept here only so the display can mark the column.
#pragma once

#include "handle_editor.hpp"
#include "multiband_geometry.hpp"
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <optional>

namespace ghostnote::app {

/// The open saturation of an EffectEditor, for its splits (QML
/// `SaturationSplitEditor`). With one band there is nothing to split; with two
/// only the low split is heard (the rest runs above it).
class SaturationSplitEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// How many bands the sound is split into, 1 to 3; 0 while none is open.
    Q_PROPERTY(int bands READ bands NOTIFY curveChanged)
    /// The splits as shown, in Hz. With fewer bands the ones not heard still
    /// hold their value.
    Q_PROPERTY(double lowSplit READ lowSplit NOTIFY curveChanged)
    Q_PROPERTY(double highSplit READ highSplit NOTIFY curveChanged)
    /// Where the splits stand across the display, as shares of its width.
    Q_PROPERTY(double lowX READ lowX NOTIFY curveChanged)
    Q_PROPERTY(double highX READ highX NOTIFY curveChanged)
    /// The band whose curve the view shows, 0 (lows) to 2 (highs): marked on
    /// the display. The view sets it; it is never in the song.
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)

public:
    enum Handle : int {
        LowSplit = 0,
        HighSplit = 1,
    };
    Q_ENUM(Handle)

    explicit SaturationSplitEditor(QObject* parent = nullptr);

    [[nodiscard]] int bands() const noexcept;
    [[nodiscard]] double lowSplit() const noexcept;
    [[nodiscard]] double highSplit() const noexcept;
    [[nodiscard]] double lowX() const noexcept;
    [[nodiscard]] double highX() const noexcept;
    [[nodiscard]] int selected() const noexcept { return selected_; }
    void setSelected(int band);

    /// The share of the width a band spans: where it begins and ends; 0 for a
    /// band the saturation does not split off.
    Q_INVOKABLE [[nodiscard]] double bandLeft(int band) const noexcept;
    Q_INVOKABLE [[nodiscard]] double bandRight(int band) const noexcept;
    /// The band that holds the share `x` of the width.
    Q_INVOKABLE [[nodiscard]] int bandAt(double x) const noexcept;
    /// The place in the saturation's parameters of the value `handle` moves,
    /// which the editor's formatValue() writes in Hz; -1 for no such handle.
    Q_INVOKABLE [[nodiscard]] int placeOf(int handle) const noexcept;
    /// Where `frequency` stands across the display, as a share of its width.
    Q_INVOKABLE [[nodiscard]] static double frequencyShare(double frequency) noexcept;

    /// The bands as the display draws them (none with one band).
    [[nodiscard]] BandSpans spans() const noexcept;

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
    int selected_ = 1;
};

} // namespace ghostnote::app
