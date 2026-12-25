// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay as the audio thread runs it (ADR-0346): echoes at a time in ms or
// in note values from the tempo map, each the feedback's share of the last,
// through a low and a high cut in the loop, each side its own or bouncing
// from one side to the other; a new time crossfaded from the old one, so that
// the echoes keep their pitch. Its character (ADR-0412, section 7): the
// saturation's core in the loop, so that each repeat is driven once more; the
// read head wobbling (wow), and a new time slid to as a tape's is, its pitch
// bending, read between the samples. Ducking (section 8): the echoes lowered
// while the input plays, by a follower of its level.
#include "colour.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

namespace {

using DelP = core::DelayParameter;
using core::DelayMode;

// The longest time in ms (the parameter's top) and the longest any time
// reaches, in note values too.
constexpr double kMostMs = 2000.0;
constexpr double kMostSeconds = 4.0;
// A new time is crossfaded in over this long.
constexpr double kFadeSeconds = 0.02;
// The tail runs until the echoes have fallen this far below the first.
constexpr double kTailDb = 100.0;
// The top of the high cut: there, none.
constexpr double kNoHighCut = 20000.0;
// The wow at 100 %: the read head swings this far each way, mostly slowly
// (the wow) and a little fast (the flutter), as a worn tape machine's.
constexpr double kWowMostSeconds = 0.0016;
constexpr double kWowHz = 0.7;
constexpr double kFlutterHz = 6.1;
constexpr double kFlutterShare = 0.05;
// The wobble's sines are worked out afresh every this many frames from the
// frames run since the delay was reset, and turned a frame at a time between.
constexpr std::int64_t kWobbleRenew = 256;
// A slide moves the read head at most this many frames a frame: the pitch
// held between an octave down and a fifth up.
constexpr double kMostSlide = 0.5;
// A slide this close to its time stands there.
constexpr double kLanded = 1e-3;
// Ducking: the input's level followed this fast as it rises; at this level
// (-30 dBFS) the echoes are lowered by half the duck's depth, nearer all of
// it the louder the input.
constexpr double kDuckAttackSeconds = 0.005;
constexpr float kDuckHalf = 0.0316f;
// The frames the loop is coloured in at most at a time.
constexpr std::size_t kPiece = 256;
// The nearest a read between samples goes, so that its four points are
// written: a sample before the one at its floor.
constexpr double kNearest = 2.0;

// The time in frames, crossfading from `from` to `to` while `left` frames of
// `frames` are left, then to `pending` if it is above 0.
struct Fade {
    std::int32_t from = 1;
    std::int32_t to = 1;
    std::int32_t pending = 0;
    int left = 0;
    int frames = 1;

    // The weight of `to` this frame (1 when it stands there), `from` and `to`
    // read before it moves them; a crossfade ending starts the pending one.
    float step() noexcept {
        if (left == 0) {
            return 1.0f;
        }
        const float t = 1.0f - (static_cast<float>(left) / static_cast<float>(frames));
        if (--left == 0) {
            from = to;
            if (pending > 0) {
                to = pending;
                pending = 0;
                left = frames;
            }
        }
        // A smooth step: its slope 0 where it starts and where it ends.
        return t * t * (3.0f - (2.0f * t));
    }
};

// The low and the high cut in the loop, each side's state.
struct Cuts {
    Cut low{};
    Cut high{};
    bool lowOn = false;
    bool highOn = false;
    std::array<CutState, 4> state{}; // each side's low cut, then each side's high cut

