// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser as the audio thread runs it (ADR-0341): up to 24 bands of one
// to four state-variable sections each, retuned without zipper noise, then a
// warmth from the saturation's core (ADR-0412), the output with its auto gain
// and a band heard alone while its node is held (ADR-0424).
#include "colour.hpp"
#include "effect_processor.hpp"

#include <ghostnote/core/eq_design.hpp>
#include <ghostnote/core/eq_response.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using EqP = core::EqParameter;
using core::BandDesign;
using core::designBand;
using core::kMaxSections;
using core::SvfCoefficients;

// Below this a section's state is silence (ADR-0340).
constexpr double kTiny = 1e-20;

double flushed(double value) noexcept {
    return std::abs(value) < kTiny ? 0.0 : value;
}

// The coefficients one frame of a section runs on. Simper's
// "SvfLinearTrapOptimised2" computes, from the input v0 and the states,
//   v3 = v0 - low
//   v1 = a1 band + a2 v3,  v2 = low + a2 band + a3 v3
//   out = m0 v0 + m1 v1 + m2 v2
//   band' = 2 v1 - band,   low' = 2 v2 - low
// with a1 = 1 / (1 + g (g + k)), a2 = g a1, a3 = g a2. The same sums,
// gathered on the input and the states, take fewer operations, and the chain
// from one frame's state to the next is three long instead of five:
//   out   = o0 v0 + o1 band + o2 low
//   band' = s1 band + s2 v3
//   low'  = low + s2 band + s3 v3
struct Taps {
    double o0;
    double o1;
    double o2;
    double s1;
    double s2;
    double s3;

    explicit Taps(const SvfCoefficients& c) noexcept {
        const double a1 = 1.0 / (1.0 + (c.g * (c.g + c.k)));
        const double a2 = c.g * a1;
        const double a3 = c.g * a2;
        const double onV3 = (c.m1 * a2) + (c.m2 * a3);
        o0 = c.m0 + onV3;
        o1 = (c.m1 * a1) + (c.m2 * a2);
        o2 = c.m2 - onV3;
        s1 = (2.0 * a1) - 1.0;
        s2 = 2.0 * a2;
        s3 = 2.0 * a3;
    }
};

// One side's memory of a section.
struct Svf {
    double low;  // the second integrator's state
    double band; // the first's

    // One frame through the trapezoidal state-variable filter.
    float tick(float in, const Taps& t) noexcept {
        const auto v0 = static_cast<double>(in);
        const double v3 = v0 - low;
        const double out = (t.o0 * v0) + (t.o1 * band) + (t.o2 * low);
        const double nextBand = (t.s1 * band) + (t.s2 * v3);
        low = (low + (t.s2 * band)) + (t.s3 * v3);
        band = nextBand;
        return static_cast<float>(out);
    }
};

// One state-variable section: its coefficients as they stand, where they
// glide to and by how much each frame, and its memory on each side.
struct Section {
    SvfCoefficients now{};
    SvfCoefficients to{};
    SvfCoefficients step{};
    int gliding = 0; // frames of the glide still to come
    double tail = 0.0;
    std::array<double, 2> low{};  // the second integrator's state, per side
    std::array<double, 2> band{}; // the first's

    // Whether it changes the sound, as it stands or glides.
    [[nodiscard]] bool live() const noexcept { return gliding > 0 || !now.passes(); }

    // Starts a glide to `target`; with `snap`, goes there at once.
    void retune(const SvfCoefficients& target, double frames, bool snap) noexcept {
        if (snap) {
            now = target;
            to = target;
            gliding = 0;
            return;
        }
        if (target == to && (gliding > 0 || now == target)) {
            return;
        }
        if (target.passes() && !live()) {
            return; // passing the sound already
        }
        if (!live()) {
            // Passing the sound as it is, its state stale: from a reset state,
            // tuned where it goes, only its output gliding in.
            low = {};
            band = {};
            now.g = target.g;
            now.k = target.k;
        }
        SvfCoefficients mixTarget = target;
        if (target.passes()) {
            // Fading out: tuned where it stands while only its output glides.
            mixTarget.g = now.g;
            mixTarget.k = now.k;
        }
        to = mixTarget;
        step = {.g = (to.g - now.g) / frames,
                .k = (to.k - now.k) / frames,
                .m0 = (to.m0 - now.m0) / frames,
                .m1 = (to.m1 - now.m1) / frames,
                .m2 = (to.m2 - now.m2) / frames};
        gliding = kGlideFrames;
    }

