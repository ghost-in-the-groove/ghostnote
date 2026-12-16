// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's full view as the window edits it (ADR-0413, ADR-0446): the
// seconds its tail takes to fall 60 dB at each frequency, worked out by the
// processor's own design (audio::reverbDecayCurve()) when a value the curve
// depends on changes and kept until the next, the tail as three lines after
// the pre-delay, and five handles on the curve: the decay, the lows' and the
// highs' share of it, and the two frequencies where they meet the middle.
// Each is dragged as a knob is turned.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "reverb_geometry.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectEditor;

/// The open reverb of an EffectEditor, as its view shows and edits it. A handle
/// dragged is heard at once through Player::previewEffect() (a store on the
/// player, no song copied) and the song changes only when it is let go: one
/// "Change effect", as a knob turned is (ADR-0413, section 3). While it is
/// dragged the curve is the gesture's, worked out again. Positions are shares
/// of the display, 0 to 1 across and down, so that QML places a handle at any
/// size.
class ReverbEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the chain's editor has a reverb open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    /// Whether a handle is held, and which (a Handle; -1 for none).
    /// Changes each time what the display draws does, so that a binding that
    /// asks where a handle stands is asked again.
    Q_PROPERTY(qulonglong version READ version NOTIFY curveChanged)
    Q_PROPERTY(bool held READ held NOTIFY heldChanged)
    Q_PROPERTY(int handle READ handle NOTIFY heldChanged)
    /// The seconds before the tail begins, as the song's tempo makes them, and
    /// the seconds the tail's display shows.
    Q_PROPERTY(double preDelay READ preDelay NOTIFY curveChanged)
    Q_PROPERTY(double tailSpan READ tailSpan NOTIFY curveChanged)
    /// Whether the pre-delay follows the tempo.
    Q_PROPERTY(bool preDelaySynced READ preDelaySynced NOTIFY curveChanged)

