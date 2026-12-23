// SPDX-License-Identifier: AGPL-3.0-or-later
// The gesture every effect view's handles share (ADR-0413, ADR-0449, ADR-0450,
// ADR-0465): a value of the open effect dragged on a display (by pointer
// position or by a relative shift from where the drag began), heard at once
// through Player::previewEffect() (no song copied) and written once, as one
// "Change effect", when let go; the wheel and the arrows nudging it and
// settling into one step after they rest; Escape, or the press cancelled,
// giving it back. A view's editor says which parameter each handle moves and
// which value a position, a shift or a nudge means; this holds the rest.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "multiband_geometry.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectEditor;

/// `value` rounded to three significant figures (0 and non-finite unchanged).
[[nodiscard]] double threeFigures(double value) noexcept;

/// Shared gesture, preview, settle, sync, and range plumbing for all effect
/// display editors, both absolute-position (`HandleEditor`) and relative-shift
/// (`SaturationEditor`, `ReverbEditor`, `DelayEditor`).
class HandleEditorBase : public QObject {
    Q_OBJECT
    QML_ANONYMOUS
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the editor has an effect of this editor's kind open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;

    ~HandleEditorBase() override;
    HandleEditorBase(const HandleEditorBase&) = delete;
    HandleEditorBase& operator=(const HandleEditorBase&) = delete;
    HandleEditorBase(HandleEditorBase&&) = delete;
    HandleEditorBase& operator=(HandleEditorBase&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }

    /// The values as shown, in the order of the kind's parameters: the song's,
    /// or the gesture's; none while no effect of the kind is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }
    /// Bumped each time what the display draws changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

signals:
    void editorChanged();
    void activeChanged();

protected:
    HandleEditorBase(core::EffectKind kind, QObject* parent);

    /// Whether `handle` is one of this view's.
    [[nodiscard]] virtual bool hasHandle(int handle) const noexcept = 0;
    /// The place, in the kind's parameters, of the value `handle` moves.
    [[nodiscard]] virtual std::size_t parameterIndex(int handle) const noexcept = 0;
    /// The value the handle dragged to (x, y) means, within its range; none
    /// to leave it where it is.
    [[nodiscard]] virtual std::optional<double> valueAt(int handle, double x,
                                                        double y) const noexcept;
    /// The value the handle dragged by `shift` from `from` means, within its
    /// range; none to leave it where it is.
    [[nodiscard]] virtual std::optional<double> valueForShift(int handle, double from,
                                                              double shift) const noexcept;
    /// The value after `steps` notches from `value`.
    [[nodiscard]] virtual double nudged(int handle, double value, double steps,
                                        bool fine) const noexcept = 0;
    /// What the editor derives from `shown()` (a curve, a position) worked
    /// out again, and the view told: its own signal.
    virtual void shownChanged() = 0;
    /// Called when `EffectEditor::openChanged` fires, after any active gesture
    /// has been stopped and before `sync()`.
    virtual void effectOpened() {}
    /// Called inside `sync()` after `shown_` is refreshed from `values` and
    /// before an active gesture's previewed value is overlaid on `shown_`.
    virtual void beforeSync(std::span<const double> /*values*/) {}
    /// Called when a gesture begins on `handle` (before `emitHeldChanged()`).
    virtual void gestureStarted(int /*handle*/) {}
    /// Called when a gesture ends on `handle` (before `emitHeldChanged()`).
    virtual void gestureEnded(int /*handle*/) {}
    /// Emits the subclass's own `heldChanged()` signal (kept on the leaf class
    /// so `held` can be `int` on `HandleEditor` and `bool` on relative views).
    virtual void emitHeldChanged() = 0;

    [[nodiscard]] bool isHeld() const noexcept { return gesture_.has_value(); }
    [[nodiscard]] int heldHandle() const noexcept { return gesture_ ? gesture_->handle : -1; }
    [[nodiscard]] const core::EffectParameter& parameterSpec(std::size_t parameter) const noexcept;
    [[nodiscard]] double least(std::size_t parameter) const noexcept;
    [[nodiscard]] double most(std::size_t parameter) const noexcept;

    void sync();
    void grabHandle(int handle, bool replaceHeld = true);
    void moveTo(int handle, double x, double y);
    void moveBy(double shift);
    void releaseHandle(int handle);
    void releaseHeld();
    void cancelHandle(int handle);
    void cancelHeld();
    void nudgeHandle(int handle, double steps, bool fine);
    bool typeHandleValue(int handle, const QString& text);
    void commit();

private:
    struct Gesture {
        int handle = 0;
        double from = 0.0;
        double now = 0.0;
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void onOpen();
    /// Before an undo or a redo: what the pointer holds is given up, and what
    /// the wheel or the keys moved is kept.
    void onHistoryStepping();
    [[nodiscard]] std::span<const double> songValues() const;
    void show(double value);
    void stopGesture(bool endPreview);

    core::EffectKind kind_;
    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<double> shown_;
    std::optional<Gesture> gesture_;
    QTimer settle_;
    std::uint64_t version_ = 0;
};

/// The base of the editors of the compressor's, limiter's, transient shaper's,
/// utility's, multiband's and saturation-split views (QML: their own elements).
/// Positions are shares of the display, 0 to 1 across and down, so that QML
/// places the handles at any size.
class HandleEditor : public HandleEditorBase {
    Q_OBJECT
    QML_ANONYMOUS
    /// The handle held, or -1.
    Q_PROPERTY(int held READ held NOTIFY heldChanged)

public:
    [[nodiscard]] int held() const noexcept { return heldHandle(); }

