// SPDX-License-Identifier: AGPL-3.0-or-later
// A uniformly partitioned convolution with no latency (ADR-0410, section 10):
// the response's first partition worked directly in four lanes, the rest in
// equal partitions through the FFT, on a grid of partitions counted from the
// convolution's reset.
#pragma once

#include "fft.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

/// An impulse response made ready for Convolution: its first partition's
/// taps, reversed, and the spectra of the partitions after it. Immutable once
/// made, so that several convolutions share one through a shared_ptr to
/// const.
class ConvolutionResponse {
public:
    /// The partition kept by the benchmark (ADR-0410), in frames.
    static constexpr std::size_t kDefaultPartition = 128;

    /// `response` in partitions of `partition` frames (64, 128 or 256; a
    /// power of two from 16 to 4096). Not real-time safe.
    ConvolutionResponse(std::span<const float> response, std::size_t partition);

    /// The same, shared.
    [[nodiscard]] static std::shared_ptr<const ConvolutionResponse>
    make(std::span<const float> response, std::size_t partition = kDefaultPartition);

    /// The frames of a partition.
    [[nodiscard]] std::size_t partition() const noexcept { return partition_; }
    /// The response's frames.
    [[nodiscard]] std::size_t length() const noexcept { return length_; }
    /// The partitions worked through the FFT: all but the first.
    [[nodiscard]] std::size_t latePartitions() const noexcept { return late_; }

private:
    friend class Convolution;

    std::size_t partition_;
    std::size_t length_;
    std::size_t late_;      // partitions after the first
    std::size_t taps_;      // the first partition's taps, rounded up to the lanes
    AlignedFloats direct_;  // the first partition's taps, last first
    AlignedFloats spectra_; // each later partition's spectrum, 2 x partition floats
    Fft fft_;               // of 2 x partition frames
};

/// One channel through a ConvolutionResponse, with no latency and a tail of
/// the response's length.
///
/// Real-time safe once made: process() never allocates, locks or throws. It
/// works on a grid of partitions counted from reset(), not from the caller's
/// blocks, so its output does not depend on how the frames are split; the
/// later partitions' products for the next partition are spread over the
/// frames of this one, so the work per frame stays nearly even. Silence in
/// from a reset is silence out.
class Convolution {
public:
    /// Not real-time safe: allocates everything process() will use.
    explicit Convolution(std::shared_ptr<const ConvolutionResponse> response);

    [[nodiscard]] const ConvolutionResponse& response() const noexcept { return *response_; }

    /// The frames its output rings on once its input is silent: the
    /// response's length.
    [[nodiscard]] std::int64_t tail() const noexcept {
        return static_cast<std::int64_t>(response_->length());
    }

    /// Audio thread: forgets the frames before, as after silence.
    void reset() noexcept;

    /// Audio thread: `in` through the response into `out`, of the same size;
    /// they may be the same frames.
    void process(std::span<const float> in, std::span<float> out) noexcept;

    /// Audio thread: `frames` through the response, in place.
    void process(std::span<float> frames) noexcept { process(frames, frames); }

private:
    // The first partition's output at `position` of this partition.
    [[nodiscard]] float direct(std::size_t position) const noexcept;
    // The products of the later partitions due by `position` of this
    // partition, for the next.
    void spread(std::size_t position) noexcept;
    // This partition is whole: its spectrum, the next partition's late part.
    void endPartition() noexcept;

    std::shared_ptr<const ConvolutionResponse> response_;
    AlignedFloats frames_;     // the partition before and this one: 2 x partition
    AlignedFloats work_;       // the FFT's
    AlignedFloats inputs_;     // the spectra of the last partitions, a ring
    AlignedFloats sum_;        // the next partition's products, summed
    AlignedFloats lateOut_;    // this partition's late part, in its second half
    std::size_t position_ = 0; // frames into this partition
    std::size_t newest_ = 0;   // the ring's slot of the last whole partition
    std::size_t products_ = 0; // later partitions' products done for the next
};

} // namespace ghostnote::audio::detail