    // Where it glides to, at once.
    void settle() noexcept {
        if (gliding > 0) {
            now = to;
            gliding = 0;
        }
    }

    // The next frame's coefficients while gliding.
    void advance() noexcept {
        if (--gliding == 0) {
            now = to;
            return;
        }
        now.g += step.g;
        now.k += step.k;
        now.m0 += step.m0;
        now.m1 += step.m1;
        now.m2 += step.m2;
    }

    // Runs it over `count` frames of `left` and `right` (empty for mono) from
    // `from`, while gliding: its coefficients move every frame.
    void glide(std::span<float> left, std::span<float> right, std::size_t from,
               std::size_t count) noexcept {
        // The state in locals: a store to the frames would otherwise have it
        // read again from memory every frame.
        Svf l{.low = low[0], .band = band[0]};
        Svf r{.low = low[1], .band = band[1]};
        const bool stereo = !right.empty();
        for (std::size_t i = from; i < from + count; ++i) {
            advance();
            const Taps taps(now);
            left[i] = l.tick(left[i], taps);
            if (stereo) {
                right[i] = r.tick(right[i], taps);
            }
        }
        keep(l, r);
    }

    // Runs it over `count` frames from `from` as it stands.
    void steady(std::span<float> left, std::span<float> right, std::size_t from,
                std::size_t count) noexcept {
        const Taps taps(now);
        Svf l{.low = low[0], .band = band[0]};
        Svf r{.low = low[1], .band = band[1]};
        float* const lp = left.data();
        if (right.empty()) {
            for (std::size_t i = from; i < from + count; ++i) {
                lp[i] = l.tick(lp[i], taps);
            }
        } else {
            float* const rp = right.data();
            for (std::size_t i = from; i < from + count; ++i) {
                lp[i] = l.tick(lp[i], taps);
                rp[i] = r.tick(rp[i], taps);
            }
        }
        keep(l, r);
    }

    void keep(const Svf& l, const Svf& r) noexcept {
        low = {l.low, r.low};
        band = {l.band, r.band};
    }

    void flush() noexcept {
        for (std::size_t side = 0; side < 2; ++side) {
            low[side] = flushed(low[side]);
            band[side] = flushed(band[side]);
        }
    }
};

// A gain that glides to new values over kGlideFrames frames.
struct Glide {
    double now = 1.0;
    double to = 1.0;
    double step = 0.0;
    int gliding = 0;

    void retune(double target, bool snap) noexcept {
        if (snap) {
            now = target;
            to = target;
            gliding = 0;
            return;
        }
        if (target == to) {
            return;
        }
        to = target;
        step = (to - now) / kGlideFrames;
        gliding = kGlideFrames;
    }

    [[nodiscard]] bool unity() const noexcept { return gliding == 0 && now == 1.0; }

    void apply(std::span<float> left, std::span<float> right) noexcept {
        const bool stereo = !right.empty();
        std::size_t i = 0;
        for (; i < left.size() && gliding > 0; ++i) {
            now = --gliding == 0 ? to : now + step;
            const auto gain = static_cast<float>(now);
            left[i] *= gain;
            if (stereo) {
                right[i] *= gain;
            }
        }
        if (now == 1.0) {
            return;
        }
        const auto gain = static_cast<float>(now);
        for (std::size_t j = i; j < left.size(); ++j) {
            left[j] *= gain;
        }
        if (stereo) {
            for (std::size_t j = i; j < right.size(); ++j) {
                right[j] *= gain;
            }
        }
    }
};

// A share from 0 to 1 that glides over kGlideFrames frames, a step a frame.
struct Ramp {
    double now = 0.0;
    double to = 0.0;
    double step = 0.0;
    int gliding = 0;

    void retune(double target) noexcept {
        if (target == to) {
            return;
        }
        to = target;
        step = (to - now) / kGlideFrames;
        gliding = kGlideFrames;
    }

    [[nodiscard]] bool off() const noexcept { return gliding == 0 && now == 0.0; }

    double next() noexcept {
        if (gliding > 0) {
            now = --gliding == 0 ? to : now + step;
        }
        return now;
    }
};

