// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/recording_stream.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <ios>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace ghostnote::audio {

namespace {

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<std::size_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

constexpr std::array<char, 8> kPeaksMagic{'G', 'N', 'P', 'K', '0', '0', '0', '1'};
constexpr std::uint32_t kPeaksVersion = 1;
constexpr std::size_t kPeaksHeaderBytes = 68;

struct SlotPinGuard {
    std::atomic<std::size_t>& slotRef;
    std::size_t resetValue;

    SlotPinGuard(std::atomic<std::size_t>& ref, std::size_t reset) noexcept
        : slotRef(ref), resetValue(reset) {}
    ~SlotPinGuard() { slotRef.store(resetValue, std::memory_order_seq_cst); }

    SlotPinGuard(const SlotPinGuard&) = delete;
    SlotPinGuard& operator=(const SlotPinGuard&) = delete;
};

void downmixStereoFrame(std::span<const float> frameSamples, float& outLeft,
                        float& outRight) noexcept {
    const std::size_t ch = frameSamples.size();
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

std::int8_t quantizePeak(float sample) noexcept {
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    const long rounded = std::lround(static_cast<double>(clamped) * 127.0);
    return static_cast<std::int8_t>(std::clamp<long>(rounded, -127, 127));
}

void writeLeU32(std::span<char> dst, std::size_t at, std::uint32_t value) noexcept {
    for (std::size_t i = 0; i < 4; ++i) {
        dst[at + i] = static_cast<char>(static_cast<std::uint8_t>((value >> (i * 8U)) & 0xFFU));
    }
}

void writeLeU64(std::span<char> dst, std::size_t at, std::uint64_t value) noexcept {
    for (std::size_t i = 0; i < 8; ++i) {
        dst[at + i] = static_cast<char>(static_cast<std::uint8_t>((value >> (i * 8U)) & 0xFFU));
    }
}

std::uint32_t readLeU32(std::span<const char> src, std::size_t at) noexcept {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto byte = static_cast<std::uint32_t>(static_cast<std::uint8_t>(src[at + i]));
        value |= (byte << (i * 8U));
    }
    return value;
}

std::uint64_t readLeU64(std::span<const char> src, std::size_t at) noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        const auto byte = static_cast<std::uint64_t>(static_cast<std::uint8_t>(src[at + i]));
        value |= (byte << (i * 8U));
    }
    return value;
}

std::uint64_t currentProcessId() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(_getpid());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

std::filesystem::path nextTempPeakPath(const std::filesystem::path& target) {
    static std::atomic<std::uint64_t> counter{1};
    const std::uint64_t id = counter.fetch_add(1, std::memory_order_relaxed);
    std::filesystem::path temp = target;
    temp += ".tmp." + std::to_string(currentProcessId()) + "." + std::to_string(id);
    return temp;
}

std::error_code renameOver(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::rename(from, to, error);
#if defined(_WIN32)
    constexpr auto kRenameWait = std::chrono::seconds(2);
    constexpr auto kLookAgain = std::chrono::milliseconds(10);
    const auto until = std::chrono::steady_clock::now() + kRenameWait;
    while (error == std::errc::permission_denied && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(kLookAgain);
        error.clear();
        std::filesystem::rename(from, to, error);
    }
#endif
    return error;
}

// Self-contained FIPS 180-4 SHA-256 implementation for constant-memory file
// hashing without pulling third-party crypto dependencies into ghostnote_audio.
class Sha256 {
public:
    void update(std::span<const std::uint8_t> data) noexcept {
        for (const std::uint8_t byte : data) {
            block_[blockLen_++] = byte;
            totalBits_ += 8U;
            if (blockLen_ == 64U) {
                compress(block_);
                blockLen_ = 0;
            }
        }
    }

