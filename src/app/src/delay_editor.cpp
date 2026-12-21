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

DelayEditor::DelayEditor(QObject* parent) : HandleEditorBase(core::EffectKind::Delay, parent) {}

bool DelayEditor::synced() const noexcept {
    return !shown().empty() && shown()[P::kTimeNote] != 0.0;
}

bool DelayEditor::coloured() const noexcept {
    return !shown().empty() &&
           (static_cast<core::DelayCharacter>(shown()[P::kCharacter]) !=
                core::DelayCharacter::Clean ||
            shown()[P::kWow] > 0.0 || shown()[P::kGlide] > 0.0 || shown()[P::kDuck] > 0.0);
}

int DelayEditor::beats() const noexcept {
    return beat_ > 0.0 ? static_cast<int>(std::lround(span_ / beat_)) : 0;
}

void DelayEditor::shownChanged() {
    if (!shown().empty()) {
        work();
    }
    emit curveChanged();
}

// The repeats, worked out again by core only when a value they depend on or
// the tempo moved, and the span the display shows.
void DelayEditor::work() {
    whole_ = editor() ? editor()->secondsPerWhole() : 2.0;
    beat_ = whole_ / 4.0;
    static_cast<void>(repeats_.take(shown(), whole_));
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
    if (editor() == nullptr || parameter < 0 || shown().empty()) {
        return {};
    }
    return editor()->formatValue(parameter, shown()[static_cast<std::size_t>(parameter)]);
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
    const core::EffectParameter& spec = parameterSpec(P::kTime);
    return std::clamp(std::round(seconds * 1000.0), spec.min, spec.max);
}

void DelayEditor::grab(int handle) {
    grabHandle(handle, false);
}

void DelayEditor::move(double shift) {
    moveBy(shift);
}

void DelayEditor::release() {
    releaseHeld();
}

void DelayEditor::cancel() {
    cancelHeld();
}

void DelayEditor::nudge(int handle, double steps, bool fine) {
    nudgeHandle(handle, steps, fine);
}

void DelayEditor::gestureStarted(int /*handle*/) {
    grabbedSeconds_ = repeats_.seconds();
    frozenSpan_ = span_;
}

void DelayEditor::gestureEnded(int /*handle*/) {
    frozenSpan_.reset();
}

std::optional<double> DelayEditor::valueForShift(int handle, double from,
                                                 double shift) const noexcept {
    if (handle == Time) {
        return timeValueFor(grabbedSeconds_ + (shift * span_));
    }
    // Down is less: the second repeat's level, a share of the first's.
    const double base = std::max(from, kLeastFeedback);
    const double wanted = base * std::pow(10.0, -shift * kDecibelsUp / 20.0);
    return wanted < kLeastFeedback
               ? 0.0
               : std::clamp(std::round(wanted * 10.0) / 10.0, 0.0, most(P::kFeedback));
}

double DelayEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    const double scale = fine ? 0.1 : 1.0;
    if (handle == Feedback) {
        const core::EffectParameter& spec = parameterSpec(P::kFeedback);
        return std::clamp(std::round((value + (steps * kNudgePoints * scale)) * 10.0) / 10.0,
                          spec.min, spec.max);
    }
    if (synced()) {
        // The next longer or shorter note value, as many as the steps say.
        const std::array<int, 16> order = notesByLength();
        const auto at = std::ranges::find(order, static_cast<int>(value));
        const auto place = static_cast<long>(at - order.begin());
        const long moved = std::lround(steps);
        const long wanted = std::clamp(place + (moved != 0 ? moved : (steps > 0.0 ? 1 : -1)), 0L,
                                       static_cast<long>(order.size()) - 1);
        return order[static_cast<std::size_t>(wanted)];
    }
    const core::EffectParameter& spec = parameterSpec(P::kTime);
    const double asked = std::round(value * (1.0 + (steps * kNudgeTime * scale)));
    // A step too small for a whole ms is one ms.
    const double next = asked != value ? asked : value + (steps > 0.0 ? 1.0 : -1.0);
    return std::clamp(next, spec.min, spec.max);
}

} // namespace ghostnote::app
