// SPDX-License-Identifier: AGPL-3.0-or-later
#include "compressor_editor.hpp"

#include "decibel_scale.hpp"
#include "effect_chain_editor.hpp"
#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::CompressorParameter;
using Levels = core::CompressorLevels;

constexpr double kInfinity = std::numeric_limits<double>::infinity();
// A ratio dragged past this is a limiter's; below one and a bit, none.
constexpr double kLimiterRatio = 30.0;
constexpr double kNoRatio = 1.05;
// A notch of the wheel or a key: an eighth of an octave of ratio.
constexpr double kNotchOctaves = 1.0 / 8.0;
// How much of a ratio's width the handle needs to stand above the knee, in dB.
constexpr double kHandleRoom = 0.5;

double toDb(double gain) noexcept {
    return 20.0 * std::log10(gain);
}

} // namespace

CompressorEditor::CompressorEditor(QObject* parent) : QObject(parent) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

CompressorEditor::~CompressorEditor() = default;

EffectChainEditor* CompressorEditor::editor() const noexcept {
    return editor_;
}

void CompressorEditor::setEditor(EffectChainEditor* editor) {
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
            connect(editor_, &EffectChainEditor::openChanged, this, &CompressorEditor::sync));
        connections_.push_back(
            connect(editor_, &EffectChainEditor::openValuesChanged, this, &CompressorEditor::sync));
    }
    emit editorChanged();
    sync();
}

std::span<const double> CompressorEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != core::EffectKind::Compressor) {
        return {};
    }
    return effect->values;
}

std::size_t CompressorEditor::parameterOf(int handle) noexcept {
    return handle == Ratio ? P::kRatio : P::kThreshold;
}

void CompressorEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its compressor.
        if (gesture_) {
            gesture_.reset();
            settle_.stop();
            emit heldChanged();
        }
        shown_.clear();
        top_ = 0.0;
        ++version_;
        emit curveChanged();
        return;
    }
    shown_.assign(values.begin(), values.end());
    if (gesture_) {
        shown_[parameterOf(gesture_->handle)] = gesture_->now;
    }
    static_cast<void>(curve_.take(shown_));
    refit();
    ++version_;
    emit curveChanged();
}

void CompressorEditor::refit() {
    if (shown_.empty()) {
        return;
    }
    // The highest the curve reaches, and where a ratio of 1 would put the full
    // scale: the handle dragged up must find room.
    double highest = 0.0;
    for (const float out : curve_.output()) {
        highest = std::max(highest, static_cast<double>(out));
    }
    const double mix = shown_[P::kMix] / 100.0;
    highest = std::max(highest, toDb((1.0 - mix) + (mix * std::pow(10.0, curve_.makeup() / 20.0))));
    const double needed = CompressorAxes::topFor(highest);
    top_ = gesture_ ? std::max(top_, needed) : needed;
}

double CompressorEditor::threshold() const noexcept {
    return shown_.empty() ? 0.0 : shown_[P::kThreshold];
}

double CompressorEditor::ratio() const noexcept {
    return shown_.empty() ? 1.0 : shown_[P::kRatio];
}

double CompressorEditor::xOf(double inputDb) const noexcept {
    return (inputDb - Levels::kLowest) / (Levels::kHighest - Levels::kLowest);
}

double CompressorEditor::yOf(double outputDb) const noexcept {
    return (top_ - outputDb) / (top_ - CompressorAxes::kBottom);
}

double CompressorEditor::outputAt(double inputDb) const noexcept {
    return curve_.outputAt(inputDb);
}

double CompressorEditor::thresholdX() const noexcept {
    return xOf(threshold());
}

double CompressorEditor::thresholdY() const noexcept {
    return shown_.empty() ? 1.0 : yOf(core::compressorOutput(shown_, threshold()));
}

double CompressorEditor::ratioX() const noexcept {
    return xOf(Levels::kHighest);
}

double CompressorEditor::ratioY() const noexcept {
    return shown_.empty() ? 1.0 : yOf(core::compressorOutput(shown_, Levels::kHighest));
}

bool CompressorEditor::ratioHandle() const noexcept {
    return !shown_.empty() && shown_[P::kMix] > 0.0 &&
           2.0 * (Levels::kHighest - curve_.curve().threshold) >
               curve_.curve().knee + (2.0 * kHandleRoom);
}

double CompressorEditor::reductionAtTop() const noexcept {
    return curve_.curve().reduction(Levels::kHighest);
}

double CompressorEditor::levelShare(double decibels) noexcept {
    return DecibelScale::share(decibels);
}

QVariantList CompressorEditor::gridLevels() const {
    QVariantList out;
    for (const double level : compressorGridLevels(top_)) {
        out.append(level);
    }
    return out;
}

// ---- Gestures ---------------------------------------------------------------

void CompressorEditor::grab(int handle) {
    if (shown_.empty() || (handle != Threshold && handle != Ratio)) {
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

void CompressorEditor::show(double value) {
    if (!gesture_ || !editor_) {
        return;
    }
    gesture_->now = value;
    shown_[parameterOf(gesture_->handle)] = value;
    // Heard at once: a store on the player, the song untouched.
    static_cast<void>(editor_->preview(static_cast<int>(parameterOf(gesture_->handle)), value));
    static_cast<void>(curve_.take(shown_));
    refit();
    ++version_;
    emit curveChanged();
}

void CompressorEditor::move(int handle, double x, double y) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    if (handle == Threshold) {
        const double level =
            Levels::kLowest + (std::clamp(x, 0.0, 1.0) * (Levels::kHighest - Levels::kLowest));
        show(std::round(level * 10.0) / 10.0);
        return;
    }
    const double wanted = top_ - (std::clamp(y, 0.0, 1.0) * (top_ - CompressorAxes::kBottom));
    // The ratio that puts the curve's right end there, with the rest as it is.
    const double ratio = core::compressorRatioFor(shown_, Levels::kHighest, wanted);
    if (std::isnan(ratio)) {
        return;
    }
    double value = ratio;
    if (value > kLimiterRatio) {
        value = kInfinity;
    } else if (value < kNoRatio) {
        value = 1.0;
    } else {
        value = std::round(value * (value < 10.0 ? 10.0 : 1.0)) / (value < 10.0 ? 10.0 : 1.0);
    }
    show(value);
}

void CompressorEditor::commit() {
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

void CompressorEditor::release(int handle) {
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    commit();
}

void CompressorEditor::cancel(int handle) {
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

void CompressorEditor::nudge(int handle, double steps, bool fine) {
    grab(handle);
    if (!gesture_ || gesture_->handle != handle) {
        return;
    }
    double value = gesture_->now;
    if (handle == Threshold) {
        value = std::clamp(std::round((value + (steps * (fine ? 0.1 : 1.0))) * 10.0) / 10.0,
                           Levels::kLowest, Levels::kHighest);
    } else {
        // From a limiter a step down comes back to the top of the range.
        const double from = std::isinf(value) ? kLimiterRatio : value;
        value = std::max(1.0, from * std::pow(2.0, steps * kNotchOctaves * (fine ? 0.1 : 1.0)));
        if (value > kLimiterRatio) {
            value = kInfinity;
        }
    }
    gesture_->settling = true;
    show(value);
    settle_.start();
}

} // namespace ghostnote::app
