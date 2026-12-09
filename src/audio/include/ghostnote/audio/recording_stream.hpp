// SPDX-License-Identifier: AGPL-3.0-or-later
// Streaming recording playback ring, waveform peak sidecar cache, content
// hash, and onset/attack detection (Milestone 6, ADR-0380).
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace ghostnote::audio {

/// Resource bounds enforced across recording stream, peak cache, and decoders.
inline constexpr std::uint32_t kMinRecordingSampleRate = 1000;
inline constexpr std::uint32_t kMaxRecordingSampleRate = 384000;
inline constexpr std::uint16_t kMaxRecordingChannels = 32;
inline constexpr std::uint32_t kDefaultPeakFramesPerBucket = 256;
inline constexpr std::size_t kMaxPeakBuckets = 16'777'216;

/// Metadata describing an opened recording stream.
struct RecordingInfo {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    std::uint64_t frames = 0;

    [[nodiscard]] double durationSeconds() const noexcept {
        return sampleRate == 0 ? 0.0
                               : static_cast<double>(frames) / static_cast<double>(sampleRate);
    }

    friend bool operator==(const RecordingInfo&, const RecordingInfo&) = default;
};

/// Sequential, seekable source of interleaved float frames decoded in chunks
/// on demand (never requiring the whole file to be decoded into memory).
class RecordingReader {
public:
    virtual ~RecordingReader() = default;

    [[nodiscard]] virtual RecordingInfo info() const noexcept = 0;

    [[nodiscard]] virtual std::expected<void, std::string> seek(std::uint64_t frame) = 0;

    /// Reads up to `maxFrames` interleaved frames into `dstInterleaved`, which
    /// must hold at least `maxFrames * info().channels` floats. Returns frames
    /// read (`0` on end-of-stream) or an error message.
    [[nodiscard]] virtual std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) = 0;
};

/// Streams a `RecordingReader` on a dedicated background worker into a
/// preallocated stereo ring buffer so the audio thread reads frames without
/// allocations, locks, condition-variable waits/signals, or I/O.
///
/// Two caller roles:
/// - Control thread: constructs/destroys, calls seek() and error().
/// - Audio thread (consumer): calls readStereo(), framePosition(),
///   endOfStream(), ready(), available(), underruns(), and hasError().
class RecordingStream {
public:
    static constexpr std::size_t kDefaultRingFrames = 65536;
    static constexpr std::size_t kMinRingFrames = 4096;
    static constexpr std::size_t kMaxRingFrames = std::size_t{1} << 22U;

    explicit RecordingStream(std::unique_ptr<RecordingReader> reader,
                             std::size_t ringFrames = kDefaultRingFrames);
    ~RecordingStream();

    RecordingStream(const RecordingStream&) = delete;
    RecordingStream& operator=(const RecordingStream&) = delete;
    RecordingStream(RecordingStream&&) = delete;
    RecordingStream& operator=(RecordingStream&&) = delete;

    [[nodiscard]] RecordingInfo info() const noexcept { return info_; }
    [[nodiscard]] std::size_t capacityFrames() const noexcept { return capacity_; }

    /// Control thread: seeks to `frame` (clamped to the recording length) on the
    /// worker thread using a lock-free generation handover.
    void seek(std::uint64_t frame) noexcept;

    /// Audio thread: copies up to `min(left.size(), right.size())` stereo frames
    /// from the ring without allocating, locking, or doing I/O. Any tail beyond
    /// the frames immediately available (on startup pre-fill, seek refill,
    /// underrun, or EOF) is filled with silence (`0.0f`). Returns the number of
    /// decoded audio frames copied into `left`/`right`.
    std::size_t readStereo(std::span<float> left, std::span<float> right) noexcept;

    /// Any thread: current frame position (pending seek target while a seek is
    /// in flight, otherwise the frame cursor advanced by readStereo()).
    [[nodiscard]] std::uint64_t framePosition() const noexcept;

    /// Any thread: true once the active stream generation has reached EOF and
    /// all buffered frames have been read by the audio thread.
    [[nodiscard]] bool endOfStream() const noexcept;

    /// Any thread: true once the worker has buffered the initial frames (or hit
    /// EOF/error) for the latest requested position.
    [[nodiscard]] bool ready() const noexcept;

    /// Consumer (audio thread): frames currently buffered and ready in the
    /// active slot.
    [[nodiscard]] std::size_t available() const noexcept;

    /// Any thread: cumulative calls to readStereo() that hit an empty ring
    /// before EOF while ready() was true.
    [[nodiscard]] std::uint64_t underruns() const noexcept {
        return underruns_.load(std::memory_order_relaxed);
    }

    /// Any thread: true if the reader reported an error. Real-time safe.
    [[nodiscard]] bool hasError() const noexcept {
        return hasError_.load(std::memory_order_acquire);
    }

    /// Control thread: the reader error message if hasError() is true.
    [[nodiscard]] std::optional<std::string> error() const;

private:
    static constexpr std::size_t kSlotCount = 3;
    static constexpr std::size_t kNoSlot = kSlotCount;

