// SPDX-License-Identifier: AGPL-3.0-or-later
// The gesture every effect view's handles share (ADR-0413, ADR-0449): a value
// of the open effect dragged on a display, heard at once through
// Player::previewEffect() (no song copied) and written once, as one
// "Change effect", when let go; the wheel and the arrows nudging it and
// settling into one step after they rest; Escape, or the press cancelled,
// giving it back. A view's editor says which parameter each handle moves and
// which value a position or a nudge means; this holds the rest.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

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

/// `value` rounded to three significant figures, as a frequency is typed.
[[nodiscard]] double threeFigures(double value) noexcept;

/// The base of the editors of the limiter's, the transient shaper's and the
/// utility's views (QML: their own elements). Positions are shares of the
/// display, 0 to 1 across and down, so that QML places the handles at any size.
class HandleEditor : public QObject {
    Q_OBJECT
    QML_ANONYMOUS
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the editor has an effect of this editor's kind open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    /// The handle held, or -1.
    Q_PROPERTY(int held READ held NOTIFY heldChanged)

public:
    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;

    ~HandleEditor() override;
    HandleEditor(const HandleEditor&) = delete;
    HandleEditor& operator=(const HandleEditor&) = delete;
    HandleEditor(HandleEditor&&) = delete;
    HandleEditor& operator=(HandleEditor&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] int held() const noexcept { return gesture_ ? gesture_->handle : -1; }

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

    /// The values as shown, in the order of the kind's parameters: the song's,
    /// or the gesture's; none while no effect of the kind is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }
    /// Bumped each time what the display draws changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

signals:
    void editorChanged();
    void activeChanged();
    void heldChanged();

protected:
    HandleEditor(core::EffectKind kind, QObject* parent);

    /// Whether `handle` is one of this view's.
    [[nodiscard]] virtual bool hasHandle(int handle) const noexcept = 0;
    /// The place, in the kind's parameters, of the value `handle` moves.
    [[nodiscard]] virtual std::size_t parameterOf(int handle) const noexcept = 0;
    /// The value the handle dragged to (x, y) means, within its range; none
    /// to leave it where it is.
    [[nodiscard]] virtual std::optional<double> valueAt(int handle, double x,
                                                        double y) const noexcept = 0;
    /// The value after `steps` notches from `value`.
    [[nodiscard]] virtual double nudged(int handle, double value, double steps,
                                        bool fine) const noexcept = 0;
    /// What the editor derives from `shown()` (a curve, a position) worked
    /// out again, and the view told: its own signal.
    virtual void shownChanged() = 0;

    /// The effect's range of `parameter`, as core has it.
    [[nodiscard]] double least(std::size_t parameter) const noexcept;
    [[nodiscard]] double most(std::size_t parameter) const noexcept;

private:
    struct Gesture {
        int handle = 0;
        double from = 0.0;
        double now = 0.0;
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void sync();
    [[nodiscard]] std::span<const double> songValues() const;
    void show(double value);
    void commit();

    core::EffectKind kind_;
    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<double> shown_;
    std::optional<Gesture> gesture_;
    QTimer settle_;
    std::uint64_t version_ = 0;
};

} // namespace ghostnote::app
