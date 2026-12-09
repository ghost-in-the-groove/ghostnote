// SPDX-License-Identifier: AGPL-3.0-or-later
// Pitch-preserving recording time-stretcher implementation (ADR-0382).
#include <ghostnote/audio/recording_stretch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Signalsmith Stretch + Linear are header-only C++11 templates whose internal
// headers and template instantiations use C-style casts, shadowed locals, and
// mixed float/double literals. Isolate both the include and the wrapper class
// that instantiates its templates so Ghostnote code stays under strict -Werror.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 0)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wold-style-cast"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wconversion"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wfloat-conversion"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#pragma clang diagnostic ignored "-Wcast-align"
#pragma clang diagnostic ignored "-Wunused-parameter"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wuseless-cast"
#endif

#include <signalsmith-stretch/signalsmith-stretch.h>

namespace ghostnote::audio::detail {

class SignalsmithEngine {
public:
    SignalsmithEngine();

    void presetDefault(int channels, float sampleRate);
    void reset() noexcept;
    void setTransposeSemitones(float semitones) noexcept;
    void process(const float* const* inPtrs, int inputFrames, float* const* outPtrs,
                 int outputFrames) noexcept;
    void seek(const float* const* inPtrs, int inputFrames, double speedRatio) noexcept;

    [[nodiscard]] int inputLatency() const noexcept;
    [[nodiscard]] int outputLatency() const noexcept;
    [[nodiscard]] int seekLength() const noexcept;
    [[nodiscard]] int blockSamples() const noexcept;
    [[nodiscard]] int intervalSamples() const noexcept;

private:
    signalsmith::stretch::SignalsmithStretch<float> stretch_{1L};
};

SignalsmithEngine::SignalsmithEngine() = default;

void SignalsmithEngine::presetDefault(int channels, float sampleRate) {
    stretch_.presetDefault(channels, sampleRate, false);
}

void SignalsmithEngine::reset() noexcept {
    stretch_.reset();
}

void SignalsmithEngine::setTransposeSemitones(float semitones) noexcept {
    stretch_.setTransposeSemitones(semitones);
}

void SignalsmithEngine::process(const float* const* inPtrs, int inputFrames, float* const* outPtrs,
                                int outputFrames) noexcept {
    stretch_.process(inPtrs, inputFrames, outPtrs, outputFrames);
}

void SignalsmithEngine::seek(const float* const* inPtrs, int inputFrames,
                             double speedRatio) noexcept {
    stretch_.seek(inPtrs, inputFrames, speedRatio);
}

int SignalsmithEngine::inputLatency() const noexcept {
    return stretch_.inputLatency();
}

int SignalsmithEngine::outputLatency() const noexcept {
    return stretch_.outputLatency();
}

int SignalsmithEngine::seekLength() const noexcept {
    return stretch_.seekLength();
}

int SignalsmithEngine::blockSamples() const noexcept {
    return stretch_.blockSamples();
}

int SignalsmithEngine::intervalSamples() const noexcept {
    return stretch_.intervalSamples();
}

} // namespace ghostnote::audio::detail

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace ghostnote::audio {

namespace {

constexpr std::size_t kMaxScratchFrames = 65536;

RecordingStretcherConfig normalizeConfig(RecordingStretcherConfig config) noexcept {
    if (!std::isfinite(config.sampleRate) || config.sampleRate <= 0.0) {
        config.sampleRate = 48000.0;
    }
    config.sampleRate = std::clamp(config.sampleRate, kMinStretchSampleRate, kMaxStretchSampleRate);
    config.channels = std::clamp<std::uint16_t>(config.channels, 1, 2);
    config.maxOutputFrames = std::clamp<std::size_t>(config.maxOutputFrames, 1, kMaxScratchFrames);
    config.maxInputFrames = std::clamp<std::size_t>(config.maxInputFrames, 1, kMaxScratchFrames);
    return config;
}

std::size_t fastFftSizeAbove(std::size_t size) noexcept {
    std::size_t pow2 = 1;
    while (pow2 < 16 && pow2 < size) {
        pow2 *= 2;
    }
    while (pow2 * 8 < size) {
        pow2 *= 2;
    }
    std::size_t multiple = (size + pow2 - 1) / pow2;
    if (multiple == 7) {
        ++multiple;
    }
    return multiple * pow2;
}

// Computes exact heap buffer bytes allocated by SignalsmithStretch<float>
// after presetDefault(channels, sampleRate, false).
std::size_t stretchInternalBytes(std::size_t blockSamples, std::size_t intervalSamples,
                                 std::size_t channels, std::size_t outputLatency) noexcept {
    const std::size_t fftSamples = fastFftSizeAbove((blockSamples + 1) / 2) * 2;
    const std::size_t bands = fftSamples / 2;
    const std::size_t inputHistory = blockSamples + intervalSamples + 1;

    // SplitFFT<float, false> buffers for real FFT half-size `bands`.
    std::size_t innerSize = 1;
    std::size_t outerSize = bands;
    while (bands > 0 && (outerSize & 1U) == 0 && (outerSize > 1 || innerSize < 32)) {
        innerSize *= 2;
        outerSize /= 2;
    }
    using ComplexF = std::complex<float>;
    std::size_t fftBytes = 0;
    // RealFFT working arrays.
    fftBytes += bands * 2 * sizeof(ComplexF);                         // tmpFreq, tmpTime
    fftBytes += (bands / 2 + 1) * sizeof(ComplexF);                   // twiddles
    fftBytes += bands * sizeof(ComplexF);                             // halfBinTwists
    fftBytes += bands * sizeof(ComplexF);                             // SplitFFT::tmpFreq
    fftBytes += innerSize * (outerSize - 1) * sizeof(ComplexF);       // outerTwiddles
    fftBytes += innerSize * (outerSize - 1) * 2 * sizeof(float);      // outerTwiddlesR/I
    fftBytes += ((innerSize * 3) / 4 + innerSize) * sizeof(ComplexF); // SimpleFFT twiddles/working
    fftBytes += innerSize * sizeof(ComplexF);                         // Pow2FFT::tmp
    if (outerSize > 5) {
        fftBytes += outerSize * 2 * sizeof(ComplexF); // dftTmp + dftTwists
    }

    // DynamicSTFT buffers (plus stashedInput and stashedOutput snapshots).
    std::size_t stftBytes = fftBytes;
    stftBytes += 2 * inputHistory * channels * sizeof(float);        // input + stashedInput
    stftBytes += 2 * blockSamples * channels * sizeof(float);        // output + stashedOutput
    stftBytes += 2 * blockSamples * sizeof(float);                   // windowProducts x2
    stftBytes += bands * channels * sizeof(ComplexF);                // spectrumBuffer
    stftBytes += std::max(fftSamples, blockSamples) * sizeof(float); // timeBuffer
    stftBytes += 2 * blockSamples * sizeof(float);                   // analysis/synthesis windows

    // SignalsmithStretch band, peak, prediction, and scratch arrays.
    struct BandLayout {
        ComplexF input;
        ComplexF prevInput;
        ComplexF output;
        float inputEnergy;
    };
    struct PeakLayout {
        float input;
        float output;
    };
    struct MapLayout {
        float inputBin;
        float freqGrad;
    };
    struct PredictionLayout {
        float energy;
        ComplexF input;
    };

    std::size_t stretchBytes = stftBytes;
    stretchBytes += bands * channels * sizeof(BandLayout);
    stretchBytes += (bands / 2) * sizeof(PeakLayout);
    stretchBytes += bands * 2 * sizeof(float); // energy, smoothedEnergy
    stretchBytes += bands * sizeof(MapLayout); // outputMap
    stretchBytes += channels * bands * sizeof(PredictionLayout);
    stretchBytes += (bands + 2) * sizeof(float);                      // formantMetric
    stretchBytes += (blockSamples + intervalSamples) * sizeof(float); // tmpProcessBuffer
    stretchBytes += outputLatency * channels * sizeof(float);         // tmpPreRollBuffer
    return stretchBytes;
}

} // namespace

struct RecordingStretcher::Impl {
    detail::SignalsmithEngine stretch;
    double sampleRate = 48000.0;
    std::uint16_t channels = 2;
    std::size_t maxOutputFrames = kDefaultMaxStretchOutputFrames;
    std::size_t maxInputFrames = kDefaultMaxStretchInputFrames;
    double semitones = 0.0;
    std::array<std::vector<float>, 2> inChannels;
    std::array<std::vector<float>, 2> outChannels;
    std::size_t inputLatency = 0;
    std::size_t outputLatency = 0;
    std::size_t seekHistory = 0;
};

RecordingStretcher::RecordingStretcher(Config config) : impl_(std::make_unique<Impl>()) {
    configure(config);
}

RecordingStretcher::~RecordingStretcher() = default;
RecordingStretcher::RecordingStretcher(RecordingStretcher&&) noexcept = default;
RecordingStretcher& RecordingStretcher::operator=(RecordingStretcher&&) noexcept = default;

void RecordingStretcher::configure(Config config) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    const Config normalized = normalizeConfig(config);
    impl_->sampleRate = normalized.sampleRate;
    impl_->channels = normalized.channels;
    impl_->maxOutputFrames = normalized.maxOutputFrames;
    impl_->maxInputFrames = normalized.maxInputFrames;

    impl_->stretch.presetDefault(static_cast<int>(normalized.channels),
                                 static_cast<float>(normalized.sampleRate));
    if (impl_->semitones != 0.0) {
        impl_->stretch.setTransposeSemitones(static_cast<float>(impl_->semitones));
    }

    for (std::size_t c = 0; c < 2; ++c) {
        if (c < normalized.channels) {
            impl_->inChannels[c].assign(normalized.maxInputFrames, 0.0f);
            impl_->outChannels[c].assign(normalized.maxOutputFrames, 0.0f);
        } else {
            impl_->inChannels[c].clear();
            impl_->outChannels[c].clear();
        }
    }

    impl_->inputLatency = static_cast<std::size_t>(std::max(0, impl_->stretch.inputLatency()));
    impl_->outputLatency = static_cast<std::size_t>(std::max(0, impl_->stretch.outputLatency()));
    impl_->seekHistory = static_cast<std::size_t>(std::max(0, impl_->stretch.seekLength()));
}

