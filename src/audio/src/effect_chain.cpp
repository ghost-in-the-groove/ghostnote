// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the audio thread runs it (ADR-0340): each
// effect's values handed over through atomics, the effects skipped that change
// nothing, and the chain asleep once its input and its tail are silent.
#include <ghostnote/audio/effect_chain.hpp>

#include "effect_processor.hpp"
#include "lanes4.hpp"

#include <algorithm>
#include <bit>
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
    if (moving_.empty()) {
        for (std::size_t p = 0; p < taken_.size(); ++p) {
            taken_[p] = values_[p].load(std::memory_order_relaxed);
        }
    } else {
        // Those that move during the song keep the value they move to.
        for (std::size_t p = 0; p < taken_.size(); ++p) {
            base_[p] = values_[p].load(std::memory_order_relaxed);
            if (moving_[p] == 0) {
                taken_[p] = base_[p];
            }
        }
    }
    take(taken_, false);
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

void EffectProcessor::moves(std::size_t parameter) {
    if (moving_.empty()) {
        moving_.assign(taken_.size(), 0);
        base_ = taken_;
    }
    moving_[parameter] = 1;
}

double EffectProcessor::base(std::size_t parameter) const noexcept {
    return base_.empty() ? taken_[parameter] : base_[parameter];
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
// frames, which have no side. A value that moves glides over kGlideFrames
// frames, a step each frame, across blocks: the same however the frames are
// split into blocks (ADR-0342).
class Utility final : public EffectProcessor {
public:
    explicit Utility(const core::Effect& effect) : EffectProcessor(effect) { takeFirst(); }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        using P = core::UtilityParameter;
        const double polarity = values[P::kPhase] != 0.0 ? -1.0 : 1.0;
        const double gain = std::pow(10.0, values[P::kGain] / 20.0) * polarity;
        const double width = values[P::kMono] != 0.0 ? 0.0 : values[P::kWidth] / 100.0;
        const Matrix target{.gain = static_cast<float>(gain),
                            .same = static_cast<float>(gain * (1.0 + width) / 2.0),
                            .other = static_cast<float>(gain * (1.0 - width) / 2.0)};
        if (snap) {
            now_ = target;
            to_ = target;
            gliding_ = 0;
            return;
        }
        if (target == to_) {
            return;
        }
        to_ = target;
        constexpr auto kFrames = static_cast<float>(kGlideFrames);
        step_ = {.gain = (to_.gain - now_.gain) / kFrames,
                 .same = (to_.same - now_.same) / kFrames,
                 .other = (to_.other - now_.other) / kFrames};
        gliding_ = kGlideFrames;
    }

    [[nodiscard]] bool changes() const noexcept override {
        return !(now_ == kUnity && to_ == kUnity);
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return 0; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const std::size_t n = left.size();
        const bool stereo = !right.empty();
        std::size_t i = 0;
        for (; i < n && gliding_ > 0; ++i) {
            if (--gliding_ == 0) {
                now_ = to_;
            } else {
                now_.gain += step_.gain;
                now_.same += step_.same;
                now_.other += step_.other;
            }
            apply(left, right, i, stereo);
        }
        // The matrix in locals: the frames are floats too, so a store to
        // them would otherwise have it read again every frame, and the loop
        // would not be vectorised.
        if (!stereo) {
            const float gain = now_.gain;
            for (std::size_t j = i; j < n; ++j) {
                left[j] *= gain;
            }
            return;
        }
        const float same = now_.same;
        const float other = now_.other;
        for (std::size_t j = i; j < n; ++j) {
            const float l = left[j];
            const float r = right[j];
            left[j] = (same * l) + (other * r);
            right[j] = (other * l) + (same * r);
        }
    }

    // It holds no sound: a value gliding when it sleeps glides on when it
    // wakes, so that waking never jumps.
    void clear() noexcept override {}

private:
    // Frame `i` through the matrix as it stands.
    void apply(std::span<float> left, std::span<float> right, std::size_t i,
               bool stereo) const noexcept {
        if (!stereo) {
            left[i] *= now_.gain;
            return;
        }
        const float l = left[i];
        const float r = right[i];
        left[i] = (now_.same * l) + (now_.other * r);
        right[i] = (now_.other * l) + (now_.same * r);
    }

    Matrix now_{};  // as it stands
    Matrix to_{};   // where it goes
    Matrix step_{}; // by how much a frame, while gliding
    int gliding_ = 0;
};

} // namespace

double longestWhole(std::span<const TempoPoint> tempi) noexcept {
    if (tempi.empty()) {
        return kNoTempo;
    }
    return std::ranges::max(tempi, {}, &TempoPoint::perWhole).perWhole;
}

