// SPDX-License-Identifier: AGPL-3.0-or-later
#include "handle_editor.hpp"

#include "effect_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

double threeFigures(double value) noexcept {
    if (value == 0.0 || !std::isfinite(value)) {
        return value;
    }
    const double scale = std::pow(10.0, std::floor(std::log10(std::abs(value))) - 2.0);
    return std::round(value / scale) * scale;
}

HandleEditorBase::HandleEditorBase(core::EffectKind kind, QObject* parent)
    : QObject(parent), kind_(kind) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

HandleEditorBase::~HandleEditorBase() = default;

EffectEditor* HandleEditorBase::editor() const noexcept {
    return editor_;
}

void HandleEditorBase::setEditor(EffectEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    stopGesture(true);
    editor_ = editor;
    if (editor_) {
        connections_.push_back(
            connect(editor_, &EffectEditor::openChanged, this, &HandleEditorBase::onOpen));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &HandleEditorBase::sync));
        connections_.push_back(connect(editor_, &EffectEditor::historyStepping, this,
                                       &HandleEditorBase::onHistoryStepping));
    }
    emit editorChanged();
    onOpen();
}

std::optional<double> HandleEditorBase::valueAt(int /*handle*/, double /*x*/,
                                                double /*y*/) const noexcept {
    return std::nullopt;
}

std::optional<double> HandleEditorBase::valueForShift(int /*handle*/, double /*from*/,
                                                      double /*shift*/) const noexcept {
    return std::nullopt;
}

std::span<const double> HandleEditorBase::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != kind_) {
        return {};
    }
    return effect->values;
}

const core::EffectParameter& HandleEditorBase::parameterSpec(std::size_t parameter) const noexcept {
    return core::effectParameters(kind_)[parameter];
}

double HandleEditorBase::least(std::size_t parameter) const noexcept {
    return parameterSpec(parameter).min;
}

double HandleEditorBase::most(std::size_t parameter) const noexcept {
    return parameterSpec(parameter).max;
}

void HandleEditorBase::onOpen() {
    // Another effect: no gesture of the last.
    stopGesture(true);
    effectOpened();
    sync();
}

// What has not rested is kept first, so that it is what an undo takes back.
void HandleEditorBase::onHistoryStepping() {
    if (gesture_ && gesture_->settling) {
        commit();
    } else {
        cancelHeld();
    }
}

void HandleEditorBase::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its effect.
        stopGesture(false);
        shown_.clear();
        ++version_;
        shownChanged();
        return;
    }
    shown_.assign(values.begin(), values.end());
    beforeSync(values);
    if (gesture_) {
        shown_[parameterIndex(gesture_->handle)] = gesture_->now;
    }
    ++version_;
    shownChanged();
}

void HandleEditorBase::stopGesture(bool endPreview) {
    if (!gesture_) {
        return;
    }
    const int handle = gesture_->handle;
    const int parameter = static_cast<int>(parameterIndex(handle));
    gesture_.reset();
    settle_.stop();
    gestureEnded(handle);
    emitHeldChanged();
    if (endPreview && editor_) {
        editor_->endPreview(parameter);
    }
}

void HandleEditorBase::grabHandle(int handle, bool replaceHeld) {
    if (shown_.empty() || !hasHandle(handle)) {
        return;
    }
    if (gesture_) {
        if (gesture_->handle == handle) {
            // Held now: it no longer rests into a step under the hand.
            gesture_->settling = false;
            settle_.stop();
            return;
        }
        if (!replaceHeld) {
            return;
        }
        commit(); // another handle: the first is let go
    }
    const double now = shown_[parameterIndex(handle)];
    gesture_ = Gesture{.handle = handle, .from = now, .now = now};
    gestureStarted(handle);
    emitHeldChanged();
}

void HandleEditorBase::show(double value) {
    if (!gesture_ || !editor_) {
        return;
    }
    const int parameter = static_cast<int>(parameterIndex(gesture_->handle));
    gesture_->now = value;
    shown_[static_cast<std::size_t>(parameter)] = value;
    // Heard at once: a store on the player, the song untouched.
    static_cast<void>(editor_->preview(parameter, value));
    ++version_;
    shownChanged();
}

void HandleEditorBase::moveTo(int handle, double x, double y) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    if (const std::optional<double> value = valueAt(handle, x, y)) {
        show(*value);
    }
}

void HandleEditorBase::moveBy(double shift) {
    if (!gesture_) {
        return;
    }
    if (const std::optional<double> value =
            valueForShift(gesture_->handle, gesture_->from, shift)) {
        show(*value);
    }
}

void HandleEditorBase::commit() {
    if (!gesture_) {
        return;
    }
    if (!editor_) {
        stopGesture(false);
        return;
    }
    const Gesture done = *gesture_;
    const int parameter = static_cast<int>(parameterIndex(done.handle));
    gesture_.reset();
    settle_.stop();
    gestureEnded(done.handle);
    emitHeldChanged();
    if (done.now != done.from) {
        editor_->commit(parameter, done.now);
    } else {
        editor_->endPreview(parameter);
    }
    sync();
}

void HandleEditorBase::releaseHandle(int handle) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    commit();
}

void HandleEditorBase::releaseHeld() {
    if (gesture_) {
        commit();
    }
}

void HandleEditorBase::cancelHandle(int handle) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    stopGesture(true);
    sync();
}

void HandleEditorBase::cancelHeld() {
    if (!gesture_) {
        return;
    }
    stopGesture(true);
    sync();
}

void HandleEditorBase::nudgeHandle(int handle, double steps, bool fine) {
    if (steps == 0.0) {
        return;
    }
    grabHandle(handle, true);
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    gesture_->settling = true;
    show(nudged(handle, gesture_->now, steps, fine));
    settle_.start();
}