public:
    /// What the curve is dragged by.
    enum Handle : std::uint8_t {
        Decay,         ///< the middle's seconds, at the frequency between the crossovers
        LowDecay,      ///< the lows' share of it, at the left of the display
        HighDecay,     ///< the highs' share of it, at the right
        LowCrossover,  ///< where the lows end
        HighCrossover, ///< where the highs begin
    };
    Q_ENUM(Handle)

    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;
    /// The sample rate the curve is worked out at: the curve hardly moves
    /// with it.
    static constexpr double kRate = 48000.0;
    /// The frequencies the lows' and the highs' handles stand at, in Hz.
    static constexpr double kLowHandleHz = 30.0;
    static constexpr double kHighHandleHz = 12000.0;
    /// The frequencies the tail's three lines are drawn for, in Hz.
    static constexpr std::array<double, 3> kBandHz{100.0, 1000.0, 8000.0};
    /// A nudge's size: this share of an axis, and of that when fine.
    static constexpr double kNudge = 0.01;
    static constexpr double kNudgeFine = 0.002;

    explicit ReverbEditor(QObject* parent = nullptr);
    ~ReverbEditor() override;
    ReverbEditor(const ReverbEditor&) = delete;
    ReverbEditor& operator=(const ReverbEditor&) = delete;
    ReverbEditor(ReverbEditor&&) = delete;
    ReverbEditor& operator=(ReverbEditor&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] bool held() const noexcept { return gesture_.has_value(); }
    [[nodiscard]] int handle() const noexcept {
        return gesture_ ? static_cast<int>(gesture_->handle) : -1;
    }
    [[nodiscard]] double preDelay() const noexcept { return preDelay_; }
    [[nodiscard]] double tailSpan() const noexcept { return tailSpan_; }
    [[nodiscard]] bool preDelaySynced() const noexcept;

    // ---- What QML places -----------------------------------------------------------
    /// The parameter a handle sets, as the effect numbers it (-1 for none).
    Q_INVOKABLE [[nodiscard]] static int parameterOf(int handle) noexcept;
    /// Its value as shown (the song's, or the gesture's), and in words.
    Q_INVOKABLE [[nodiscard]] double valueOf(int handle) const noexcept;
    Q_INVOKABLE [[nodiscard]] QString textOf(int handle) const;
    /// Where it stands across the curve's display and down it, 0 to 1.
    Q_INVOKABLE [[nodiscard]] double xOf(int handle) const noexcept;
    Q_INVOKABLE [[nodiscard]] double yOf(int handle) const noexcept;
    /// Where a frequency stands across, and a time in seconds stands down.
    Q_INVOKABLE [[nodiscard]] static double xOfHz(double hz) noexcept;
    Q_INVOKABLE [[nodiscard]] static double yOfSeconds(double seconds) noexcept;
    /// Where a time stands across the tail's display, and a level in dB down.
    Q_INVOKABLE [[nodiscard]] double tailX(double seconds) const noexcept;
    Q_INVOKABLE [[nodiscard]] static double tailY(double decibels) noexcept;
    /// The seconds the tail takes to fall 60 dB at `hz` (interpolated on the
    /// curve), and in tail line `band` (0 to 2, the lows to the highs).
    Q_INVOKABLE [[nodiscard]] double decayAt(double hz) const noexcept;
    Q_INVOKABLE [[nodiscard]] double bandSeconds(int band) const noexcept;

    // ---- Gestures ------------------------------------------------------------------
    /// A handle pressed: a drag begins.
    Q_INVOKABLE void grab(int handle);
    /// The pointer moved `shift` of the display from where it was pressed,
    /// down for the vertical handles and to the right for the crossovers: the
    /// value follows along the axis, three significant figures at a time.
    Q_INVOKABLE void move(double shift);
    /// The handle let go: one undo step; nothing when it is where it was.
    Q_INVOKABLE void release();
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel();
    /// The wheel or the arrows on a handle: `steps` of kNudge of its axis (up
    /// and right raise a value), kNudgeFine when `fine`; one step once they
    /// rest kSettleMs.
    Q_INVOKABLE void nudge(int handle, double steps, bool fine);

    // ---- What the displays draw (C++) -----------------------------------------------
    /// The seconds at each of the kDecayPoints frequencies.
    [[nodiscard]] std::span<const float> curve() const noexcept { return curve_; }
    /// The seconds of the tail's three lines.
    [[nodiscard]] std::span<const double> bands() const noexcept { return bands_; }
    /// The two crossovers as shown, in Hz.
    [[nodiscard]] std::array<double, 2> crossovers() const noexcept;
    /// Bumped each time what is drawn changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    /// How many times the curve has been worked out: not again for a value it
    /// does not depend on.
    [[nodiscard]] std::uint64_t worked() const noexcept { return curvesWorked_; }
    /// The values as shown, in the order of core::ReverbParameter; none while
    /// no reverb is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }

signals:
    void editorChanged();
    void activeChanged();
    void curveChanged();
    void heldChanged();

private:
    struct Gesture {
        Handle handle = Decay;
        double from = 0.0;
        double now = 0.0;
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void onOpen();
    void sync();
    void work();
    [[nodiscard]] std::span<const double> songValues() const;
    /// The value `handle` takes, `shift` of its axis from `from`, in range.
    [[nodiscard]] static double valueFor(int handle, double from, double shift) noexcept;
    void show(double value);
    void commit();

    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<double> shown_;
    core::Effect effect_;
    std::array<float, kDecayPoints> curve_{};
    std::array<double, 3> bands_{};
    std::array<double, 8> worked_{};
    bool primed_ = false;
    double preDelay_ = 0.0;
    double tailSpan_ = 1.0;
    std::optional<Gesture> gesture_;
    QTimer settle_;
    std::uint64_t version_ = 0;
    std::uint64_t curvesWorked_ = 0;
};

} // namespace ghostnote::app
