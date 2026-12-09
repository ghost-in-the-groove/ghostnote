// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time and offline synchronized recording playback engine (Milestone 6, ADR-0384).
#pragma once

#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_stretch.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sample_rate.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// Supported playback gain bounds and default smoothing / discontinuity settings.
inline constexpr double kMinRecordingPlaybackVolume = 0.0;
inline constexpr double kMaxRecordingPlaybackVolume = 2.0;
inline constexpr double kDefaultPlaybackRampSeconds = 0.005;
inline constexpr std::size_t kDefaultDiscontinuityToleranceFrames = 256;

/// Configuration applied on the control thread when creating or reconfiguring
/// a `RecordingPlayback` coordinator.
struct RecordingPlaybackConfig {
    double outputSampleRate = static_cast<double>(kDefaultSampleRate);
    double sourceSampleRate = static_cast<double>(kDefaultSampleRate);
    std::uint16_t sourceChannels = 2;
    std::uint64_t sourceFrames = 0;
    std::size_t maxOutputFrames = kDefaultMaxStretchOutputFrames;
    std::size_t maxInputFrames = kDefaultMaxStretchInputFrames;
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
    double rampSeconds = kDefaultPlaybackRampSeconds;
    std::size_t discontinuityToleranceFrames = kDefaultDiscontinuityToleranceFrames;
    bool compensateLatency = true;

    friend bool operator==(const RecordingPlaybackConfig&,
                           const RecordingPlaybackConfig&) = default;
};

/// Synchronized external-recording playback coordinator combining
/// `RecordingSyncMap`, `RecordingStretcher`, and `RecordingStretchDriver`
/// with click-free gain/mute smoothing and discontinuity handling.
///
/// Threading contract:
/// - Control thread: constructor, destructor, `configure()`, `setSyncMap()`,
///   `servicePendingSeek()`, and `seekStream()`.
/// - Audio thread (live mode): `renderLiveBlock()`, `reset()`, `setVolume()`,
///   `setMuted()`, `setReferenceA4Hz()`, `pendingSeekFrame()`, and read-only
///   queries are `noexcept` and perform zero heap allocations, locks, or I/O.
/// - Offline mode: `renderOfflineBlock()` pulls deterministically from a
///   `RecordingReader` through the identical sync, stretch, and gain pipeline.
class RecordingPlayback {
public:
    using Config = RecordingPlaybackConfig;

    explicit RecordingPlayback(Config config = {});
    ~RecordingPlayback();

    RecordingPlayback(const RecordingPlayback&) = delete;
    RecordingPlayback& operator=(const RecordingPlayback&) = delete;
    RecordingPlayback(RecordingPlayback&&) = delete;
    RecordingPlayback& operator=(RecordingPlayback&&) = delete;

    /// Control thread: reconfigures sample rates, stretcher buffers, and limits.
    void configure(Config config);

    /// Control thread: swaps in a new `RecordingSyncMap` via a lock-free
    /// triple-slot handover so concurrent `renderLiveBlock()` calls never block.
    void setSyncMap(RecordingSyncMap syncMap);

    /// Audio thread (`noexcept`, RTSan-safe): clears playback continuity, phase,
    /// stretcher STFT history, and pending seek flags without reallocating.
    void reset() noexcept;

    /// Any thread (`noexcept`, lock-free): sets playback volume clamped to [0.0, 2.0].
    void setVolume(double volume) noexcept;

    /// Any thread (`noexcept`, lock-free): mutes or unmutes output smoothly.
    void setMuted(bool muted) noexcept;

    /// Any thread (`noexcept`, lock-free): sets A4 tuning reference clamped to
    /// [kMinReferenceA4Hz, kMaxReferenceA4Hz].
    void setReferenceA4Hz(double hz) noexcept;