// The frames a band heard alone runs at a time, through buffers of its own.
constexpr std::size_t kSoloFrames = 256;
// The narrowest and widest a band heard alone is.
constexpr double kSoloLeastQ = 0.3;
constexpr double kSoloMostQ = 40.0;
// 100 dB down, as a factor on amplitude: where a tail ends (ADR-0340).
const double kSoloTailDepth = std::log(1e5);

// An equaliser: each band's sections in band order, its warmth, then the
// output gain, raised or lowered by the auto gain's estimate when it is on
// (core::eqAutoGain()). A band heard alone (solo()) is a band-pass at its
// frequency and width over the frames as they came, faded in over the
// equaliser's sound and out again.
// Only the bands whose values moved are designed again, at the start of the
// block that takes them; a band that changes nothing runs nothing.
class Equalizer final : public EffectProcessor {
public:
    Equalizer(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), warmth_(sampleRate),
          estimate_(sampleRate, core::eqEstimateFrequencies()) {
        takeFirst();
        primed_ = true;
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        double output = values[EqP::kOutput];
        if (values[EqP::kAutoGain] != 0.0) {
            // Worked out again only for the bands that moved (core::EqCurve).
            static_cast<void>(estimate_.take(values));
            output += std::clamp(-core::eqLevelChange(estimate_.bands()), -core::kMostAutoGain,
                                 core::kMostAutoGain);
        }
        output_.retune(std::pow(10.0, output / 20.0), snap);
        // The amount opens the warm sound's share and drives it alike, so
        // that a little is gentle (ADR-0412).
        const double warmth = values[EqP::kWarmth] / 100.0;
        warmth_.set(warmth > 0.0 ? core::EffectColour::Warm : core::EffectColour::None,
                    warmth * EqP::kMostWarmthDrive, snap, warmth);
        for (std::size_t b = 0; b < EqP::kBands; ++b) {
            const core::EqBand band = core::eqBand(values, b);
            if (primed_ && band == bands_[b]) {
                if (snap) {
                    // Where it glides to, at once: nothing to design again.
                    for (Section& section : sections_[b]) {
                        section.settle();
                    }
                }
                continue;
            }
            bands_[b] = band;
            const BandDesign design = designBand(band, rate_);
            for (std::size_t s = 0; s < kMaxSections; ++s) {
                Section& section = sections_[b][s];
                section.retune(design.sections[s], kGlideFrames, snap);
                if (s < design.count) {
                    section.tail = design.tails[s];
                }
            }
        }
        if (soloing_ != kNoSolo) {
            tuneSolo(snap);
        }
    }

    void takeSolo(std::size_t band) noexcept override {
        if (band >= EqP::kBands) {
            soloing_ = kNoSolo;
            solo_.retune(0.0);
            return;
        }
        const bool starting = solo_.off();
        soloing_ = band;
        if (starting) {
            soloSection_.low = {};
            soloSection_.band = {};
        }
        tuneSolo(starting);
        solo_.retune(1.0);
    }

