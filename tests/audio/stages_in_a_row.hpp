// SPDX-License-Identifier: AGPL-3.0-or-later
// Saturating blocks in a row, apart or sharing one oversampled section
// (ADR-0410, section 4, task 8), made of the cores themselves: what the
// aliasing table and the benchmarks compare.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "amp_core.hpp"
#include "oversampler.hpp"
#include "saturation_core.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::test {

// Drives (or a saturation set to 4x) then an amp in a row (ADR-0410, section 4, task 8): each block
// on its own section, as each runs alone (a drive at 2x, the amp at 4x, one factor higher
// exporting), or all of them in one section at 4x (8x exporting), raised once and lowered once,
// each block made at the raised rate so that every filter of it is designed for that rate.
class InARow {
public:
    InARow(double sampleRate, const std::vector<core::EffectKind>& drives, double driveDb,
           double ampGain, bool shared, bool exporting)
        : shared_(shared), factor_(exporting ? 8 : 4),
          over_(sampleRate, shared ? factor_ : 1, shared ? factor_ : 1) {
        const double rate = shared ? sampleRate * static_cast<double>(factor_) : sampleRate;
        for (const core::EffectKind kind : drives) {
            core::Effect effect = core::Effect::of(kind);
            audio::detail::SaturationSettings settings;
            if (kind == core::EffectKind::Saturation) {
                // Set to 4x, as the amp runs alone.
                effect.values[core::SaturationParameter::kDrive] = driveDb;
                effect.values[core::SaturationParameter::kOversampling] = 1.0;
                settings = audio::detail::saturationSettings(effect.values, exporting);
            } else {
                effect.values[core::DrivePedalParameter::kDrive] = driveDb;
                settings = audio::detail::drivePedalSettings(kind, effect.values, exporting);
            }
            if (shared) {
                settings.factor = 1;
            }
            drives_.push_back(std::make_unique<audio::detail::SaturationCore>(rate, 8));
            drives_.back()->set(settings, 0);
        }
        core::Effect amp = core::Effect::of(core::EffectKind::Amp);
        amp.values[core::AmpParameter::kGain] = ampGain;
        audio::detail::AmpSettings settings = audio::detail::ampSettings(amp.values, exporting);
        if (shared) {
            settings.factor = 1;
        }
        amp_ = std::make_unique<audio::detail::AmpCore>(rate);
        amp_->set(settings, 0);
    }

    void process(std::span<float> frames) {
        const auto all = [this](std::span<float> l, std::span<float> r) {
            for (const auto& drive : drives_) {
                drive->process(l, r);
            }
            amp_->process(l, r);
        };
        if (shared_) {
            over_.process(frames, {}, all);
        } else {
            all(frames, {});
        }
    }

private:
    bool shared_;
    std::size_t factor_;
    audio::detail::Oversampler over_;
    std::vector<std::unique_ptr<audio::detail::SaturationCore>> drives_;
    std::unique_ptr<audio::detail::AmpCore> amp_;
};

} // namespace ghostnote::test