bool HandleEditorBase::typeHandleValue(int handle, const QString& text) {
    if (!editor_ || shown_.empty() || !hasHandle(handle)) {
        return false;
    }
    const std::size_t parameter = parameterIndex(handle);
    const double typed = editor_->parseValue(static_cast<int>(parameter), text);
    if (std::isnan(typed)) {
        return false;
    }
    if (gesture_) {
        commit(); // what was being dragged is let go first
    }
    grabHandle(handle, true);
    show(std::clamp(typed, least(parameter), most(parameter)));
    commit();
    return true;
}

// ---- HandleEditor -----------------------------------------------------------

HandleEditor::HandleEditor(core::EffectKind kind, QObject* parent)
    : HandleEditorBase(kind, parent) {}

void HandleEditor::grab(int handle) {
    grabHandle(handle, true);
}

void HandleEditor::move(int handle, double x, double y) {
    moveTo(handle, x, y);
}

void HandleEditor::release(int handle) {
    releaseHandle(handle);
}

void HandleEditor::cancel(int handle) {
    cancelHandle(handle);
}

void HandleEditor::nudge(int handle, double steps, bool fine) {
    nudgeHandle(handle, steps, fine);
}

bool HandleEditor::typeValue(int handle, const QString& text) {
    return typeHandleValue(handle, text);
}

// ---- BandSplitEditor --------------------------------------------------------

BandSplitEditor::BandSplitEditor(core::EffectKind kind, std::size_t lowParameter,
                                 std::size_t highParameter, int initialSelected,
                                 bool clampSelectedToBands, QObject* parent)
    : HandleEditor(kind, parent), lowParameter_(lowParameter), highParameter_(highParameter),
      selected_(initialSelected), clampSelectedToBands_(clampSelectedToBands) {}

int BandSplitEditor::bands() const noexcept {
    return shown().empty() ? 0 : static_cast<int>(bandCount(shown()));
}

double BandSplitEditor::lowFrequency() const noexcept {
    return shown().empty() ? 0.0 : shown()[lowParameter_];
}

double BandSplitEditor::highFrequency() const noexcept {
    return shown().empty() ? 0.0 : shown()[highParameter_];
}

double BandSplitEditor::lowX() const noexcept {
    return bands() < 2 ? 0.0 : spans().span[0].right;
}

double BandSplitEditor::highX() const noexcept {
    return bands() < 3 ? 0.0 : spans().span[1].right;
}

void BandSplitEditor::setSelected(int band) {
    const int highest = clampSelectedToBands_ ? std::max(bands(), 1) - 1 : 2;
    band = std::clamp(band, 0, highest);
    if (band != selected_) {
        selected_ = band;
        emit selectedChanged();
    }
}

double BandSplitEditor::bandLeft(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].left
               : 0.0;
}

double BandSplitEditor::bandRight(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].right
               : 0.0;
}

int BandSplitEditor::bandAt(double x) const noexcept {
    const BandSpans all = spans();
    return all.count == 0 ? 0 : static_cast<int>(all.bandAt(x));
}

int BandSplitEditor::placeOf(int handle) const noexcept {
    return hasHandle(handle) ? static_cast<int>(parameterOf(handle)) : -1;
}

double BandSplitEditor::frequencyShare(double frequency) noexcept {
    return bandAxes(1.0, 1.0).x(frequency);
}

BandSpans BandSplitEditor::spans() const noexcept {
    const int count = bands();
    return count < 2 ? BandSpans{}
                     : bandSpans(shown()[lowParameter_], shown()[highParameter_],
                                 static_cast<std::size_t>(count));
}

bool BandSplitEditor::hasCrossoverHandle(int handle) const noexcept {
    if (shown().empty() || handle < kLowHandle || handle > kHighHandle) {
        return false;
    }
    return bands() >= (handle == kLowHandle ? 2 : 3);
}

std::size_t BandSplitEditor::crossoverParameter(int handle) const noexcept {
    return handle == kHighHandle ? highParameter_ : lowParameter_;
}

double BandSplitEditor::crossoverValueAt(int handle, double x) const noexcept {
    const std::size_t parameter = crossoverParameter(handle);
    const double value = threeFigures(bandAxes(1.0, 1.0).frequencyAt(x));
    return std::clamp(value, least(parameter), most(parameter));
}

double BandSplitEditor::crossoverNudged(int handle, double value, double steps,
                                        bool fine) const noexcept {
    const std::size_t parameter = crossoverParameter(handle);
    // A notch is a semitone, a tenth of it with Shift; right goes up.
    const double next = threeFigures(value * std::pow(2.0, steps * (fine ? 0.1 : 1.0) / 12.0));
    return std::clamp(next, least(parameter), most(parameter));
}

bool BandSplitEditor::hasHandle(int handle) const noexcept {
    return hasCrossoverHandle(handle);
}

std::size_t BandSplitEditor::parameterOf(int handle) const noexcept {
    return crossoverParameter(handle);
}

std::optional<double> BandSplitEditor::valueAt(int handle, double x, double /*y*/) const noexcept {
    return crossoverValueAt(handle, x);
}

double BandSplitEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    return crossoverNudged(handle, value, steps, fine);
}

void BandSplitEditor::shownChanged() {
    if (clampSelectedToBands_) {
        const int count = std::max(bands(), 1);
        if (selected_ >= count) {
            selected_ = count - 1;
            emit selectedChanged();
        }
    }
    emit bandsChanged();
    emitSplitChanged();
}

} // namespace ghostnote::app
