// SPDX-License-Identifier: AGPL-3.0-or-later
// The drive pedals' voicings (ADR-0411): an overdrive, a distortion and a fuzz
// written as settings of the saturation core (ADR-0344), each a few stages
// over it: the lows cut before the curve, the curve and its bias, a hump or a
// roll-off on the shaped sound. Each keeps its own oversampled section:
// sharing one with neighbouring saturating blocks was measured to cost more or
// alias more (ADR-0410, section 4).
#include "saturation_core.hpp"

#include <algorithm>
#include <cmath>

namespace ghostnote::audio::detail {

namespace {

using P = core::DrivePedalParameter;

double gainOf(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

// The most the level match may raise a shaped sound: a gated fuzz leaves so
// little that matching it would shout.
constexpr double kMostMakeup = core::kFuzzMostMakeup;

} // namespace

SaturationSettings drivePedalSettings(core::EffectKind kind, std::span<const double> values,
                                      bool exporting) noexcept {
    SaturationSettings settings;
    double extra = 1.0; // on the drive set: how much further the voicing pushes
    switch (kind) {
    case core::EffectKind::Overdrive:
        // Soft and a little asymmetric; the lows cut before the curve so that
        // they do not muddy it, a hump in the mids after it, the top rolled
        // off.
        settings.curve = Curve::Soft;
        settings.bias = 0.25;
        settings.lowCut = 150.0;
        settings.bumpGain = 1.7;
        settings.bumpFrequency = 900.0;
        settings.highLoss = 7000.0;
        break;
    case core::EffectKind::Distortion:
        // Hard, pushed 6 dB further, the lows cut tighter, a smaller mid hump,
        // the top rolled off in two poles.
        settings.curve = Curve::Hard;
        extra = 2.0;
        settings.bias = 0.08;
        settings.lowCut = 250.0;
        settings.bumpGain = 1.4;
        settings.bumpFrequency = 1200.0;
        settings.highLoss = 5500.0;
        settings.highLossPoles = 2;
        break;
    case core::EffectKind::Fuzz:
        // Hard and asymmetric, pushed furthest, little cut. The bias follows
        // the drive, so that its share of the swing stays the same however
        // hard it is pushed: a small one makes the clipped wave lopsided
        // (even harmonics); starved, it climbs past what the curve passes for
        // a quiet sound, which is gated out, and a note that dies away
        // sputters.
        settings.curve = Curve::Hard;
        extra = core::kFuzzPush;
        settings.lowCut = 80.0;
        settings.highLoss = 7000.0;
        break;
    default:
        break;
    }
    settings.drive = gainOf(values[P::kDrive]) * extra;
    if (kind == core::EffectKind::Fuzz) {
        settings.bias = settings.drive *
                        (core::kFuzzBias + (core::kFuzzBiasStarve * values[P::kStarve] / 100.0));
    }
    settings.tone = values[P::kTone] / 100.0;
    settings.output = gainOf(values[P::kLevel]);
    // The level is relative to what a clean sound would be.
    settings.makeup =
        std::min(kMostMakeup, matchedMakeup(settings.curve, settings.drive, settings.bias));
    settings.mix = 1.0;
    settings.factor = exporting ? 4 : 2;
    return settings;
}

} // namespace ghostnote::audio::detail
