// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/nam_captures.hpp>

#include "CDSPResampler.h"
#include "NAM/activations.h"
#include "NAM/dsp.h"
#include "NAM/get_dsp.h"
#include "NAM/slimmable.h"
#include "nam_about.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

// The network always runs on steps of this many frames at 48 kHz, counted
// from when it was prepared: its arithmetic rounds differently with the
// number of frames it is given, so fixed steps make what comes out depend
// on the samples alone, however the device cuts them into blocks. It costs
// kStep - 1 frames of latency.
constexpr int kStep = 64;

// Resamplers around a capture for a song at another rate (ADR-0212) are
// r8brain-free-src's, whose filters run in blocks and give their output in
// bursts: a pair is late by as much as its longest burst. The first design
// below that keeps a pair late by less than kMostLatency frames is used:
// linear phase before minimum phase, then the narrowest transition band
// (r8brain's percentage of the band below Nyquist), then the most
// attenuation.
constexpr std::int64_t kMostLatency = 256;
constexpr std::array kTransitionBands = {8.0, 12.0, 16.0, 20.0, 25.0, 30.0, 40.0};
constexpr std::array kAttenuations = {136.45, 110.0, 90.0};
// Frames fed through a pair to find how late it is: long past its bursts.
constexpr int kLatencyHorizon = 12000;

// The longest a capture of a kind other than a WaveNet is let settle when
// measured: its network (an LSTM) may never quite reach a constant.
constexpr std::int64_t kMostSettle = 9600; // 200 ms at 48 kHz
// Below this a change of the network's output for silence is no change.
constexpr float kStill = 1e-9f;

// How the resamplers for one song rate are built, and how late the whole
// way through is (the pair and the steps).
struct Design {
    double transitionBand = 0.0;
    double attenuation = 0.0;
    r8b::EDSPFilterPhaseResponse phase = r8b::fprLinearPhase;
    std::int64_t latency = kStep - 1;
};

struct Pair {
    std::unique_ptr<r8b::CDSPResampler> up;
    std::unique_ptr<r8b::CDSPResampler> down;
};

Pair makePair(double songRate, int maxFrames, const Design& design) {
    return {.up = std::make_unique<r8b::CDSPResampler>(songRate, kCaptureRate, maxFrames,
                                                       design.transitionBand, design.attenuation,
                                                       design.phase),
            .down = std::make_unique<r8b::CDSPResampler>(kCaptureRate, songRate, kStep,
                                                         design.transitionBand, design.attenuation,
                                                         design.phase)};
}

// The most frames the output of `design`'s pair falls behind its input, fed
// a frame at a time, with the frames at 48 kHz gathered in steps of `step`
// between the two: what a capture must play late by so that it always has
// a frame to give. The resamplers give what they can as soon as they can,
// so blocks of any size give the same frames at the same places.
std::int64_t lagOf(double songRate, const Design& design, int step) {
    Pair pair = makePair(songRate, 1, design);
    std::int64_t in = 0;
    std::int64_t out = 0;
    std::int64_t lag = 0;
    int gathered = 0;
    std::array<double, kStep> mid{};
    for (int i = 0; i < kLatencyHorizon; ++i) {
        double zero = 0.0;
        double* up = nullptr;
        const int m = pair.up->process(&zero, 1, up);
        ++in;
        for (int j = 0; j < m; ++j) {
            mid[static_cast<std::size_t>(gathered++)] = 0.0;
            if (gathered == step) {
                double* down = nullptr;
                out += pair.down->process(mid.data(), step, down);
                gathered = 0;
            }
        }
        lag = (std::max)(lag, in - out);
    }
    return lag;
}