    [[nodiscard]] std::array<std::uint8_t, 32> finish() noexcept {
        block_[blockLen_++] = 0x80U;
        if (blockLen_ > 56U) {
            while (blockLen_ < 64U) {
                block_[blockLen_++] = 0U;
            }
            compress(block_);
            blockLen_ = 0;
        }
        while (blockLen_ < 56U) {
            block_[blockLen_++] = 0U;
        }
        for (std::size_t i = 0; i < 8; ++i) {
            const std::size_t shift = (7U - i) * 8U;
            block_[56U + i] = static_cast<std::uint8_t>((totalBits_ >> shift) & 0xFFU);
        }
        compress(block_);

        std::array<std::uint8_t, 32> out{};
        for (std::size_t i = 0; i < 8; ++i) {
            const std::uint32_t word = state_[i];
            out[(i * 4U) + 0U] = static_cast<std::uint8_t>((word >> 24U) & 0xFFU);
            out[(i * 4U) + 1U] = static_cast<std::uint8_t>((word >> 16U) & 0xFFU);
            out[(i * 4U) + 2U] = static_cast<std::uint8_t>((word >> 8U) & 0xFFU);
            out[(i * 4U) + 3U] = static_cast<std::uint8_t>(word & 0xFFU);
        }
        return out;
    }

private:
    void compress(const std::array<std::uint8_t, 64>& block) noexcept {
        static constexpr std::array<std::uint32_t, 64> kRoundConstants{
            0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U,
            0x923f82a4U, 0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
            0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U,
            0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
            0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U,
            0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
            0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
            0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
            0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU,
            0x5b9cca4fU, 0x682e6ff3U, 0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
            0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
        };
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16U; ++i) {
            const std::size_t base = i * 4U;
            w[i] = (static_cast<std::uint32_t>(block[base]) << 24U) |
                   (static_cast<std::uint32_t>(block[base + 1U]) << 16U) |
                   (static_cast<std::uint32_t>(block[base + 2U]) << 8U) |
                   static_cast<std::uint32_t>(block[base + 3U]);
        }
        for (std::size_t i = 16U; i < 64U; ++i) {
            const std::uint32_t s0 =
                std::rotr(w[i - 15U], 7) ^ std::rotr(w[i - 15U], 18) ^ (w[i - 15U] >> 3U);
            const std::uint32_t s1 =
                std::rotr(w[i - 2U], 17) ^ std::rotr(w[i - 2U], 19) ^ (w[i - 2U] >> 10U);
            w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];

        for (std::size_t i = 0; i < 64U; ++i) {
            const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
            const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
    };
    std::array<std::uint8_t, 64> block_{};
    std::size_t blockLen_ = 0;
    std::uint64_t totalBits_ = 0;
};

std::expected<void, std::string> validateReaderInfo(const RecordingInfo& info) {
    if (info.sampleRate < kMinRecordingSampleRate || info.sampleRate > kMaxRecordingSampleRate) {
        return std::unexpected("recording sample rate " + std::to_string(info.sampleRate) +
                               " Hz is out of range");
    }
    if (info.channels == 0 || info.channels > kMaxRecordingChannels) {
        return std::unexpected("recording channel count " + std::to_string(info.channels) +
                               " is out of range");
    }
    return {};
}

} // namespace

RecordingStream::RecordingStream(std::unique_ptr<RecordingReader> reader, std::size_t ringFrames)
    : reader_(std::move(reader)), info_(reader_ ? reader_->info() : RecordingInfo{}),
      capacity_(std::bit_ceil(std::clamp(ringFrames, kMinRingFrames, kMaxRingFrames))),
      mask_(capacity_ - 1), chunkFrames_(std::min<std::size_t>(4096, capacity_ / 2)),
      prefillFrames_(
          std::min<std::size_t>(capacity_ / 2, std::max<std::size_t>(chunkFrames_ * 4, 8192))) {
    for (Slot& slot : slots_) {
        slot.left.assign(capacity_, 0.0f);
        slot.right.assign(capacity_, 0.0f);
    }

    if (!reader_) {
        recordError("null recording reader");
        requestedGen_.store(1, std::memory_order_relaxed);
        publishedEmptyEofGen_.store(1, std::memory_order_relaxed);
        slots_[0].eof.store(true, std::memory_order_relaxed);
        published_.store(std::uint64_t{1} << 2U, std::memory_order_release);
        return;
    }

    if (const auto valid = validateReaderInfo(info_); !valid) {
        recordError(valid.error());
        requestedGen_.store(1, std::memory_order_relaxed);
        publishedEmptyEofGen_.store(1, std::memory_order_relaxed);
        slots_[0].eof.store(true, std::memory_order_relaxed);
        published_.store(std::uint64_t{1} << 2U, std::memory_order_release);
        return;
    }

    scratch_.assign(chunkFrames_ * info_.channels, 0.0f);
    requestedGen_.store(1, std::memory_order_release);
    worker_ = std::thread([this] { workerLoop(); });
}