    [[nodiscard]] bool changes() const noexcept override {
        if (!output_.unity() || warmth_.sounds() || !solo_.off()) {
            return true;
        }
        for (const std::array<Section, kMaxSections>& band : sections_) {
            for (const Section& section : band) {
                if (section.live()) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        // The sections run one after another: their tails add up.
        double frames = 0.0;
        for (const std::array<Section, kMaxSections>& band : sections_) {
            for (const Section& section : band) {
                if (section.live()) {
                    frames += section.tail;
                }
            }
        }
        if (!solo_.off()) {
            frames = std::max(frames, soloSection_.tail);
        }
        return static_cast<std::int64_t>(frames) + warmth_.tailFrames();
    }

    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return warmth_.latencyFrames();
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (solo_.off()) {
            run(left, right);
            return;
        }
        // A band heard alone: the frames as they came through its band-pass,
        // in pieces of buffers of its own, over what the equaliser makes of
        // them.
        const bool stereo = !right.empty();
        for (std::size_t at = 0; at < left.size(); at += kSoloFrames) {
            const std::size_t count = std::min(kSoloFrames, left.size() - at);
            const std::span<float> l = left.subspan(at, count);
            const std::span<float> r = stereo ? right.subspan(at, count) : right;
            const std::span<float> soloLeft = std::span(soloLeft_).first(count);
            const std::span<float> soloRight =
                stereo ? std::span(soloRight_).first(count) : std::span<float>{};
            std::ranges::copy(l, soloLeft.begin());
            if (stereo) {
                std::ranges::copy(r, soloRight.begin());
            }
            const std::size_t gliding =
                std::min(count, static_cast<std::size_t>(soloSection_.gliding));
            if (gliding > 0) {
                soloSection_.glide(soloLeft, soloRight, 0, gliding);
            }
            if (gliding < count) {
                soloSection_.steady(soloLeft, soloRight, gliding, count - gliding);
            }
            soloSection_.flush();
            run(l, r);
            for (std::size_t i = 0; i < count; ++i) {
                const auto share = static_cast<float>(solo_.next());
                l[i] += share * (soloLeft[i] - l[i]);
                if (stereo) {
                    r[i] += share * (soloRight[i] - r[i]);
                }
            }
        }
        if (solo_.off()) {
            soloSection_.low = {}; // faded out: it starts afresh next time
            soloSection_.band = {};
        }
    }

    void clear() noexcept override {
        for (std::array<Section, kMaxSections>& band : sections_) {
            for (Section& section : band) {
                section.low = {};
                section.band = {};
            }
        }
        soloSection_.low = {};
        soloSection_.band = {};
        sinceFlush_ = 0;
        warmth_.reset();
    }

private:
    // Frames between two flushes of the sections' state.
    static constexpr std::size_t kFlushFrames = 64;

    // The equaliser's own sound over the frames, in place.
    void run(std::span<float> left, std::span<float> right) noexcept {
        // In pieces that end where the frames it has run since its reset
        // reach a multiple of kFlushFrames, where the state is flushed: the
        // same frames however the blocks split them, so that playback and the
        // offline render give the same samples.
        const std::size_t n = left.size();
        std::size_t at = 0;
        while (at < n) {
            const std::size_t count = std::min(n - at, kFlushFrames - sinceFlush_);
            runSections(left, right, at, count);
            sinceFlush_ += count;
            if (sinceFlush_ == kFlushFrames) {
                sinceFlush_ = 0;
                for (std::array<Section, kMaxSections>& band : sections_) {
                    for (Section& section : band) {
                        section.flush();
                    }
                }
            }
            at += count;
        }
        warmth_.process(left, right);
        output_.apply(left, right);
    }

    // The band heard alone tuned to its band's values as they stand: a
    // band-pass at its frequency and width, peaking at unity.
    void tuneSolo(bool snap) noexcept {
        const core::EqBand& band = bands_[soloing_];
        const double frequency = std::clamp(band.frequency, 10.0, 0.49 * rate_);
        const double q = std::clamp(band.q, kSoloLeastQ, kSoloMostQ);
        const double g = std::tan(std::numbers::pi * frequency / rate_);
        const double k = 1.0 / q;
        soloSection_.retune({.g = g, .k = k, .m0 = 0.0, .m1 = k, .m2 = 0.0}, kGlideFrames, snap);
        // It rings for 2 q / w0 seconds a neper.
        soloSection_.tail = std::ceil(kSoloTailDepth * 2.0 * q * rate_ /
                                      (2.0 * std::numbers::pi * frequency));
    }

    // Runs each live section, in order, over `count` frames from `from`.
    void runSections(std::span<float> left, std::span<float> right, std::size_t from,
                     std::size_t count) noexcept {
        for (std::array<Section, kMaxSections>& band : sections_) {
            for (Section& section : band) {
                if (!section.live()) {
                    continue;
                }
                const std::size_t gliding =
                    std::min(count, static_cast<std::size_t>(section.gliding));
                if (gliding > 0) {
                    section.glide(left, right, from, gliding);
                }
                if (gliding < count && !section.now.passes()) {
                    section.steady(left, right, from + gliding, count - gliding);
                }
            }
        }
    }

    double rate_;
    std::size_t sinceFlush_ = 0;
    bool primed_ = false;
    Glide output_{};
    Colour warmth_;
    // The bands' response on the auto gain's grid, kept band by band.
    core::EqCurve estimate_;
    // The band heard alone, kNoSolo for none; its band-pass, how much of it
    // is heard, and its buffers.
    std::size_t soloing_ = kNoSolo;
    Section soloSection_{};
    Ramp solo_{};
    std::array<float, kSoloFrames> soloLeft_{};
    std::array<float, kSoloFrames> soloRight_{};
    std::array<core::EqBand, EqP::kBands> bands_{};
    std::array<std::array<Section, kMaxSections>, EqP::kBands> sections_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeEqualizer(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Equalizer>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