Design designFor(double songRate) {
    Design best{};
    std::int64_t least = (std::numeric_limits<std::int64_t>::max)();
    for (const auto phase : {r8b::fprLinearPhase, r8b::fprMinPhase}) {
        for (const double band : kTransitionBands) {
            for (const double attenuation : kAttenuations) {
                Design design{.transitionBand = band, .attenuation = attenuation, .phase = phase};
                const std::int64_t pair = lagOf(songRate, design, 1);
                if (pair < kMostLatency) {
                    design.latency = lagOf(songRate, design, kStep);
                    return design;
                }
                if (pair < least) {
                    least = pair;
                    best = design;
                }
            }
        }
    }
    best.latency = lagOf(songRate, best, kStep);
    return best;
}

// Why the file `json` holds is not played; empty when nothing here says so.
// A SlimmableWavenet anywhere (a WaveNet whose layers say how to slim them)
// swaps its network inside process() and frees the old one there (ADR-0212);
// a version too long is one the library would not survive matching. Recurses
// as deep as the file nests, which nestsDeeperThan() bounds before.
std::string_view refusalOf(const nlohmann::json& json) {
    if (json.is_object()) {
        if (const auto found = json.find("slimmable"); found != json.end() && found->is_object()) {
            return detail::kSlimmableRefusal;
        }
        if (const auto found = json.find("version");
            found != json.end() && found->is_string() &&
            found->get_ref<const std::string&>().size() > detail::kMaxVersionText) {
            return detail::kVersionRefusal;
        }
    }
    if (json.is_structured()) {
        for (const nlohmann::json& inside : json) {
            if (const std::string_view why = refusalOf(inside); !why.empty()) {
                return why;
            }
        }
    }
    return {};
}

std::string textOf(const nlohmann::json& metadata, const char* key) {
    if (!metadata.is_object()) {
        return {};
    }
    const auto found = metadata.find(key);
    return found != metadata.end() && found->is_string()
               ? std::string(core::assetText(found->get_ref<const std::string&>()))
               : std::string();
}

// A capture NeuralAmpModelerCore plays: at 48 kHz in steps of kStep, through
// a pair of resamplers when the song is at another rate, its rest output
// taken off before the way down, and given back late by the most the way
// through ever falls behind.
class NamCapture final : public Capture {
public:
    NamCapture(std::unique_ptr<nam::DSP> model, const nam::dspData& data, bool twoSizes,
               double songRate, std::size_t maxFrames, const Design& design)
        : model_(std::move(model)), maxFrames_(maxFrames), resampled_(songRate != kCaptureRate),
          latency_(design.latency) {
        about_ = {.name = textOf(data.metadata, "name"),
                  .modeledBy = textOf(data.metadata, "modeled_by"),
                  .gearMake = textOf(data.metadata, "gear_make"),
                  .gearModel = textOf(data.metadata, "gear_model"),
                  .gearType = textOf(data.metadata, "gear_type"),
                  .toneType = textOf(data.metadata, "tone_type"),
                  .architecture = std::string(core::assetText(data.architecture)),
                  .rate = data.expected_sample_rate > 0.0 ? data.expected_sample_rate
                                                          : kCaptureRate,
                  .twoSizes = twoSizes};
        if (model_->HasLoudness()) {
            loudness_ = model_->GetLoudness();
        }
        std::size_t burst = kStep;
        if (resampled_) {
            pair_ = makePair(songRate, static_cast<int>(maxFrames), design);
            in_.assign(maxFrames, 0.0);
            burst = static_cast<std::size_t>(pair_.down->getMaxOutLen(kStep));
        }
        // Room for what it holds back, a block's worth and what one step
        // may give at once.
        ring_.assign(static_cast<std::size_t>(latency_) + maxFrames + burst + kStep + 1, 0.0f);
        model_->ResetAndPrewarm(kCaptureRate, kStep);
        measureRest();
        filled_ = static_cast<std::size_t>(latency_);
        // Its settle time in the song's frames: the network's reach and a
        // step, then the way in and out.
        settle_ = static_cast<std::int64_t>(std::ceil(static_cast<double>(settleMid_ + kStep) *
                                                      songRate / kCaptureRate)) +
                  (2 * latency_);
        quiet_ = settle_;
    }

