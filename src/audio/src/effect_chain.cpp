// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the audio thread runs it (ADR-0340): each
// effect's values handed over through atomics, the effects skipped that change
// nothing, and the chain asleep once its input and its tail are silent.
#include <ghostnote/audio/effect_chain.hpp>

#include "effect_processor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace ghostnote::audio {

namespace detail {

EffectProcessor::EffectProcessor(const core::Effect& effect)
    : kind_(effect.kind), values_(std::make_unique<std::atomic<double>[]>(effect.values.size())),
      bypassed_(effect.bypassed), taken_(effect.values), off_(effect.bypassed) {
    for (std::size_t p = 0; p < effect.values.size(); ++p) {
        values_[p].store(effect.values[p], std::memory_order_relaxed);
    }
}

void EffectProcessor::set(const core::Effect& effect) noexcept {
    const std::size_t count = std::min(effect.values.size(), taken_.size());
    for (std::size_t p = 0; p < count; ++p) {
        values_[p].store(effect.values[p], std::memory_order_relaxed);
    }
    bypassed_.store(effect.bypassed, std::memory_order_relaxed);
    // Published with the values: a block that sees the new version reads
    // values at least as new.
    version_.fetch_add(1, std::memory_order_release);
}

void EffectProcessor::prepare() noexcept {
    const std::uint32_t version = version_.load(std::memory_order_acquire);
    if (version == seen_) {
        return;
    }
    seen_ = version;
    for (std::size_t p = 0; p < taken_.size(); ++p) {
        taken_[p] = values_[p].load(std::memory_order_relaxed);
    }
    take(taken_);
    const bool off = bypassed_.load(std::memory_order_relaxed);
    if (off != off_) {
        off_ = off;
        fading_ = true;
        if (!off) {
            clear(); // back from a bypass: from a reset state, not a stale one
        }
    }
}

bool EffectProcessor::active() const noexcept {
    return fading_ || (!off_ && changes());
}

std::int64_t EffectProcessor::tail() const noexcept {
    return off_ ? 0 : tailFrames();
}

void EffectProcessor::run(std::span<float> left, std::span<float> right) noexcept {
    if (fading_) {
        crossfade(left, right);
        fading_ = false;
        return;
    }
    if (!off_ && changes()) {
        process(left, right);
    }
}

void EffectProcessor::reset() noexcept {
    clear(); // a bypass that flipped still crossfades
}

void EffectProcessor::crossfade(std::span<float> left, std::span<float> right) noexcept {
    const std::size_t m = std::min(left.size(), kCrossfadeFrames);
    if (m == 0) {
        return;
    }
    const bool stereo = !right.empty();
    std::copy_n(left.begin(), m, dryLeft_.begin());
    if (stereo) {
        std::copy_n(right.begin(), m, dryRight_.begin());
    }
    // Bypassed now: its own output fades into the frames as they came, which
    // the frames after the fade keep. On again: the other way, its output
    // kept after the fade.
    const std::span<float> wetLeft = off_ ? left.first(m) : left;
    const std::span<float> wetRight = off_ && stereo ? right.first(m) : right;
    process(wetLeft, wetRight);
    const auto blend = [&](std::span<float> frames,
                           const std::array<float, kCrossfadeFrames>& dry) {
        for (std::size_t i = 0; i < m; ++i) {
            const float t = static_cast<float>(i + 1) / static_cast<float>(m);
            const float dryShare = off_ ? t : 1.0f - t;
            frames[i] = (frames[i] * (1.0f - dryShare)) + (dry[i] * dryShare);
        }
    };
    blend(left, dryLeft_);
    if (stereo) {
        blend(right, dryRight_);
    }
}

namespace {

// What a utility does to a stereo frame, and to a mono one.
struct Matrix {
    float gain = 1.0f;  // on mono frames
    float same = 1.0f;  // each side's share of itself
    float other = 0.0f; // and of the other side

    friend bool operator==(const Matrix&, const Matrix&) = default;
};
constexpr Matrix kUnity{};

// Gain, polarity, mono and width: a 2 x 2 matrix on stereo frames, from the
// sum and the difference of the sides (mid and side), and a gain on mono
// frames, which have no side. A value that moves glides over the block.
class Utility final : public EffectProcessor {
public:
    explicit Utility(const core::Effect& effect) : EffectProcessor(effect) {
        takeFirst();
        now_ = to_;
    }

protected:
    void take(std::span<const double> values) noexcept override {
        using P = core::UtilityParameter;
        const double polarity = values[P::kPhase] != 0.0 ? -1.0 : 1.0;
        const double gain = std::pow(10.0, values[P::kGain] / 20.0) * polarity;
        const double width = values[P::kMono] != 0.0 ? 0.0 : values[P::kWidth] / 100.0;
        to_ = {.gain = static_cast<float>(gain),
               .same = static_cast<float>(gain * (1.0 + width) / 2.0),
               .other = static_cast<float>(gain * (1.0 - width) / 2.0)};
    }

