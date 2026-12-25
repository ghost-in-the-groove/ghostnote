// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the audio thread runs it (ADR-0340): each
// effect's values handed over through atomics, the effects skipped that change
// nothing, and the chain asleep once its input and its tail are silent.
#include <ghostnote/audio/effect_chain.hpp>

#include "cabinet.hpp"
#include "capture_block.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"
#include "lanes4.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <utility>

namespace ghostnote::audio {

namespace detail {

namespace {

// Where no hand holds a parameter (EffectProcessor::hold()).
constexpr double kNotHeld = std::numeric_limits<double>::quiet_NaN();

} // namespace

EffectProcessor::EffectProcessor(const core::Effect& effect)
    : kind_(effect.kind), id_(effect.id),
      values_(std::make_unique<std::atomic<double>[]>(effect.values.size())),
      bypassed_(effect.bypassed),
      held_(std::make_unique<std::atomic<double>[]>(effect.values.size())), taken_(effect.values),
      off_(effect.bypassed) {
    for (std::size_t p = 0; p < effect.values.size(); ++p) {
        values_[p].store(effect.values[p], std::memory_order_relaxed);
        held_[p].store(kNotHeld, std::memory_order_relaxed);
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

void EffectProcessor::setValue(std::size_t parameter, double value) noexcept {
    if (parameter >= core::effectParameters(kind_).size()) {
        return;
    }
    values_[parameter].store(value, std::memory_order_relaxed);
    // Published as set() publishes: the next block reads this value.
    version_.fetch_add(1, std::memory_order_release);
}

void EffectProcessor::hold(std::size_t parameter, std::optional<double> value) noexcept {
    if (parameter >= taken_.size()) {
        return;
    }
    // Let go after the song's own value was handed over: whoever sees it let
    // go sees that value too.
    held_[parameter].store(value.value_or(kNotHeld), std::memory_order_release);
    version_.fetch_add(1, std::memory_order_release);
}

void EffectProcessor::solo(std::size_t part) noexcept {
    solo_.store(part, std::memory_order_relaxed);
    // Published as setValue() publishes: the next block takes it.
    version_.fetch_add(1, std::memory_order_release);
}

void EffectProcessor::prepare() noexcept {
    const bool first = !ran_;
    ran_ = true;
    const std::uint32_t version = version_.load(std::memory_order_acquire);
    if (version == seen_) {
        return;
    }
    seen_ = version;
    gripped_ = false;
    for (std::size_t p = 0; p < taken_.size(); ++p) {
        // Read before the value: one let go is seen with the value that was
        // handed over before it.
        const double held = held_[p].load(std::memory_order_acquire);
        const double value = values_[p].load(std::memory_order_relaxed);
        if (!base_.empty()) {
            base_[p] = value;
        }
        if (!std::isnan(held)) {
            taken_[p] = held;
            gripped_ = true;
        } else if (moving_.empty() || moving_[p] == 0) {
            taken_[p] = value;
        }
        // Those that move during the song keep the value they move to, and
        // one just let go stays where it was held until the next move().
    }
    // Made anew in place of one a hand held (a reload): it stands where the
    // hand is, with nothing before it to glide from.
    take(taken_, first && gripped_);
    const std::size_t solo = solo_.load(std::memory_order_relaxed);
    if (solo != soloTaken_) {
        soloTaken_ = solo;
        takeSolo(solo);
    }
    const bool off = bypassed_.load(std::memory_order_relaxed);
    if (off != off_ && !bypassMoves_) {
        off_ = off;
        fading_ = true;
        faded_ = 0;
        if (!off) {
            clear(); // back from a bypass: from a reset state, not a stale one
        }
    }
}

void EffectProcessor::moveBypass(bool off, bool snap) noexcept {
    if (off == off_) {
        return;
    }
    off_ = off;
    fading_ = !snap;
    faded_ = 0;
    if (!off) {
        clear(); // back from a bypass: from a reset state, not a stale one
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
        passed_ = false; // back from a bypass, cleared as it flipped
        crossfade(left, right);
        return;
    }
    if (!off_ && changes()) {
        if (passed_) {
            passed_ = false;
            resume();
        }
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

void EffectProcessor::reset(bool passing) noexcept {
    passed_ = false;
    clear(); // a bypass that flipped still crossfades
    if (passing && !off_ && !fading_) {
        enter();
    }
}

void EffectProcessor::crossfade(std::span<float> left, std::span<float> right) noexcept {
    // The fade runs over kCrossfadeFrames frames in all, counted from the
    // flip: a block that ends sooner leaves the rest to the next.
    const std::size_t m = std::min(left.size(), kCrossfadeFrames - faded_);
    if (m == 0) {
        fading_ = false;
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
            const float t =
                static_cast<float>(faded_ + i + 1) / static_cast<float>(kCrossfadeFrames);
            const float dryShare = off_ ? t : 1.0f - t;
            frames[i] = (frames[i] * (1.0f - dryShare)) + (dry[i] * dryShare);
        }
    };
    blend(left, dryLeft_);
    if (stereo) {
        blend(right, dryRight_);
    }
    faded_ += m;
    fading_ = faded_ < kCrossfadeFrames;
}

namespace {

// What a utility does to a stereo frame, and to a mono one: each side out of
// both sides in (`ll` is the left's share of the left, `lr` its share of the
// right), so that the sides may be swapped (ADR-0386).
struct Matrix {
    float gain = 1.0f; // on mono frames
    float ll = 1.0f;
    float lr = 0.0f;
    float rl = 0.0f;
    float rr = 1.0f;

    friend bool operator==(const Matrix&, const Matrix&) = default;
};
constexpr Matrix kUnity{};

// The lowest frequency the lows are kept mono below (ADR-0386).
constexpr double kLowestMonoBelow = kLowestCrossover;

// Gain, polarity, mono, width and swap: a 2 x 2 matrix on stereo frames,
// from the sum and the difference of the sides (mid and side), and a gain on
// mono frames, which have no side. A value that moves glides over
// kGlideFrames frames, a step each frame, across blocks: the same however the
// frames are split into blocks (ADR-0342); a swap glides too, through the
// sides' sum halfway, so that it never clicks.
//
// Then, on stereo frames, the lows kept mono (ADR-0386): a Linkwitz-Riley
// crossover of fourth order on the side, of which only the high part is kept,
// and on the mid the allpass the crossover's two parts add up to, so that
// both keep the same phase above the frequency and the sides' sum stays flat.
// Its frequency glides on the trapezoidal state variable filters, which are
// smooth to retune each frame (Simper); turned on or off, it fades in or out
// over kGlideFrames frames.
class Utility final : public EffectProcessor {
public:
    Utility(const core::Effect& effect, double rate) : EffectProcessor(effect), rate_(rate) {
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        using P = core::UtilityParameter;
        const double polarity = values[P::kPhase] != 0.0 ? -1.0 : 1.0;
        const double gain = std::pow(10.0, values[P::kGain] / 20.0) * polarity;
        const double width = values[P::kMono] != 0.0 ? 0.0 : values[P::kWidth] / 100.0;
        const auto same = static_cast<float>(gain * (1.0 + width) / 2.0);
        const auto other = static_cast<float>(gain * (1.0 - width) / 2.0);
        const bool swap = values[P::kSwap] != 0.0;
        const Matrix target{.gain = static_cast<float>(gain),
                            .ll = swap ? other : same,
                            .lr = swap ? same : other,
                            .rl = swap ? same : other,
                            .rr = swap ? other : same};
        takeMonoBelow(values[P::kMonoBelow], snap);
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
                 .ll = (to_.ll - now_.ll) / kFrames,
                 .lr = (to_.lr - now_.lr) / kFrames,
                 .rl = (to_.rl - now_.rl) / kFrames,
                 .rr = (to_.rr - now_.rr) / kFrames};
        gliding_ = kGlideFrames;
    }

    [[nodiscard]] bool changes() const noexcept override {
        return !(now_ == kUnity && to_ == kUnity) || lows();
    }

    // The lows' filters ring at their frequency while they run; a utility
    // without them holds no sound.
    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        return lows() ? crossoverTail(lowsAt_, rate_) : 0;
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const std::size_t n = left.size();
        const bool stereo = !right.empty();
        std::size_t i = 0;
        for (; i < n && gliding_ > 0; ++i) {
            if (--gliding_ == 0) {
                now_ = to_;
            } else {
                now_.gain += step_.gain;
                now_.ll += step_.ll;
                now_.lr += step_.lr;
                now_.rl += step_.rl;
                now_.rr += step_.rr;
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
        if (!(now_ == kUnity)) {
            const float ll = now_.ll;
            const float lr = now_.lr;
            const float rl = now_.rl;
            const float rr = now_.rr;
            for (std::size_t j = i; j < n; ++j) {
                const float l = left[j];
                const float r = right[j];
                left[j] = (ll * l) + (lr * r);
                right[j] = (rl * l) + (rr * r);
            }
        }
        if (lows()) {
            monoLows(left, right);
        }
    }

    // The lows' filters forget what they held; a value gliding when it
    // sleeps glides on when it wakes, so that waking never jumps.
    void clear() noexcept override { lowsState_ = {}; }

private:
    // What the lows' three filters remember: the mid's allpass and the
    // side's two high-passes, the high part of a Linkwitz-Riley crossover
    // (CrossoverState, which also works out the low part, not needed here).
    using LowsState = std::array<CutState, 3>;

    // Whether the lows are kept mono, or fading in or out.
    [[nodiscard]] bool lows() const noexcept { return amount_.to > 0.0f || amount_.now > 0.0f; }

    // Takes the frequency the lows are kept mono below, 0 for none.
    void takeMonoBelow(double frequency, bool snap) noexcept {
        const bool on = frequency > 0.0;
        if (on) {
            lowsAt_ = std::clamp(frequency, kLowestMonoBelow, 0.45 * rate_);
        }
        const double g = std::tan(std::numbers::pi * lowsAt_ / rate_);
        if (snap) {
            g_.retune(g, true);
            amount_.retune(on ? 1.0 : 0.0, true);
            if (!on) {
                lowsState_ = {};
            }
            return;
        }
        if (on && !lows()) {
            // Turned on: at its frequency at once, fading in from nothing.
            lowsState_ = {};
            g_.retune(g, true);
        } else if (on) {
            g_.retune(g, false);
        }
        amount_.retune(on ? 1.0 : 0.0, false);
    }

    // The lows kept mono over stereo frames, in place.
    void monoLows(std::span<float> left, std::span<float> right) noexcept {
        LowsState s = lowsState_;
        Glide g = g_;
        Glide amount = amount_;
        Cut tuning = Cut::at(static_cast<double>(g.now));
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (g.gliding()) {
                tuning = Cut::at(static_cast<double>(g.next()));
            }
            const float a = amount.next();
            const float mid = 0.5f * (left[i] + right[i]);
            const float side = 0.5f * (left[i] - right[i]);
            const float allpass = s[0].allpass(tuning, mid);
            const float higher = s[2].high(tuning, s[1].high(tuning, side));
            const float m = mid + (a * (allpass - mid));
            const float d = side + (a * (higher - side));
            left[i] = m + d;
            right[i] = m - d;
        }
        g_ = g;
        amount_ = amount;
        if (!lows()) {
            s = {}; // faded out: it starts afresh when turned on again
        }
        lowsState_ = s;
    }

    // Frame `i` through the matrix as it stands.
    void apply(std::span<float> left, std::span<float> right, std::size_t i,
               bool stereo) const noexcept {
        if (!stereo) {
            left[i] *= now_.gain;
            return;
        }
        const float l = left[i];
        const float r = right[i];
        left[i] = (now_.ll * l) + (now_.lr * r);
        right[i] = (now_.rl * l) + (now_.rr * r);
    }

    double rate_;
    Matrix now_{};  // as it stands
    Matrix to_{};   // where it goes
    Matrix step_{}; // by how much a frame, while gliding
    int gliding_ = 0;
    // The lows kept mono: the frequency last turned on, its tan gliding, how
    // much of the filtered sound is taken (0 to 1) and the filters' states.
    double lowsAt_ = kLowestMonoBelow;
    Glide g_{};
    Glide amount_{};
    LowsState lowsState_{};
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
        return std::make_unique<Utility>(effect, sampleRate);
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
    case core::EffectKind::Multiband:
        return makeMultiband(effect, sampleRate);
    case core::EffectKind::Overdrive:
    case core::EffectKind::Distortion:
    case core::EffectKind::Fuzz:
        return makeDrivePedal(effect, sampleRate, false);
    case core::EffectKind::Amp:
        return makeAmp(effect, sampleRate, false);
    case core::EffectKind::Chorus:
    case core::EffectKind::Flanger:
    case core::EffectKind::Phaser:
    case core::EffectKind::Tremolo:
        return makeModulation(effect, sampleRate);
    case core::EffectKind::Rotary:
        return makeRotary(effect, sampleRate);
    case core::EffectKind::Wah:
        return makeWah(effect, sampleRate);
    case core::EffectKind::Volume:
        return makeVolume(effect, sampleRate);
    case core::EffectKind::Octaver:
    case core::EffectKind::Whammy:
        return makeSourceBlock(effect);
    case core::EffectKind::Cabinet:
        // Only in a rig, which offers it the response its files make
        // (Cabinet::offer()); until then it passes the sound through.
        return std::make_unique<Cabinet>(effect, sampleRate);
    case core::EffectKind::Split:
    case core::EffectKind::Mix:
        // Only in a rig, which routes the sound through them itself.
        break;
    case core::EffectKind::Capture:
        // Only in a rig, which hands it the capture its file holds
        // (CaptureBlock::hold()); until then it passes the sound through.
        return std::make_unique<CaptureBlock>(effect, sampleRate);
    case core::EffectKind::Gate:
        return makeGate(effect, sampleRate);
    }
    return std::make_unique<Utility>(core::Effect::of(core::EffectKind::Utility), sampleRate);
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

std::uint64_t overFullScale(std::span<const float> side) noexcept {
    const std::size_t n = side.size();
    f4::F4 most = f4::all(0.0f);
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        most = f4::larger(most, f4::magnitude(f4::loadu(side.data() + i)));
    }
    float peak = f4::largest(most);
    for (; i < n; ++i) {
        peak = std::max(peak, std::abs(side[i]));
    }
    if (!(peak > 1.0f)) {
        return 0;
    }
    return static_cast<std::uint64_t>(
        std::ranges::count_if(side, [](float x) { return std::abs(x) > 1.0f; }));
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
    for (const EffectLane& lane : lanes) {
        if (keeps(effects, lane)) {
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

bool EffectChain::keeps(std::span<const core::Effect> effects, const EffectLane& lane) noexcept {
    // Only the lanes of parameters these effects change, to values they
    // allow: a sequence made from another song brings others.
    if (lane.effect >= effects.size()) {
        return false;
    }
    const core::Effect& effect = effects[lane.effect];
    const std::span<const core::EffectParameter> parameters = core::effectParameters(effect.kind);
    const bool changed =
        std::ranges::contains(effect.changes, lane.parameter, &core::EffectChange::parameter);
    return changed && std::ranges::all_of(lane.points, [&](const MixPoint& point) {
               return parameters[lane.parameter].allows(point.value);
           });
}

void EffectChain::keyTo(std::size_t effect, std::shared_ptr<const detail::NoteSpans> spans,
                        std::int64_t lead) {
    if (effect >= effects_.size()) {
        return;
    }
    effects_[effect]->keyTo(std::move(spans), lead);
    keyed_ = std::ranges::any_of(effects_, &detail::EffectProcessor::keyed);
}

void EffectChain::follow(std::size_t effect, std::size_t parameter, std::span<const MixPoint> lane,
                         std::int64_t lead, double low, double high) {
    if (effect >= effects_.size() ||
        parameter >= core::effectParameters(effects_[effect]->kind()).size()) {
        return;
    }
    // The lane's value 0..1 turned into the parameter's, moved earlier by
    // `lead` frames: the sound it is given is that much behind the song's
    // frame. It stands at `low` before the first point.
    EffectLane made{.effect = effect, .parameter = parameter};
    made.points.reserve(lane.size() + 1);
    const double shift = static_cast<double>(lead) / rate_;
    made.points.push_back({.time = -1.0e9, .value = low, .gradual = false});
    for (const MixPoint& point : lane) {
        made.points.push_back({.time = point.time - shift,
                               .value = low + (point.value * (high - low)),
                               .gradual = point.gradual});
    }
    const auto at = std::ranges::find_if(lanes_, [&](const EffectLane& held) {
        return held.effect > effect || (held.effect == effect && held.parameter >= parameter);
    });
    if (at != lanes_.end() && at->effect == effect && at->parameter == parameter) {
        *at = std::move(made);
    } else {
        lanes_.insert(at, std::move(made));
    }
    effects_[effect]->moves(parameter);
    followed_ = true;
    // Where they stand at the start of the song, before it runs.
    takeLanes(0, true);
}

void EffectChain::lane(std::size_t effect, std::size_t parameter, std::span<const MixPoint> points,
                       std::int64_t lead) {
    if (effect >= effects_.size() || points.empty() ||
        (parameter != kBypassLane &&
         parameter >= core::effectParameters(effects_[effect]->kind()).size())) {
        return;
    }
    // The lane's points moved earlier by `lead` frames, as follow() moves
    // them: the sound it is given is that much behind the song's frame.
    EffectLane made{.effect = effect, .parameter = parameter};
    made.points.assign(points.begin(), points.end());
    const double shift = static_cast<double>(lead) / rate_;
    for (MixPoint& point : made.points) {
        point.time -= shift;
    }
    const auto at = std::ranges::find_if(lanes_, [&](const EffectLane& held) {
        return held.effect > effect || (held.effect == effect && held.parameter >= parameter);
    });
    if (at != lanes_.end() && at->effect == effect && at->parameter == parameter) {
        *at = std::move(made);
    } else {
        lanes_.insert(at, std::move(made));
    }
    if (parameter == kBypassLane) {
        effects_[effect]->movesBypass();
    } else {
        effects_[effect]->moves(parameter);
    }
    followed_ = true;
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

std::int64_t EffectChain::latencyOf(std::span<const core::Effect> effects, double sampleRate,
                                    bool exporting) {
    std::int64_t frames = 0;
    for (const core::Effect& effect : effects) {
        // A reverb and a delay are never late, and the largest to make.
        if (effect.bypassed || effect.kind == core::EffectKind::Reverb ||
            effect.kind == core::EffectKind::Delay) {
            continue;
        }
        const std::unique_ptr<detail::EffectProcessor> probe =
            detail::makeProcessor(effect, sampleRate, {});
        if (exporting) {
            probe->forExport();
        }
        frames += probe->latency();
    }
    return frames;
}

core::EffectKind EffectChain::kind(std::size_t effect) const noexcept {
    return effects_[effect]->kind();
}

detail::CaptureBlock* EffectChain::capture(std::size_t effect) noexcept {
    return effects_[effect]->kind() == core::EffectKind::Capture
               ? static_cast<detail::CaptureBlock*>(effects_[effect].get())
               : nullptr;
}

const detail::CaptureBlock* EffectChain::captureOf(std::size_t effect) const noexcept {
    return effects_[effect]->kind() == core::EffectKind::Capture
               ? static_cast<const detail::CaptureBlock*>(effects_[effect].get())
               : nullptr;
}

detail::Cabinet* EffectChain::cabinet(std::size_t effect) noexcept {
    return effects_[effect]->kind() == core::EffectKind::Cabinet
               ? static_cast<detail::Cabinet*>(effects_[effect].get())
               : nullptr;
}

void EffectChain::set(std::size_t effect, const core::Effect& value) noexcept {
    effects_[effect]->set(value);
}

void EffectChain::setValue(std::size_t effect, std::size_t parameter, double value) noexcept {
    if (effect < effects_.size()) {
        effects_[effect]->setValue(parameter, value);
    }
}

void EffectChain::hold(std::size_t effect, std::size_t parameter,
                       std::optional<double> value) noexcept {
    if (effect < effects_.size()) {
        effects_[effect]->hold(parameter, value);
    }
}

void EffectChain::solo(std::size_t effect, std::size_t part) noexcept {
    if (effect < effects_.size()) {
        effects_[effect]->solo(part);
    }
}

bool EffectChain::carries(std::span<const core::Effect> effects, std::span<const EffectLane> lanes,
                          std::span<const TempoPoint> tempi) const noexcept {
    if (!fits(effects)) {
        return false;
    }
    // The lanes it would keep, in order, are those it holds.
    std::size_t kept = 0;
    for (const EffectLane& lane : lanes) {
        if (keeps(effects, lane)) {
            if (kept == lanes_.size() || !(lanes_[kept] == lane)) {
                return false;
            }
            ++kept;
        }
    }
    // The lanes a rig's blocks follow are compared by the rig.
    if (kept != lanes_.size() && !followed_) {
        return false;
    }
    // A kind that follows the tempo was made for these tempi (a delay's
    // room among them); the others never read them.
    return std::ranges::none_of(effects_, &detail::EffectProcessor::followsTempo) ||
           std::ranges::equal(tempi_, tempi);
}

std::int64_t EffectChain::latency() const noexcept {
    std::int64_t frames = 0;
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        frames += effect->latency();
    }
    return frames;
}

namespace {

// The most places a chain's latency may change within one block before the
// last is moved instead (a block of a second holds 188 grid points).
constexpr std::size_t kMostLatencySteps = 256;

} // namespace

void EffectChain::followLatency() {
    steps_.reserve(kMostLatencySteps);
}

void EffectChain::startBlock(const float* start) noexcept {
    steps_.clear();
    blockStart_ = start;
}

std::span<const LatencyStep> EffectChain::latencySteps() const noexcept {
    return steps_;
}

void EffectChain::noteLatency(const float* left) noexcept {
    if (blockStart_ == nullptr || steps_.capacity() == 0) {
        return;
    }
    const std::int64_t frames = latency();
    if (!steps_.empty() && steps_.back().frames == frames) {
        return;
    }
    const auto from = static_cast<std::size_t>(left - blockStart_);
    if (steps_.size() == steps_.capacity()) {
        steps_.back() = {.from = from, .frames = frames}; // never allocates
        return;
    }
    steps_.push_back({.from = from, .frames = frames});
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

std::size_t EffectChain::bands(std::size_t effect) const noexcept {
    return effect < effects_.size() ? effects_[effect]->bands() : 0;
}

float EffectChain::bandReduction(std::size_t effect, std::size_t band) const noexcept {
    return effect < effects_.size() ? effects_[effect]->bandReduction(band) : 0.0f;
}

void EffectChain::sleep() noexcept {
    // What it took over is forgotten too: the next sound wakes it reset.
    // Each effect is told, those it took over among them, which an older
    // chain left awake.
    adopted_ = false;
    asleep_ = true;
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->rest(true);
    }
    passing_ = false;
}

void EffectChain::settle(bool asleep) noexcept {
    if (asleep == asleep_) {
        return;
    }
    asleep_ = asleep;
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->rest(asleep);
    }
}

bool EffectChain::awake() const noexcept {
    // Before it first runs, an effect it took over that rang in its chain
    // rings in this one.
    return !asleep_ ||
           (adopted_ && std::ranges::any_of(effects_, [](const auto& e) { return !e->resting(); }));
}

void EffectChain::takeAdopted() noexcept {
    adopted_ = false;
    const bool asleep = std::ranges::all_of(effects_, [](const auto& e) { return e->resting(); });
    // The flags of the effects it made are the chain's; those of the effects
    // it took over, the older chain's, which no longer runs.
    asleep_ = !asleep;
    settle(asleep);
    passing_ = false;
    quiet_ = 0;
}

bool EffectChain::keep(std::size_t effect, const EffectChain& donor, std::size_t from) {
    if (&donor == this || donor.rate_ != rate_ || effect >= effects_.size() ||
        from >= donor.effects_.size()) {
        return false;
    }
    const std::shared_ptr<detail::EffectProcessor>& kept = donor.effects_[from];
    const detail::EffectProcessor& made = *effects_[effect];
    // One keyed by notes was handed where they are as this chain was made
    // (keyTo()): it is made anew.
    if (kept == effects_[effect] || kept->keyed() || made.keyed() || !kept->movesAs(made) ||
        !kept->madeAs(made)) {
        return false;
    }
    effects_[effect] = kept;
    adopted_ = true;
    return true;
}

std::size_t EffectChain::keep(const EffectChain& donor, std::span<const core::Effect> effects) {
    if (effects.size() != effects_.size()) {
        return 0; // not the effects it was made of
    }
    std::size_t kept = 0;
    for (std::size_t e = 0; e < effects.size(); ++e) {
        const core::EffectId id = effects[e].id;
        if (id == 0) {
            continue;
        }
        const auto found = std::ranges::find(donor.effects_, id, &detail::EffectProcessor::id);
        if (found == donor.effects_.end() ||
            !keep(e, donor, static_cast<std::size_t>(found - donor.effects_.begin()))) {
            continue;
        }
        set(e, effects[e]);
        ++kept;
    }
    return kept;
}

void EffectChain::forExport() noexcept {
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->forExport();
    }
}

void EffectChain::takeLanes(std::int64_t frame, bool snap) noexcept {
    const double seconds = static_cast<double>(frame) / rate_;
    bool valued = false; // the effect's lanes so far moved a parameter
    for (std::size_t l = 0; l < lanes_.size(); ++l) {
        const EffectLane& lane = lanes_[l];
        detail::EffectProcessor& effect = *effects_[lane.effect];
        if (lane.parameter == kBypassLane) {
            // A block's bypass (ADR-0410, section 2): off at 1.
            const double base = effect.bypassBase() ? 1.0 : 0.0;
            effect.moveBypass(mixValueAt(lane.points, seconds, base) >= 0.5, snap);
        } else {
            effect.move(lane.parameter,
                        mixValueAt(lane.points, seconds, effect.base(lane.parameter)));
            valued = true;
        }
        // Lanes go by effect: the last of an effect's hands its values over.
        if (l + 1 == lanes_.size() || lanes_[l + 1].effect != lane.effect) {
            if (valued) {
                effect.retake(snap);
            }
            valued = false;
        }
    }
}

void EffectChain::process(std::span<float> left, std::span<float> right) noexcept {
    if (adopted_) {
        takeAdopted();
    }
    framed_ = false;
    run(left, right);
}

void EffectChain::takeTempo(std::int64_t frame, bool snap) noexcept {
    const double perWhole =
        perWholeAt(tempi_, static_cast<double>(frame) / rate_, detail::kNoTempo);
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        if (effect->followsTempo()) {
            effect->tempo(perWhole, snap);
        }
    }
}

void EffectChain::process(std::span<float> left, std::span<float> right, std::int64_t frame,
                          bool held) noexcept {
    if (adopted_) {
        takeAdopted();
    }
    if (!moves()) {
        run(left, right);
        return;
    }
    if (held) {
        // Standing at the values there, the next frames a jump. Held there
        // already, its values are those but for one handed over meanwhile (a
        // knob dragged over a tail, or let go), which glides.
        if (frame != heldAt_) {
            heldAt_ = frame;
            heldFrames_ = 0;
        }
        const bool snap = heldFrames_ == 0;
        if (snap) {
            passing_ = false; // what passed was elsewhere in the song
        }
        takeLanes(frame, snap);
        takeTempo(frame, snap);
        framed_ = true;
        pieceFrame_ = frame + heldFrames_;
        run(left, right);
        heldFrames_ += static_cast<std::int64_t>(left.size());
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
        if (now != next_) {
            passing_ = false; // what passed was elsewhere in the song
        }
        if (now != next_ || into == 0) {
            const bool snap = now != next_ || (asleep_ && (!passing_ || lanes_.empty()));
            takeLanes(now - into + kGrid, snap);
            if (!tempi_.empty()) {
                takeTempo(now - into + kGrid, snap);
            }
        }
        framed_ = true;
        pieceFrame_ = now;
        heldFrames_ = 0;
        run(left.subspan(at, count), right.empty() ? right : right.subspan(at, count));
        at += count;
        next_ = now + static_cast<std::int64_t>(count);
    }
}

void EffectChain::copyToTaps(std::size_t effect, bool after, std::span<const float> left,
                             std::span<const float> right, std::size_t at,
                             std::size_t count) noexcept {
    for (EffectTap* tap = taps_; tap != nullptr; tap = tap->next) {
        // A tap of an effect past the last copies what the chain gives.
        const std::size_t place = std::min(tap->effect, effects_.size() - 1);
        const bool afterIt = tap->after || tap->effect >= effects_.size();
        if (place != effect || afterIt != after) {
            continue;
        }
        const std::size_t from = tap->frames + at;
        if (from >= tap->left.size()) {
            continue;
        }
        const std::size_t n = std::min(count, tap->left.size() - from);
        std::copy_n(left.begin() + static_cast<std::ptrdiff_t>(at), n,
                    tap->left.begin() + static_cast<std::ptrdiff_t>(from));
        const std::span<const float> side = right.empty() ? left : right;
        std::copy_n(side.begin() + static_cast<std::ptrdiff_t>(at), n,
                    tap->right.begin() + static_cast<std::ptrdiff_t>(from));
    }
}

void EffectChain::noteRun(std::size_t effect, std::span<const float> left,
                          std::span<const float> right) noexcept {
    const detail::EffectProcessor& ran = *effects_[effect];
    // One that leaves the sound as it is goes over nothing and takes nothing
    // off: what reached it did.
    if (!ran.active()) {
        return;
    }
    if (over_ != nullptr) {
        const std::uint64_t over = detail::overFullScale(left) + detail::overFullScale(right);
        if (over != 0) {
            over_[effect]->fetch_add(over, std::memory_order_relaxed);
        }
    }
    if (deepest_ != nullptr) {
        BandReductions& deepest = deepest_[effect];
        const std::size_t bands = std::min(ran.bands(), kMeteredBands);
        for (std::size_t b = 0; b < bands; ++b) {
            deepest[b] = std::max(deepest[b], ran.bandReduction(b));
        }
    }
}

void EffectChain::run(std::span<float> left, std::span<float> right) noexcept {
    if (taps_ == nullptr || effects_.empty()) {
        runEffects(left, right);
        return;
    }
    // The frames as they come: what every tap holds of a frame no effect
    // runs over. The frames effects run over are copied again as they run.
    for (std::size_t e = 0; e < effects_.size(); ++e) {
        copyToTaps(e, false, left, right, 0, left.size());
        copyToTaps(e, true, left, right, 0, left.size());
    }
    runEffects(left, right);
    for (EffectTap* tap = taps_; tap != nullptr; tap = tap->next) {
        tap->frames += left.size();
    }
}

void EffectChain::runEffects(std::span<float> left, std::span<float> right) noexcept {
    if (effects_.empty()) {
        return;
    }
    bool any = false;
    std::int64_t tail = 0;
    for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
        effect->prepare();
        if (effect->active()) {
            any = true;
            tail += effect->tail();
        }
    }
    noteLatency(left.data());
    if (!any) {
        // Nothing to compute: the frames go through as they are, and an
        // effect turned on later starts from a reset state. Sound going
        // through is told apart from silence (passing_): a step of a lane's
        // value is then glided to, as when awake, and not jumped to, as when
        // nothing sounds that it could be heard in. The last frame alone
        // says so, whatever the blocks: from a silent one nothing can jump.
        settle(true);
        if (!left.empty()) {
            passing_ = left.back() != 0.0f || (!right.empty() && right.back() != 0.0f);
        }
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
                passing_ = false;
                return; // silence in, silence out
            }
            at += *first;
            const bool passing = passing_ && *first == 0;
            for (const std::shared_ptr<detail::EffectProcessor>& effect : effects_) {
                effect->reset(passing);
            }
            settle(false);
            passing_ = false;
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
            for (std::size_t e = 0; e < effects_.size(); ++e) {
                if (taps_ != nullptr) {
                    copyToTaps(e, false, left, right, at, count);
                }
                if (effects_[e]->active()) {
                    if (keyed_ && framed_) {
                        // Where the frames it runs are in the song, though a
                        // silent stretch before them was not run.
                        effects_[e]->position(pieceFrame_ + static_cast<std::int64_t>(at));
                    }
                    if (spent_ == nullptr) {
                        effects_[e]->run(left.subspan(at, count), runRight);
                    } else {
                        // Its time, while its rig is measured (ADR-0410, section 12).
                        const auto start = std::chrono::steady_clock::now();
                        effects_[e]->run(left.subspan(at, count), runRight);
                        spent_[e] += static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count());
                    }
                    if (over_ != nullptr || deepest_ != nullptr) {
                        noteRun(e, left.subspan(at, count), runRight);
                    }
                } else {
                    effects_[e]->pass();
                }
                if (taps_ != nullptr) {
                    copyToTaps(e, true, left, right, at, count);
                }
            }
        }
        quiet_ = quiet;
        settle(end < n);
        passing_ = false;
        at = end;
    }
}

} // namespace ghostnote::audio