    void process(std::span<float> frames) noexcept override {
        for (const float sample : frames) {
            quiet_ = sample == 0.0f ? quiet_ + 1 : 0;
        }
        if (resampled_) {
            std::ranges::copy(frames, in_.begin());
            double* up = nullptr;
            const int m = pair_.up->process(in_.data(), static_cast<int>(frames.size()), up);
            for (int i = 0; i < m; ++i) {
                gather(static_cast<float>(up[i]));
            }
        } else {
            for (const float sample : frames) {
                gather(sample);
            }
        }
        // It holds at least the frames it is late by: none is missing here.
        for (float& sample : frames) {
            if (filled_ == 0) {
                sample = 0.0f;
                continue;
            }
            sample = ring_[head_];
            head_ = (head_ + 1) % ring_.size();
            --filled_;
        }
    }

    void settle() noexcept override {
        while (quiet_ < settle_) {
            const auto count = static_cast<std::size_t>(
                (std::min)(static_cast<std::int64_t>(silence_.size()), settle_ - quiet_));
            const std::span<float> zeros = std::span(silence_).first(count);
            std::ranges::fill(zeros, 0.0f);
            process(zeros);
        }
    }

    [[nodiscard]] std::size_t maxFrames() const noexcept override { return maxFrames_; }
    [[nodiscard]] std::int64_t settleFrames() const noexcept override { return settle_; }
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override { return latency_; }
    [[nodiscard]] float restOutput() const noexcept override { return rest_; }
    [[nodiscard]] std::optional<double> loudness() const noexcept override { return loudness_; }
    [[nodiscard]] const CaptureAbout& about() const noexcept override { return about_; }

private:
    // Takes a frame at 48 kHz; a step gathered, runs the network over it
    // and sends what it gives on.
    void gather(float sample) noexcept {
        stepIn_[gathered_++] = sample;
        if (gathered_ < stepIn_.size()) {
            return;
        }
        gathered_ = 0;
        float* input = stepIn_.data();
        float* output = stepOut_.data();
        model_->process(&input, &output, kStep);
        if (!resampled_) {
            for (const float y : stepOut_) {
                give(y - rest_);
            }
            return;
        }
        for (std::size_t i = 0; i < stepOut_.size(); ++i) {
            midDown_[i] = static_cast<double>(stepOut_[i] - rest_);
        }
        double* down = nullptr;
        const int k = pair_.down->process(midDown_.data(), kStep, down);
        for (int i = 0; i < k; ++i) {
            give(static_cast<float>(down[i]));
        }
    }

    void give(float sample) noexcept {
        if (filled_ < ring_.size()) {
            ring_[(head_ + filled_) % ring_.size()] = sample;
            ++filled_;
        }
    }

    // What the network gives for silence once warmed, and after how much
    // silence it gives it: a WaveNet's reach (GetPrewarmSamples()); for
    // another kind, when its output stops moving, at most kMostSettle.
    void measureRest() {
        const auto reach = static_cast<std::int64_t>(model_->GetPrewarmSamples());
        const std::int64_t frames =
            (std::min)((std::max)(2 * reach, std::int64_t{4800}), kMostSettle + reach);
        std::int64_t lastMove = 0;
        float last = 0.0f;
        for (std::int64_t at = 0; at < frames; at += kStep) {
            stepIn_.fill(0.0f);
            float* input = stepIn_.data();
            float* output = stepOut_.data();
            model_->process(&input, &output, kStep);
            for (std::size_t i = 0; i < stepOut_.size(); ++i) {
                if (std::abs(stepOut_[i] - last) > kStill) {
                    lastMove = at + static_cast<std::int64_t>(i);
                }
                last = stepOut_[i];
            }
        }
        rest_ = last;
        settleMid_ = (std::min)((std::max)(reach, lastMove + 1), kMostSettle + reach);
    }