    /// A handle pressed: a drag begins.
    Q_INVOKABLE void grab(int handle);
    /// The handle dragged to (x, y), shares of the display.
    Q_INVOKABLE void move(int handle, double x, double y);
    /// The handle let go: one undo step; nothing when it is where it was.
    Q_INVOKABLE void release(int handle);
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel(int handle);
    /// The wheel or the arrows on a handle: `steps` notches (`fine`, a tenth of
    /// each); one step once they rest kSettleMs.
    Q_INVOKABLE void nudge(int handle, double steps, bool fine);
    /// The value typed for a handle, as the parameter's units are written
    /// ("250", "2k", "A4" for a frequency): one undo step, within the
    /// parameter's range. False, nothing changed, when the text reads as no
    /// value or the handle is not one of this view's.
    Q_INVOKABLE bool typeValue(int handle, const QString& text);

signals:
    void heldChanged();

protected:
    HandleEditor(core::EffectKind kind, QObject* parent);

    /// The place, in the kind's parameters, of the value `handle` moves.
    [[nodiscard]] virtual std::size_t parameterOf(int handle) const noexcept = 0;

    [[nodiscard]] std::size_t parameterIndex(int handle) const noexcept override {
        return parameterOf(handle);
    }
    void emitHeldChanged() override { emit heldChanged(); }
};

/// The shared band-split overlay base of `SaturationSplitEditor` and
/// `MultibandEditor`: owns band count, split/crossover positions and spans,
/// hit-testing, selected band state, and logarithmic crossover drag/nudge math.
class BandSplitEditor : public HandleEditor {
    Q_OBJECT
    QML_ANONYMOUS
    /// How many bands the sound is split into; 0 while no effect is open.
    Q_PROPERTY(int bands READ bands NOTIFY bandsChanged)
    /// Where the splits stand across the display, as shares of its width.
    Q_PROPERTY(double lowX READ lowX NOTIFY bandsChanged)
    Q_PROPERTY(double highX READ highX NOTIFY bandsChanged)
    /// The band selected/shown on the display.
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)

public:
    static constexpr int kLowHandle = 0;
    static constexpr int kHighHandle = 1;

    [[nodiscard]] int bands() const noexcept;
    [[nodiscard]] double lowX() const noexcept;
    [[nodiscard]] double highX() const noexcept;
    [[nodiscard]] int selected() const noexcept { return selected_; }
    void setSelected(int band);

    /// The share of the width a band spans: where it begins and ends; 0 for a
    /// band the effect does not split off.
    Q_INVOKABLE [[nodiscard]] double bandLeft(int band) const noexcept;
    Q_INVOKABLE [[nodiscard]] double bandRight(int band) const noexcept;
    /// The band that holds the share `x` of the width.
    Q_INVOKABLE [[nodiscard]] int bandAt(double x) const noexcept;
    /// The place in the effect's parameters of the value `handle` moves,
    /// which the editor's formatValue() writes in its units; -1 for no such handle.
    Q_INVOKABLE [[nodiscard]] int placeOf(int handle) const noexcept;
    /// Where `frequency` stands across the display, as a share of its width.
    Q_INVOKABLE [[nodiscard]] static double frequencyShare(double frequency) noexcept;

    /// The bands as the display draws them (none when fewer than 2 bands).
    [[nodiscard]] BandSpans spans() const noexcept;

signals:
    void bandsChanged();
    void selectedChanged();

protected:
    BandSplitEditor(core::EffectKind kind, std::size_t lowParameter, std::size_t highParameter,
                    int initialSelected, bool clampSelectedToBands, QObject* parent);

    /// How many bands `values` splits into (never called with empty `values`).
    [[nodiscard]] virtual std::size_t bandCount(std::span<const double> values) const noexcept = 0;
    /// Emits the subclass's `curveChanged()` signal when shown values change.
    virtual void emitSplitChanged() = 0;

    [[nodiscard]] double lowFrequency() const noexcept;
    [[nodiscard]] double highFrequency() const noexcept;
    [[nodiscard]] bool hasCrossoverHandle(int handle) const noexcept;
    [[nodiscard]] std::size_t crossoverParameter(int handle) const noexcept;
    [[nodiscard]] double crossoverValueAt(int handle, double x) const noexcept;
    [[nodiscard]] double crossoverNudged(int handle, double value, double steps,
                                         bool fine) const noexcept;

    [[nodiscard]] bool hasHandle(int handle) const noexcept override;
    [[nodiscard]] std::size_t parameterOf(int handle) const noexcept override;
    [[nodiscard]] std::optional<double> valueAt(int handle, double x,
                                                double y) const noexcept override;
    [[nodiscard]] double nudged(int handle, double value, double steps,
                                bool fine) const noexcept override;
    void shownChanged() override;

private:
    std::size_t lowParameter_;
    std::size_t highParameter_;
    int selected_;
    bool clampSelectedToBands_;
};

} // namespace ghostnote::app