    [[nodiscard]] float run(float x, std::size_t side) noexcept {
        if (lowOn) {
            x = state[side].high(low, x);
        }
        if (highOn) {
            x = state[2 + side].low(high, x);
        }
        return flush(x);
    }
};

// The sample of `line` (`length` frames) written `delay` frames (1 to
// `length`) before the next one goes at `at`.
[[nodiscard]] inline float read(const float* line, std::int32_t length, std::int32_t at,
                                std::int32_t delay) noexcept {
    std::int32_t i = at - delay;
    if (i < 0) {
        i += length;
    }
    return line[i];
}

// The echo of `line` this frame: at `to`, or between `from` and `to` by
// `weight` while a crossfade runs.
[[nodiscard]] inline float echo(const float* line, std::int32_t length, std::int32_t at,
                                std::int32_t from, std::int32_t to, float weight) noexcept {
    const float now = read(line, length, at, to);
    if (weight >= 1.0f) {
        return now;
    }
    const float was = read(line, length, at, from);
    return was + (weight * (now - was));
}

// The sound of `line` `delay` frames (kNearest to `length` - 3) before the
// next frame goes at `at`, between the samples: a cubic through the four
// around it (Catmull-Rom), which damps the highs far less than a straight
// line would on every pass through the loop.
[[nodiscard]] inline float readBetween(const float* line, std::int32_t length, std::int32_t at,
                                       double delay) noexcept {
    const auto whole = static_cast<std::int32_t>(delay);
    const auto t = static_cast<float>(delay - static_cast<double>(whole));
    // From the newest of the four, a frame after the floor, back.
    std::int32_t i = at - whole + 1;
    if (i < 0) {
        i += length;
    }
    const float p0 = line[i];
    i = i == 0 ? length - 1 : i - 1;
    const float p1 = line[i];
    i = i == 0 ? length - 1 : i - 1;
    const float p2 = line[i];
    i = i == 0 ? length - 1 : i - 1;
    const float p3 = line[i];
    return p1 + (0.5f * t *
                 (p2 - p0 +
                  (t * ((2.0f * p0) - (5.0f * p1) + (4.0f * p2) - p3 +
                        (t * ((3.0f * (p1 - p2)) + p3 - p0))))));
}

// The echo of `line` between the samples: at `to`, or between `from` and
// `to` by `weight` while a crossfade runs.
[[nodiscard]] inline float echoBetween(const float* line, std::int32_t length, std::int32_t at,
                                       double from, double to, float weight) noexcept {
    const float now = readBetween(line, length, at, to);
    if (weight >= 1.0f) {
        return now;
    }
    const float was = readBetween(line, length, at, from);
    return was + (weight * (now - was));
}

// The wow's wobble, from -1 to 1: a slow sine and a little of a fast one,
// their phases from the frames run since the delay was reset, never the
// clock, so that a render wobbles as playback does. Each is turned a frame
// at a time and worked out afresh every kWobbleRenew frames, so that where
// it stands on a frame does not depend on how the frames were split.
class Wobble {
public:
    void tune(double rate) noexcept {
        slow_.turn(kWowHz / rate);
        fast_.turn(kFlutterHz / rate);
    }

    // Stands at frame `frame` since the reset.
    void seek(std::int64_t frame) noexcept {
        const std::int64_t renewed = frame - (frame % kWobbleRenew);
        renew(renewed);
        for (std::int64_t f = renewed; f < frame; ++f) {
            slow_.step();
            fast_.step();
        }
        frame_ = frame;
    }

    [[nodiscard]] std::int64_t frame() const noexcept { return frame_; }

    [[nodiscard]] double value() const noexcept {
        return ((1.0 - kFlutterShare) * slow_.sine) + (kFlutterShare * fast_.sine);
    }

    void next() noexcept {
        if (++frame_ % kWobbleRenew == 0) {
            renew(frame_);
        } else {
            slow_.step();
            fast_.step();
        }
    }

private:
    struct Sine {
        double cycles = 0.0; // a frame's share of a turn
        double turnCos = 1.0;
        double turnSin = 0.0;
        double cosine = 1.0;
        double sine = 0.0;

        void turn(double perFrame) noexcept {
            cycles = perFrame;
            turnCos = std::cos(2.0 * std::numbers::pi * perFrame);
            turnSin = std::sin(2.0 * std::numbers::pi * perFrame);
        }
        void at(std::int64_t frame) noexcept {
            const double whole = cycles * static_cast<double>(frame);
            const double phase = 2.0 * std::numbers::pi * (whole - std::floor(whole));
            cosine = std::cos(phase);
            sine = std::sin(phase);
        }
        void step() noexcept {
            const double c = (cosine * turnCos) - (sine * turnSin);
            sine = (sine * turnCos) + (cosine * turnSin);
            cosine = c;
        }
    };

