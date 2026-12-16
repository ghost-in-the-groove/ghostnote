// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor's full view as the window edits it (ADR-0413, ADR-0442): its
// transfer curve worked out by core when a value changes and kept until the
// next, and two handles on it, the threshold and the ratio, dragged to set
// them as the knobs do.
#pragma once

#include <ghostnote/core/compressor_curve.hpp>

#include "compressor_geometry.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectChainEditor;

/// The open compressor of an EffectChainEditor, as its view shows and edits
/// it. A handle dragged is heard at once through Player::previewEffect() (a
/// store on the player, no song copied) and the song changes only when it is
/// let go: one "Change effect", as a knob turned is (ADR-0413, section 3).
/// While it is dragged the curve is the gesture's, worked out again by core;
/// positions are shares of the display, 0 to 1 across and down, so that QML
/// places the handles at any size.
class CompressorEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("effect_chain_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectChainEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the chain's editor has a compressor open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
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
    /// The handle held, or -1.
    Q_PROPERTY(int held READ held NOTIFY heldChanged)

public:
    enum Handle : int { Threshold = 0, Ratio = 1 };
    Q_ENUM(Handle)

    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;

    explicit CompressorEditor(QObject* parent = nullptr);
    ~CompressorEditor() override;
    CompressorEditor(const CompressorEditor&) = delete;
    CompressorEditor& operator=(const CompressorEditor&) = delete;
    CompressorEditor(CompressorEditor&&) = delete;
    CompressorEditor& operator=(CompressorEditor&&) = delete;

    [[nodiscard]] EffectChainEditor* editor() const noexcept;
    void setEditor(EffectChainEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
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
    [[nodiscard]] int held() const noexcept { return gesture_ ? gesture_->handle : -1; }

    // ---- Gestures (positions are shares of the display, 0 to 1) -------------

    /// A handle pressed: a drag begins.
    Q_INVOKABLE void grab(int handle);
    /// The handle dragged to (x, y): the threshold follows x, the ratio y.
    Q_INVOKABLE void move(int handle, double x, double y);
    /// The handle let go: one undo step; nothing when it is where it was.
    Q_INVOKABLE void release(int handle);
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel(int handle);
    /// The wheel or the arrows on a handle: `steps` of a dB of threshold
    /// (`fine`, a tenth), or an eighth of an octave of ratio; one step once
    /// they rest kSettleMs.
    Q_INVOKABLE void nudge(int handle, double steps, bool fine);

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
    /// Bumped each time what the display draws changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    [[nodiscard]] const core::CompressorCurve& curve() const noexcept { return curve_; }
    /// The values as shown, in the order of CompressorParameter; none while
    /// no compressor is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }

signals:
    void editorChanged();
    void activeChanged();
    void curveChanged();
    void heldChanged();

private:
    struct Gesture {
        int handle = 0;
        double from = 0.0;
        double now = 0.0;
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void sync();
    [[nodiscard]] std::span<const double> songValues() const;
    [[nodiscard]] static std::size_t parameterOf(int handle) noexcept;
    /// The handle's gesture drawn and heard as `value`.
    void show(double value);
    void commit();
    void refit();

    QPointer<EffectChainEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<double> shown_;
    core::CompressorCurve curve_;
    std::optional<Gesture> gesture_;
    QTimer settle_;
    double top_ = 0.0;
    std::uint64_t version_ = 0;
};

} // namespace ghostnote::app
