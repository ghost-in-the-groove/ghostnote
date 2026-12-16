// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cabinet.hpp"

#include <ghostnote/audio/cabinet_curve.hpp>
#include <ghostnote/audio/wav_reader.hpp>

#include "resampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <mutex>
#include <numbers>
#include <utility>

namespace ghostnote::audio::detail {
namespace {

// The frames over which a response cut short fades out, in seconds.
constexpr double kCutFadeSeconds = 0.002;

// The ear's weight of `frequency` (IEC 61672 A-weighting, as a gain, 1 at
// 1 kHz).
double aWeight(double frequency) {
    const double f2 = frequency * frequency;
    constexpr double k1 = 20.598997 * 20.598997;
    constexpr double k2 = 107.65265 * 107.65265;
    constexpr double k3 = 737.86223 * 737.86223;
    constexpr double k4 = 12194.217 * 12194.217;
    const double gain = (k4 * f2 * f2) / ((f2 + k1) * std::sqrt((f2 + k2) * (f2 + k3)) * (f2 + k4));
    return gain * 1.2589254; // +2.0 dB: 1 at 1 kHz
}

// The power of `response` at `frequency` (its discrete-time Fourier
// transform there, squared).
double powerAt(std::span<const float> response, double frequency, double sampleRate) {
    const double step = 2.0 * std::numbers::pi * frequency / sampleRate;
    const double c = std::cos(step);
    const double s = std::sin(step);
    double re = 0.0;
    double im = 0.0;
    // The phasor e^(-i step n), turned a step at a time and set again every
    // 4096 steps so that rounding does not build up.
    double pr = 1.0;
    double pi = 0.0;
    for (std::size_t n = 0; n < response.size(); ++n) {
        if (n % 4096 == 0) {
            pr = std::cos(step * static_cast<double>(n));
            pi = -std::sin(step * static_cast<double>(n));
        }
        re += static_cast<double>(response[n]) * pr;
        im += static_cast<double>(response[n]) * pi;
        const double nr = (pr * c) + (pi * s);
        pi = (pi * c) - (pr * s);
        pr = nr;
    }
    return (re * re) + (im * im);
}

void scale(std::vector<float>& samples, double gain) {
    const auto g = static_cast<float>(gain);
    for (float& sample : samples) {
        sample *= g;
    }
}

// One file of a cabinet, read: its channels averaged, at its rate.
struct Read {
    std::vector<float> samples;
    double rate = 0.0;
};

std::expected<Read, std::string> readResponse(const core::Asset& file) {
    const auto bytes = std::as_bytes(file.bytes());
    auto decoded = decodeWav(bytes);
    if (!decoded) {
        return std::unexpected(std::format("{}: {}", file.about().name, decoded.error()));
    }
    const double rate = decoded->format.sampleRate;
    std::vector<float> samples = std::move(*decoded).intoMono();
    if (heardStart(samples) == samples.size()) {
        return std::unexpected(std::format("{}: it holds no sound", file.about().name));
    }
    return Read{.samples = std::move(samples), .rate = rate};
}

// Those of `files` whose bytes are here: what a cabinet plays (ADR-0447).
std::vector<core::AssetRef> heldFiles(std::span<const core::AssetRef> files) {
    std::vector<core::AssetRef> held;
    held.reserve(files.size());
    std::ranges::copy_if(files, std::back_inserter(held),
                         [](const core::AssetRef& file) { return file && !file->missing(); });
    return held;
}

// What the cache keeps: the files' hashes, the blend and the rate.
struct Key {
    core::Sha256 first{};
    core::Sha256 second{};
    bool two = false;
    double blend = 0.0;
    double rate = 0.0;
    bool operator==(const Key&) const = default;
};

struct Cache {
    std::mutex mutex;
    std::vector<std::pair<Key, std::weak_ptr<const ConvolutionResponse>>> kept;
};

Cache& cache() {
    static Cache kept;
    return kept;
}

} // namespace

std::size_t heardStart(std::span<const float> response) noexcept {
    float peak = 0.0f;
    for (const float sample : response) {
        peak = std::max(peak, std::abs(sample));
    }
    if (peak == 0.0f) {
        return response.size();
    }
    const auto threshold =
        static_cast<float>(static_cast<double>(peak) * std::sqrt(kCabinetUnheard));
    const auto first =
        std::ranges::find_if(response, [&](float sample) { return std::abs(sample) >= threshold; });
    return static_cast<std::size_t>(first - response.begin());
}

std::size_t heardEnd(std::span<const float> response) noexcept {
    double total = 0.0;
    for (const float sample : response) {
        total += static_cast<double>(sample) * static_cast<double>(sample);
    }
    const double unheard = total * kCabinetUnheard;
    double left = 0.0;
    std::size_t end = response.size();
    while (end > 0) {
        const double sample = static_cast<double>(response[end - 1]);
        if (left + (sample * sample) > unheard) {
            break;
        }
        left += sample * sample;
        --end;
    }
    return end;
}

double weightedGain(std::span<const float> response, double sampleRate) {
    double weighted = 0.0;
    double weights = 0.0;
    for (int band = -24; band <= 18; ++band) { // 62.5 Hz to 8 kHz, sixth octaves
        const double frequency = 1000.0 * std::exp2(band / 6.0);
        if (frequency >= 0.45 * sampleRate) {
            break;
        }
        const double weight = aWeight(frequency) * aWeight(frequency);
        weighted += weight * powerAt(response, frequency, sampleRate);
        weights += weight;
    }
    if (weighted <= 0.0 || weights <= 0.0) {
        return 1.0;
    }
    return 1.0 / std::sqrt(weighted / weights);
}

std::expected<std::vector<float>, std::string> cabinetSamples(std::span<const core::AssetRef> given,
                                                              double blend, double sampleRate) {
    const std::vector<core::AssetRef> files = heldFiles(given);
    if (files.empty()) {
        return std::unexpected(std::string("a cabinet needs an impulse response"));
    }
    std::vector<Read> read;
    read.reserve(files.size());
    double start = 0.0; // seconds before the first sound of any
    for (std::size_t i = 0; i < files.size(); ++i) {
        auto one = readResponse(*files[i]);
        if (!one) {
            return std::unexpected(std::move(one.error()));
        }
        const double at = static_cast<double>(heardStart(one->samples)) / one->rate;
        start = i == 0 ? at : std::min(start, at);
        read.push_back(std::move(*one));
    }
    std::vector<std::vector<float>> levelled;
    levelled.reserve(read.size());
    for (Read& one : read) {
        const auto from = std::min(one.samples.size() - 1,
                                   static_cast<std::size_t>(std::floor(start * one.rate)));
        const std::span<const float> heard = std::span(one.samples).subspan(from);
        const auto most = static_cast<std::size_t>(kMaxCabinetSeconds * one.rate);
        const std::size_t end =
            std::clamp<std::size_t>(heardEnd(heard), 1, std::max<std::size_t>(most, 1));
        std::vector<float> samples = resample(heard.first(end), one.rate, sampleRate);
        if (end < heard.size()) {
            // Cut short: faded out over its last frames, so that the cut
            // does not click.
            const std::size_t fade = std::min(
                samples.size() / 4, static_cast<std::size_t>(kCutFadeSeconds * sampleRate));
            for (std::size_t i = 0; i < fade; ++i) {
                const double x = static_cast<double>(i + 1) / static_cast<double>(fade + 1);
                samples[samples.size() - 1 - i] *=
                    static_cast<float>(0.5 - (0.5 * std::cos(std::numbers::pi * x)));
            }
        }
        scale(samples, weightedGain(samples, sampleRate));
        levelled.push_back(std::move(samples));
    }
    if (levelled.size() == 1) {
        return std::move(levelled.front());
    }
    const double second = std::clamp(blend / 100.0, 0.0, 1.0);
    std::vector<float> sum(std::max(levelled[0].size(), levelled[1].size()), 0.0f);
    for (std::size_t i = 0; i < levelled[0].size(); ++i) {
        sum[i] += static_cast<float>((1.0 - second) * static_cast<double>(levelled[0][i]));
    }
    for (std::size_t i = 0; i < levelled[1].size(); ++i) {
        sum[i] += static_cast<float>(second * static_cast<double>(levelled[1][i]));
    }
    scale(sum, weightedGain(sum, sampleRate));
    return sum;
}

std::expected<std::shared_ptr<const ConvolutionResponse>, std::string>
cabinetResponse(std::span<const core::AssetRef> given, double blend, double sampleRate) {
    const std::vector<core::AssetRef> files = heldFiles(given);
    Key key{.two = files.size() > 1, .blend = files.size() > 1 ? blend : 0.0, .rate = sampleRate};
    if (!files.empty()) {
        key.first = files[0]->hash();
    }
    if (key.two) {
        key.second = files[1]->hash();
    }
    Cache& kept = cache();
    {
        const std::scoped_lock lock(kept.mutex);
        for (const auto& [held, response] : kept.kept) {
            if (held == key) {
                if (auto shared = response.lock()) {
                    return shared;
                }
            }
        }
    }
    auto samples = cabinetSamples(files, blend, sampleRate);
    if (!samples) {
        return std::unexpected(std::move(samples.error()));
    }
    std::shared_ptr<const ConvolutionResponse> made = ConvolutionResponse::make(*samples);
    const std::scoped_lock lock(kept.mutex);
    std::erase_if(kept.kept, [](const auto& entry) { return entry.second.expired(); });
    kept.kept.emplace_back(key, made);
    return made;
}

Cabinet::Cabinet(const core::Effect& effect, double sampleRate) : EffectProcessor(effect) {
    static_cast<void>(sampleRate);
    takeFirst();
}

Cabinet::~Cabinet() {
    for (std::atomic<Convolution*>& retired : retired_) {
        delete retired.exchange(nullptr, std::memory_order_acq_rel);
    }
}

void Cabinet::offer(std::shared_ptr<const ConvolutionResponse> response) {
    if (response == offered_ && generation_ != 0) {
        return;
    }
    for (std::atomic<Convolution*>& retired : retired_) {
        delete retired.exchange(nullptr, std::memory_order_acq_rel);
    }
    auto made = response ? std::make_unique<Convolution>(response) : nullptr;
    const std::size_t index = slots_.freeSlot();
    // What the slot held was never taken (the audio thread takes a slot's
    // convolution out of it), so it is freed here.
    slots_.slot(index).convolution = std::move(made);
    slots_.publish(index, ++generation_);
    published_.store(generation_, std::memory_order_release);
    offered_ = std::move(response);
}

void Cabinet::take(std::span<const double> values, bool snap) noexcept {
    const auto gain =
        static_cast<float>(std::pow(10.0, values[core::CabinetParameter::kLevel] / 20.0));
    if (snap) {
        level_ = gain;
        levelTo_ = gain;
        gliding_ = 0;
        return;
    }
    if (gain == levelTo_) {
        return;
    }
    levelTo_ = gain;
    levelStep_ = (levelTo_ - level_) / static_cast<float>(kGlideFrames);
    gliding_ = kGlideFrames;
}

std::int64_t Cabinet::tailFrames() const noexcept {
    std::int64_t tail = current_ ? current_->tail() : 0;
    if (fading_ && previous_) {
        tail = std::max(tail, previous_->tail());
    }
    return tail;
}

void Cabinet::retire(std::unique_ptr<Convolution> convolution) noexcept {
    if (!convolution) {
        return;
    }
    for (std::atomic<Convolution*>& place : retired_) {
        Convolution* empty = nullptr;
        if (place.compare_exchange_strong(empty, convolution.get(), std::memory_order_acq_rel)) {
            static_cast<void>(convolution.release());
            return;
        }
    }
    // No place free: kept until there is one (pickUp() takes nothing new
    // meanwhile).
    previous_ = std::move(convolution);
}

void Cabinet::pickUp() noexcept {
    if (fading_) {
        return;
    }
    if (previous_) {
        retire(std::move(previous_));
        if (previous_) {
            return;
        }
    }
    if (published_.load(std::memory_order_acquire) == seen_) {
        return; // nothing new: no pin taken
    }
    const auto pin = slots_.pin();
    if (!pin || pin.generation() == seen_) {
        return;
    }
    const bool first = seen_ == 0;
    if (current_ && !first) {
        const bool room = std::ranges::any_of(retired_, [](const std::atomic<Convolution*>& place) {
            return place.load(std::memory_order_acquire) == nullptr;
        });
        if (!room) {
            return;
        }
    }
    seen_ = pin.generation();
    std::unique_ptr<Convolution> next = std::move(pin->convolution);
    if (first) {
        current_ = std::move(next);
        return;
    }
    previous_ = std::move(current_);
    current_ = std::move(next);
    fading_ = true;
    faded_ = 0;
}

void Cabinet::process(std::span<float> left, std::span<float> right) noexcept {
    pickUp();
    const bool stereo = !right.empty();
    std::array<float, kChunk> in{};
    std::array<float, kChunk> now{};
    std::array<float, kChunk> before{};
    for (std::size_t at = 0; at < left.size(); at += kChunk) {
        const std::size_t frames = std::min(kChunk, left.size() - at);
        const std::span<float> input(in.data(), frames);
        for (std::size_t i = 0; i < frames; ++i) {
            input[i] = stereo ? 0.5f * (left[at + i] + right[at + i]) : left[at + i];
        }
        const std::span<float> wetNow(now.data(), frames);
        const std::span<float> wetBefore(before.data(), frames);
        if (current_) {
            current_->process(input, wetNow);
        }
        if (fading_ && previous_) {
            previous_->process(input, wetBefore);
        }
        for (std::size_t i = 0; i < frames; ++i) {
            if (gliding_ > 0) {
                level_ = --gliding_ == 0 ? levelTo_ : level_ + levelStep_;
            }
            float out = current_ ? level_ * wetNow[i] : input[i];
            if (fading_) {
                const float was = previous_ ? level_ * wetBefore[i] : input[i];
                const float share =
                    static_cast<float>(++faded_) / static_cast<float>(kCrossfadeFrames);
                out = was + ((out - was) * share);
                if (faded_ >= kCrossfadeFrames) {
                    fading_ = false;
                    // The old one is not run again; given back from the next
                    // block on (pickUp()), never freed here.
                }
            }
            left[at + i] = out;
            if (stereo) {
                right[at + i] = out;
            }
        }
    }
    if (!fading_ && previous_) {
        retire(std::move(previous_));
    }
}

void Cabinet::clear() noexcept {
    if (current_) {
        current_->reset();
    }
    if (fading_) {
        fading_ = false;
        retire(std::move(previous_));
    }
}

} // namespace ghostnote::audio::detail

namespace ghostnote::audio {

double CabinetCurve::hertzOf(std::size_t index) noexcept {
    return kFirstHertz * std::exp2(static_cast<double>(index) * kStepOctaves);
}

std::expected<CabinetCurve, std::string> cabinetCurve(std::span<const core::AssetRef> files,
                                                      double blend, double sampleRate) {
    auto samples = detail::cabinetSamples(files, blend, sampleRate);
    if (!samples) {
        return std::unexpected(std::move(samples.error()));
    }
    CabinetCurve curve;
    for (std::size_t index = 0;; ++index) {
        const double frequency = CabinetCurve::hertzOf(index);
        if (frequency > CabinetCurve::kLastHertz * 1.0001 || frequency >= 0.45 * sampleRate) {
            break;
        }
        const double power = detail::powerAt(*samples, frequency, sampleRate);
        curve.decibels.push_back(power > 1e-12 ? 10.0 * std::log10(power) : -120.0);
    }
    return curve;
}

} // namespace ghostnote::audio