    void renew(std::int64_t frame) noexcept {
        slow_.at(frame);
        fast_.at(frame);
    }

    Sine slow_{};
    Sine fast_{};
    std::int64_t frame_ = -1;
};

class Delay final : public EffectProcessor {
public:
    Delay(const core::Effect& effect, double sampleRate, double longestWhole)
        : EffectProcessor(effect), rate_(sampleRate), colour_(sampleRate, Colour::Level::Unity) {
        fade_.frames = std::max(1, static_cast<int>(std::lround(kFadeSeconds * sampleRate)));
        // Room for the longest time in ms, or a whole note at the slowest
        // tempo of the song, whichever is longer, up to kMostSeconds; and
        // past it the wow's swing and the four points of a read between
        // the samples.
        const double seconds = std::min(std::max(kMostMs / 1000.0, longestWhole), kMostSeconds);
        mostDelay_ = static_cast<std::int32_t>(std::ceil(seconds * sampleRate)) + 1;
        wowMost_ = kWowMostSeconds * sampleRate;
        length_ = mostDelay_ + static_cast<std::int32_t>(std::ceil(wowMost_)) + 4;
        memory_.assign(2 * static_cast<std::size_t>(length_), 0.0f);
        wobble_.tune(sampleRate);
        duckRise_ = static_cast<float>(1.0 - std::exp(-1.0 / (kDuckAttackSeconds * sampleRate)));
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] bool followsTempo() const noexcept override { return true; }

    [[nodiscard]] bool madeAs(const EffectProcessor& other) const noexcept override {
        // Its line holds room for a whole note at the song's slowest tempo:
        // one made for a slower tempo needs more.
        const auto* delay = dynamic_cast<const Delay*>(&other);
        return delay != nullptr && delay->mostDelay_ == mostDelay_ && delay->length_ == length_;
    }

    void tempo(double secondsPerWhole, bool snap) noexcept override {
        perWhole_ = secondsPerWhole;
        if (syncWholes_ > 0.0) {
            retime(snap);
        }
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        // The character first: its latency comes off the time.
        const auto character = static_cast<core::DelayCharacter>(values[DelP::kCharacter]);
        colour_.set(character == core::DelayCharacter::Tape   ? core::EffectColour::Tape
                    : character == core::DelayCharacter::Warm ? core::EffectColour::Warm
                                                              : core::EffectColour::None,
                    values[DelP::kDrive], snap);
        wow_.retune(values[DelP::kWow] / 100.0, snap);
        const double glide = values[DelP::kGlide] / 1000.0;
        glideOn_ = glide > 0.0;
        // Three of its time constants in the glide: 95 % of the way there;
        // up to full speed in a crossfade's time, or as fast as the glide's
        // own slowing down needs.
        slideStep_ = 1.0 - std::exp(-3.0 / ((glideOn_ ? glide : kFadeSeconds) * rate_));
        slideTurn_ = std::max(kMostSlide / (kFadeSeconds * rate_), slideStep_);
        // The duck's depth as the share of the echoes it takes away.
        const bool ducked = duck_.now != 0.0f || duck_.gliding();
        duck_.retune(1.0 - std::pow(10.0, -values[DelP::kDuck] / 20.0), snap);
        if (!ducked) {
            level_ = 0.0f; // its follower starts afresh
        }
        duckFall_ =
            static_cast<float>(1.0 - std::exp(-1.0 / (values[DelP::kRelease] / 1000.0 * rate_)));
        timeMs_ = values[DelP::kTime];
        syncWholes_ = syncWholes(values[DelP::kTimeNote]);
        retime(snap);
        feedback_.retune(values[DelP::kFeedback] / 100.0, snap);
        pingPong_ = static_cast<DelayMode>(values[DelP::kMode]) == DelayMode::PingPong;
        cuts_.lowOn = values[DelP::kLowCut] > 0.0;
        if (cuts_.lowOn) {
            cuts_.low.tune(values[DelP::kLowCut], rate_);
        }
        cuts_.highOn = values[DelP::kHighCut] < kNoHighCut;
        if (cuts_.highOn) {
            cuts_.high.tune(values[DelP::kHighCut], rate_);
        }
        width_.retune(values[DelP::kWidth] / 100.0, snap);
        mix_.retune(values[DelP::kMix] / 100.0, snap);
        retail();
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now > 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool between = sliding_ || wow_.now != 0.0f || wow_.gliding();
        const bool coloured = colour_.sounds();
        const bool ducked = duck_.now != 0.0f || duck_.gliding();
        if (between) {
            if (coloured) {
                runShaped<true, true>(left, right, ducked);
            } else {
                runShaped<true, false>(left, right, ducked);
            }
        } else if (coloured) {
            runShaped<false, true>(left, right, ducked);
        } else if (ducked) {
            runShaped<false, false>(left, right, true);
        } else if (right.empty()) {
            runMono(left);
        } else if (pingPong_) {
            runStereo<true>(left, right);
        } else {
            runStereo<false>(left, right);
        }
        ran_ += static_cast<std::int64_t>(left.size());
    }

