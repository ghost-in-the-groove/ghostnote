// SPDX-License-Identifier: AGPL-3.0-or-later
// The volume pedal as the audio thread runs it (ADR-0430): a gain from the
// pedal's position along its taper, the position gliding over the chain's
// grid and the gain worked out from it every frame, so that a pedal swept
// during the song never zips.
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using P = core::VolumeParameter;

class Volume final : public EffectProcessor {
public:
    Volume(const core::Effect& effect, double /*sampleRate*/) : EffectProcessor(effect) {
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        stood_ = false;
        taper_ = static_cast<core::VolumeTaper>(values[P::kTaper]);
        position_.retune(values[P::kPosition] / 100.0, snap);
    }

    [[nodiscard]] bool changes() const noexcept override {
        // A pedal that moves during the song stays awake toe down: asleep, a
        // change would stand at once instead of gliding in, and zip.
        return position_.left > 0 || position_.now != 1.0f || anyMoves();
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return 0; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < left.size(); ++i) {
            // The taper is worked out while the position moves, and once
            // after it stops.
            if (position_.gliding() || !stood_) {
                gain_ = static_cast<float>(
                    core::volumeGain(static_cast<double>(position_.next()), taper_));
                stood_ = !position_.gliding();
            }
            left[i] *= gain_;
            if (stereo) {
                right[i] *= gain_;
            }
        }
    }

    void clear() noexcept override {}

private:
    core::VolumeTaper taper_ = core::VolumeTaper::Audio;
    Glide position_{};
    float gain_ = 1.0f;
    bool stood_ = false; // the gain is the position's, which is not moving
};

} // namespace

std::unique_ptr<EffectProcessor> makeVolume(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Volume>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
