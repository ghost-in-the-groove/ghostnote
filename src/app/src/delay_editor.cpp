// SPDX-License-Identifier: AGPL-3.0-or-later
#include "delay_editor.hpp"

#include "decibel_scale.hpp"
#include "effect_editor.hpp"
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::DelayParameter;

const core::EffectParameter& specOf(std::size_t parameter) noexcept {
    return core::effectParameters(core::EffectKind::Delay)[parameter];
}

// The note values by their length, the shortest first (the list is by name
// and triplets and dotted notes interleave): each the place of a TempoSync
// other than Off.
std::array<int, 16> notesByLength() {
    std::array<int, 16> order{};
    std::iota(order.begin(), order.end(), 1);
    std::ranges::sort(order, {}, [](int note) {
        const std::optional<core::Fraction> length =
            core::tempoSyncLength(static_cast<core::TempoSync>(note));
        return length ? length->toDouble() : 0.0;
    });
    return order;
}

double noteSeconds(int note, double whole) noexcept {
    const std::optional<core::Fraction> length =
        core::tempoSyncLength(static_cast<core::TempoSync>(note));
    return length ? length->toDouble() * whole : 0.0;
}

} // namespace

DelayEditor::DelayEditor(QObject* parent) : QObject(parent) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

DelayEditor::~DelayEditor() = default;

EffectEditor* DelayEditor::editor() const noexcept {
    return editor_;
}

void DelayEditor::setEditor(EffectEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    if (gesture_) {
        cancel();
    }
    editor_ = editor;
    if (editor_) {
        connections_.push_back(
            connect(editor_, &EffectEditor::openChanged, this, &DelayEditor::onOpen));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &DelayEditor::sync));
    }
    emit editorChanged();
    onOpen();
}

std::span<const double> DelayEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != core::EffectKind::Delay) {
        return {};
    }
    return effect->values;
}

void DelayEditor::onOpen() {
    // Another effect: no gesture of the last.
    if (gesture_) {
        cancel();
    }
    sync();
}

bool DelayEditor::synced() const noexcept {
    return !shown_.empty() && shown_[P::kTimeNote] != 0.0;
}

bool DelayEditor::coloured() const noexcept {
    return !shown_.empty() &&
           (static_cast<core::DelayCharacter>(shown_[P::kCharacter]) !=
                core::DelayCharacter::Clean ||
            shown_[P::kWow] > 0.0 || shown_[P::kGlide] > 0.0 || shown_[P::kDuck] > 0.0);
}

int DelayEditor::beats() const noexcept {
    return beat_ > 0.0 ? static_cast<int>(std::lround(span_ / beat_)) : 0;
}

void DelayEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its delay.
        if (gesture_) {
            gesture_.reset();
            frozenSpan_.reset();
            settle_.stop();
            emit heldChanged();
        }
        shown_.clear();
        ++version_;
        emit curveChanged();
        return;
    }
    shown_.assign(values.begin(), values.end());
    if (gesture_) {
        shown_[static_cast<std::size_t>(parameterOf(gesture_->handle))] = gesture_->now;
    }
    work();
    ++version_;
    emit curveChanged();
}

// The repeats, worked out again by core only when a value they depend on or
// the tempo moved, and the span the display shows.
void DelayEditor::work() {
    whole_ = editor_ ? editor_->secondsPerWhole() : 2.0;
    beat_ = whole_ / 4.0;
    static_cast<void>(repeats_.take(shown_, whole_));
    const std::span<const core::DelayRepeat> list = repeats_.repeats();
    const double last = list.empty() ? 0.0 : list.back().seconds;
    const double needed = RepeatAxes::beatsFor(last, repeats_.seconds(), beat_) * beat_;
    span_ = frozenSpan_ ? *frozenSpan_ : needed;
}

int DelayEditor::parameterOf(int handle) const noexcept {
    switch (handle) {
    case Time:
        return static_cast<int>(synced() ? P::kTimeNote : P::kTime);
    case Feedback:
        return static_cast<int>(P::kFeedback);
    default:
        return -1;
    }
}

QString DelayEditor::textOf(int handle) const {
    const int parameter = parameterOf(handle);
    if (editor_ == nullptr || parameter < 0 || shown_.empty()) {
        return {};
    }
    return editor_->formatValue(parameter, shown_[static_cast<std::size_t>(parameter)]);
}

double DelayEditor::yOfDecibels(double decibels) noexcept {
    return RepeatAxes::yShare(decibels);
}

double DelayEditor::xOfSeconds(double seconds) const noexcept {
    return span_ > 0.0 ? std::clamp(seconds / span_, 0.0, 1.0) : 0.0;
}

double DelayEditor::levelOf(int n) const noexcept {
    const std::span<const core::DelayRepeat> list = repeats_.repeats();
    return n >= 1 && static_cast<std::size_t>(n) <= list.size()
               ? list[static_cast<std::size_t>(n) - 1].levelDb
               : -std::numeric_limits<double>::infinity();
}