RecordingStream::~RecordingStream() {
    stopRequested_.store(true, std::memory_order_release);
    {
        std::lock_guard lock(wakeMutex_);
    }
    wakeCv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void RecordingStream::seek(std::uint64_t frame) noexcept {
    if (info_.frames > 0) {
        frame = std::min(frame, info_.frames);
    } else {
        frame = 0;
    }
    {
        std::lock_guard controlLock(controlMutex_);
        seekTarget_.store(frame, std::memory_order_release);
        requestedGen_.fetch_add(1, std::memory_order_acq_rel);
    }
    {
        std::lock_guard wakeLock(wakeMutex_);
    }
    wakeCv_.notify_one();
}

std::optional<RecordingStream::AcquiredSlot> RecordingStream::acquireAudioSlot() const noexcept {
    std::uint64_t pub = published_.load(std::memory_order_acquire);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const std::uint64_t gen = pub >> 2U;
        if (gen == 0) {
            return std::nullopt;
        }
        const auto idx = static_cast<std::size_t>(pub & 3U);
        if (idx >= kSlotCount) {
            return std::nullopt;
        }
        audioSlot_.store(idx, std::memory_order_seq_cst);
        const std::uint64_t confirmed = published_.load(std::memory_order_seq_cst);
        if (confirmed == pub) {
            return AcquiredSlot{.generation = gen, .index = idx};
        }
        pub = confirmed;
    }
    return std::nullopt;
}

