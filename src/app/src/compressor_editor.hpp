// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor's full view as the window edits it (ADR-0413, ADR-0442): its
// transfer curve worked out by core when a value changes and kept until the
// next, and two handles on it, the threshold and the ratio, dragged to set
// them as the knobs do.
#pragma once

#include <ghostnote/core/compressor_curve.hpp>

#include "compressor_geometry.hpp"
#include "handle_editor.hpp"
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <optional>
#include <span>

namespace ghostnote::app {

/// The open compressor of an EffectEditor, as its view shows and edits
/// it. A handle dragged is heard at once through Player::previewEffect() (a
/// store on the player, no song copied) and the song changes only when it is
/// let go: one "Change effect", as a knob turned is (ADR-0413, section 3).
/// While it is dragged the curve is the gesture's, worked out again by core;
/// positions are shares of the display, 0 to 1 across and down, so that QML
/// places the handles at any size.
class CompressorEditor : public HandleEditor {
    Q_OBJECT
    QML_ELEMENT
    /// The highest level out the display shows, in dB: 0, 6, 12, 24 or 36,
    /// grown to hold the curve and while a handle is dragged, shrunk only once
    /// no gesture runs.
    Q_PROPERTY(double top READ top NOTIFY curveChanged)
    /// The values as shown: the song's, or the gesture's.
    Q_PROPERTY(double threshold READ threshold NOTIFY curveChanged)
    Q_PROPERTY(double ratio READ ratio NOTIFY curveChanged)
    /// Where the handles stand, as shares of the display.
    Q_PROPERTY(double thresholdX READ thresholdX NOTIFY curveChanged)
    Q_PROPERTY(double thresholdY READ thresholdY NOTIFY curveChanged)
    Q_PROPERTY(double ratioX READ ratioX NOTIFY curveChanged)
    Q_PROPERTY(double ratioY READ ratioY NOTIFY curveChanged)
    /// Whether the ratio's handle can stand on the curve: its right end is
    /// above the knee and the mix is not dry.
    Q_PROPERTY(bool ratioHandle READ ratioHandle NOTIFY curveChanged)
    /// What the compressor takes off a full-scale level, and the makeup (with
    /// auto makeup), in dB.
    Q_PROPERTY(double reductionAtTop READ reductionAtTop NOTIFY curveChanged)
    Q_PROPERTY(double makeup READ makeup NOTIFY curveChanged)

public:
    enum Handle : int { Threshold = 0, Ratio = 1 };
    Q_ENUM(Handle)

    explicit CompressorEditor(QObject* parent = nullptr);

    [[nodiscard]] double top() const noexcept { return top_; }
    [[nodiscard]] double threshold() const noexcept;
    [[nodiscard]] double ratio() const noexcept;
    [[nodiscard]] double thresholdX() const noexcept;
    [[nodiscard]] double thresholdY() const noexcept;
    [[nodiscard]] double ratioX() const noexcept;
    [[nodiscard]] double ratioY() const noexcept;
    [[nodiscard]] bool ratioHandle() const noexcept;
    [[nodiscard]] double reductionAtTop() const noexcept;
    [[nodiscard]] double makeup() const noexcept { return curve_.makeup(); }

    /// Where a level out stands up the display, 0 at the bottom, 1 at `top()`.
    Q_INVOKABLE [[nodiscard]] double yOf(double outputDb) const noexcept;
    Q_INVOKABLE [[nodiscard]] double xOf(double inputDb) const noexcept;
    /// What a steady level of `inputDb` comes out as, in dB, on the curve.
    Q_INVOKABLE [[nodiscard]] double outputAt(double inputDb) const noexcept;
    /// Where `decibels` stands on the history's scale, 0 at the bottom, 1 at the
    /// top: the one decibel scale of every display (DecibelScale).
    Q_INVOKABLE [[nodiscard]] static double levelShare(double decibels) noexcept;
    /// The levels the grid marks, in dB, up the output axis from the top.
    Q_INVOKABLE [[nodiscard]] QVariantList gridLevels() const;

    // ---- What the display draws (C++) -----------------------------------------
    /// The level out at each of CompressorLevels, in dB.
    [[nodiscard]] std::span<const float> output() const noexcept { return curve_.output(); }
    [[nodiscard]] const core::CompressorCurve& curve() const noexcept { return curve_; }

signals:
    void curveChanged();

protected:
    [[nodiscard]] bool hasHandle(int handle) const noexcept override {
        return handle == Threshold || handle == Ratio;
    }
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    /// The threshold follows x, the ratio y.
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    /// `steps` of a dB of threshold (`fine`, a tenth), or an eighth of an octave
    /// of ratio.
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override;

private:
    void refit();

    core::CompressorCurve curve_;
    double top_ = 0.0;
};

} // namespace ghostnote::app
