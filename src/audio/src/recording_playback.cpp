// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time and offline synchronized recording playback engine (Milestone 6, ADR-0384).
#include <ghostnote/audio/recording_playback.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

static_assert(std::atomic<double>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<std::size_t>::is_always_lock_free);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

constexpr double kReferenceA4Hz = 440.0;
constexpr double kMinResampleRatioBeforePreStage = 0.55;
constexpr double kMaxResampleRatioBeforePreStage = 1.80;
constexpr std::size_t kMaxScratchFrames = 65536;
constexpr std::size_t kMaxLiveInlineSkipFrames = 8192;

struct SlotPinGuard {
    std::atomic<std::size_t>& slotRef;
    std::size_t resetValue;

    SlotPinGuard(std::atomic<std::size_t>& ref, std::size_t reset) noexcept
        : slotRef(ref), resetValue(reset) {}
    ~SlotPinGuard() { slotRef.store(resetValue, std::memory_order_seq_cst); }

    SlotPinGuard(const SlotPinGuard&) = delete;
    SlotPinGuard& operator=(const SlotPinGuard&) = delete;
};

double clampVolume(double volume) noexcept {
    if (!std::isfinite(volume)) {
        return 0.0;
    }
    return std::clamp(volume, kMinRecordingPlaybackVolume, kMaxRecordingPlaybackVolume);
}

double clampA4Hz(double hz) noexcept {
    if (std::isnan(hz)) {
        return kReferenceA4Hz;
    }
    return std::clamp(hz, kMinReferenceA4Hz, kMaxReferenceA4Hz);
}

// Seconds of the song, at its written tempo, an output second plays at
// `playbackSpeed`: the sync map is asked at the written tempo (ADR-0392).
double songSecondsPerOutputSecond(double playbackSpeed) noexcept {
    return std::isfinite(playbackSpeed) && playbackSpeed > 0.0 ? playbackSpeed : 1.0;
}

double semitonesForA4(double hz) noexcept {
    return 12.0 * std::log2(clampA4Hz(hz) / kReferenceA4Hz);
}

std::uint64_t clampSourceFrame(double frameEstimate, std::uint64_t totalFrames) noexcept {
    if (!std::isfinite(frameEstimate) || frameEstimate <= 0.0) {
        return 0;
    }
    const double maxU64 = static_cast<double>(std::numeric_limits<std::uint64_t>::max());
    const double clamped = std::min(frameEstimate, maxU64);
    const auto rounded = static_cast<std::uint64_t>(std::llround(clamped));
    return totalFrames > 0 ? std::min(rounded, totalFrames) : rounded;
}

void downmixFrameToStereo(std::span<const float> frameSamples, float& outLeft,
                          float& outRight) noexcept {
    const std::size_t ch = frameSamples.size();
    if (ch == 0) {
        outLeft = 0.0f;
        outRight = 0.0f;
        return;
    }
    if (ch == 1) {
        outLeft = frameSamples[0];
        outRight = frameSamples[0];
        return;
    }
    if (ch == 2) {
        outLeft = frameSamples[0];
        outRight = frameSamples[1];
        return;
    }
    double leftSum = static_cast<double>(frameSamples[0]);
    double rightSum = static_cast<double>(frameSamples[1]);
    for (std::size_t c = 2; c < ch; ++c) {
        const double extra = 0.5 * static_cast<double>(frameSamples[c]);
        leftSum += extra;
        rightSum += extra;
    }
    const double norm = 1.0 + (0.5 * static_cast<double>(ch - 2));
    outLeft = static_cast<float>(leftSum / norm);
    outRight = static_cast<float>(rightSum / norm);
}

RecordingPlaybackConfig normalizePlaybackConfig(RecordingPlaybackConfig config) noexcept {
    if (!std::isfinite(config.outputSampleRate) || config.outputSampleRate <= 0.0) {
        config.outputSampleRate = static_cast<double>(kDefaultSampleRate);
    }
    config.outputSampleRate =
        std::clamp(config.outputSampleRate, kMinStretchSampleRate, kMaxStretchSampleRate);

    if (!std::isfinite(config.sourceSampleRate) || config.sourceSampleRate <= 0.0) {
        config.sourceSampleRate = config.outputSampleRate;
    }
    config.sourceSampleRate =
        std::clamp(config.sourceSampleRate, kMinStretchSampleRate, kMaxStretchSampleRate);

    config.sourceChannels =
        std::clamp<std::uint16_t>(config.sourceChannels, 1, kMaxRecordingChannels);
    config.maxOutputFrames = std::clamp<std::size_t>(config.maxOutputFrames, 1, kMaxScratchFrames);
    config.maxInputFrames = std::clamp<std::size_t>(
        std::max(config.maxInputFrames, config.maxOutputFrames * 4U), 1, kMaxScratchFrames);
    config.volume = clampVolume(config.volume);
    config.referenceA4Hz = clampA4Hz(config.referenceA4Hz);
    if (!std::isfinite(config.rampSeconds) || config.rampSeconds < 0.0) {
        config.rampSeconds = kDefaultPlaybackRampSeconds;
    }
    config.rampSeconds = std::clamp(config.rampSeconds, 0.0, 0.25);
    return config;
}

class LiveSource {
public:
    static constexpr bool kIsLive = true;

    LiveSource(RecordingStream& stream, double fallbackRate, std::uint64_t fallbackFrames) noexcept
        : stream_(stream), info_(stream.info()), fallbackRate_(fallbackRate),
          fallbackFrames_(fallbackFrames) {}

    [[nodiscard]] double sourceRate() const noexcept {
        if (info_.sampleRate >= kMinRecordingSampleRate &&
            info_.sampleRate <= kMaxRecordingSampleRate) {
            return static_cast<double>(info_.sampleRate);
        }
        return fallbackRate_;
    }

    [[nodiscard]] std::uint64_t totalFrames() const noexcept {
        return info_.frames > 0 ? info_.frames : fallbackFrames_;
    }

    [[nodiscard]] bool isReady() const noexcept { return stream_.ready() && !stream_.hasError(); }

