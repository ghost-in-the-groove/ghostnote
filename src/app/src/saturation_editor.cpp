// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_editor.hpp"

#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

namespace {

constexpr double kFloorDb = -120.0;

double sizeOf(double decibels) noexcept {
    return std::pow(10.0, decibels / 20.0);
}

} // namespace

SaturationEditor::SaturationEditor(QObject* parent)
    : HandleEditorBase(core::EffectKind::Saturation, parent) {}

void SaturationEditor::effectOpened() {
    // Another effect: its middle band first.
    if (band_ != core::SaturationBand::Mid) {
        band_ = core::SaturationBand::Mid;
        emit bandChanged();
    }
}

void SaturationEditor::beforeSync(std::span<const double> values) {
    // A band the saturation no longer splits into goes back to the middle.
    if (static_cast<std::size_t>(band_) >= core::saturationBands(values) &&
        band_ != core::SaturationBand::Mid) {
        band_ = core::SaturationBand::Mid;
        emit bandChanged();
    }
}

void SaturationEditor::setBand(int band) {
    const auto wanted = static_cast<core::SaturationBand>(std::clamp(band, 0, 2));
    if (wanted == band_) {
        return;
    }
    if (isHeld()) {
        commit(); // the handle of the band shown is let go
    }
    band_ = wanted;
    emit bandChanged();
    sync();
}

int SaturationEditor::bands() const noexcept {
    return shown().empty() ? 1 : static_cast<int>(core::saturationBands(shown()));
}

bool SaturationEditor::heard() const noexcept {
    return !shown().empty() && core::saturationBandHeard(shown(), band_);
}

bool SaturationEditor::filtered() const noexcept {
    return !shown().empty() && core::saturationFiltered(shown(), band_);
}

int SaturationEditor::driveParameter() const noexcept {
    return static_cast<int>(core::saturationDriveParameter(band_));
}

int SaturationEditor::styleParameter() const noexcept {
    return static_cast<int>(core::saturationStyleParameter(band_));
}

std::size_t SaturationEditor::parameterIndex(int /*handle*/) const noexcept {
    return static_cast<std::size_t>(driveParameter());
}

double SaturationEditor::drive() const noexcept {
    return shown().empty() ? 0.0 : shown()[static_cast<std::size_t>(driveParameter())];
}

double SaturationEditor::style() const noexcept {
    return shown().empty() ? 0.0 : shown()[static_cast<std::size_t>(styleParameter())];
}

void SaturationEditor::shownChanged() {
    if (shown().empty()) {
        top_ = 1.0;
        emit curveChanged();
        return;
    }
    static_cast<void>(curve_.take(shown(), band_));
    refit();
    takeHarmonics();
    emit curveChanged();
}

void SaturationEditor::refit() {
    if (shown().empty()) {
        return;
    }
    const double needed = SaturationAxes::topFor(curve_.highest());
    top_ = isHeld() ? std::max(top_, needed) : needed;
}

void SaturationEditor::takeHarmonics() {
    if (shown().empty()) {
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
    if (shown().empty() || !harmonics_.take(curve_.shape(), harmonicsDb_)) {
        emit harmonicsChanged(); // the level's caption, not the bars
        return;
    }
    ++harmonicsVersion_;
    emit harmonicsChanged();
}

double SaturationEditor::kneeDb() const noexcept {
    return shown().empty() ? 0.0 : core::saturationKnee(curve_.shape());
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
    return shown().empty() ? x : curve_.outputAt(x);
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
    grabHandle(0, false);
}

void SaturationEditor::move(double shift) {
    moveBy(shift);
}

void SaturationEditor::release() {
    releaseHeld();
}

void SaturationEditor::cancel() {
    cancelHeld();
}

void SaturationEditor::nudge(double steps, bool fine) {
    nudgeHandle(0, steps, fine);
}

std::optional<double> SaturationEditor::valueForShift(int /*handle*/, double from,
                                                      double shift) const noexcept {
    const double wanted = from - (shift * kDriveDbPerHalfWidth);
    return std::round(std::clamp(wanted, 0.0, core::kMostDriveDb) * 10.0) / 10.0;
}

double SaturationEditor::nudged(int /*handle*/, double value, double steps,
                                bool fine) const noexcept {
    return std::clamp(std::round((value + (steps * (fine ? 0.1 : 1.0))) * 10.0) / 10.0, 0.0,
                      core::kMostDriveDb);
}

} // namespace ghostnote::app