std::size_t RecordingStream::readStereo(std::span<float> left, std::span<float> right) noexcept {
    const std::size_t requestedFrames = std::min(left.size(), right.size());
    const auto zeroUnfilled = [&](std::size_t from) noexcept {
        if (from < left.size()) {
            std::fill(left.begin() + static_cast<std::ptrdiff_t>(from), left.end(), 0.0f);
        }
        if (from < right.size()) {
            std::fill(right.begin() + static_cast<std::ptrdiff_t>(from), right.end(), 0.0f);
        }
    };

    SlotPinGuard pin(audioSlot_, kNoSlot);
    const std::optional<AcquiredSlot> acquired = acquireAudioSlot();
    if (!acquired) {
        zeroUnfilled(0);
        return 0;
    }

    Slot& slot = slots_[acquired->index];
    // Load eof before writePos so any observed EOF sees the final writePos.
    const bool eof = slot.eof.load(std::memory_order_acquire);
    const std::size_t writePos = slot.writePos.load(std::memory_order_acquire);
    const std::size_t readPos = slot.readPos.load(std::memory_order_relaxed);
    const std::size_t availableFrames = writePos >= readPos ? writePos - readPos : 0;
    const std::size_t taken = std::min(requestedFrames, availableFrames);

    if (taken > 0) {
        const std::size_t start = readPos & mask_;
        const std::size_t first = std::min(taken, capacity_ - start);
        std::copy_n(slot.left.begin() + static_cast<std::ptrdiff_t>(start), first, left.begin());
        std::copy_n(slot.left.begin(), taken - first,
                    left.begin() + static_cast<std::ptrdiff_t>(first));
        std::copy_n(slot.right.begin() + static_cast<std::ptrdiff_t>(start), first, right.begin());
        std::copy_n(slot.right.begin(), taken - first,
                    right.begin() + static_cast<std::ptrdiff_t>(first));
        slot.readPos.store(readPos + taken, std::memory_order_release);
    }

    zeroUnfilled(taken);

    const std::size_t newReadPos = readPos + taken;
    const std::uint64_t latestReq = requestedGen_.load(std::memory_order_acquire);
    if (latestReq == acquired->generation) {
        audioFrame_.store(slot.startFrame + newReadPos, std::memory_order_relaxed);
        audioFrameGen_.store(acquired->generation, std::memory_order_release);
        if (eof && newReadPos >= writePos) {
            audioEofGen_.store(acquired->generation, std::memory_order_release);
        } else if (taken < requestedFrames && !eof) {
            underruns_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return taken;
}

std::uint64_t RecordingStream::framePosition() const noexcept {
    const std::uint64_t req = requestedGen_.load(std::memory_order_acquire);
    const std::uint64_t pub = published_.load(std::memory_order_acquire) >> 2U;
    const std::uint64_t aGen = audioFrameGen_.load(std::memory_order_acquire);
    if (req == pub && aGen == pub) {
        return audioFrame_.load(std::memory_order_acquire);
    }
    return seekTarget_.load(std::memory_order_acquire);
}

bool RecordingStream::endOfStream() const noexcept {
    const std::uint64_t req = requestedGen_.load(std::memory_order_acquire);
    const std::uint64_t pub = published_.load(std::memory_order_acquire) >> 2U;
    if (pub == 0 || req != pub) {
        return false;
    }
    return audioEofGen_.load(std::memory_order_acquire) == pub ||
           publishedEmptyEofGen_.load(std::memory_order_acquire) == pub;
}

bool RecordingStream::ready() const noexcept {
    const std::uint64_t req = requestedGen_.load(std::memory_order_acquire);
    const std::uint64_t pub = published_.load(std::memory_order_acquire) >> 2U;
    return pub != 0 && pub == req;
}

std::size_t RecordingStream::available() const noexcept {
    SlotPinGuard pin(audioSlot_, kNoSlot);
    const std::optional<AcquiredSlot> acquired = acquireAudioSlot();
    if (!acquired) {
        return 0;
    }
    const Slot& slot = slots_[acquired->index];
    const std::size_t writePos = slot.writePos.load(std::memory_order_acquire);
    const std::size_t readPos = slot.readPos.load(std::memory_order_relaxed);
    return writePos >= readPos ? writePos - readPos : 0;
}

std::optional<std::string> RecordingStream::error() const {
    if (!hasError_.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    std::lock_guard lock(errorMutex_);
    return errorMessage_;
}

void RecordingStream::recordError(std::string message) {
    {
        std::lock_guard lock(errorMutex_);
        errorMessage_ = std::move(message);
    }
    hasError_.store(true, std::memory_order_release);
}

std::size_t RecordingStream::pickFreeSlot(std::size_t activeSlot) const noexcept {
    const std::size_t pinned = audioSlot_.load(std::memory_order_seq_cst);
    for (std::size_t idx = 0; idx < kSlotCount; ++idx) {
        if (idx != activeSlot && idx != pinned) {
            return idx;
        }
    }
    return 0;
}

void RecordingStream::workerLoop() noexcept {
    std::uint64_t activeGen = 0;
    std::size_t activeSlot = 0;
    bool slotHasPublished = false;
    bool slotEof = false;
    std::size_t writePos = 0;

    const auto decodeChunkIntoSlot = [&](Slot& slot, std::size_t maxFrames) noexcept {
        const std::expected<std::size_t, std::string> got =
            reader_->readFrames(scratch_, maxFrames);
        if (!got) {
            recordError(got.error());
            return std::pair<std::size_t, bool>{0, true};
        }
        if (*got == 0) {
            return std::pair<std::size_t, bool>{0, true};
        }
        const std::size_t ch = info_.channels;
        for (std::size_t i = 0; i < *got; ++i) {
            float l = 0.0f;
            float r = 0.0f;
            downmixStereoFrame(std::span<const float>(scratch_).subspan(i * ch, ch), l, r);
            const std::size_t slotPos = (writePos + i) & mask_;
            slot.left[slotPos] = l;
            slot.right[slotPos] = r;
        }
        return std::pair<std::size_t, bool>{*got, false};
    };

    while (!stopRequested_.load(std::memory_order_acquire)) {
        const std::uint64_t reqGen = requestedGen_.load(std::memory_order_acquire);
        if (reqGen != activeGen) {
            const std::uint64_t targetFrame = seekTarget_.load(std::memory_order_acquire);
            if (requestedGen_.load(std::memory_order_acquire) != reqGen) {
                continue;
            }
            const std::size_t nextSlot = pickFreeSlot(slotHasPublished ? activeSlot : kNoSlot);
            Slot& slot = slots_[nextSlot];
            slot.writePos.store(0, std::memory_order_relaxed);
            slot.readPos.store(0, std::memory_order_relaxed);
            slot.eof.store(false, std::memory_order_relaxed);
            slot.startFrame = targetFrame;
            writePos = 0;
            slotEof = false;

            if (info_.frames > 0 && targetFrame >= info_.frames) {
                slotEof = true;
            } else {
                const std::expected<void, std::string> sought = reader_->seek(targetFrame);
                if (!sought) {
                    recordError(sought.error());
                    slotEof = true;
                }
            }

            while (!slotEof && writePos < prefillFrames_ &&
                   !stopRequested_.load(std::memory_order_acquire) &&
                   requestedGen_.load(std::memory_order_acquire) == reqGen) {
                const std::size_t want = std::min(chunkFrames_, prefillFrames_ - writePos);
                const auto [framesRead, hitEof] = decodeChunkIntoSlot(slot, want);
                writePos += framesRead;
                if (hitEof) {
                    slotEof = true;
                }
            }

            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            if (requestedGen_.load(std::memory_order_acquire) != reqGen) {
                continue;
            }

            slot.writePos.store(writePos, std::memory_order_relaxed);
            slot.eof.store(slotEof, std::memory_order_relaxed);
            if (slotEof && writePos == 0) {
                publishedEmptyEofGen_.store(reqGen, std::memory_order_release);
            }
            activeGen = reqGen;
            activeSlot = nextSlot;
            slotHasPublished = true;
            published_.store((reqGen << 2U) | static_cast<std::uint64_t>(nextSlot),
                             std::memory_order_seq_cst);
            continue;
        }

        Slot& slot = slots_[activeSlot];
        const std::size_t readPos = slot.readPos.load(std::memory_order_acquire);
        const std::size_t buffered = writePos >= readPos ? writePos - readPos : 0;
        const std::size_t free = capacity_ - buffered;
        if (!slotEof && free >= chunkFrames_) {
            const auto [framesRead, hitEof] = decodeChunkIntoSlot(slot, chunkFrames_);
            if (framesRead > 0) {
                writePos += framesRead;
                slot.writePos.store(writePos, std::memory_order_release);
            }
            if (hitEof) {
                slotEof = true;
                slot.eof.store(true, std::memory_order_release);
            }
            continue;
        }

        std::unique_lock lock(wakeMutex_);
        if (slotEof) {
            wakeCv_.wait(lock, [&] {
                return stopRequested_.load(std::memory_order_acquire) ||
                       requestedGen_.load(std::memory_order_acquire) != activeGen;
            });
        } else {
            wakeCv_.wait_for(lock, std::chrono::milliseconds(1), [&] {
                return stopRequested_.load(std::memory_order_acquire) ||
                       requestedGen_.load(std::memory_order_acquire) != activeGen;
            });
        }
    }
}

std::expected<std::array<std::uint8_t, 32>, std::string>
recordingFileSha256(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return std::unexpected("cannot hash " + path.string() + ": not a regular file");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return std::unexpected("cannot open " + path.string() + " for hashing");
    }

    constexpr std::size_t kBufferBytes = 65536;
    std::vector<char> buffer(kBufferBytes);
    std::vector<std::uint8_t> bytes(kBufferBytes);
    Sha256 hasher;
    while (file.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) ||
           file.gcount() > 0) {
        const auto count = static_cast<std::size_t>(file.gcount());
        for (std::size_t i = 0; i < count; ++i) {
            bytes[i] = static_cast<std::uint8_t>(static_cast<unsigned char>(buffer[i]));
        }
        hasher.update(std::span<const std::uint8_t>(bytes).first(count));
        if (file.eof()) {
            break;
        }
    }
    if (file.bad()) {
        return std::unexpected("failed reading " + path.string() + " for hashing");
    }
    return hasher.finish();
}

std::expected<RecordingPeaks, std::string>
computeRecordingPeaks(RecordingReader& reader, std::array<std::uint8_t, 32> sha256,
                      std::uint32_t framesPerBucket) {
    if (framesPerBucket == 0) {
        return std::unexpected(std::string("framesPerBucket must be at least 1"));
    }
    const RecordingInfo info = reader.info();
    if (const auto valid = validateReaderInfo(info); !valid) {
        return std::unexpected(valid.error());
    }
    if (const auto sought = reader.seek(0); !sought) {
        return std::unexpected(sought.error());
    }

    RecordingPeaks peaks{
        .sampleRate = info.sampleRate,
        .framesPerBucket = framesPerBucket,
        .totalFrames = 0,
        .sha256 = sha256,
        .buckets = {},
    };
    if (info.frames > 0) {
        const std::uint64_t expectedBuckets =
            ((info.frames - 1U) / static_cast<std::uint64_t>(framesPerBucket)) + 1U;
        if (expectedBuckets > kMaxPeakBuckets) {
            return std::unexpected(std::string("recording exceeds maximum waveform peak buckets"));
        }
        peaks.buckets.reserve(static_cast<std::size_t>(expectedBuckets));
    }

    constexpr std::size_t kChunkFrames = 4096;
    const std::size_t channels = info.channels;
    std::vector<float> chunk(kChunkFrames * channels);

    float bucketLow = 1.0f;
    float bucketHigh = -1.0f;
    std::uint32_t bucketCount = 0;

    const auto flushBucket = [&]() -> std::expected<void, std::string> {
        if (bucketCount == 0) {
            return {};
        }
        if (peaks.buckets.size() >= kMaxPeakBuckets) {
            return std::unexpected(std::string("recording exceeds maximum waveform peak buckets"));
        }
        peaks.buckets.push_back(PeakPair{
            .low = quantizePeak(bucketLow),
            .high = quantizePeak(bucketHigh),
        });
        bucketLow = 1.0f;
        bucketHigh = -1.0f;
        bucketCount = 0;
        return {};
    };

    while (true) {
        const std::expected<std::size_t, std::string> got = reader.readFrames(chunk, kChunkFrames);
        if (!got) {
            return std::unexpected(got.error());
        }
        if (*got == 0) {
            break;
        }
        for (std::size_t frame = 0; frame < *got; ++frame) {
            const std::size_t base = frame * channels;
            for (std::size_t c = 0; c < channels; ++c) {
                const float raw = chunk[base + c];
                const float sample = std::isfinite(raw) ? std::clamp(raw, -1.0f, 1.0f) : 0.0f;
                bucketLow = std::min(bucketLow, sample);
                bucketHigh = std::max(bucketHigh, sample);
            }
            ++bucketCount;
            ++peaks.totalFrames;
            if (bucketCount == framesPerBucket) {
                if (const auto flushed = flushBucket(); !flushed) {
                    return std::unexpected(flushed.error());
                }
            }
        }
    }
    if (const auto flushed = flushBucket(); !flushed) {
        return std::unexpected(flushed.error());
    }
    return peaks;
}

std::expected<void, std::string> writeRecordingPeaks(const std::filesystem::path& path,
                                                     const RecordingPeaks& peaks) {
    if (peaks.sampleRate == 0 || peaks.framesPerBucket == 0) {
        return std::unexpected(std::string("recording peaks metadata is incomplete"));
    }
    if (peaks.buckets.size() > kMaxPeakBuckets) {
        return std::unexpected(std::string("recording peaks bucket count exceeds budget"));
    }

    const std::filesystem::path tempPath = nextTempPeakPath(path);
    const auto removeTemp = [&]() {
        std::error_code ignored;
        std::filesystem::remove(tempPath, ignored);
    };

    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return std::unexpected("cannot write recording peaks to " + path.string());
        }

        std::array<char, kPeaksHeaderBytes> header{};
        std::copy_n(kPeaksMagic.begin(), kPeaksMagic.size(), header.begin());
        writeLeU32(header, 8U, kPeaksVersion);
        writeLeU32(header, 12U, peaks.sampleRate);
        writeLeU32(header, 16U, peaks.framesPerBucket);
        writeLeU64(header, 20U, peaks.totalFrames);
        for (std::size_t i = 0; i < peaks.sha256.size(); ++i) {
            header[28U + i] = static_cast<char>(peaks.sha256[i]);
        }
        writeLeU64(header, 60U, static_cast<std::uint64_t>(peaks.buckets.size()));
        out.write(header.data(), static_cast<std::streamsize>(header.size()));

        std::array<char, 8192> chunk{};
        std::size_t at = 0;
        for (const PeakPair& bucket : peaks.buckets) {
            chunk[at++] = static_cast<char>(static_cast<std::uint8_t>(bucket.low));
            chunk[at++] = static_cast<char>(static_cast<std::uint8_t>(bucket.high));
            if (at == chunk.size()) {
                out.write(chunk.data(), static_cast<std::streamsize>(at));
                at = 0;
            }
        }
        if (at > 0) {
            out.write(chunk.data(), static_cast<std::streamsize>(at));
        }
        out.flush();
        if (!out.good()) {
            removeTemp();
            return std::unexpected("failed writing recording peaks to " + path.string());
        }
    }

    if (const std::error_code ec = renameOver(tempPath, path)) {
        removeTemp();
        return std::unexpected("cannot replace recording peaks " + path.string() + ": " +
                               ec.message());
    }
    return {};
}