    [[nodiscard]] bool hasError() const noexcept { return stream_.hasError(); }
    [[nodiscard]] bool endOfStream() const noexcept { return stream_.endOfStream(); }
    [[nodiscard]] std::size_t availableFrames() const noexcept { return stream_.available(); }
    [[nodiscard]] std::size_t capacityFrames() const noexcept { return stream_.capacityFrames(); }
    [[nodiscard]] std::uint64_t cursorFrame() const noexcept { return stream_.framePosition(); }

    void readStereo(std::span<float> dstLeft, std::span<float> dstRight,
                    std::size_t frames) noexcept {
        static_cast<void>(stream_.readStereo(dstLeft.first(frames), dstRight.first(frames)));
    }

    void skipBufferedFrames(std::size_t frames, std::span<float> scratchLeft,
                            std::span<float> scratchRight) noexcept {
        std::size_t remaining = frames;
        const std::size_t chunkCap = std::min(scratchLeft.size(), scratchRight.size());
        if (chunkCap == 0) {
            return;
        }
        while (remaining > 0) {
            const std::size_t step = std::min(remaining, chunkCap);
            const std::size_t got =
                stream_.readStereo(scratchLeft.first(step), scratchRight.first(step));
            if (got == 0) {
                break;
            }
            remaining -= got;
        }
    }

private:
    RecordingStream& stream_;
    RecordingInfo info_{};
    double fallbackRate_ = static_cast<double>(kDefaultSampleRate);
    std::uint64_t fallbackFrames_ = 0;
};

class OfflineSource {
public:
    static constexpr bool kIsLive = false;

    OfflineSource(RecordingReader& reader, double fallbackRate, std::uint64_t fallbackFrames,
                  std::vector<float>& interleavedScratch, std::uint64_t& cursor, bool& eof,
                  bool& seeded) noexcept
        : reader_(reader), info_(reader.info()), fallbackRate_(fallbackRate),
          fallbackFrames_(fallbackFrames), interleaved_(interleavedScratch), cursor_(cursor),
          eof_(eof), seeded_(seeded) {}

    [[nodiscard]] double sourceRate() const noexcept {
        if (info_.sampleRate >= kMinRecordingSampleRate &&
            info_.sampleRate <= kMaxRecordingSampleRate) {
            return static_cast<double>(info_.sampleRate);
        }
        return fallbackRate_;
    }

    [[nodiscard]] std::uint64_t totalFrames() const noexcept {
        return info_.frames > 0 ? info_.frames : fallbackFrames_;
    }

    [[nodiscard]] bool isReady() const noexcept { return true; }
    [[nodiscard]] bool hasError() const noexcept { return false; }
    [[nodiscard]] bool endOfStream() const noexcept { return eof_; }
    [[nodiscard]] std::size_t availableFrames() const noexcept {
        return std::numeric_limits<std::size_t>::max();
    }
    [[nodiscard]] std::size_t capacityFrames() const noexcept {
        return std::numeric_limits<std::size_t>::max();
    }
    [[nodiscard]] std::uint64_t cursorFrame() const noexcept { return cursor_; }
    [[nodiscard]] bool isSeeded() const noexcept { return seeded_; }

    [[nodiscard]] bool seekTo(std::uint64_t frame) {
        const std::uint64_t total = totalFrames();
        const std::uint64_t clamped = total > 0 ? std::min(frame, total) : 0;
        const std::expected<void, std::string> sought = reader_.seek(clamped);
        if (!sought) {
            errorMessage = sought.error();
            return false;
        }
        cursor_ = clamped;
        eof_ = total > 0 ? (clamped >= total) : true;
        seeded_ = true;
        return true;
    }

    [[nodiscard]] bool readStereo(std::span<float> dstLeft, std::span<float> dstRight,
                                  std::size_t frames) {
        if (frames == 0) {
            return true;
        }
        const std::size_t ch = std::max<std::uint16_t>(1, info_.channels);
        if (interleaved_.size() < frames * ch) {
            interleaved_.resize(frames * ch, 0.0f);
        }
        std::size_t done = 0;
        while (done < frames && !eof_) {
            const std::size_t want = frames - done;
            const std::expected<std::size_t, std::string> got =
                reader_.readFrames(std::span<float>(interleaved_).first(want * ch), want);
            if (!got) {
                errorMessage = got.error();
                return false;
            }
            if (*got == 0) {
                eof_ = true;
                break;
            }
            for (std::size_t i = 0; i < *got; ++i) {
                float l = 0.0f;
                float r = 0.0f;
                downmixFrameToStereo(std::span<const float>(interleaved_).subspan(i * ch, ch), l,
                                     r);
                dstLeft[done + i] = l;
                dstRight[done + i] = r;
            }
            done += *got;
            cursor_ += *got;
        }
        if (done < frames) {
            std::fill(dstLeft.begin() + static_cast<std::ptrdiff_t>(done),
                      dstLeft.begin() + static_cast<std::ptrdiff_t>(frames), 0.0f);
            std::fill(dstRight.begin() + static_cast<std::ptrdiff_t>(done),
                      dstRight.begin() + static_cast<std::ptrdiff_t>(frames), 0.0f);
        }
        return true;
    }

    std::string errorMessage{};

private:
    RecordingReader& reader_;
    RecordingInfo info_{};
    double fallbackRate_ = static_cast<double>(kDefaultSampleRate);
    std::uint64_t fallbackFrames_ = 0;
    std::vector<float>& interleaved_;
    std::uint64_t& cursor_;
    bool& eof_;
    bool& seeded_;
};

} // namespace

RecordingPlayback::RecordingPlayback(Config config) {
    configure(config);
}

RecordingPlayback::~RecordingPlayback() = default;