    std::unique_ptr<nam::DSP> model_;
    std::size_t maxFrames_;
    bool resampled_;
    std::int64_t latency_;
    Pair pair_{};
    CaptureAbout about_{};
    std::optional<double> loudness_{};
    float rest_ = 0.0f;
    std::int64_t settleMid_ = 0; // at 48 kHz
    std::int64_t settle_ = 0;    // the song's frames
    std::int64_t quiet_ = 0;     // silent frames that came in last
    // Audio thread buffers, sized when made.
    std::vector<double> in_;
    std::array<float, kStep> stepIn_{};
    std::array<float, kStep> stepOut_{};
    std::array<double, kStep> midDown_{};
    std::size_t gathered_ = 0;
    std::array<float, kStep> silence_{};
    // What came back, waiting to be given: a ring of `filled_` frames from
    // `head_`.
    std::vector<float> ring_;
    std::size_t head_ = 0;
    std::size_t filled_ = 0;
};

class NamCaptures final : public CaptureSource {
public:
    [[nodiscard]] std::expected<std::unique_ptr<Capture>, std::string>
    prepare(const core::Asset& file, CaptureSize size, double sampleRate,
            std::size_t maxFrames) const override {
        if (file.about().kind != core::AssetKind::Capture) {
            return std::unexpected(std::format("{} is not a capture", file.about().name));
        }
        if (file.missing()) {
            return std::unexpected(std::format("the file {} is missing", file.about().name));
        }
        if (maxFrames == 0 || !(sampleRate > 0.0)) {
            return std::unexpected(
                std::format("{} cannot be prepared for no frames", file.about().name));
        }
        try {
            const std::span<const std::uint8_t> bytes = file.bytes();
            if (detail::nestsDeeperThan(bytes, kMaxCaptureDepth)) {
                return std::unexpected(
                    std::format("{} {}", file.about().name, detail::kDeepRefusal));
            }
            // NeuralAmpModelerCore reads a capture from memory as well as
            // from a path: the bytes the rig carries are never written out.
            const nlohmann::json json = nlohmann::json::parse(bytes.begin(), bytes.end());
            if (const std::string_view why = refusalOf(json); !why.empty()) {
                return std::unexpected(std::format("{} {}", file.about().name, why));
            }
            nam::dspData data;
            std::unique_ptr<nam::DSP> model = nam::get_dsp(json, data, {.prewarm = false});
            if (!model || model->NumInputChannels() != 1 || model->NumOutputChannels() != 1) {
                return std::unexpected(
                    std::format("{} is not a capture of one channel", file.about().name));
            }
            bool twoSizes = false;
            if (auto* slimmable = dynamic_cast<nam::SlimmableModel*>(model.get())) {
                slimmable->SetSlimmableSize(size == CaptureSize::Full ? 1.0 : 0.0);
                twoSizes = !slimmable->GetSlimmableSizeBreakpoints().empty();
            }
            return std::make_unique<NamCapture>(std::move(model), data, twoSizes, sampleRate,
                                                maxFrames, designAt(sampleRate));
        } catch (const std::exception& e) {
            return std::unexpected(std::format("{} is not a capture that can be played: {}",
                                               file.about().name, e.what()));
        }
    }

    [[nodiscard]] std::int64_t latencyAt(double sampleRate) const override {
        return designAt(sampleRate).latency;
    }

private:
    // The resamplers' design for each rate asked for, found once.
    Design designAt(double sampleRate) const {
        if (sampleRate == kCaptureRate) {
            return {};
        }
        const std::scoped_lock lock(mutex_);
        const auto found = designs_.find(sampleRate);
        if (found != designs_.end()) {
            return found->second;
        }
        return designs_.emplace(sampleRate, designFor(sampleRate)).first->second;
    }

    mutable std::mutex mutex_;
    mutable std::map<double, Design> designs_;
};

} // namespace

std::shared_ptr<const CaptureSource> namCaptures() {
    static const std::shared_ptr<const CaptureSource> source = [] {
        // The fast tanh, as NeuralAmpModelerCore's own plugin plays.
        nam::activations::Activation::enable_fast_tanh();
        return std::make_shared<const NamCaptures>();
    }();
    return source;
}

} // namespace ghostnote::audio