    void resume() noexcept override { clear(); }

    void clear() noexcept override {
        std::ranges::fill(memory_, 0.0f);
        at_ = 0;
        cuts_.state = {};
        // The time where it goes.
        if (fade_.pending > 0) {
            fade_.to = fade_.pending;
        }
        fade_.from = fade_.to;
        fade_.pending = 0;
        fade_.left = 0;
        slideNow_ = fade_.to;
        slideSpeed_ = 0.0;
        sliding_ = false;
        longest_ = fade_.to;
        colour_.reset();
        level_ = 0.0f;
        ran_ = 0;
        wobble_ = {};
        wobble_.tune(rate_);
        retail();
    }

private:
    // The time in frames from the values and the tempo: crossfaded to from
    // where it stands, after the crossfade under way if one is, or, with
    // `snap`, there at once.
    // The colour in the loop is its latency late: the read comes that much
    // sooner, so that each echo still comes at the time. With a glide, a new
    // time is slid to from where the head stands instead, the pitch bending
    // while it moves; a slide under way when the glide is turned off ends
    // as fast as a crossfade would.
    void retime(bool snap) noexcept {
        const double seconds =
            std::min(syncWholes_ > 0.0 ? syncWholes_ * perWhole_ : timeMs_ / 1000.0, kMostSeconds);
        const auto frames = static_cast<std::int32_t>(
            std::clamp(std::llround(seconds * rate_) - colour_.latencyFrames(),
                       static_cast<long long>(kNearest), static_cast<long long>(mostDelay_)));
        if (snap) {
            fade_.from = frames;
            fade_.to = frames;
            fade_.pending = 0;
            fade_.left = 0;
            slideNow_ = frames;
            slideSpeed_ = 0.0;
            sliding_ = false;
        } else if ((glideOn_ || sliding_) && fade_.left == 0) {
            if (!sliding_) {
                slideNow_ = fade_.to;
            }
            fade_.from = frames;
            fade_.to = frames;
            fade_.pending = 0;
            sliding_ = slideNow_ != static_cast<double>(frames);
            if (!sliding_) {
                slideSpeed_ = 0.0;
            }
        } else if (fade_.left > 0) {
            // Taken once this crossfade ends; none if it ends there anyway.
            fade_.pending = frames == fade_.to ? 0 : frames;
        } else if (frames != fade_.to) {
            fade_.from = fade_.to;
            fade_.to = frames;
            fade_.left = fade_.frames;
        }
        // A slide turning back runs on until it stops: as far as its speed
        // takes it while it slows.
        const double stopping =
            slideSpeed_ > 0.0 ? slideSpeed_ * slideSpeed_ / (2.0 * slideTurn_) : 0.0;
        longest_ = std::max({fade_.from, fade_.to, fade_.pending,
                             static_cast<std::int32_t>(std::ceil(slideNow_ + stopping)) + 1});
        retail();
    }