void RecordingPlayback::configure(Config config) {
    config_ = normalizePlaybackConfig(config);
    effectiveOutputRate_ = config_.outputSampleRate;
    effectiveSourceRate_ = config_.sourceSampleRate;
    effectiveSourceChannels_ = config_.sourceChannels;
    effectiveSourceFrames_ = config_.sourceFrames;
    effectiveMaxOutputFrames_ = config_.maxOutputFrames;
    effectiveMaxInputFrames_ = config_.maxInputFrames;
    rawBufferCapacity_ = std::max<std::size_t>(effectiveMaxInputFrames_, 16384);
    effectiveRampSeconds_ = config_.rampSeconds;
    rampFrames_ = static_cast<std::size_t>(
        std::max<long long>(1, std::llround(effectiveRampSeconds_ * effectiveOutputRate_)));
    discontinuityToleranceFrames_ = config_.discontinuityToleranceFrames;
    compensateLatency_ = config_.compensateLatency;

    stretcher_.configure({.sampleRate = effectiveOutputRate_,
                          .channels = 2,
                          .maxOutputFrames = effectiveMaxOutputFrames_,
                          .maxInputFrames = effectiveMaxInputFrames_});
    inputLatencyFrames_ = stretcher_.inputLatencyFrames();
    outputLatencyFrames_ = stretcher_.outputLatencyFrames();

    inLeft_.assign(effectiveMaxInputFrames_, 0.0f);
    inRight_.assign(effectiveMaxInputFrames_, 0.0f);
    rawLeft_.assign(rawBufferCapacity_, 0.0f);
    rawRight_.assign(rawBufferCapacity_, 0.0f);
    dummyOutLeft_.assign(effectiveMaxOutputFrames_, 0.0f);
    dummyOutRight_.assign(effectiveMaxOutputFrames_, 0.0f);
    interleavedScratch_.assign(
        rawBufferCapacity_ * std::max<std::uint16_t>(effectiveSourceChannels_, 2), 0.0f);

    volume_.store(config_.volume, std::memory_order_relaxed);
    muted_.store(config_.muted, std::memory_order_relaxed);
    referenceA4Hz_.store(config_.referenceA4Hz, std::memory_order_relaxed);
    referenceA4Overridden_.store(config_.referenceA4Hz != kReferenceA4Hz,
                                 std::memory_order_release);

    reset();
}

void RecordingPlayback::setSyncMap(RecordingSyncMap syncMap) {
    std::lock_guard lock(syncMapMutex_);
    const std::size_t published = publishedSyncSlot_.load(std::memory_order_acquire);
    const std::size_t pinned = audioSyncSlot_.load(std::memory_order_seq_cst);
    std::size_t target = 0;
    for (std::size_t idx = 0; idx < kSyncSlotCount; ++idx) {
        if (idx != published && idx != pinned) {
            target = idx;
            break;
        }
    }
    syncSlots_[target] = std::move(syncMap);
    publishedSyncSlot_.store(target, std::memory_order_seq_cst);
}

void RecordingPlayback::reset() noexcept {
    stretcher_.reset();
    driver_.resetPhase();
    resetContinuityState();
    resetResamplerState();

    pendingSeekFrame_.store(0, std::memory_order_relaxed);
    pendingSeekPending_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_relaxed);

    wasActive_ = false;
    awaitingSeek_ = false;
    awaitingSeekFrame_ = 0;
    expectedLiveStreamFrame_ = 0;
    liveStreamObserved_ = false;
    offlineCursor_ = 0;
    offlineEof_ = false;
    offlineSeeded_ = false;

    currentGain_ = 0.0f;
    rampStartGain_ = 0.0f;
    rampTargetGain_ = 0.0f;
    rampProgress_ = rampFrames_;

    lastOutLeft_ = 0.0f;
    lastOutRight_ = 0.0f;
    declickLeft_ = 0.0f;
    declickRight_ = 0.0f;
    declickPos_ = rampFrames_;
}

void RecordingPlayback::setVolume(double volume) noexcept {
    volume_.store(clampVolume(volume), std::memory_order_relaxed);
}

void RecordingPlayback::setMuted(bool muted) noexcept {
    muted_.store(muted, std::memory_order_relaxed);
}

void RecordingPlayback::setReferenceA4Hz(double hz) noexcept {
    referenceA4Hz_.store(clampA4Hz(hz), std::memory_order_relaxed);
    referenceA4Overridden_.store(true, std::memory_order_release);
}

double RecordingPlayback::volume() const noexcept {
    return volume_.load(std::memory_order_relaxed);
}

bool RecordingPlayback::muted() const noexcept {
    return muted_.load(std::memory_order_relaxed);
}

double RecordingPlayback::referenceA4Hz() const noexcept {
    return referenceA4Hz_.load(std::memory_order_relaxed);
}

bool RecordingPlayback::isActive() const noexcept {
    return active_.load(std::memory_order_relaxed);
}