double DelayEditor::timeOf(int n) const noexcept {
    return n >= 1 ? static_cast<double>(n) * repeats_.seconds() : 0.0;
}

double DelayEditor::xOf(int handle) const noexcept {
    return xOfSeconds(timeOf(handle == Feedback ? 2 : 1));
}

double DelayEditor::yOf(int handle) const noexcept {
    return yOfDecibels(levelOf(handle == Feedback ? 2 : 1));
}

// ---- Gestures ---------------------------------------------------------------

double DelayEditor::timeValueFor(double seconds) const noexcept {
    if (synced()) {
        int nearest = 1;
        double least = std::numeric_limits<double>::infinity();
        for (const int note : notesByLength()) {
            const double gap = std::abs(noteSeconds(note, whole_) - seconds);
            if (gap < least) {
                least = gap;
                nearest = note;
            }
        }
        return nearest;
    }
    const core::EffectParameter& spec = specOf(P::kTime);
    return std::clamp(std::round(seconds * 1000.0), spec.min, spec.max);
}

void DelayEditor::grab(int handle) {
    if (shown_.empty() || gesture_ || parameterOf(handle) < 0) {
        return;
    }
    const double now = shown_[static_cast<std::size_t>(parameterOf(handle))];
    gesture_ = Gesture{.handle = static_cast<Handle>(handle),
                       .from = now,
                       .now = now,
                       .seconds = repeats_.seconds()};
    frozenSpan_ = span_;
    emit heldChanged();
}

void DelayEditor::show(double value) {
    if (!gesture_ || !editor_) {
        return;
    }
    const int parameter = parameterOf(gesture_->handle);
    gesture_->now = value;
    shown_[static_cast<std::size_t>(parameter)] = value;
    // Heard at once: a store on the player, the song untouched.
    static_cast<void>(editor_->preview(parameter, value));
    work();
    ++version_;
    emit curveChanged();
}

void DelayEditor::move(double shift) {
    if (!gesture_) {
        return;
    }
    if (gesture_->handle == Time) {
        show(timeValueFor(gesture_->seconds + (shift * span_)));
        return;
    }
    // Down is less: the second repeat's level, a share of the first's.
    const double from = std::max(gesture_->from, kLeastFeedback);
    const double wanted = from * std::pow(10.0, -shift * kDecibelsUp / 20.0);
    const core::EffectParameter& spec = specOf(P::kFeedback);
    show(wanted < kLeastFeedback ? 0.0
                                 : std::clamp(std::round(wanted * 10.0) / 10.0, 0.0, spec.max));
}

void DelayEditor::commit() {
    if (!gesture_ || !editor_) {
        gesture_.reset();
        frozenSpan_.reset();
        return;
    }
    const Gesture done = *gesture_;
    const int parameter = parameterOf(done.handle);
    gesture_.reset();
    frozenSpan_.reset();
    settle_.stop();
    emit heldChanged();
    if (done.now != done.from) {
        editor_->commit(parameter, done.now);
    } else {
        editor_->endPreview(parameter);
    }
    sync();
}

void DelayEditor::release() {
    if (gesture_) {
        commit();
    }
}

void DelayEditor::cancel() {
    if (!gesture_) {
        return;
    }
    const int parameter = parameterOf(gesture_->handle);
    gesture_.reset();
    frozenSpan_.reset();
    settle_.stop();
    emit heldChanged();
    if (editor_) {
        editor_->endPreview(parameter);
    }
    sync();
}

void DelayEditor::nudge(int handle, double steps, bool fine) {
    if (gesture_ && static_cast<int>(gesture_->handle) != handle) {
        commit(); // another handle's keys: the last is let go
    }
    grab(handle);
    if (!gesture_ || steps == 0.0) {
        return;
    }
    const double scale = fine ? 0.1 : 1.0;
    double value = gesture_->now;
    if (handle == Feedback) {
        const core::EffectParameter& spec = specOf(P::kFeedback);
        value = std::clamp(std::round((value + (steps * kNudgePoints * scale)) * 10.0) / 10.0,
                           spec.min, spec.max);
    } else if (synced()) {
        // The next longer or shorter note value, as many as the steps say.
        const std::array<int, 16> order = notesByLength();
        const auto at = std::ranges::find(order, static_cast<int>(value));
        const auto place = static_cast<long>(at - order.begin());
        const long moved = std::lround(steps);
        const long wanted = std::clamp(place + (moved != 0 ? moved : (steps > 0.0 ? 1 : -1)), 0L,
                                       static_cast<long>(order.size()) - 1);
        value = order[static_cast<std::size_t>(wanted)];
    } else {
        const core::EffectParameter& spec = specOf(P::kTime);
        const double asked = std::round(value * (1.0 + (steps * kNudgeTime * scale)));
        // A step too small for a whole ms is one ms.
        const double next = asked != value ? asked : value + (steps > 0.0 ? 1.0 : -1.0);
        value = std::clamp(next, spec.min, spec.max);
    }
    gesture_->settling = true;
    show(value);
    settle_.start();
}

} // namespace ghostnote::app
