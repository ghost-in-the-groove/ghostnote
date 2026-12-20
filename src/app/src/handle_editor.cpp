// SPDX-License-Identifier: AGPL-3.0-or-later
#include "handle_editor.hpp"

#include "effect_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

double threeFigures(double value) noexcept {
    if (value <= 0.0) {
        return value;
    }
    const double scale = std::pow(10.0, std::floor(std::log10(value)) - 2.0);
    return std::round(value / scale) * scale;
}

HandleEditor::HandleEditor(core::EffectKind kind, QObject* parent) : QObject(parent), kind_(kind) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

HandleEditor::~HandleEditor() = default;

EffectEditor* HandleEditor::editor() const noexcept {
    return editor_;
}

void HandleEditor::setEditor(EffectEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    if (gesture_) {
        cancel(gesture_->handle);
    }
    editor_ = editor;
    if (editor_) {
        connections_.push_back(
            connect(editor_, &EffectEditor::openChanged, this, &HandleEditor::sync));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &HandleEditor::sync));
    }
    emit editorChanged();
    sync();
}

std::span<const double> HandleEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != kind_) {
        return {};
    }
    return effect->values;
}

double HandleEditor::least(std::size_t parameter) const noexcept {
    return core::effectParameters(kind_)[parameter].min;
}

double HandleEditor::most(std::size_t parameter) const noexcept {
    return core::effectParameters(kind_)[parameter].max;
}

void HandleEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its effect.
        if (gesture_) {
            gesture_.reset();
            settle_.stop();
            emit heldChanged();
        }
        shown_.clear();
        ++version_;
        shownChanged();
        return;
    }
    shown_.assign(values.begin(), values.end());
    if (gesture_) {
        shown_[parameterOf(gesture_->handle)] = gesture_->now;
    }
    ++version_;
    shownChanged();
}

void HandleEditor::grab(int handle) {
    if (shown_.empty() || !hasHandle(handle)) {
        return;
    }
    if (gesture_) {
        if (gesture_->handle == handle) {
            return;
        }
        commit(); // another handle: the first is let go
    }
    const double now = shown_[parameterOf(handle)];
    gesture_ = Gesture{.handle = handle, .from = now, .now = now};
    emit heldChanged();
}

void HandleEditor::show(double value) {
    if (!gesture_ || !editor_) {
        return;
    }
    gesture_->now = value;
    shown_[parameterOf(gesture_->handle)] = value;
    // Heard at once: a store on the player, the song untouched.
    static_cast<void>(editor_->preview(static_cast<int>(parameterOf(gesture_->handle)), value));
    ++version_;
    shownChanged();
}

void HandleEditor::move(int handle, double x, double y) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    if (const std::optional<double> value = valueAt(handle, x, y)) {
        show(*value);
    }
}

void HandleEditor::commit() {
    if (!gesture_ || !editor_) {
        gesture_.reset();
        return;
    }
    const Gesture done = *gesture_;
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (done.now != done.from) {
        editor_->commit(static_cast<int>(parameterOf(done.handle)), done.now);
    } else {
        editor_->endPreview(static_cast<int>(parameterOf(done.handle)));
    }
    sync();
}

void HandleEditor::release(int handle) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    commit();
}

void HandleEditor::cancel(int handle) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    const int parameter = static_cast<int>(parameterOf(handle));
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (editor_) {
        editor_->endPreview(parameter);
    }
    sync();
}

void HandleEditor::nudge(int handle, double steps, bool fine) {
    grab(handle);
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    gesture_->settling = true;
    show(nudged(handle, gesture_->now, steps, fine));
    settle_.start();
}

bool HandleEditor::typeValue(int handle, const QString& text) {
    if (!editor_ || shown_.empty() || !hasHandle(handle)) {
        return false;
    }
    const std::size_t parameter = parameterOf(handle);
    const double typed = editor_->parseValue(static_cast<int>(parameter), text);
    if (std::isnan(typed)) {
        return false;
    }
    if (gesture_) {
        commit(); // what was being dragged is let go first
    }
    grab(handle);
    show(std::clamp(typed, least(parameter), most(parameter)));
    commit();
    return true;
}

} // namespace ghostnote::app