void RecordingStretcher::reset() noexcept {
    if (impl_) {
        impl_->stretch.reset();
    }
}

void RecordingStretcher::setSemitones(double semitones) noexcept {
    if (!impl_) {
        return;
    }
    const double clamped = std::isfinite(semitones)
                               ? std::clamp(semitones, kMinStretchSemitones, kMaxStretchSemitones)
                               : 0.0;
    if (clamped == impl_->semitones) {
        return;
    }
    impl_->semitones = clamped;
    impl_->stretch.setTransposeSemitones(static_cast<float>(clamped));
}

void RecordingStretcher::process(std::span<const float> inLeft, std::span<const float> inRight,
                                 std::size_t inputFrames, std::span<float> outLeft,
                                 std::span<float> outRight, std::size_t outputFrames) noexcept {
    if (!impl_) {
        return;
    }
    const std::size_t reqOutLeft = std::min(outputFrames, outLeft.size());
    const std::size_t reqOutRight =
        impl_->channels > 1 ? std::min(outputFrames, outRight.size()) : 0;
    const std::size_t clampedOut = impl_->channels > 1
                                       ? std::min({reqOutLeft, reqOutRight, impl_->maxOutputFrames})
                                       : std::min(reqOutLeft, impl_->maxOutputFrames);

    const std::size_t clampedIn =
        impl_->channels > 1
            ? std::min({inputFrames, impl_->maxInputFrames, inLeft.size(), inRight.size()})
            : std::min({inputFrames, impl_->maxInputFrames, inLeft.size()});

    if (clampedOut == 0 && clampedIn == 0) {
        return;
    }

    if (clampedIn > 0) {
        std::copy_n(inLeft.data(), clampedIn, impl_->inChannels[0].data());
        if (impl_->channels > 1) {
            std::copy_n(inRight.data(), clampedIn, impl_->inChannels[1].data());
        }
    }

    const std::size_t secondChannel = impl_->channels > 1 ? 1 : 0;
    std::array<const float*, 2> inPtrs{impl_->inChannels[0].data(),
                                       impl_->inChannels[secondChannel].data()};
    std::array<float*, 2> outPtrs{impl_->outChannels[0].data(),
                                  impl_->outChannels[secondChannel].data()};

    impl_->stretch.process(inPtrs.data(), static_cast<int>(clampedIn), outPtrs.data(),
                           static_cast<int>(clampedOut));

    if (clampedOut > 0) {
        std::copy_n(impl_->outChannels[0].data(), clampedOut, outLeft.data());
        if (impl_->channels > 1) {
            std::copy_n(impl_->outChannels[1].data(), clampedOut, outRight.data());
        } else if (outRight.size() >= clampedOut) {
            std::copy_n(impl_->outChannels[0].data(), clampedOut, outRight.data());
        }
    }

    if (reqOutLeft > clampedOut) {
        std::fill(outLeft.begin() + static_cast<std::ptrdiff_t>(clampedOut),
                  outLeft.begin() + static_cast<std::ptrdiff_t>(reqOutLeft), 0.0f);
    }
    if (impl_->channels > 1 && reqOutRight > clampedOut) {
        std::fill(outRight.begin() + static_cast<std::ptrdiff_t>(clampedOut),
                  outRight.begin() + static_cast<std::ptrdiff_t>(reqOutRight), 0.0f);
    } else if (impl_->channels == 1 && outRight.size() > clampedOut) {
        const std::size_t reqMonoRight = std::min(outputFrames, outRight.size());
        if (reqMonoRight > clampedOut) {
            std::fill(outRight.begin() + static_cast<std::ptrdiff_t>(clampedOut),
                      outRight.begin() + static_cast<std::ptrdiff_t>(reqMonoRight), 0.0f);
        }
    }
}