    // The tail from the values alone: echoes at the longest time they stood
    // at or moved to when last taken (the colour's latency and the wow's
    // swing with it), until the feedback has taken them kTailDb down (the
    // colour in the loop never raises them), and the crossfade's frames and
    // the colour's. It changes only where values are taken, on the grid,
    // never where a crossfade or a slide ends, so that where the chain falls
    // asleep does not depend on how the frames are split.
    void retail() noexcept {
        const double feedback =
            std::max(static_cast<double>(feedback_.now), static_cast<double>(feedback_.to));
        double echoes = 1.0;
        if (feedback > 0.0) {
            echoes += std::ceil(kTailDb / (-20.0 * std::log10(feedback)));
        }
        const double wow =
            std::max(static_cast<double>(wow_.now), static_cast<double>(wow_.to)) * wowMost_;
        const double period = static_cast<double>(longest_) +
                              static_cast<double>(colour_.latencyFrames()) + std::ceil(wow);
        tail_ =
            static_cast<std::int64_t>(echoes * period) + fade_.frames + colour_.tailFrames() + 1;
    }

    // Each run works on the members: kept in locals and written back at the
    // end of the run, as the compressor's state is, it measured no faster
    // (ADR-0346, section 5).
    void runMono(std::span<float> frames) noexcept {
        float* line = memory_.data();
        const std::int32_t length = length_;
        std::int32_t at = at_;
        Fade& fade = fade_;
        Cuts& cuts = cuts_;
        Glide& feedback = feedback_;
        Glide& mix = mix_;
        for (float& sample : frames) {
            const std::int32_t from = fade.from;
            const std::int32_t to = fade.to;
            const float weight = fade.step();
            const float wet = echo(line, length, at, from, to, weight);
            const float dry = sample;
            line[at] = cuts.run(dry + (feedback.next() * wet), 0);
            if (++at == length) {
                at = 0;
            }
            sample = dry + (mix.next() * (wet - dry));
        }
        // The width means nothing to one side, but glides on.
        for (std::size_t i = 0; i < frames.size() && width_.gliding(); ++i) {
            static_cast<void>(width_.next());
        }
        at_ = at;
    }

    template <bool PingPong>
    void runStereo(std::span<float> left, std::span<float> right) noexcept {
        float* lineLeft = memory_.data();
        const std::int32_t length = length_;
        float* lineRight = lineLeft + length;
        std::int32_t at = at_;
        Fade& fade = fade_;
        Cuts& cuts = cuts_;
        Glide& feedback = feedback_;
        Glide& width = width_;
        Glide& mix = mix_;
        const std::size_t n = left.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::int32_t from = fade.from;
            const std::int32_t to = fade.to;
            const float weight = fade.step();
            const float g = feedback.next();
            const float wetLeft = echo(lineLeft, length, at, from, to, weight);
            const float wetRight = echo(lineRight, length, at, from, to, weight);
            const float dryLeft = left[i];
            const float dryRight = right[i];
            if constexpr (PingPong) {
                // Both sides into the left, each echo then to the other side.
                lineLeft[at] = cuts.run((0.5f * (dryLeft + dryRight)) + (g * wetRight), 0);
                lineRight[at] = cuts.run(g * wetLeft, 1);
            } else {
                lineLeft[at] = cuts.run(dryLeft + (g * wetLeft), 0);
                lineRight[at] = cuts.run(dryRight + (g * wetRight), 1);
            }
            if (++at == length) {
                at = 0;
            }
            const float m = mix.next();
            const float mid = 0.5f * (wetLeft + wetRight);
            const float side = 0.5f * (wetLeft - wetRight) * width.next();
            left[i] = dryLeft + (m * (mid + side - dryLeft));
            right[i] = dryRight + (m * (mid - side - dryRight));
        }
        at_ = at;
    }