std::optional<std::uint64_t> RecordingPlayback::pendingSeekFrame() const noexcept {
    if (!pendingSeekPending_.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    return pendingSeekFrame_.load(std::memory_order_relaxed);
}

bool RecordingPlayback::servicePendingSeek(RecordingStream& stream) noexcept {
    if (!pendingSeekPending_.exchange(false, std::memory_order_acq_rel)) {
        return false;
    }
    const std::uint64_t target = pendingSeekFrame_.load(std::memory_order_relaxed);
    stream.seek(target);
    return true;
}

void RecordingPlayback::seekStream(RecordingStream& stream, double sequenceSeconds,
                                   double playbackSpeed) noexcept {
    const RecordingInfo info = stream.info();
    const double sourceRate =
        (info.sampleRate >= kMinRecordingSampleRate && info.sampleRate <= kMaxRecordingSampleRate)
            ? static_cast<double>(info.sampleRate)
            : effectiveSourceRate_;
    const std::uint64_t totalFrames = info.frames > 0 ? info.frames : effectiveSourceFrames_;
    const double durationSeconds =
        totalFrames > 0 ? static_cast<double>(totalFrames) / sourceRate : 0.0;
    const RecordingPosition pos = querySyncMap(sequenceSeconds, playbackSpeed, durationSeconds);
    std::uint64_t targetFrame = 0;
    if (pos.recordingSeconds > 0.0) {
        targetFrame = clampSourceFrame(pos.recordingSeconds * sourceRate, totalFrames);
    }
    pendingSeekPending_.store(false, std::memory_order_release);
    stream.seek(targetFrame);
}

std::size_t RecordingPlayback::acquireSyncSlot() const noexcept {
    std::size_t pub = publishedSyncSlot_.load(std::memory_order_acquire);
    for (int attempt = 0; attempt < 4; ++attempt) {
        audioSyncSlot_.store(pub, std::memory_order_seq_cst);
        const std::size_t confirmed = publishedSyncSlot_.load(std::memory_order_seq_cst);
        if (confirmed == pub) {
            return pub;
        }
        pub = confirmed;
    }
    return pub < kSyncSlotCount ? pub : 0;
}

RecordingPosition RecordingPlayback::querySyncMap(double sequenceSeconds, double playbackSpeed,
                                                  double recordingDurationSeconds) const noexcept {
    SlotPinGuard pin(audioSyncSlot_, kNoSyncSlot);
    const std::size_t idx = acquireSyncSlot();
    return syncSlots_[idx].at(sequenceSeconds, playbackSpeed, recordingDurationSeconds);
}

void RecordingPlayback::resetContinuityState() noexcept {
    primeStage_ = PrimeStage::None;
    primeAccumFrames_ = 0;
    primePreRollRemaining_ = 0;
    primeInputRatio_ = 1.0;
    logicalSyncFrame_ = 0.0;
}

void RecordingPlayback::resetResamplerState() noexcept {
    resamplePrimed_ = false;
    resamplePhase_ = 0.0;
    resampleCurL_ = 0.0f;
    resampleCurR_ = 0.0f;
    resampleNextL_ = 0.0f;
    resampleNextR_ = 0.0f;
}

void RecordingPlayback::engageDeclick(bool resetGainToZero) noexcept {
    declickLeft_ = lastOutLeft_;
    declickRight_ = lastOutRight_;
    declickPos_ = 0;
    if (resetGainToZero) {
        currentGain_ = 0.0f;
        rampStartGain_ = 0.0f;
        rampProgress_ = 0;
    }
}

void RecordingPlayback::requestLiveSeek(std::uint64_t targetFrame) noexcept {
    const bool alreadyNear =
        awaitingSeek_ &&
        (targetFrame >= awaitingSeekFrame_
             ? (targetFrame - awaitingSeekFrame_) <= discontinuityToleranceFrames_
             : (awaitingSeekFrame_ - targetFrame) <= discontinuityToleranceFrames_);
    if (alreadyNear) {
        return;
    }
    awaitingSeek_ = true;
    awaitingSeekFrame_ = targetFrame;
    pendingSeekFrame_.store(targetFrame, std::memory_order_relaxed);
    pendingSeekPending_.store(true, std::memory_order_release);
}

void RecordingPlayback::renderSilenceWithDeclick(std::span<float> outLeft,
                                                 std::span<float> outRight) noexcept {
    const std::size_t count = std::min(outLeft.size(), outRight.size());
    if (count == 0) {
        return;
    }
    if (declickPos_ >= rampFrames_ || (declickLeft_ == 0.0f && declickRight_ == 0.0f)) {
        std::fill(outLeft.begin(), outLeft.begin() + static_cast<std::ptrdiff_t>(count), 0.0f);
        std::fill(outRight.begin(), outRight.begin() + static_cast<std::ptrdiff_t>(count), 0.0f);
        declickPos_ = rampFrames_;
        lastOutLeft_ = 0.0f;
        lastOutRight_ = 0.0f;
        return;
    }
    const float invRamp = 1.0f / static_cast<float>(rampFrames_);
    for (std::size_t i = 0; i < count; ++i) {
        if (declickPos_ < rampFrames_) {
            const float decay = 1.0f - (static_cast<float>(declickPos_) * invRamp);
            outLeft[i] = declickLeft_ * decay;
            outRight[i] = declickRight_ * decay;
            ++declickPos_;
        } else {
            outLeft[i] = 0.0f;
            outRight[i] = 0.0f;
        }
    }
    lastOutLeft_ = outLeft[count - 1];
    lastOutRight_ = outRight[count - 1];
}

void RecordingPlayback::applyGainAndDeclick(std::span<float> outLeft, std::span<float> outRight,
                                            double startRecSeconds, double stretchRate,
                                            double recordingDurationSeconds,
                                            float targetGain) noexcept {
    const std::size_t count = std::min(outLeft.size(), outRight.size());
    if (count == 0) {
        return;
    }
    if (targetGain != rampTargetGain_) {
        rampStartGain_ = currentGain_;
        rampTargetGain_ = targetGain;
        rampProgress_ = 0;
    }

    const bool checkEofFade = recordingDurationSeconds > 0.0 && effectiveRampSeconds_ > 0.0;
    const float invRamp = rampFrames_ > 0 ? (1.0f / static_cast<float>(rampFrames_)) : 1.0f;
    const double rateOverFs = stretchRate / effectiveOutputRate_;

    for (std::size_t i = 0; i < count; ++i) {
        const float sampleGain = currentGain_;
        if (rampProgress_ < rampFrames_) {
            ++rampProgress_;
            const float alpha = static_cast<float>(rampProgress_) * invRamp;
            currentGain_ = rampStartGain_ + ((rampTargetGain_ - rampStartGain_) * alpha);
        } else {
            currentGain_ = rampTargetGain_;
        }

        float eofScale = 1.0f;
        if (checkEofFade) {
            const double recAtSample = startRecSeconds + (static_cast<double>(i) * rateOverFs);
            if (recAtSample >= recordingDurationSeconds) {
                eofScale = 0.0f;
            } else {
                const double remaining = recordingDurationSeconds - recAtSample;
                if (remaining < effectiveRampSeconds_) {
                    eofScale =
                        static_cast<float>(std::clamp(remaining / effectiveRampSeconds_, 0.0, 1.0));
                }
            }
        }

        const float effectiveGain = sampleGain * eofScale;
        float l = outLeft[i] * effectiveGain;
        float r = outRight[i] * effectiveGain;

        if (declickPos_ < rampFrames_) {
            const float decay = 1.0f - (static_cast<float>(declickPos_) * invRamp);
            l += declickLeft_ * decay;
            r += declickRight_ * decay;
            ++declickPos_;
        }

        outLeft[i] = l;
        outRight[i] = r;
    }
    lastOutLeft_ = outLeft[count - 1];
    lastOutRight_ = outRight[count - 1];
}

template <typename Source>
RecordingPlayback::PlaybackError
RecordingPlayback::readStretcherInput(Source& source, std::span<float> dstLeft,
                                      std::span<float> dstRight, std::size_t stretcherFrames,
                                      bool usePreResampler, double preResampleStep) {
    if (stretcherFrames == 0) {
        return PlaybackError::None;
    }
    constexpr bool isLive = Source::kIsLive;

    const auto readSlice = [&](std::span<float> l, std::span<float> r,
                               std::size_t n) -> PlaybackError {
        if constexpr (isLive) {
            source.readStereo(l, r, n);
            return PlaybackError::None;
        } else {
            return source.readStereo(l, r, n) ? PlaybackError::None
                                              : PlaybackError::ReaderReadFailed;
        }
    };

    if (!usePreResampler) {
        return readSlice(dstLeft, dstRight, stretcherFrames);
    }

    auto readOneRaw = [&](float& outL, float& outR) -> PlaybackError {
        std::array<float, 1> tmpL{0.0f};
        std::array<float, 1> tmpR{0.0f};
        const PlaybackError err = readSlice(tmpL, tmpR, 1);
        if (err != PlaybackError::None) {
            return err;
        }
        outL = tmpL[0];
        outR = tmpR[0];
        return PlaybackError::None;
    };

    if (!resamplePrimed_) {
        if (const PlaybackError err = readOneRaw(resampleCurL_, resampleCurR_);
            err != PlaybackError::None) {
            return err;
        }
        if (const PlaybackError err = readOneRaw(resampleNextL_, resampleNextR_);
            err != PlaybackError::None) {
            return err;
        }
        resamplePhase_ = 0.0;
        resamplePrimed_ = true;
    }

    const double totalPhaseAdvance =
        resamplePhase_ + (static_cast<double>(stretcherFrames) * preResampleStep);
    const auto rawNeeded = static_cast<std::size_t>(
        std::max<long long>(0, static_cast<long long>(std::floor(totalPhaseAdvance))));

    if (rawNeeded > 0 && rawNeeded <= rawBufferCapacity_) {
        if (const PlaybackError err = readSlice(rawLeft_, rawRight_, rawNeeded);
            err != PlaybackError::None) {
            return err;
        }
        std::size_t rawIdx = 0;
        for (std::size_t i = 0; i < stretcherFrames; ++i) {
            const auto frac = static_cast<float>(resamplePhase_);
            dstLeft[i] = resampleCurL_ + ((resampleNextL_ - resampleCurL_) * frac);
            dstRight[i] = resampleCurR_ + ((resampleNextR_ - resampleCurR_) * frac);
            resamplePhase_ += preResampleStep;
            while (resamplePhase_ >= 1.0) {
                resampleCurL_ = resampleNextL_;
                resampleCurR_ = resampleNextR_;
                if (rawIdx < rawNeeded) {
                    resampleNextL_ = rawLeft_[rawIdx];
                    resampleNextR_ = rawRight_[rawIdx];
                    ++rawIdx;
                } else {
                    if (const PlaybackError err = readOneRaw(resampleNextL_, resampleNextR_);
                        err != PlaybackError::None) {
                        return err;
                    }
                }
                resamplePhase_ -= 1.0;
            }
        }
    } else {
        for (std::size_t i = 0; i < stretcherFrames; ++i) {
            const auto frac = static_cast<float>(resamplePhase_);
            dstLeft[i] = resampleCurL_ + ((resampleNextL_ - resampleCurL_) * frac);
            dstRight[i] = resampleCurR_ + ((resampleNextR_ - resampleCurR_) * frac);
            resamplePhase_ += preResampleStep;
            while (resamplePhase_ >= 1.0) {
                resampleCurL_ = resampleNextL_;
                resampleCurR_ = resampleNextR_;
                if (const PlaybackError err = readOneRaw(resampleNextL_, resampleNextR_);
                    err != PlaybackError::None) {
                    return err;
                }
                resamplePhase_ -= 1.0;
            }
        }
    }
    return PlaybackError::None;
}

template <typename Source>
RecordingPlayback::PlaybackError
RecordingPlayback::prepareSourceAndPrime(Source& source, std::uint64_t targetSyncFrame,
                                         double sourceRate, std::uint64_t totalSourceFrames,
                                         double inputRatio, bool usePreResampler,
                                         double preResampleStep, bool& outPrimed) {
    outPrimed = false;
    constexpr bool isLive = Source::kIsLive;

    if constexpr (isLive) {
        if (!source.isReady()) {
            return PlaybackError::None;
        }
        if (primeStage_ == PrimeStage::None) {
            const std::uint64_t streamPos = source.cursorFrame();
            const std::uint64_t tol = static_cast<std::uint64_t>(discontinuityToleranceFrames_);

            if (awaitingSeek_) {
                if (targetSyncFrame + tol < awaitingSeekFrame_) {
                    requestLiveSeek(targetSyncFrame);
                    return PlaybackError::None;
                }
                const bool landed =
                    (streamPos >= awaitingSeekFrame_ ? (streamPos - awaitingSeekFrame_) <= tol
                                                     : (awaitingSeekFrame_ - streamPos) <= tol);
                if (!landed) {
                    return PlaybackError::None;
                }
                if (targetSyncFrame > streamPos) {
                    const std::uint64_t forward = targetSyncFrame - streamPos;
                    const std::size_t maxSkip =
                        std::min<std::size_t>(kMaxLiveInlineSkipFrames, source.availableFrames());
                    if (forward > static_cast<std::uint64_t>(maxSkip)) {
                        if (forward > static_cast<std::uint64_t>(kMaxLiveInlineSkipFrames)) {
                            requestLiveSeek(targetSyncFrame);
                        }
                        return PlaybackError::None;
                    }
                    source.skipBufferedFrames(static_cast<std::size_t>(forward), rawLeft_,
                                              rawRight_);
                }
                awaitingSeek_ = false;
            } else {
                if (targetSyncFrame == streamPos) {
                    // Aligned directly.
                } else if (targetSyncFrame > streamPos) {
                    const std::uint64_t forward = targetSyncFrame - streamPos;
                    const std::size_t avail = source.availableFrames();
                    if (forward <= static_cast<std::uint64_t>(kMaxLiveInlineSkipFrames) &&
                        forward <= static_cast<std::uint64_t>(avail)) {
                        source.skipBufferedFrames(static_cast<std::size_t>(forward), rawLeft_,
                                                  rawRight_);
                    } else if (forward > tol) {
                        requestLiveSeek(targetSyncFrame);
                        return PlaybackError::None;
                    }
                } else {
                    const std::uint64_t backward = streamPos - targetSyncFrame;
                    if (backward > tol) {
                        requestLiveSeek(targetSyncFrame);
                        return PlaybackError::None;
                    }
                }
            }

            expectedLiveStreamFrame_ = source.cursorFrame();
            liveStreamObserved_ = true;
            primeAccumFrames_ = 0;
            primePreRollRemaining_ = outputLatencyFrames_;
            primeInputRatio_ = inputRatio;
            primeStage_ = compensateLatency_ ? PrimeStage::InputSeek : PrimeStage::Ready;
            logicalSyncFrame_ = static_cast<double>(targetSyncFrame);
            if (!compensateLatency_) {
                outPrimed = true;
                return PlaybackError::None;
            }
        }
    } else {
        if (primeStage_ == PrimeStage::None) {
            if (!source.isSeeded() || source.cursorFrame() != targetSyncFrame) {
                if (!source.seekTo(targetSyncFrame)) {
                    return PlaybackError::ReaderSeekFailed;
                }
            }
            primeAccumFrames_ = 0;
            primePreRollRemaining_ = outputLatencyFrames_;
            primeInputRatio_ = inputRatio;
            primeStage_ = compensateLatency_ ? PrimeStage::InputSeek : PrimeStage::Ready;
            logicalSyncFrame_ = static_cast<double>(targetSyncFrame);
            if (!compensateLatency_) {
                outPrimed = true;
                return PlaybackError::None;
            }
        }
    }

    if (primeStage_ == PrimeStage::InputSeek) {
        const std::size_t seekFrames = std::min(inputLatencyFrames_, effectiveMaxInputFrames_);
        if (seekFrames == 0) {
            primeStage_ = PrimeStage::OutputPreRoll;
        } else {
            const std::size_t remainingStretch = seekFrames - primeAccumFrames_;
            std::size_t toProduce = remainingStretch;
            if constexpr (isLive) {
                if (!source.endOfStream()) {
                    const std::size_t availRaw = source.availableFrames();
                    const std::size_t maxByAvail =
                        usePreResampler
                            ? static_cast<std::size_t>(std::floor(static_cast<double>(availRaw) /
                                                                  std::max(preResampleStep, 1e-6)))
                            : availRaw;
                    if (maxByAvail == 0) {
                        return PlaybackError::None;
                    }
                    toProduce = std::min(remainingStretch, maxByAvail);
                }
            }
            if (toProduce > 0) {
                const PlaybackError err = readStretcherInput(
                    source, std::span<float>(inLeft_).subspan(primeAccumFrames_, toProduce),
                    std::span<float>(inRight_).subspan(primeAccumFrames_, toProduce), toProduce,
                    usePreResampler, preResampleStep);
                if (err != PlaybackError::None) {
                    return err;
                }
                if constexpr (isLive) {
                    expectedLiveStreamFrame_ = source.cursorFrame();
                }
                if (!usePreResampler && source.endOfStream()) {
                    primeAccumFrames_ += toProduce;
                    if (primeAccumFrames_ < seekFrames) {
                        std::fill(inLeft_.begin() + static_cast<std::ptrdiff_t>(primeAccumFrames_),
                                  inLeft_.begin() + static_cast<std::ptrdiff_t>(seekFrames), 0.0f);
                        std::fill(inRight_.begin() + static_cast<std::ptrdiff_t>(primeAccumFrames_),
                                  inRight_.begin() + static_cast<std::ptrdiff_t>(seekFrames), 0.0f);
                        primeAccumFrames_ = seekFrames;
                    }
                } else {
                    primeAccumFrames_ += toProduce;
                }
            }
            if (primeAccumFrames_ < seekFrames) {
                return PlaybackError::None;
            }
            stretcher_.seek(std::span<const float>(inLeft_).first(seekFrames),
                            std::span<const float>(inRight_).first(seekFrames), seekFrames,
                            primeInputRatio_);
            primeStage_ = PrimeStage::OutputPreRoll;
            primePreRollRemaining_ = outputLatencyFrames_;
        }
    }

    if (primeStage_ == PrimeStage::OutputPreRoll) {
        const std::size_t maxOutByInBudget = std::max<std::size_t>(
            1, static_cast<std::size_t>(static_cast<double>(effectiveMaxInputFrames_) /
                                        std::max(primeInputRatio_, kMinStretchSpeedRatio)) -
                   1U);
        const std::size_t maxChunkOut = std::min(effectiveMaxOutputFrames_, maxOutByInBudget);

        while (primePreRollRemaining_ > 0) {
            std::size_t stepOut = std::min(primePreRollRemaining_, maxChunkOut);
            if constexpr (isLive) {
                if (!source.endOfStream()) {
                    const std::size_t availRaw = source.availableFrames();
                    const double rawPerOut =
                        primeInputRatio_ * (usePreResampler ? preResampleStep : 1.0);
                    const std::size_t neededEst = static_cast<std::size_t>(
                        std::ceil(driver_.fractionalPhase() +
                                  (static_cast<double>(stepOut) * rawPerOut)) +
                        2.0);
                    if (availRaw < neededEst) {
                        const std::size_t safeAvail = availRaw > 2 ? (availRaw - 2) : 0;
                        const auto maxOutNow = static_cast<std::size_t>(
                            std::floor(static_cast<double>(safeAvail) / std::max(rawPerOut, 1e-6)));
                        if (maxOutNow == 0) {
                            return PlaybackError::None;
                        }
                        stepOut = std::min(stepOut, maxOutNow);
                    }
                }
            }

            const std::size_t stepIn =
                driver_.nextInputFrames(stepOut, primeInputRatio_, effectiveMaxInputFrames_);
            const PlaybackError err = readStretcherInput(source, inLeft_, inRight_, stepIn,
                                                         usePreResampler, preResampleStep);
            if (err != PlaybackError::None) {
                return err;
            }
            if constexpr (isLive) {
                expectedLiveStreamFrame_ = source.cursorFrame();
            }
            stretcher_.process(std::span<const float>(inLeft_).first(stepIn),
                               std::span<const float>(inRight_).first(stepIn), stepIn,
                               dummyOutLeft_, dummyOutRight_, stepOut);
            primePreRollRemaining_ -= stepOut;
        }
        primeStage_ = PrimeStage::Ready;
        const double targetF = static_cast<double>(targetSyncFrame);
        if (targetF > logicalSyncFrame_ &&
            (targetF - logicalSyncFrame_) <= static_cast<double>(effectiveMaxInputFrames_)) {
            logicalSyncFrame_ = targetF;
        }
        static_cast<void>(sourceRate);
        static_cast<void>(totalSourceFrames);
    }

    outPrimed = (primeStage_ == PrimeStage::Ready);
    return PlaybackError::None;
}

template <typename Source>
RecordingPlayback::PlaybackError
RecordingPlayback::renderChunkImpl(Source& source, double sequenceSeconds, double playbackSpeed,
                                   std::span<float> outLeft, std::span<float> outRight) {
    const std::size_t chunkOut = std::min(outLeft.size(), outRight.size());
    if (chunkOut == 0) {
        return PlaybackError::None;
    }

    const double sourceRate = source.sourceRate();
    const std::uint64_t totalSourceFrames = source.totalFrames();
    const double recordingDurationSeconds =
        totalSourceFrames > 0 ? (static_cast<double>(totalSourceFrames) / sourceRate) : 0.0;

    const RecordingPosition pos =
        querySyncMap(sequenceSeconds, playbackSpeed, recordingDurationSeconds);

    if (!pos.active) {
        if (pos.recordingSeconds < 0.0 && std::isfinite(sequenceSeconds)) {
            const double songPerOutput =
                songSecondsPerOutputSecond(playbackSpeed) / effectiveOutputRate_;
            const double chunkSeconds = static_cast<double>(chunkOut) * songPerOutput;
            const RecordingPosition posEnd = querySyncMap(sequenceSeconds + chunkSeconds,
                                                          playbackSpeed, recordingDurationSeconds);
            if (posEnd.active && posEnd.recordingSeconds >= 0.0) {
                const double rate = pos.stretchRate > 0.0 ? pos.stretchRate : 1.0;
                const auto rawSilent = static_cast<std::size_t>(std::max<long long>(
                    1, std::llround((-pos.recordingSeconds) * effectiveOutputRate_ / rate)));
                std::size_t silentCount =
                    std::min(chunkOut, rawSilent > 2U ? (rawSilent - 2U) : std::size_t{1});
                while (silentCount < chunkOut) {
                    const double probeSeq =
                        sequenceSeconds + (static_cast<double>(silentCount) * songPerOutput);
                    if (querySyncMap(probeSeq, playbackSpeed, recordingDurationSeconds).active) {
                        break;
                    }
                    ++silentCount;
                }
                if (silentCount < chunkOut) {
                    if (wasActive_) {
                        engageDeclick(true);
                        stretcher_.reset();
                        driver_.resetPhase();
                        resetContinuityState();
                        resetResamplerState();
                        wasActive_ = false;
                    }
                    renderSilenceWithDeclick(outLeft.first(silentCount),
                                             outRight.first(silentCount));
                    const double nextSeq =
                        sequenceSeconds + (static_cast<double>(silentCount) * songPerOutput);
                    return renderChunkImpl(source, nextSeq, playbackSpeed,
                                           outLeft.subspan(silentCount),
                                           outRight.subspan(silentCount));
                }
            }
        }

        if (wasActive_) {
            engageDeclick(true);
            stretcher_.reset();
            driver_.resetPhase();
            resetContinuityState();
            resetResamplerState();
            wasActive_ = false;
        }
        active_.store(false, std::memory_order_relaxed);
        renderSilenceWithDeclick(outLeft.first(chunkOut), outRight.first(chunkOut));
        return PlaybackError::None;
    }

    if (source.hasError()) {
        if (wasActive_) {
            engageDeclick(true);
            stretcher_.reset();
            driver_.resetPhase();
            resetContinuityState();
            resetResamplerState();
            wasActive_ = false;
        }
        active_.store(false, std::memory_order_relaxed);
        renderSilenceWithDeclick(outLeft.first(chunkOut), outRight.first(chunkOut));
        return PlaybackError::None;
    }

    const double rateRatio = sourceRate / effectiveOutputRate_;
    const bool usePreResampler = (rateRatio < kMinResampleRatioBeforePreStage ||
                                  rateRatio > kMaxResampleRatioBeforePreStage);
    const double preResampleStep = usePreResampler ? rateRatio : 1.0;
    const double stretchInputRatio =
        std::clamp(usePreResampler ? pos.stretchRate : (pos.stretchRate * rateRatio),
                   kMinStretchSpeedRatio, kMaxStretchSpeedRatio);

    const double tuningSemitones =
        referenceA4Overridden_.load(std::memory_order_acquire)
            ? semitonesForA4(referenceA4Hz_.load(std::memory_order_relaxed))
            : pos.pitchSemitones;
    const double rateSemitones = usePreResampler ? 0.0 : (12.0 * std::log2(rateRatio));
    stretcher_.setSemitones(tuningSemitones + rateSemitones);

    const double desiredSyncFrameF = std::max(0.0, pos.recordingSeconds * sourceRate);
    const std::uint64_t targetSyncFrame = clampSourceFrame(desiredSyncFrameF, totalSourceFrames);

    constexpr bool isLive = Source::kIsLive;
    if (primeStage_ == PrimeStage::Ready) {
        bool discontinuous = std::abs(desiredSyncFrameF - logicalSyncFrame_) >
                             static_cast<double>(discontinuityToleranceFrames_);
        if constexpr (isLive) {
            if (!discontinuous && liveStreamObserved_ && source.isReady()) {
                const std::uint64_t actual = source.cursorFrame();
                const std::uint64_t diff = actual >= expectedLiveStreamFrame_
                                               ? (actual - expectedLiveStreamFrame_)
                                               : (expectedLiveStreamFrame_ - actual);
                if (diff > static_cast<std::uint64_t>(discontinuityToleranceFrames_)) {
                    discontinuous = true;
                }
            }
        }
        if (discontinuous) {
            engageDeclick(true);
            stretcher_.reset();
            driver_.resetPhase();
            resetContinuityState();
            resetResamplerState();
        }
    }

    if (primeStage_ != PrimeStage::Ready) {
        bool primed = false;
        const PlaybackError err =
            prepareSourceAndPrime(source, targetSyncFrame, sourceRate, totalSourceFrames,
                                  stretchInputRatio, usePreResampler, preResampleStep, primed);
        if (err != PlaybackError::None) {
            return err;
        }
        if (!primed) {
            active_.store(false, std::memory_order_relaxed);
            renderSilenceWithDeclick(outLeft.first(chunkOut), outRight.first(chunkOut));
            return PlaybackError::None;
        }
        engageDeclick(true);
    }

    const std::size_t inFrames =
        driver_.nextInputFrames(chunkOut, stretchInputRatio, effectiveMaxInputFrames_);
    const PlaybackError readErr =
        readStretcherInput(source, inLeft_, inRight_, inFrames, usePreResampler, preResampleStep);
    if (readErr != PlaybackError::None) {
        return readErr;
    }
    if constexpr (isLive) {
        expectedLiveStreamFrame_ = source.cursorFrame();
        liveStreamObserved_ = true;
    }

    stretcher_.process(std::span<const float>(inLeft_).first(inFrames),
                       std::span<const float>(inRight_).first(inFrames), inFrames, outLeft,
                       outRight, chunkOut);

    const float targetGain = muted_.load(std::memory_order_relaxed)
                                 ? 0.0f
                                 : static_cast<float>(volume_.load(std::memory_order_relaxed));
    applyGainAndDeclick(outLeft, outRight, pos.recordingSeconds, pos.stretchRate,
                        recordingDurationSeconds, targetGain);

    logicalSyncFrame_ += static_cast<double>(chunkOut) * stretchInputRatio * preResampleStep;
    wasActive_ = true;
    active_.store(true, std::memory_order_relaxed);
    return PlaybackError::None;
}

template <typename Source>
RecordingPlayback::PlaybackError
RecordingPlayback::renderBlockImpl(Source& source, double sequenceSeconds, double playbackSpeed,
                                   std::span<float> outLeft, std::span<float> outRight) {
    const std::size_t totalFrames = std::min(outLeft.size(), outRight.size());
    if (outLeft.size() > totalFrames) {
        std::fill(outLeft.begin() + static_cast<std::ptrdiff_t>(totalFrames), outLeft.end(), 0.0f);
    }
    if (outRight.size() > totalFrames) {
        std::fill(outRight.begin() + static_cast<std::ptrdiff_t>(totalFrames), outRight.end(),
                  0.0f);
    }
    if (totalFrames == 0) {
        return PlaybackError::None;
    }

    const std::size_t safeMaxOut = std::min<std::size_t>(
        effectiveMaxOutputFrames_, std::max<std::size_t>(1, effectiveMaxInputFrames_ / 4U));
    const double songPerOutput = songSecondsPerOutputSecond(playbackSpeed) / effectiveOutputRate_;
    std::size_t done = 0;
    while (done < totalFrames) {
        const std::size_t chunkOut = std::min(totalFrames - done, safeMaxOut);
        const double chunkSeqSeconds =
            sequenceSeconds + (static_cast<double>(done) * songPerOutput);
        const PlaybackError err =
            renderChunkImpl(source, chunkSeqSeconds, playbackSpeed, outLeft.subspan(done, chunkOut),
                            outRight.subspan(done, chunkOut));
        if (err != PlaybackError::None) {
            return err;
        }
        done += chunkOut;
    }
    return PlaybackError::None;
}

void RecordingPlayback::renderLiveBlock(RecordingStream& stream, double sequenceSeconds,
                                        double playbackSpeed, std::span<float> outLeft,
                                        std::span<float> outRight) noexcept {
    LiveSource source(stream, effectiveSourceRate_, effectiveSourceFrames_);
    static_cast<void>(renderBlockImpl(source, sequenceSeconds, playbackSpeed, outLeft, outRight));
}

std::expected<void, std::string> RecordingPlayback::renderOfflineBlock(RecordingReader& reader,
                                                                       double sequenceSeconds,
                                                                       double playbackSpeed,
                                                                       std::span<float> outLeft,
                                                                       std::span<float> outRight) {
    OfflineSource source(reader, effectiveSourceRate_, effectiveSourceFrames_, interleavedScratch_,
                         offlineCursor_, offlineEof_, offlineSeeded_);
    const PlaybackError err =
        renderBlockImpl(source, sequenceSeconds, playbackSpeed, outLeft, outRight);
    if (err != PlaybackError::None) {
        return std::unexpected(std::move(source.errorMessage));
    }
    return {};
}

} // namespace ghostnote::audio