void RecordingStretcher::seek(std::span<const float> inLeft, std::span<const float> inRight,
                              std::size_t inputFrames, double speedRatio) noexcept {
    if (!impl_) {
        return;
    }
    const std::size_t clampedIn =
        impl_->channels > 1
            ? std::min({inputFrames, impl_->maxInputFrames, inLeft.size(), inRight.size()})
            : std::min({inputFrames, impl_->maxInputFrames, inLeft.size()});
    if (clampedIn == 0) {
        return;
    }

    std::copy_n(inLeft.data(), clampedIn, impl_->inChannels[0].data());
    if (impl_->channels > 1) {
        std::copy_n(inRight.data(), clampedIn, impl_->inChannels[1].data());
    }

    const std::size_t secondChannel = impl_->channels > 1 ? 1 : 0;
    std::array<const float*, 2> inPtrs{impl_->inChannels[0].data(),
                                       impl_->inChannels[secondChannel].data()};
    const double safeRate =
        std::isfinite(speedRatio)
            ? std::clamp(speedRatio, kMinStretchSpeedRatio, kMaxStretchSpeedRatio)
            : 1.0;
    impl_->stretch.seek(inPtrs.data(), static_cast<int>(clampedIn), safeRate);
}

std::size_t RecordingStretcher::inputLatencyFrames() const noexcept {
    return impl_ ? impl_->inputLatency : 0;
}