std::expected<RecordingPeaks, std::string> readRecordingPeaks(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return std::unexpected("cannot read recording peaks " + path.string() +
                               ": not a regular file");
    }
    const std::uintmax_t fileBytes = std::filesystem::file_size(path, ec);
    if (ec || fileBytes < kPeaksHeaderBytes) {
        return std::unexpected("truncated recording peaks header in " + path.string());
    }

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return std::unexpected("cannot open recording peaks " + path.string());
    }

    std::array<char, kPeaksHeaderBytes> header{};
    if (!in.read(header.data(), static_cast<std::streamsize>(header.size())) ||
        in.gcount() != static_cast<std::streamsize>(header.size())) {
        return std::unexpected("truncated recording peaks header in " + path.string());
    }

    if (!std::equal(kPeaksMagic.begin(), kPeaksMagic.end(), header.begin())) {
        return std::unexpected("invalid recording peaks magic in " + path.string());
    }
    const std::uint32_t version = readLeU32(header, 8U);
    if (version != kPeaksVersion) {
        return std::unexpected("unsupported recording peaks version " + std::to_string(version));
    }

    RecordingPeaks peaks;
    peaks.sampleRate = readLeU32(header, 12U);
    peaks.framesPerBucket = readLeU32(header, 16U);
    peaks.totalFrames = readLeU64(header, 20U);
    for (std::size_t i = 0; i < peaks.sha256.size(); ++i) {
        peaks.sha256[i] = static_cast<std::uint8_t>(static_cast<unsigned char>(header[28U + i]));
    }
    const std::uint64_t bucketCount = readLeU64(header, 60U);

    if (peaks.sampleRate < kMinRecordingSampleRate || peaks.sampleRate > kMaxRecordingSampleRate) {
        return std::unexpected("invalid recording peaks sample rate in " + path.string());
    }
    if (peaks.framesPerBucket == 0) {
        return std::unexpected("invalid recording peaks bucket width in " + path.string());
    }
    if (bucketCount > kMaxPeakBuckets) {
        return std::unexpected("recording peaks bucket count exceeds limit in " + path.string());
    }
    const std::uint64_t expectedBytes = kPeaksHeaderBytes + (bucketCount * 2U);
    if (fileBytes != expectedBytes) {
        return std::unexpected("corrupt or truncated recording peaks payload in " + path.string());
    }

    peaks.buckets.resize(static_cast<std::size_t>(bucketCount));
    constexpr std::size_t kChunkBuckets = 4096;
    std::vector<char> chunk(kChunkBuckets * 2U);
    std::size_t filled = 0;
    while (filled < peaks.buckets.size()) {
        const std::size_t wantBuckets = std::min(kChunkBuckets, peaks.buckets.size() - filled);
        const std::size_t wantBytes = wantBuckets * 2U;
        if (!in.read(chunk.data(), static_cast<std::streamsize>(wantBytes)) ||
            in.gcount() != static_cast<std::streamsize>(wantBytes)) {
            return std::unexpected("truncated recording peaks payload in " + path.string());
        }
        for (std::size_t i = 0; i < wantBuckets; ++i) {
            peaks.buckets[filled + i] = PeakPair{
                .low = static_cast<std::int8_t>(static_cast<std::uint8_t>(chunk[i * 2U])),
                .high = static_cast<std::int8_t>(static_cast<std::uint8_t>(chunk[(i * 2U) + 1U])),
            };
        }
        filled += wantBuckets;
    }
    return peaks;
}