    /// Audio thread (`noexcept`, RTSan-safe): renders `min(outLeft.size(), outRight.size())`
    /// stereo frames from `stream` starting at `sequenceSeconds` and `playbackSpeed`.
    /// `sequenceSeconds` are the song's at its written tempo, as the sync map is
    /// asked (ADR-0392): a player at speed `s` passes its own seconds times `s`,
    /// and the song moves `s` seconds per output second through the block.
    /// When a jump or A-B loop wrap requires seeking `stream`, publishes an atomic
    /// `pendingSeekFrame()` for `servicePendingSeek()` on the control thread.
    void renderLiveBlock(RecordingStream& stream, double sequenceSeconds, double playbackSpeed,
                         std::span<float> outLeft, std::span<float> outRight) noexcept;

    /// Control/worker thread: deterministically seeks and reads from `reader` and
    /// renders `min(outLeft.size(), outRight.size())` stereo frames starting at
    /// `sequenceSeconds` and `playbackSpeed` through the identical pipeline.
    [[nodiscard]] std::expected<void, std::string>
    renderOfflineBlock(RecordingReader& reader, double sequenceSeconds, double playbackSpeed,
                       std::span<float> outLeft, std::span<float> outRight);

    /// Any thread (`noexcept`, lock-free): returns the source frame requested by
    /// the audio thread when a live seek is pending, if any.
    [[nodiscard]] std::optional<std::uint64_t> pendingSeekFrame() const noexcept;

    /// Control thread: if `renderLiveBlock()` requested a seek due to a jump or
    /// loop wrap, dispatches `stream.seek()` and returns `true`.
    bool servicePendingSeek(RecordingStream& stream) noexcept;

    /// Control thread: seeks `stream` to the recording frame matching
    /// `sequenceSeconds` (or `0` during pre-roll) without blocking the audio thread.
    void seekStream(RecordingStream& stream, double sequenceSeconds,
                    double playbackSpeed = 1.0) noexcept;

    [[nodiscard]] const Config& config() const noexcept { return config_; }
    [[nodiscard]] double volume() const noexcept;
    [[nodiscard]] bool muted() const noexcept;
    [[nodiscard]] double referenceA4Hz() const noexcept;
    [[nodiscard]] std::size_t inputLatencyFrames() const noexcept { return inputLatencyFrames_; }
    [[nodiscard]] std::size_t outputLatencyFrames() const noexcept { return outputLatencyFrames_; }
    [[nodiscard]] bool isActive() const noexcept;

private:
    static constexpr std::size_t kSyncSlotCount = 3;
    static constexpr std::size_t kNoSyncSlot = kSyncSlotCount;

    enum class PrimeStage : std::uint8_t {
        None,
        InputSeek,
        OutputPreRoll,
        Ready,
    };

    enum class PlaybackError : std::uint8_t {
        None,
        ReaderSeekFailed,
        ReaderReadFailed,
    };

    template <typename Source>
    [[nodiscard]] PlaybackError renderBlockImpl(Source& source, double sequenceSeconds,
                                                double playbackSpeed, std::span<float> outLeft,
                                                std::span<float> outRight);

    template <typename Source>
    [[nodiscard]] PlaybackError renderChunkImpl(Source& source, double sequenceSeconds,
                                                double playbackSpeed, std::span<float> outLeft,
                                                std::span<float> outRight);

    template <typename Source>
    [[nodiscard]] PlaybackError
    prepareSourceAndPrime(Source& source, std::uint64_t targetSyncFrame, double sourceRate,
                          std::uint64_t totalSourceFrames, double inputRatio, bool usePreResampler,
                          double preResampleStep, bool& outPrimed);

    template <typename Source>
    [[nodiscard]] PlaybackError
    readStretcherInput(Source& source, std::span<float> dstLeft, std::span<float> dstRight,
                       std::size_t stretcherFrames, bool usePreResampler, double preResampleStep);

