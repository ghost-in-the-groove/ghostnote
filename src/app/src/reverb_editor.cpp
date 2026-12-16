// SPDX-License-Identifier: AGPL-3.0-or-later
#include "reverb_editor.hpp"

#include <ghostnote/audio/reverb.hpp>

#include "effect_editor.hpp"
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::ReverbParameter;

// The values the curve depends on, then the tail's: the type, the space, the
// decay and its two shares, the crossovers, and the pre-delay in seconds.
constexpr std::array<std::size_t, 7> kCurveValues{P::kType,         P::kSpace,     P::kDecay,
                                                  P::kLowDecay,     P::kHighDecay, P::kLowCrossover,
                                                  P::kHighCrossover};

// `value` to three significant figures.
double roundedTo3(double value) noexcept {
    if (value == 0.0 || !std::isfinite(value)) {
        return value;
    }
    const double unit = std::pow(10.0, std::floor(std::log10(std::abs(value))) - 2.0);
    return std::round(value / unit) * unit;
}

// One unit of the last of three significant figures of `value`.
double unitOf(double value) noexcept {
    return std::pow(10.0, std::floor(std::log10(std::max(std::abs(value), 1e-9))) - 2.0);
}

const core::EffectParameter& specOf(int parameter) noexcept {
    return core::effectParameters(core::EffectKind::Reverb)[static_cast<std::size_t>(parameter)];
}

} // namespace

ReverbEditor::ReverbEditor(QObject* parent)
    : QObject(parent), effect_(core::Effect::of(core::EffectKind::Reverb)) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

ReverbEditor::~ReverbEditor() = default;

EffectEditor* ReverbEditor::editor() const noexcept {
    return editor_;
}

void ReverbEditor::setEditor(EffectEditor* editor) {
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
            connect(editor_, &EffectEditor::openChanged, this, &ReverbEditor::onOpen));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &ReverbEditor::sync));
    }
    emit editorChanged();
    onOpen();
}

std::span<const double> ReverbEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != core::EffectKind::Reverb) {
        return {};
    }
    return effect->values;
}

void ReverbEditor::onOpen() {
    // Another effect: no gesture of the last.
    if (gesture_) {
        cancel();
    }
    sync();
}

bool ReverbEditor::preDelaySynced() const noexcept {
    return !shown_.empty() && shown_[P::kPreDelayNote] != 0.0;
}

void ReverbEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its reverb.
        if (gesture_) {
            gesture_.reset();
            settle_.stop();
            emit heldChanged();
        }
        shown_.clear();
        primed_ = false;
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

// The curve and the tail, worked out again only when a value they depend on
// (or the tempo, for a pre-delay in note values) is not what they were worked
// out from.
void ReverbEditor::work() {
    std::array<double, 8> now{};
    for (std::size_t i = 0; i < kCurveValues.size(); ++i) {
        now[i] = shown_[kCurveValues[i]];
    }
    const double whole = editor_ ? editor_->secondsPerWhole() : 2.0;
    now[kCurveValues.size()] = whole;
    effect_.values.assign(shown_.begin(), shown_.end());
    preDelay_ = audio::reverbPreDelay(effect_, whole);
    // The curve is kept when only the pre-delay or the tempo moved.
    const bool curveMoved =
        !primed_ || !std::ranges::equal(std::span(now).first(kCurveValues.size()),
                                        std::span(worked_).first(kCurveValues.size()));
    if (curveMoved) {
        ++curvesWorked_;
        std::array<double, kDecayPoints + kBandHz.size()> frequencies{};
        for (std::size_t i = 0; i < kDecayPoints; ++i) {
            frequencies[i] = decayPointHz(i);
        }
        std::ranges::copy(kBandHz, frequencies.begin() + kDecayPoints);
        std::array<double, kDecayPoints + kBandHz.size()> seconds{};
        audio::reverbDecayCurve(effect_, kRate, frequencies, seconds);
        for (std::size_t i = 0; i < kDecayPoints; ++i) {
            curve_[i] = static_cast<float>(seconds[i]);
        }
        for (std::size_t i = 0; i < bands_.size(); ++i) {
            bands_[i] = seconds[kDecayPoints + i];
        }
    }
    worked_ = now;
    primed_ = true;
    tailSpan_ = TailAxes::spanFor(preDelay_ + *std::ranges::max_element(bands_));
}

int ReverbEditor::parameterOf(int handle) noexcept {
    switch (handle) {
    case Decay:
        return static_cast<int>(P::kDecay);
    case LowDecay:
        return static_cast<int>(P::kLowDecay);
    case HighDecay:
        return static_cast<int>(P::kHighDecay);
    case LowCrossover:
        return static_cast<int>(P::kLowCrossover);
    case HighCrossover:
        return static_cast<int>(P::kHighCrossover);
    default:
        return -1;
    }
}

double ReverbEditor::valueOf(int handle) const noexcept {
    const int parameter = parameterOf(handle);
    return shown_.empty() || parameter < 0 ? 0.0 : shown_[static_cast<std::size_t>(parameter)];
}

