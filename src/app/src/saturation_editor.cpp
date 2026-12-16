// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_editor.hpp"

#include "effect_editor.hpp"
#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::SaturationParameter;

constexpr double kFloorDb = -120.0;

double sizeOf(double decibels) noexcept {
    return std::pow(10.0, decibels / 20.0);
}

} // namespace

SaturationEditor::SaturationEditor(QObject* parent) : QObject(parent) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

SaturationEditor::~SaturationEditor() = default;

EffectEditor* SaturationEditor::editor() const noexcept {
    return editor_;
}

void SaturationEditor::setEditor(EffectEditor* editor) {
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
            connect(editor_, &EffectEditor::openChanged, this, &SaturationEditor::onOpen));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &SaturationEditor::sync));
    }
    emit editorChanged();
    onOpen();
}

std::span<const double> SaturationEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != core::EffectKind::Saturation) {
        return {};
    }
    return effect->values;
}

void SaturationEditor::onOpen() {
    // Another effect: its middle band first, and no gesture of the last.
    if (gesture_) {
        cancel();
    }
    if (band_ != core::SaturationBand::Mid) {
        band_ = core::SaturationBand::Mid;
        emit bandChanged();
    }
    sync();
}

void SaturationEditor::setBand(int band) {
    const auto wanted = static_cast<core::SaturationBand>(std::clamp(band, 0, 2));
    if (wanted == band_) {
        return;
    }
    if (gesture_) {
        commit(); // the handle of the band shown is let go
    }
    band_ = wanted;
    emit bandChanged();
    sync();
}

int SaturationEditor::bands() const noexcept {
    return shown_.empty() ? 1 : static_cast<int>(core::saturationBands(shown_));
}

bool SaturationEditor::heard() const noexcept {
    return !shown_.empty() && core::saturationBandHeard(shown_, band_);
}

bool SaturationEditor::filtered() const noexcept {
    return !shown_.empty() && core::saturationFiltered(shown_, band_);
}

int SaturationEditor::driveParameter() const noexcept {
    return static_cast<int>(core::saturationDriveParameter(band_));
}

int SaturationEditor::styleParameter() const noexcept {
    return static_cast<int>(core::saturationStyleParameter(band_));
}

double SaturationEditor::drive() const noexcept {
    return shown_.empty() ? 0.0 : shown_[static_cast<std::size_t>(driveParameter())];
}

double SaturationEditor::style() const noexcept {
    return shown_.empty() ? 0.0 : shown_[static_cast<std::size_t>(styleParameter())];
}

void SaturationEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    if (!active) {
        // A gesture does not outlive its saturation.
        if (gesture_) {
            gesture_.reset();
            settle_.stop();
            emit heldChanged();
        }
        shown_.clear();
        top_ = 1.0;
        ++version_;
        emit curveChanged();
        return;
    }
    // A band the saturation no longer splits into goes back to the middle.
    if (static_cast<std::size_t>(band_) >= core::saturationBands(values) &&
        band_ != core::SaturationBand::Mid) {
        band_ = core::SaturationBand::Mid;
        emit bandChanged();
    }
    shown_.assign(values.begin(), values.end());
    if (gesture_) {
        shown_[static_cast<std::size_t>(driveParameter())] = gesture_->now;
    }
    static_cast<void>(curve_.take(shown_, band_));
    refit();
    takeHarmonics();
    ++version_;
    emit curveChanged();
}

void SaturationEditor::refit() {
    if (shown_.empty()) {
        return;
    }
    const double needed = SaturationAxes::topFor(curve_.highest());
    top_ = gesture_ ? std::max(top_, needed) : needed;
}

void SaturationEditor::takeHarmonics() {
    if (shown_.empty()) {
        return;
    }
    if (harmonics_.take(curve_.shape(), harmonicsDb_)) {
        ++harmonicsVersion_;
        emit harmonicsChanged();
    }
}

void SaturationEditor::setLevel(double decibels) {
    const bool live = std::isfinite(decibels) && decibels > kQuietDb;
    const double used =
        live ? std::min(std::round(decibels / kLevelStep) * kLevelStep, 12.0) : kReferenceDb;
    if (used == harmonicsDb_ && live == live_) {
        return;
    }
    harmonicsDb_ = used;
    live_ = live;
    if (shown_.empty() || !harmonics_.take(curve_.shape(), harmonicsDb_)) {
        emit harmonicsChanged(); // the level's caption, not the bars
        return;
    }
    ++harmonicsVersion_;
    emit harmonicsChanged();
}

double SaturationEditor::kneeDb() const noexcept {
    return shown_.empty() ? 0.0 : core::saturationKnee(curve_.shape());
}

double SaturationEditor::kneeSize() const noexcept {
    return std::min(1.0, sizeOf(kneeDb()));
}

double SaturationEditor::xOf(double input) noexcept {
    return (input + SaturationAxes::kInputTop) / (2.0 * SaturationAxes::kInputTop);
}

double SaturationEditor::yOf(double output) const noexcept {
    return (top_ - output) / (2.0 * top_);
}

double SaturationEditor::outputAt(double x) const noexcept {
    return shown_.empty() ? x : curve_.outputAt(x);
}

QVariantList SaturationEditor::gridOutputs() const {
    QVariantList out;
    for (const double level : saturationGridLevels(top_)) {
        out.append(-level); // from the top down
    }
    return out;
}

double SaturationEditor::harmonicLevel(int n) const noexcept {
    return n >= 1 ? static_cast<double>(harmonics_.level(static_cast<std::size_t>(n))) : kFloorDb;
}

// ---- Gestures ---------------------------------------------------------------

void SaturationEditor::grab() {
    if (shown_.empty() || gesture_) {
        return;
    }
    const double now = drive();
    gesture_ = Gesture{.from = now, .now = now};
    emit heldChanged();
}

void SaturationEditor::show(double driveDb) {
    if (!gesture_ || !editor_) {
        return;
    }
    gesture_->now = driveDb;
    shown_[static_cast<std::size_t>(driveParameter())] = driveDb;
    // Heard at once: a store on the player, the song untouched.
    static_cast<void>(editor_->preview(driveParameter(), driveDb));
    static_cast<void>(curve_.take(shown_, band_));
    refit();
    takeHarmonics();
    ++version_;
    emit curveChanged();
}

void SaturationEditor::move(double shift) {
    if (!gesture_) {
        return;
    }
    const double wanted = gesture_->from - (shift * kDriveDbPerHalfWidth);
    show(std::round(std::clamp(wanted, 0.0, core::kMostDriveDb) * 10.0) / 10.0);
}

void SaturationEditor::commit() {
    if (!gesture_ || !editor_) {
        gesture_.reset();
        return;
    }
    const Gesture done = *gesture_;
    const int parameter = driveParameter();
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

void SaturationEditor::release() {
    if (gesture_) {
        commit();
    }
}

void SaturationEditor::cancel() {
    if (!gesture_) {
        return;
    }
    const int parameter = driveParameter();
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (editor_) {
        editor_->endPreview(parameter);
    }
    sync();
}

void SaturationEditor::nudge(double steps, bool fine) {
    grab();
    if (!gesture_) {
        return;
    }
    const double value =
        std::clamp(std::round((gesture_->now + (steps * (fine ? 0.1 : 1.0))) * 10.0) / 10.0, 0.0,
                   core::kMostDriveDb);
    gesture_->settling = true;
    show(value);
    settle_.start();
}

} // namespace ghostnote::app