    struct Slot {
        std::vector<float> left;
        std::vector<float> right;
        std::atomic<std::size_t> writePos{0};
        std::atomic<std::size_t> readPos{0};
        std::atomic<bool> eof{false};
        std::uint64_t startFrame = 0;
    };

    struct AcquiredSlot {
        std::uint64_t generation = 0;
        std::size_t index = 0;
    };

    void workerLoop() noexcept;
    void recordError(std::string message);
    [[nodiscard]] std::size_t pickFreeSlot(std::size_t activeSlot) const noexcept;
    [[nodiscard]] std::optional<AcquiredSlot> acquireAudioSlot() const noexcept;

    std::unique_ptr<RecordingReader> reader_;
    RecordingInfo info_{};
    std::size_t capacity_ = 0;
    std::size_t mask_ = 0;
    std::size_t chunkFrames_ = 0;
    std::size_t prefillFrames_ = 0;

    std::array<Slot, kSlotCount> slots_{};
    std::vector<float> scratch_{};

    // Packed (generation << 2) | slotIdx for the latest worker-published slot.
    // Generation 0 means no generation has been published yet.
    std::atomic<std::uint64_t> published_{0};
    // Slot currently pinned by the audio thread (`kNoSlot` when idle).
    mutable std::atomic<std::size_t> audioSlot_{kNoSlot};

    // Control -> worker seek state (serialized on control thread by controlMutex_).
    std::mutex controlMutex_;
    std::atomic<std::uint64_t> seekTarget_{0};
    std::atomic<std::uint64_t> requestedGen_{0};
    std::atomic<bool> stopRequested_{false};

    // Audio-thread playback cursor and EOF completion tracking.
    std::atomic<std::uint64_t> audioFrame_{0};
    std::atomic<std::uint64_t> audioFrameGen_{0};
    std::atomic<std::uint64_t> audioEofGen_{0};
    std::atomic<std::uint64_t> publishedEmptyEofGen_{0};
    std::atomic<std::uint64_t> underruns_{0};

    // Error state (hasError_ is lock-free; errorMessage_ is control/worker only).
    std::atomic<bool> hasError_{false};
    mutable std::mutex errorMutex_;
    std::string errorMessage_;

    // Control/worker wakeup synchronization (never touched by audio thread).
    std::mutex wakeMutex_;
    std::condition_variable wakeCv_;

    std::thread worker_;
};

/// Min/max sample pair for one waveform peak bucket, quantized symmetrically to
/// [-127, 127].
struct PeakPair {
    std::int8_t low = 0;
    std::int8_t high = 0;

    friend bool operator==(const PeakPair&, const PeakPair&) = default;
};

/// Compact waveform peak overview for a recording file, paired with its SHA-256
/// content digest so relocated files can be matched by content.
struct RecordingPeaks {
    std::uint32_t sampleRate = 0;
    std::uint32_t framesPerBucket = kDefaultPeakFramesPerBucket;
    std::uint64_t totalFrames = 0;
    std::array<std::uint8_t, 32> sha256{};
    std::vector<PeakPair> buckets{};

    friend bool operator==(const RecordingPeaks&, const RecordingPeaks&) = default;
};

/// Computes the 256-bit SHA-256 digest of `path` by streaming it in fixed-size
/// chunks (constant memory).
[[nodiscard]] std::expected<std::array<std::uint8_t, 32>, std::string>
recordingFileSha256(const std::filesystem::path& path);

/// Streams `reader` from frame 0 in chunks (never decoding the full file into
/// memory) and builds compact min/max peak buckets of `framesPerBucket` frames.
[[nodiscard]] std::expected<RecordingPeaks, std::string>
computeRecordingPeaks(RecordingReader& reader, std::array<std::uint8_t, 32> sha256,
                      std::uint32_t framesPerBucket = kDefaultPeakFramesPerBucket);

/// Atomically writes `peaks` to a compact binary sidecar file (`GNPK0001`).
[[nodiscard]] std::expected<void, std::string>
writeRecordingPeaks(const std::filesystem::path& path, const RecordingPeaks& peaks);

/// Reads and validates a binary peak sidecar file written by
/// writeRecordingPeaks(). Rejects truncated, unknown, or out-of-budget headers.
[[nodiscard]] std::expected<RecordingPeaks, std::string>
readRecordingPeaks(const std::filesystem::path& path);

/// Options controlling streaming onset / attack detection.
struct AttackDetectOptions {
    /// Minimum spacing between reported attacks, in seconds.
    double minGapSeconds = 0.12;
    /// Adaptive threshold sensitivity (> 0). Higher values lower the adaptive
    /// threshold so subtler attacks are reported.
    double sensitivity = 1.5;
    /// Maximum number of attack timestamps returned.
    std::size_t maxAttacks = 16384;
};

/// Streams `reader` from frame 0 in small hops and returns sorted attack/onset
/// timestamps in seconds.
[[nodiscard]] std::expected<std::vector<double>, std::string>
detectRecordingAttacks(RecordingReader& reader, const AttackDetectOptions& options = {});

} // namespace ghostnote::audio