std::expected<std::vector<double>, std::string>
detectRecordingAttacks(RecordingReader& reader, const AttackDetectOptions& options) {
    if (!std::isfinite(options.minGapSeconds) || options.minGapSeconds < 0.0) {
        return std::unexpected(std::string("minGapSeconds must be finite and non-negative"));
    }
    if (!std::isfinite(options.sensitivity) || options.sensitivity <= 0.0) {
        return std::unexpected(std::string("sensitivity must be finite and positive"));
    }
    const RecordingInfo info = reader.info();
    if (const auto valid = validateReaderInfo(info); !valid) {
        return std::unexpected(valid.error());
    }
    if (const auto sought = reader.seek(0); !sought) {
        return std::unexpected(sought.error());
    }

    std::vector<double> attacks;
    if (options.maxAttacks == 0) {
        return attacks;
    }

    const std::size_t channels = info.channels;
    const double sampleRate = static_cast<double>(info.sampleRate);
    const std::size_t hopFrames = std::max<std::size_t>(64, (info.sampleRate + 50U) / 100U);
    std::vector<float> chunk(hopFrames * channels);

    constexpr std::size_t kHalfWindow = 8;
    constexpr std::size_t kPeakRadius = 2;
    constexpr double kLogCompression = 20.0;
    constexpr double kMinRmsFloor = 1e-4;

    struct HopStats {
        std::uint64_t onsetFrame = 0;
        double flux = 0.0;
        double rms = 0.0;
    };

    std::array<double, kMaxRecordingChannels> prevSamples{};
    double prevLogEnergy = 0.0;
    std::uint64_t totalFrames = 0;
    std::deque<HopStats> window;
    std::size_t evaluatedIndex = 0;

    const double clampedSensitivity = std::clamp(options.sensitivity, 0.1, 10.0);

    const auto evaluateCandidate = [&](std::size_t center) {
        const HopStats& cand = window[center];
        if (cand.flux <= 0.0 || cand.rms < kMinRmsFloor) {
            return;
        }
        for (std::size_t offset = 1; offset <= kPeakRadius; ++offset) {
            if (center >= offset && cand.flux <= window[center - offset].flux) {
                return;
            }
            if (center + offset < window.size() && cand.flux < window[center + offset].flux) {
                return;
            }
        }
        double sumFlux = 0.0;
        std::size_t count = 0;
        const std::size_t lo = center > kHalfWindow ? center - kHalfWindow : 0;
        const std::size_t hi = std::min(window.size() - 1U, center + kHalfWindow);
        for (std::size_t i = lo; i <= hi; ++i) {
            sumFlux += window[i].flux;
            ++count;
        }
        const double localMean = count > 0 ? sumFlux / static_cast<double>(count) : 0.0;
        const double threshold = (0.15 + (1.8 * localMean)) / clampedSensitivity;
        if (cand.flux <= threshold) {
            return;
        }
        const double timeSeconds = static_cast<double>(cand.onsetFrame) / sampleRate;
        if (!attacks.empty()) {
            const double minSpacing = std::max(options.minGapSeconds, 1e-9);
            if ((timeSeconds - attacks.back()) < minSpacing) {
                return;
            }
        }
        if (attacks.size() < options.maxAttacks) {
            attacks.push_back(timeSeconds);
        }
    };

    while (attacks.size() < options.maxAttacks) {
        const std::expected<std::size_t, std::string> got = reader.readFrames(chunk, hopFrames);
        if (!got) {
            return std::unexpected(got.error());
        }
        if (*got == 0) {
            break;
        }

        double hpEnergySum = 0.0;
        double absEnergySum = 0.0;
        double peakTransient = 0.0;
        std::uint64_t peakFrameOffset = 0;

        for (std::size_t frame = 0; frame < *got; ++frame) {
            const std::size_t base = frame * channels;
            double frameTransient = 0.0;
            for (std::size_t c = 0; c < channels; ++c) {
                const float raw = chunk[base + c];
                const double s = std::isfinite(raw) ? static_cast<double>(raw) : 0.0;
                const double hp = s - (0.95 * prevSamples[c]);
                prevSamples[c] = s;
                hpEnergySum += hp * hp;
                absEnergySum += s * s;
                frameTransient += std::abs(hp);
            }
            if (frameTransient > peakTransient) {
                peakTransient = frameTransient;
                peakFrameOffset = static_cast<std::uint64_t>(frame);
            }
        }

        const double denom = static_cast<double>(*got * channels);
        const double hpRms = std::sqrt(hpEnergySum / denom);
        const double rawRms = std::sqrt(absEnergySum / denom);
        const double combinedRms = std::hypot(0.5 * rawRms, hpRms);
        const double logEnergy = std::log1p(kLogCompression * combinedRms);
        const double flux = std::max(0.0, logEnergy - prevLogEnergy);
        prevLogEnergy = logEnergy;

        window.push_back(HopStats{
            .onsetFrame = totalFrames + peakFrameOffset,
            .flux = flux,
            .rms = rawRms,
        });
        totalFrames += *got;

        while (window.size() - evaluatedIndex > kHalfWindow) {
            evaluateCandidate(evaluatedIndex);
            ++evaluatedIndex;
            if (evaluatedIndex > kHalfWindow) {
                window.pop_front();
                --evaluatedIndex;
            }
            if (attacks.size() >= options.maxAttacks) {
                break;
            }
        }
    }

    while (evaluatedIndex < window.size() && attacks.size() < options.maxAttacks) {
        evaluateCandidate(evaluatedIndex);
        ++evaluatedIndex;
    }
    return attacks;
}

} // namespace ghostnote::audio
