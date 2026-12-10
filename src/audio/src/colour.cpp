// SPDX-License-Identifier: AGPL-3.0-or-later
#include "colour.hpp"

#include "effect_processor.hpp"
#include "saturation_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using SatP = core::SaturationParameter;

constexpr auto kGlide = static_cast<std::size_t>(kGlideFrames);
constexpr std::size_t kSaturationValues = SatP::kOversampling + 1;

// The core's settings for `colour` (not none) driven by `driveDb`, `mix` of
// it wet: the saturation's own for that style at its defaults (no tone, its
// level matched, 2x), so that a colour sounds as that style does; at `level`
// Unity, never louder than it came.
SaturationSettings settingsFor(core::EffectColour colour, double driveDb, double mix,
                               Colour::Level level) noexcept {
    const std::span<const core::EffectParameter> parameters =
        core::effectParameters(core::EffectKind::Saturation);
    std::array<double, kSaturationValues> values{};
    for (std::size_t p = 0; p < values.size(); ++p) {
        values[p] = parameters[p].initial;
    }
    values[SatP::kDrive] = driveDb;
    values[SatP::kStyle] = static_cast<double>(static_cast<int>(colour) - 1);
    values[SatP::kMix] = mix * 100.0;
    SaturationSettings settings = saturationSettings(values, false);
    if (colour == core::EffectColour::Clip) {
        // Unbiased, the clip makes no offset of its own: the DC blocker would
        // only swing a sound clipped unevenly past full scale the other way.
        settings.dcCut = 0.0;
    }
    if (level == Colour::Level::Unity) {
        // The curve's slope is at most 1, where it crosses 0: undoing only
        // the drive, no frame comes out steeper than it went in, whatever
        // its level or bias, and with no bump no band is raised. In a loop
        // whose feedback is under 1 the repeats then always fall.
        settings.makeup = 1.0 / settings.drive;
        settings.bumpGain = 1.0;
    }
    return settings;
}

} // namespace

Colour::Colour(double sampleRate, Level level)
    : core_(std::make_unique<SaturationCore>(sampleRate, 2)), level_(level) {}

Colour::~Colour() = default;

void Colour::set(core::EffectColour colour, double driveDb, bool snap, double mix) noexcept {
    const bool on = colour != core::EffectColour::None;
    if (on) {
        // Not heard yet: it stands there at once, and the crossing starts it
        // from a reset state.
        const bool unheard = direct_ && wantDirect_;
        core_->set(settingsFor(colour, driveDb, mix, level_), snap || unheard ? 0 : kGlide);
        latency_ = std::llround(core_->latency());
    } else {
        latency_ = 0;
    }
    active_ = on || !wantDirect_;
    wantDirect_ = !on;
    tail_ = active_ ? core_->tailFrames() + static_cast<std::int64_t>(2 * kFade) : 0;
}

void Colour::process(std::span<float> left, std::span<float> right) noexcept {
    if (warm_ > 0 && wantDirect_) {
        warm_ = 0; // turned off again before it was heard
    }
    if (wantDirect_ != direct_ && fade_ == 0 && warm_ == 0) {
        if (direct_) {
            // Going in: from a reset state, warmed first.
            core_->reset();
            warm_ = kFade;
        } else {
            direct_ = true;
            fade_ = kFade;
        }
    }
    // Warming: the core hears the frames, which stay as they came, so that
    // its filters have settled on the sound before it is heard; then the
    // crossing in.
    const bool stereo = !right.empty();
    std::size_t at = 0;
    while (warm_ > 0 && at < left.size()) {
        const std::size_t m = std::min(warm_, left.size() - at);
        std::copy_n(left.begin() + static_cast<std::ptrdiff_t>(at), m, dryLeft_.begin());
        if (stereo) {
            std::copy_n(right.begin() + static_cast<std::ptrdiff_t>(at), m, dryRight_.begin());
        }
        core_->process(std::span(dryLeft_).first(m),
                       stereo ? std::span(dryRight_).first(m) : std::span<float>{});
        warm_ -= m;
        at += m;
        if (warm_ == 0) {
            direct_ = false;
            fade_ = kFade;
        }
    }
    if (at > 0) {
        if (at < left.size()) {
            cross(left.subspan(at), stereo ? right.subspan(at) : right);
        }
        return;
    }
    cross(left, right);
}

void Colour::cross(std::span<float> left, std::span<float> right) noexcept {
    if (fade_ == 0) {
        if (!direct_) {
            core_->process(left, right);
        }
        return;
    }
    // Crossing: into the core from the frames as they came, or out of it,
    // the frames after an outward crossing left as they came.
    const bool stereo = !right.empty();
    const std::size_t m = std::min(fade_, left.size());
    std::copy_n(left.begin(), m, dryLeft_.begin());
    if (stereo) {
        std::copy_n(right.begin(), m, dryRight_.begin());
    }
    core_->process(direct_ ? left.first(m) : left, direct_ && stereo ? right.first(m) : right);
    const std::size_t done = kFade - fade_;
    const auto blend = [&](std::span<float> frames, const std::array<float, kFade>& dry) {
        for (std::size_t i = 0; i < m; ++i) {
            // A raised cosine, which leaves no corner where it starts and
            // ends: the core is a few frames late, and a straight line's
            // corners would show its difference from the sound as a kink.
            const double t = static_cast<double>(done + i + 1) / static_cast<double>(kFade);
            const auto rise = static_cast<float>(0.5 - (0.5 * std::cos(std::numbers::pi * t)));
            const float coreShare = direct_ ? 1.0f - rise : rise;
            frames[i] = (frames[i] * coreShare) + (dry[i] * (1.0f - coreShare));
        }
    };
    blend(left, dryLeft_);
    if (stereo) {
        blend(right, dryRight_);
    }
    fade_ -= m;
}

void Colour::reset() noexcept {
    core_->reset();
    fade_ = 0;
    warm_ = 0;
    direct_ = wantDirect_;
}

} // namespace ghostnote::audio::detail