QString ReverbEditor::textOf(int handle) const {
    const int parameter = parameterOf(handle);
    return editor_ == nullptr || parameter < 0 ? QString()
                                               : editor_->formatValue(parameter, valueOf(handle));
}

std::array<double, 2> ReverbEditor::crossovers() const noexcept {
    return shown_.empty()
               ? std::array<double, 2>{250.0, 4000.0}
               : std::array<double, 2>{shown_[P::kLowCrossover], shown_[P::kHighCrossover]};
}

double ReverbEditor::xOfHz(double hz) noexcept {
    return DecayAxes::xShare(hz);
}

double ReverbEditor::yOfSeconds(double seconds) noexcept {
    return DecayAxes::yShare(seconds);
}

double ReverbEditor::tailX(double seconds) const noexcept {
    return tailSpan_ > 0.0 ? std::clamp(seconds / tailSpan_, 0.0, 1.0) : 0.0;
}

double ReverbEditor::tailY(double decibels) noexcept {
    return TailAxes::yShare(decibels);
}

double ReverbEditor::decayAt(double hz) const noexcept {
    // On the curve, between its points, straight along the log axes.
    const double share = DecayAxes::xShare(hz) * static_cast<double>(kDecayPoints - 1);
    const auto i = std::min(static_cast<std::size_t>(share), kDecayPoints - 2);
    const double t = share - static_cast<double>(i);
    const double a = static_cast<double>(curve_[i]);
    const double b = static_cast<double>(curve_[i + 1]);
    return a > 0.0 && b > 0.0 ? std::exp(std::log(a) + (t * (std::log(b) - std::log(a)))) : a;
}

double ReverbEditor::bandSeconds(int band) const noexcept {
    return band >= 0 && band < 3 ? bands_[static_cast<std::size_t>(band)] : 0.0;
}

double ReverbEditor::xOf(int handle) const noexcept {
    switch (handle) {
    case Decay:
        return xOfHz(std::sqrt(crossovers()[0] * crossovers()[1]));
    case LowDecay:
        return xOfHz(kLowHandleHz);
    case HighDecay:
        return xOfHz(kHighHandleHz);
    case LowCrossover:
        return xOfHz(crossovers()[0]);
    case HighCrossover:
        return xOfHz(crossovers()[1]);
    default:
        return 0.0;
    }
}

double ReverbEditor::yOf(int handle) const noexcept {
    return yOfSeconds(decayAt(DecayAxes::hzAt(xOf(handle))));
}

// ---- Gestures ---------------------------------------------------------------

double ReverbEditor::valueFor(int handle, double from, double shift) noexcept {
    const core::EffectParameter& spec = specOf(parameterOf(handle));
    const bool across = handle == LowCrossover || handle == HighCrossover;
    // Down is less for the decays, to the right is more for the crossovers.
    const double decades =
        across ? shift * DecayAxes::decadesAcross() : -shift * DecayAxes::decadesUp();
    const double wanted = from * std::pow(10.0, decades);
    return std::clamp(roundedTo3(wanted), spec.min, spec.max);
}

void ReverbEditor::grab(int handle) {
    if (shown_.empty() || gesture_ || parameterOf(handle) < 0) {
        return;
    }
    const double now = valueOf(handle);
    gesture_ = Gesture{.handle = static_cast<Handle>(handle), .from = now, .now = now};
    emit heldChanged();
}

void ReverbEditor::show(double value) {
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

void ReverbEditor::move(double shift) {
    if (!gesture_) {
        return;
    }
    show(valueFor(gesture_->handle, gesture_->from, shift));
}

void ReverbEditor::commit() {
    if (!gesture_ || !editor_) {
        gesture_.reset();
        return;
    }
    const Gesture done = *gesture_;
    const int parameter = parameterOf(done.handle);
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (done.now != done.from) {
        editor_->commit(parameter, done.now);
    } else {
        editor_->endPreview(parameter);
    }
    sync();
}

void ReverbEditor::release() {
    if (gesture_) {
        commit();
    }
}

void ReverbEditor::cancel() {
    if (!gesture_) {
        return;
    }
    const int parameter = parameterOf(gesture_->handle);
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (editor_) {
        editor_->endPreview(parameter);
    }
    sync();
}

void ReverbEditor::nudge(int handle, double steps, bool fine) {
    if (gesture_ && static_cast<int>(gesture_->handle) != handle) {
        commit(); // another handle's keys: the last is let go
    }
    grab(handle);
    if (!gesture_ || steps == 0.0) {
        return;
    }
    const bool across = handle == LowCrossover || handle == HighCrossover;
    // Up raises a decay, to the right raises a crossover.
    const double share = steps * (fine ? kNudgeFine : kNudge) * (across ? 1.0 : -1.0);
    double value = valueFor(handle, gesture_->now, share);
    const core::EffectParameter& spec = specOf(parameterOf(handle));
    if (value == gesture_->now) {
        // A step too small for three figures: one unit of the last.
        value = std::clamp(gesture_->now +
                               (steps > 0.0 ? unitOf(gesture_->now) : -unitOf(gesture_->now)),
                           spec.min, spec.max);
    }
    gesture_->settling = true;
    show(value);
    settle_.start();
}

} // namespace ghostnote::app