    [[nodiscard]] bool changes() const noexcept override {
        return !(now_ == kUnity && to_ == kUnity);
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return 0; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const std::size_t n = left.size();
        const Matrix from = now_;
        const Matrix to = to_;
        now_ = to_;
        if (right.empty()) {
            if (from.gain == to.gain) {
                for (float& sample : left) {
                    sample *= to.gain;
                }
                return;
            }
            for (std::size_t i = 0; i < n; ++i) {
                left[i] *= from.gain + ((to.gain - from.gain) * fraction(i, n));
            }
            return;
        }
        if (from == to) {
            for (std::size_t i = 0; i < n; ++i) {
                const float l = left[i];
                const float r = right[i];
                left[i] = (to.same * l) + (to.other * r);
                right[i] = (to.other * l) + (to.same * r);
            }
            return;
        }
        for (std::size_t i = 0; i < n; ++i) {
            const float t = fraction(i, n);
            const float same = from.same + ((to.same - from.same) * t);
            const float other = from.other + ((to.other - from.other) * t);
            const float l = left[i];
            const float r = right[i];
            left[i] = (same * l) + (other * r);
            right[i] = (other * l) + (same * r);
        }
    }

    // It holds no sound: a value gliding when it sleeps glides on when it
    // wakes, so that waking never jumps.
    void clear() noexcept override {}

private:
    // How far a glide over `n` frames has gone at frame `i`: all the way at
    // the last.
    [[nodiscard]] static float fraction(std::size_t i, std::size_t n) noexcept {
        return static_cast<float>(i + 1) / static_cast<float>(n);
    }

    Matrix now_{}; // as it stands
    Matrix to_{};  // where it goes
};

} // namespace

std::unique_ptr<EffectProcessor> makeProcessor(const core::Effect& effect, double sampleRate) {
    switch (effect.kind) {
    case core::EffectKind::Utility:
        return std::make_unique<Utility>(effect);
    case core::EffectKind::Equalizer:
        return makeEqualizer(effect, sampleRate);
    case core::EffectKind::Saturation:
        return makeSaturation(effect, sampleRate, false);
    }
    return std::make_unique<Utility>(core::Effect::of(core::EffectKind::Utility));
}

std::optional<std::size_t> lastSound(std::span<const float> left,
                                     std::span<const float> right) noexcept {
    for (std::size_t i = left.size(); i > 0; --i) {
        if (left[i - 1] != 0.0f || (!right.empty() && right[i - 1] != 0.0f)) {
            return i - 1;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> firstSound(std::span<const float> left,
                                      std::span<const float> right) noexcept {
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (left[i] != 0.0f || (!right.empty() && right[i] != 0.0f)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace detail

EffectChain::EffectChain() noexcept = default;

EffectChain::EffectChain(std::span<const core::Effect> effects, double sampleRate) {
    effects_.reserve(effects.size());
    for (const core::Effect& effect : effects) {
        effects_.push_back(detail::makeProcessor(effect, sampleRate));
    }
}

EffectChain::~EffectChain() = default;
EffectChain::EffectChain(EffectChain&&) noexcept = default;
EffectChain& EffectChain::operator=(EffectChain&&) noexcept = default;

bool EffectChain::fits(std::span<const core::Effect> effects) const noexcept {
    return effects.size() == effects_.size() &&
           std::ranges::equal(effects_, effects, {}, &detail::EffectProcessor::kind,
                              &core::Effect::kind);
}

bool EffectChain::update(std::span<const core::Effect> effects) noexcept {
    if (!fits(effects)) {
        return false;
    }
    for (std::size_t e = 0; e < effects_.size(); ++e) {
        effects_[e]->set(effects[e]);
    }
    return true;
}

double EffectChain::latency() const noexcept {
    double frames = 0.0;
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        frames += effect->latency();
    }
    return frames;
}

void EffectChain::sleep() noexcept {
    asleep_ = true;
}

void EffectChain::forExport() noexcept {
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->forExport();
    }
}

void EffectChain::process(std::span<float> left, std::span<float> right) noexcept {
    if (effects_.empty()) {
        return;
    }
    bool any = false;
    std::int64_t tail = 0;
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->prepare();
        if (effect->active()) {
            any = true;
            tail += effect->tail();
        }
    }
    if (!any) {
        // Nothing to compute: the frames go through as they are, and an
        // effect turned on later starts from a reset state.
        asleep_ = true;
        return;
    }
    const std::size_t n = left.size();
    const std::optional<std::size_t> last = detail::lastSound(left, right);
    std::size_t begin = 0;
    if (asleep_) {
        if (!last) {
            return; // silence in, silence out
        }
        // Woken by the first sound, from a reset state: what the frames
        // before it would have given is silence either way.
        begin = detail::firstSound(left, right).value_or(0);
        for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
            effect->reset();
        }
        asleep_ = false;
    }
    // It runs until its tail's end after the last sound: the frames after
    // that hold silence already.
    std::size_t end = n;
    if (last) {
        const auto after =
            static_cast<std::uint64_t>(*last) + 1U + static_cast<std::uint64_t>(tail);
        end = static_cast<std::size_t>(std::min<std::uint64_t>(n, after));
    } else {
        end = quiet_ >= tail ? 0
                             : static_cast<std::size_t>(std::min<std::int64_t>(
                                   static_cast<std::int64_t>(n), tail - quiet_));
    }
    if (end > begin) {
        const std::size_t count = end - begin;
        const std::span<float> runRight = right.empty() ? right : right.subspan(begin, count);
        for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
            effect->run(left.subspan(begin, count), runRight);
        }
    }
    asleep_ = end < n;
    quiet_ =
        last ? static_cast<std::int64_t>(n - 1 - *last) : quiet_ + static_cast<std::int64_t>(n);
}

} // namespace ghostnote::audio