std::size_t RecordingStretcher::outputLatencyFrames() const noexcept {
    return impl_ ? impl_->outputLatency : 0;
}

std::size_t RecordingStretcher::seekHistoryFrames() const noexcept {
    return impl_ ? impl_->seekHistory : 0;
}

std::size_t RecordingStretcher::maxInputFrames() const noexcept {
    return impl_ ? impl_->maxInputFrames : 0;
}

std::size_t RecordingStretcher::maxOutputFrames() const noexcept {
    return impl_ ? impl_->maxOutputFrames : 0;
}

std::uint16_t RecordingStretcher::channels() const noexcept {
    return impl_ ? impl_->channels : 0;
}

double RecordingStretcher::sampleRate() const noexcept {
    return impl_ ? impl_->sampleRate : 0.0;
}

double RecordingStretcher::semitones() const noexcept {
    return impl_ ? impl_->semitones : 0.0;
}

std::size_t RecordingStretcher::memoryBytes() const noexcept {
    if (!impl_) {
        return 0;
    }
    std::size_t scratchBytes = 0;
    for (std::size_t c = 0; c < 2; ++c) {
        scratchBytes += impl_->inChannels[c].capacity() * sizeof(float);
        scratchBytes += impl_->outChannels[c].capacity() * sizeof(float);
    }
    const auto blockSamples = static_cast<std::size_t>(std::max(0, impl_->stretch.blockSamples()));
    const auto intervalSamples =
        static_cast<std::size_t>(std::max(0, impl_->stretch.intervalSamples()));
    return sizeof(*this) + sizeof(Impl) + scratchBytes +
           stretchInternalBytes(blockSamples, intervalSamples, impl_->channels,
                                impl_->outputLatency);
}

std::size_t RecordingStretchDriver::nextInputFrames(std::size_t outputFrames, double speedRatio,
                                                    std::size_t maxInputFrames) noexcept {
    if (outputFrames == 0 || maxInputFrames == 0) {
        return 0;
    }
    const double safeRatio =
        std::isfinite(speedRatio)
            ? std::clamp(speedRatio, kMinStretchSpeedRatio, kMaxStretchSpeedRatio)
            : 1.0;
    phase_ += static_cast<double>(outputFrames) * safeRatio;
    const auto needed = static_cast<std::size_t>(std::floor(phase_));
    phase_ -= static_cast<double>(needed);
    return std::min(needed, maxInputFrames);
}

} // namespace ghostnote::audio