    [[nodiscard]] std::size_t acquireSyncSlot() const noexcept;
    [[nodiscard]] RecordingPosition querySyncMap(double sequenceSeconds, double playbackSpeed,
                                                 double recordingDurationSeconds) const noexcept;
    void resetContinuityState() noexcept;
    void engageDeclick(bool resetGainToZero) noexcept;
    void renderSilenceWithDeclick(std::span<float> outLeft, std::span<float> outRight) noexcept;
    void applyGainAndDeclick(std::span<float> outLeft, std::span<float> outRight,
                             double startRecSeconds, double stretchRate,
                             double recordingDurationSeconds, float targetGain) noexcept;
    void resetResamplerState() noexcept;
    void requestLiveSeek(std::uint64_t targetFrame) noexcept;

    Config config_{};
    double effectiveOutputRate_ = static_cast<double>(kDefaultSampleRate);
    double effectiveSourceRate_ = static_cast<double>(kDefaultSampleRate);
    std::uint16_t effectiveSourceChannels_ = 2;
    std::uint64_t effectiveSourceFrames_ = 0;
    std::size_t effectiveMaxOutputFrames_ = kDefaultMaxStretchOutputFrames;
    std::size_t effectiveMaxInputFrames_ = kDefaultMaxStretchInputFrames;
    std::size_t rawBufferCapacity_ = kDefaultMaxStretchInputFrames;
    std::size_t rampFrames_ = 240;
    double effectiveRampSeconds_ = kDefaultPlaybackRampSeconds;
    std::size_t discontinuityToleranceFrames_ = kDefaultDiscontinuityToleranceFrames;
    bool compensateLatency_ = true;
    std::size_t inputLatencyFrames_ = 0;
    std::size_t outputLatencyFrames_ = 0;

    RecordingStretcher stretcher_{};
    RecordingStretchDriver driver_{};

    std::vector<float> inLeft_{};
    std::vector<float> inRight_{};
    std::vector<float> rawLeft_{};
    std::vector<float> rawRight_{};
    std::vector<float> dummyOutLeft_{};
    std::vector<float> dummyOutRight_{};
    std::vector<float> interleavedScratch_{};

    std::array<RecordingSyncMap, kSyncSlotCount> syncSlots_{};
    std::atomic<std::size_t> publishedSyncSlot_{0};
    mutable std::atomic<std::size_t> audioSyncSlot_{kNoSyncSlot};
    std::mutex syncMapMutex_;

    std::atomic<double> volume_{0.8};
    std::atomic<bool> muted_{false};
    std::atomic<double> referenceA4Hz_{440.0};
    std::atomic<bool> referenceA4Overridden_{false};
    std::atomic<bool> active_{false};

    std::atomic<std::uint64_t> pendingSeekFrame_{0};
    std::atomic<bool> pendingSeekPending_{false};

    PrimeStage primeStage_ = PrimeStage::None;
    std::size_t primeAccumFrames_ = 0;
    std::size_t primePreRollRemaining_ = 0;
    double primeInputRatio_ = 1.0;

    bool wasActive_ = false;
    bool awaitingSeek_ = false;
    std::uint64_t awaitingSeekFrame_ = 0;
    std::uint64_t expectedLiveStreamFrame_ = 0;
    bool liveStreamObserved_ = false;

    double logicalSyncFrame_ = 0.0;
    std::uint64_t offlineCursor_ = 0;
    bool offlineEof_ = false;
    bool offlineSeeded_ = false;

    bool resamplePrimed_ = false;
    double resamplePhase_ = 0.0;
    float resampleCurL_ = 0.0f;
    float resampleCurR_ = 0.0f;
    float resampleNextL_ = 0.0f;
    float resampleNextR_ = 0.0f;

    float currentGain_ = 0.0f;
    float rampStartGain_ = 0.0f;
    float rampTargetGain_ = 0.0f;
    std::size_t rampProgress_ = 0;

    float lastOutLeft_ = 0.0f;
    float lastOutRight_ = 0.0f;
    float declickLeft_ = 0.0f;
    float declickRight_ = 0.0f;
    std::size_t declickPos_ = 0;
};

} // namespace ghostnote::audio