std::unique_ptr<EffectProcessor> makeProcessor(const core::Effect& effect, double sampleRate,
                                               std::span<const TempoPoint> tempi) {
    switch (effect.kind) {
    case core::EffectKind::Utility:
        return std::make_unique<Utility>(effect);
    case core::EffectKind::Equalizer:
        return makeEqualizer(effect, sampleRate);
    case core::EffectKind::Compressor:
        return makeCompressor(effect, sampleRate);
    case core::EffectKind::Saturation:
        return makeSaturation(effect, sampleRate, false);
    case core::EffectKind::Reverb:
        return makeReverb(effect, sampleRate);
    case core::EffectKind::Delay:
        return makeDelay(effect, sampleRate, longestWhole(tempi));
    case core::EffectKind::TransientShaper:
        return makeTransientShaper(effect, sampleRate);
    case core::EffectKind::Limiter:
        return makeLimiter(effect, sampleRate);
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

std::size_t nextSilent(std::span<const float> left, std::span<const float> right,
                       std::size_t from) noexcept {
    const std::size_t n = left.size();
    const bool stereo = !right.empty();
    std::size_t i = from;
    for (; i + 4 <= n; i += 4) {
        unsigned silent = f4::zeros(f4::loadu(left.data() + i));
        if (stereo) {
            silent &= f4::zeros(f4::loadu(right.data() + i));
        }
        if (silent != 0U) {
            return i + static_cast<std::size_t>(std::countr_zero(silent));
        }
    }
    for (; i < n; ++i) {
        if (left[i] == 0.0f && (!stereo || right[i] == 0.0f)) {
            return i;
        }
    }
    return n;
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

EffectChain::EffectChain(std::span<const core::Effect> effects, double sampleRate,
                         std::span<const EffectLane> lanes, std::span<const TempoPoint> tempi)
    : rate_(sampleRate) {
    effects_.reserve(effects.size());
    for (const core::Effect& effect : effects) {
        effects_.push_back(detail::makeProcessor(effect, sampleRate, tempi));
    }
    if (std::ranges::any_of(effects_, &detail::EffectProcessor::followsTempo)) {
        tempi_.assign(tempi.begin(), tempi.end());
        takeTempo(0, true);
    }
    // Only the lanes of parameters these effects change, to values they
    // allow: a sequence made from another song brings others.
    for (const EffectLane& lane : lanes) {
        if (lane.effect >= effects.size()) {
            continue;
        }
        const core::Effect& effect = effects[lane.effect];
        const std::span<const core::EffectParameter> parameters =
            core::effectParameters(effect.kind);
        const bool changed =
            std::ranges::contains(effect.changes, lane.parameter, &core::EffectChange::parameter);
        if (changed && std::ranges::all_of(lane.points, [&](const MixPoint& point) {
                return parameters[lane.parameter].allows(point.value);
            })) {
            lanes_.push_back(lane);
        }
    }
    if (lanes_.empty()) {
        return;
    }
    changes_.reserve(effects.size());
    for (const core::Effect& effect : effects) {
        changes_.push_back(effect.changes);
    }
    for (const EffectLane& lane : lanes_) {
        effects_[lane.effect]->moves(lane.parameter);
    }
    // Where they stand at the start of the song, before it runs.
    takeLanes(0, true);
}

EffectChain::~EffectChain() = default;
EffectChain::EffectChain(EffectChain&&) noexcept = default;
EffectChain& EffectChain::operator=(EffectChain&&) noexcept = default;

bool EffectChain::fits(std::span<const core::Effect> effects) const noexcept {
    if (effects.size() != effects_.size() ||
        !std::ranges::equal(effects_, effects, {}, &detail::EffectProcessor::kind,
                            &core::Effect::kind)) {
        return false;
    }
    // Changes during the song are in its lanes, which a new chain makes.
    if (changes_.empty()) {
        return std::ranges::all_of(
            effects, [](const core::Effect& effect) { return effect.changes.empty(); });
    }
    return std::ranges::equal(changes_, effects, {}, {}, &core::Effect::changes);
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

std::int64_t EffectChain::latency() const noexcept {
    std::int64_t frames = 0;
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        frames += effect->latency();
    }
    return frames;
}

bool EffectChain::limits() const noexcept {
    for (auto effect = effects_.rbegin(); effect != effects_.rend(); ++effect) {
        if ((*effect)->active()) {
            return (*effect)->kind() == core::EffectKind::Limiter;
        }
    }
    return false;
}

float EffectChain::gainReduction(std::size_t effect) const noexcept {
    return effect < effects_.size() ? effects_[effect]->gainReduction() : 0.0f;
}

void EffectChain::sleep() noexcept {
    asleep_ = true;
}

void EffectChain::forExport() noexcept {
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->forExport();
    }
}

void EffectChain::takeLanes(std::int64_t frame, bool snap) noexcept {
    const double seconds = static_cast<double>(frame) / rate_;
    for (std::size_t l = 0; l < lanes_.size(); ++l) {
        const EffectLane& lane = lanes_[l];
        detail::EffectProcessor& effect = *effects_[lane.effect];
        effect.move(lane.parameter, mixValueAt(lane.points, seconds, effect.base(lane.parameter)));
        // Lanes go by effect: the last of an effect's hands its values over.
        if (l + 1 == lanes_.size() || lanes_[l + 1].effect != lane.effect) {
            effect.retake(snap);
        }
    }
}

void EffectChain::process(std::span<float> left, std::span<float> right) noexcept {
    run(left, right);
}

void EffectChain::takeTempo(std::int64_t frame, bool snap) noexcept {
    const double perWhole =
        perWholeAt(tempi_, static_cast<double>(frame) / rate_, detail::kNoTempo);
    for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
        if (effect->followsTempo()) {
            effect->tempo(perWhole, snap);
        }
    }
}

void EffectChain::process(std::span<float> left, std::span<float> right, std::int64_t frame,
                          bool held) noexcept {
    if (!moves()) {
        run(left, right);
        return;
    }
    if (held) {
        // Standing at the values there, the next frames a jump.
        takeLanes(frame, true);
        takeTempo(frame, true);
        run(left, right);
        next_ = -1;
        return;
    }
    // In pieces that end on the grid: at each of its points, the values at
    // the end of the grid's block, glided to while awake; at once after a
    // jump, or asleep, when nothing sounds that a step could be heard in.
    constexpr auto kGrid = static_cast<std::int64_t>(detail::kGlideFrames);
    const std::size_t n = left.size();
    std::size_t at = 0;
    while (at < n) {
        const std::int64_t now = frame + static_cast<std::int64_t>(at);
        const std::int64_t into = ((now % kGrid) + kGrid) % kGrid;
        const std::size_t count = std::min(n - at, static_cast<std::size_t>(kGrid - into));
        if (now != next_ || into == 0) {
            const bool snap = now != next_ || asleep_;
            takeLanes(now - into + kGrid, snap);
            if (!tempi_.empty()) {
                takeTempo(now - into + kGrid, snap);
            }
        }
        run(left.subspan(at, count), right.empty() ? right : right.subspan(at, count));
        at += count;
        next_ = now + static_cast<std::int64_t>(count);
    }
}

void EffectChain::run(std::span<float> left, std::span<float> right) noexcept {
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
    // Frame by frame: asleep, it wakes at the first sound, from a reset
    // state (what the frames before it would have given is silence either
    // way); awake, it runs until its tail has followed the last sound, and
    // falls asleep there, inside a block as across blocks, so that where it
    // sleeps and wakes depends on the frames alone, not on the blocks.
    const std::size_t n = left.size();
    const bool stereo = !right.empty();
    std::size_t at = 0;
    while (at < n) {
        if (asleep_) {
            const std::optional<std::size_t> first =
                detail::firstSound(left.subspan(at), stereo ? right.subspan(at) : right);
            if (!first) {
                return; // silence in, silence out
            }
            at += *first;
            for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
                effect->reset();
            }
            asleep_ = false;
            quiet_ = 0;
        }
        // Over sounding frames to the next silent one, four at a time; a
        // silent run then puts it to sleep once it is longer than the tail.
        std::size_t end = at;
        std::int64_t quiet = quiet_;
        while (end < n) {
            const std::size_t silent = detail::nextSilent(left, right, end);
            if (silent > end) {
                quiet = 0;
                end = silent;
                if (end == n) {
                    break;
                }
            }
            std::size_t sound = silent + 1;
            while (sound < n && left[sound] == 0.0f && (!stereo || right[sound] == 0.0f)) {
                ++sound;
            }
            const auto run = static_cast<std::int64_t>(sound - silent);
            if (quiet + run > tail) {
                const std::int64_t more = std::max<std::int64_t>(0, tail - quiet);
                end = silent + static_cast<std::size_t>(more);
                quiet += more;
                break;
            }
            quiet += run;
            end = sound;
        }
        if (end > at) {
            const std::size_t count = end - at;
            const std::span<float> runRight = stereo ? right.subspan(at, count) : right;
            for (const std::unique_ptr<detail::EffectProcessor>& effect : effects_) {
                effect->run(left.subspan(at, count), runRight);
            }
        }
        quiet_ = quiet;
        asleep_ = end < n;
        at = end;
    }
}

} // namespace ghostnote::audio
