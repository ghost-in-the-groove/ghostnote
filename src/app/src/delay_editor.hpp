// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay's full view as the window edits it (ADR-0413, ADR-0446): the
// repeats of a single sound, worked out by core (core::DelayRepeats) when a
// value they depend on or the tempo at the caret changes and kept until the
// next, over the beats of that tempo, and two handles: the first repeat, whose
// time is dragged (to a note value when the time follows the tempo), and the
// second, whose height is the feedback. Each is dragged as a knob is turned.
#pragma once

#include <ghostnote/core/delay_repeats.hpp>

#include "delay_geometry.hpp"
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

class EffectEditor;

/// The open delay of an EffectEditor, as its view shows and edits it. A handle
/// dragged is heard at once through Player::previewEffect() (a store on the
/// player, no song copied) and the song changes only when it is let go: one
/// "Change effect", as a knob turned is (ADR-0413, section 3). While it is
/// dragged the repeats are the gesture's, worked out again, and the display
/// keeps its span so that the pointer and the handle stay together. Positions
/// are shares of the display, 0 to 1 across and down, so that QML places a
/// handle at any size.
class DelayEditor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("effect_editor.hpp")
    Q_PROPERTY(
        ghostnote::app::EffectEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    /// Whether the chain's editor has a delay open.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    /// Whether a handle is held, and which (a Handle; -1 for none).
    /// Changes each time what the display draws does, so that a binding that
    /// asks where a handle stands is asked again.
    Q_PROPERTY(qulonglong version READ version NOTIFY curveChanged)
    Q_PROPERTY(bool held READ held NOTIFY heldChanged)
    Q_PROPERTY(int handle READ handle NOTIFY heldChanged)
    /// The seconds the display shows, and the seconds of a beat (a quarter
    /// note) at the tempo where the caret is, and how many beats are shown.
    Q_PROPERTY(double span READ span NOTIFY curveChanged)
    Q_PROPERTY(double beat READ beat NOTIFY curveChanged)
    Q_PROPERTY(int beats READ beats NOTIFY curveChanged)
    /// How many repeats are listed, and the seconds between them.
    Q_PROPERTY(int repeatCount READ repeatCount NOTIFY curveChanged)
    Q_PROPERTY(double seconds READ seconds NOTIFY curveChanged)
    /// Whether the time follows the tempo, whether the sound goes between the
    /// sides, and whether the cuts act.
    Q_PROPERTY(bool synced READ synced NOTIFY curveChanged)
    Q_PROPERTY(bool pingPong READ pingPong NOTIFY curveChanged)
    Q_PROPERTY(bool lowCut READ lowCut NOTIFY curveChanged)
    Q_PROPERTY(bool highCut READ highCut NOTIFY curveChanged)
    /// Whether more than the loop's gain and cuts shape the repeats: the
    /// character, the wow, the glide or the duck.
    Q_PROPERTY(bool coloured READ coloured NOTIFY curveChanged)

public:
    /// What the display is dragged by.
    enum Handle : std::uint8_t {
        Time,     ///< the first repeat: when it comes
        Feedback, ///< the second repeat: its height, the share of the first
    };
    Q_ENUM(Handle)

    /// How long after the wheel or a key stops a handle's move is one step.
    static constexpr int kSettleMs = 400;
    /// The decibels the whole of the display's height holds.
    static constexpr double kDecibelsUp = 66.0;
    /// The feedback below which a dragged feedback is none, in %, and where a
    /// drag from none starts from.
    static constexpr double kLeastFeedback = 1.0;
    /// A nudge's size: a time's share (the tenth of that when fine), a
    /// feedback's percent points (the tenth of that when fine).
    static constexpr double kNudgeTime = 0.01;
    static constexpr double kNudgePoints = 1.0;

    explicit DelayEditor(QObject* parent = nullptr);
    ~DelayEditor() override;
    DelayEditor(const DelayEditor&) = delete;
    DelayEditor& operator=(const DelayEditor&) = delete;
    DelayEditor(DelayEditor&&) = delete;
    DelayEditor& operator=(DelayEditor&&) = delete;

    [[nodiscard]] EffectEditor* editor() const noexcept;
    void setEditor(EffectEditor* editor);
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] bool held() const noexcept { return gesture_.has_value(); }
    [[nodiscard]] int handle() const noexcept {
        return gesture_ ? static_cast<int>(gesture_->handle) : -1;
    }
    [[nodiscard]] double span() const noexcept { return span_; }
    [[nodiscard]] double beat() const noexcept { return beat_; }
    [[nodiscard]] int beats() const noexcept;
    [[nodiscard]] int repeatCount() const noexcept {
        return static_cast<int>(repeats_.repeats().size());
    }
    [[nodiscard]] double seconds() const noexcept { return repeats_.seconds(); }
    [[nodiscard]] bool synced() const noexcept;
    [[nodiscard]] bool pingPong() const noexcept { return repeats_.pingPong(); }
    [[nodiscard]] bool lowCut() const noexcept { return repeats_.lowCut(); }
    [[nodiscard]] bool highCut() const noexcept { return repeats_.highCut(); }
    [[nodiscard]] bool coloured() const noexcept;

    // ---- What QML places -----------------------------------------------------------
    /// The parameter a handle sets as the effect numbers it: the time in ms or,
    /// when it follows the tempo, the note value (-1 for none).
    Q_INVOKABLE [[nodiscard]] int parameterOf(int handle) const noexcept;
    /// Its value in words as shown (the song's, or the gesture's).
    Q_INVOKABLE [[nodiscard]] QString textOf(int handle) const;
    /// Where it stands across the display and down it, 0 to 1.
    Q_INVOKABLE [[nodiscard]] double xOf(int handle) const noexcept;
    Q_INVOKABLE [[nodiscard]] double yOf(int handle) const noexcept;
    /// Where `decibels` stands down the display, 0 to 1; and where a time
    /// stands across.
    Q_INVOKABLE [[nodiscard]] static double yOfDecibels(double decibels) noexcept;
    Q_INVOKABLE [[nodiscard]] double xOfSeconds(double seconds) const noexcept;
    /// The level of repeat `n` (1 for the first) at the middle, in dB; -inf
    /// for none.
    Q_INVOKABLE [[nodiscard]] double levelOf(int n) const noexcept;
    /// The time of repeat `n` (1 for the first), in seconds.
    Q_INVOKABLE [[nodiscard]] double timeOf(int n) const noexcept;

    // ---- Gestures ------------------------------------------------------------------
    /// A handle pressed: a drag begins.
    Q_INVOKABLE void grab(int handle);
    /// The pointer moved `shift` of the display from where it was pressed (to
    /// the right for the time, down for the feedback): the value follows,
    /// the time snapping to a note value when it follows the tempo.
    Q_INVOKABLE void move(double shift);
    /// The handle let go: one undo step; nothing when it is where it was.
    Q_INVOKABLE void release();
    /// The gesture given up: the song's values heard and drawn again.
    Q_INVOKABLE void cancel();
    /// The wheel or the arrows on a handle: `steps` (right and up raise a
    /// value, `fine` a tenth of a step); one step once they rest kSettleMs.
    Q_INVOKABLE void nudge(int handle, double steps, bool fine);

    // ---- What the display draws (C++) ------------------------------------------------
    [[nodiscard]] std::span<const core::DelayRepeat> repeats() const noexcept {
        return repeats_.repeats();
    }
    /// The axes at a display `width` by `height`.
    [[nodiscard]] RepeatAxes axes(double width, double height) const noexcept {
        return {.width = width, .height = height, .span = span_, .beat = beat_};
    }
    /// Bumped each time what is drawn changes.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    /// The values as shown, in the order of core::DelayParameter; none while
    /// no delay is open.
    [[nodiscard]] std::span<const double> shown() const noexcept { return shown_; }

signals:
    void editorChanged();
    void activeChanged();
    void curveChanged();
    void heldChanged();

private:
    struct Gesture {
        Handle handle = Time;
        double from = 0.0;     // the parameter's value when it was grabbed
        double now = 0.0;      // and now
        double seconds = 0.0;  // the time in seconds when it was grabbed
        bool settling = false; // the wheel or keys: committed once they rest
    };

    void onOpen();
    void sync();
    void work();
    [[nodiscard]] std::span<const double> songValues() const;
    /// The time's parameter value for `seconds`: its ms, or the note value
    /// nearest to it when it follows the tempo.
    [[nodiscard]] double timeValueFor(double seconds) const noexcept;
    void show(double value);
    void commit();

    QPointer<EffectEditor> editor_;
    std::vector<QMetaObject::Connection> connections_;
    bool active_ = false;
    std::vector<double> shown_;
    core::DelayRepeats repeats_;
    double whole_ = 2.0; // the seconds a whole note lasts at the caret
    double beat_ = 0.5;
    double span_ = 2.0;
    std::optional<double> frozenSpan_; // the span kept while a handle is held
    std::optional<Gesture> gesture_;
    QTimer settle_;
    std::uint64_t version_ = 0;
};

} // namespace ghostnote::app
