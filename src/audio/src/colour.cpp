// SPDX-License-Identifier: AGPL-3.0-or-later
#include "colour.hpp"

#include "effect_processor.hpp"
#include "saturation_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using SatP = core::SaturationParameter;

constexpr auto kGlide = static_cast<std::size_t>(kGlideFrames);
constexpr std::size_t kSaturationValues = SatP::kOversampling + 1;

// The core's settings for `colour` (not none) driven by `driveDb`, `mix` of
// it wet: the saturation's own for that style at its defaults (no tone, its
// level matched, 2x), so that a colour sounds as that style does.
SaturationSettings settingsFor(core::EffectColour colour, double driveDb, double mix) noexcept {
    const std::span<const core::EffectParameter> parameters =
        core::effectParameters(core::EffectKind::Saturation);
    std::array<double, kSaturationValues> values{};
    for (std::size_t p = 0; p < values.size(); ++p) {
        values[p] = parameters[p].initial;
    }
    values[SatP::kDrive] = driveDb;
    values[SatP::kStyle] = static_cast<double>(static_cast<int>(colour) - 1);
    values[SatP::kMix] = mix * 100.0;
    return saturationSettings(values, false);
}

} // namespace

Colour::Colour(double sampleRate) : core_(std::make_unique<SaturationCore>(sampleRate, 2)) {}

Colour::~Colour() = default;

void Colour::set(core::EffectColour colour, double driveDb, bool snap, double mix) noexcept {
    const bool on = colour != core::EffectColour::None;
    if (on) {
        // Not heard yet: it stands there at once, and the crossing starts it
        // from a reset state.
        const bool unheard = direct_ && wantDirect_;
        core_->set(settingsFor(colour, driveDb, mix), snap || unheard ? 0 : kGlide);
        latency_ = std::llround(core_->latency());
    } else {
        latency_ = 0;
    }
    active_ = on || !wantDirect_;
    wantDirect_ = !on;
    tail_ = active_ ? core_->tailFrames() + static_cast<std::int64_t>(kFade) : 0;
}

void Colour::process(std::span<float> left, std::span<float> right) noexcept {
    if (wantDirect_ != direct_ && fade_ == 0) {
        direct_ = wantDirect_;
        fade_ = kFade;
        if (!direct_) {
            core_->reset();
        }
    }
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
            const float t = static_cast<float>(done + i + 1) / static_cast<float>(kFade);
            const float coreShare = direct_ ? 1.0f - t : t;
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
    direct_ = wantDirect_;
}

} // namespace ghostnote::audio::detail