    // With the colour in the loop, or reading between the samples (a slide,
    // the wow), or `ducked`, or any of them: the run in pieces of at most
    // kPiece frames when coloured, each piece's echoes read from frames
    // written before it, coloured together and then written back.
    template <bool Between, bool Coloured>
    void runShaped(std::span<float> left, std::span<float> right, bool ducked) noexcept {
        float* lineLeft = memory_.data();
        const std::int32_t length = length_;
        float* lineRight = lineLeft + length;
        const bool stereo = !right.empty();
        const bool pingPong = stereo && pingPong_;
        std::int32_t at = at_;
        Fade& fade = fade_;
        Cuts& cuts = cuts_;
        Glide& feedback = feedback_;
        Glide& width = width_;
        Glide& mix = mix_;
        Glide& wow = wow_;
        Glide& duck = duck_;
        float level = level_;
        const float rise = duckRise_;
        const float fall = duckFall_;
        const double wowMost = wowMost_;
        const double farthest = static_cast<double>(length - 3);
        if constexpr (Between) {
            if (wobble_.frame() != ran_) {
                wobble_.seek(ran_);
            }
        }
        const std::size_t n = left.size();
        std::size_t done = 0;
        while (done < n) {
            const std::size_t most = Coloured ? std::min(n - done, kPiece) : n - done;
            const std::int32_t first = at;
            std::size_t i = 0;
            for (; i < most; ++i) {
                // Where the reads are this frame, before anything moves.
                double from = 0.0;
                double to = 0.0;
                if constexpr (Between) {
                    const double swing = static_cast<double>(wow.now) * wowMost * wobble_.value();
                    from =
                        std::clamp((sliding_ ? slideNow_ : fade.from) + swing, kNearest, farthest);
                    to = std::clamp((sliding_ ? slideNow_ : fade.to) + swing, kNearest, farthest);
                } else {
                    from = fade.from;
                    to = fade.to;
                }
                if constexpr (Coloured) {
                    // Every frame read must have been written before this
                    // piece: the newest a read between samples takes is a
                    // frame after its floor.
                    const double nearest = std::floor(std::min(from, to)) - (Between ? 1.0 : 0.0);
                    if (nearest < static_cast<double>(i + 1)) {
                        break;
                    }
                }
                const float weight = sliding_ ? 1.0f : fade.step();
                if constexpr (Between) {
                    if (sliding_) {
                        slideOn();
                    }
                    static_cast<void>(wow.next());
                    wobble_.next();
                }
                const float g = feedback.next();
                float wetLeft = 0.0f;
                float wetRight = 0.0f;
                if constexpr (Between) {
                    wetLeft = echoBetween(lineLeft, length, at, from, to, weight);
                    if (stereo) {
                        wetRight = echoBetween(lineRight, length, at, from, to, weight);
                    }
                } else {
                    const auto a = static_cast<std::int32_t>(from);
                    const auto b = static_cast<std::int32_t>(to);
                    wetLeft = echo(lineLeft, length, at, a, b, weight);
                    if (stereo) {
                        wetRight = echo(lineRight, length, at, a, b, weight);
                    }
                }
                const float dryLeft = left[done + i];
                const float m = mix.next();
                // Ducked, the echoes heard are lowered as the input's level
                // rises, those in the loop left as they are.
                float heard = 1.0f;
                if (ducked) {
                    const float in = stereo ? std::max(std::abs(dryLeft), std::abs(right[done + i]))
                                            : std::abs(dryLeft);
                    level = flush(level + ((in > level ? rise : fall) * (in - level)));
                    heard = 1.0f - (duck.next() * level / (level + kDuckHalf));
                }
                if (!stereo) {
                    const float written = cuts.run(dryLeft + (g * wetLeft), 0);
                    if constexpr (Coloured) {
                        pieceLeft_[i] = written;
                    } else {
                        lineLeft[at] = written;
                    }
                    static_cast<void>(width.next());
                    left[done + i] = dryLeft + (m * ((heard * wetLeft) - dryLeft));
                } else {
                    const float dryRight = right[done + i];
                    float writtenLeft = 0.0f;
                    float writtenRight = 0.0f;
                    if (pingPong) {
                        writtenLeft = cuts.run((0.5f * (dryLeft + dryRight)) + (g * wetRight), 0);
                        writtenRight = cuts.run(g * wetLeft, 1);
                    } else {
                        writtenLeft = cuts.run(dryLeft + (g * wetLeft), 0);
                        writtenRight = cuts.run(dryRight + (g * wetRight), 1);
                    }
                    if constexpr (Coloured) {
                        pieceLeft_[i] = writtenLeft;
                        pieceRight_[i] = writtenRight;
                    } else {
                        lineLeft[at] = writtenLeft;
                        lineRight[at] = writtenRight;
                    }
                    const float mid = 0.5f * heard * (wetLeft + wetRight);
                    const float side = 0.5f * heard * (wetLeft - wetRight) * width.next();
                    left[done + i] = dryLeft + (m * (mid + side - dryLeft));
                    right[done + i] = dryRight + (m * (mid - side - dryRight));
                }
                if (++at == length) {
                    at = 0;
                }
            }
            if constexpr (Coloured) {
                // The piece through the colour, then into the lines.
                colour_.process(std::span(pieceLeft_).first(i),
                                stereo ? std::span(pieceRight_).first(i) : std::span<float>{});
                std::int32_t w = first;
                for (std::size_t k = 0; k < i; ++k) {
                    lineLeft[w] = flush(pieceLeft_[k]);
                    if (stereo) {
                        lineRight[w] = flush(pieceRight_[k]);
                    }
                    if (++w == length) {
                        w = 0;
                    }
                }
            }
            done += i;
        }
        at_ = at;
        level_ = level;
    }

