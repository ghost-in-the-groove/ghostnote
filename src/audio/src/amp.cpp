// SPDX-License-Identifier: AGPL-3.0-or-later
// The amp effect (ADR-0416): its values made into the core's settings, the
// core run over the frames.
#include <ghostnote/core/mix_effects.hpp>

#include "amp_core.hpp"
#include "effect_processor.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

namespace {

constexpr auto kGlide = static_cast<std::size_t>(kGlideFrames);

class Amp final : public EffectProcessor {
public:
    Amp(const core::Effect& effect, double sampleRate, bool exporting)
        : EffectProcessor(effect), core_(sampleRate), exporting_(exporting) {
        start();
    }

    void forExport() noexcept override {
        exporting_ = true;
        start();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        core_.set(ampSettings(values, exporting_), first_ || snap ? 0 : kGlide);
    }

    [[nodiscard]] bool changes() const noexcept override { return true; }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return core_.tailFrames(); }

    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return std::llround(core_.latency());
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        core_.process(left, right);
    }

    void clear() noexcept override { core_.reset(); }

private:
    // Stands at the values it was given, at once.
    void start() noexcept {
        first_ = true;
        takeFirst();
        first_ = false;
    }

    AmpCore core_;
    bool exporting_;
    bool first_ = true;
};

} // namespace

std::unique_ptr<EffectProcessor> makeAmp(const core::Effect& effect, double sampleRate,
                                         bool exporting) {
    return std::make_unique<Amp>(effect, sampleRate, exporting);
}

} // namespace ghostnote::audio::detail