    // The read head a frame further on its slide: its speed a share of the
    // way left, at most kMostSlide, standing there once close enough. The
    // speed itself changes by at most slideTurn_ a frame, so that the pitch
    // bends without a corner where a slide starts or turns.
    void slideOn() noexcept {
        const double way = static_cast<double>(fade_.to) - slideNow_;
        if (std::abs(way) <= kLanded) {
            slideNow_ = fade_.to;
            slideSpeed_ = 0.0;
            sliding_ = false;
            return;
        }
        const double speed = std::clamp(way * slideStep_, -kMostSlide, kMostSlide);
        slideSpeed_ += std::clamp(speed - slideSpeed_, -slideTurn_, slideTurn_);
        slideNow_ += slideSpeed_;
    }

    double rate_;
    // Each side's line, length_ frames, one after the other, allocated once.
    std::vector<float> memory_;
    std::int32_t length_ = 0;
    std::int32_t mostDelay_ = 0; // the longest time the line holds, in frames
    std::int32_t at_ = 0;        // where the next frame goes
    Fade fade_{};
    std::int32_t longest_ = 1; // the longest of the fade's times when last taken
    double timeMs_ = 0.0;
    double syncWholes_ = 0.0;
    double perWhole_ = kNoTempo;
    Glide feedback_{};
    Glide width_{};
    Glide mix_{};
    bool pingPong_ = false;
    Cuts cuts_{};
    std::int64_t tail_ = 0;
    bool primed_ = false;
    // The character (ADR-0412, section 7).
    Colour colour_;
    std::array<float, kPiece> pieceLeft_{};
    std::array<float, kPiece> pieceRight_{};
    Glide wow_{};
    double wowMost_ = 0.0; // the swing at 100 %, in frames
    Wobble wobble_{};
    std::int64_t ran_ = 0; // frames run since the reset
    bool glideOn_ = false;
    bool sliding_ = false;
    double slideNow_ = 1.0; // where the read head stands while it slides
    double slideStep_ = 1.0;
    double slideSpeed_ = 0.0; // frames a frame
    double slideTurn_ = 1.0;  // the most the speed changes in a frame
    // Ducking (ADR-0412, section 8).
    Glide duck_{};          // the share of the echoes it takes away at most
    float level_ = 0.0f;    // the input's level followed
    float duckRise_ = 1.0f; // its follower's step towards a louder input
    float duckFall_ = 1.0f; // and towards a quieter one
};

} // namespace

std::unique_ptr<EffectProcessor> makeDelay(const core::Effect& effect, double sampleRate,
                                           double longestWhole) {
    return std::make_unique<Delay>(effect, sampleRate, longestWhole);
}

} // namespace ghostnote::audio::detail
