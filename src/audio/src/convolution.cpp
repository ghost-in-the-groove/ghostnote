// SPDX-License-Identifier: AGPL-3.0-or-later
#include "convolution.hpp"

#include "lanes4.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>

namespace ghostnote::audio::detail {

namespace {

constexpr std::size_t kLanes = 4;

std::size_t checkedPartition(std::size_t partition) {
    if (partition < 16 || partition > 4096 || !std::has_single_bit(partition)) {
        throw std::invalid_argument(
            "ConvolutionResponse: the partition must be a power of two from 16 to 4096");
    }
    return partition;
}

} // namespace

ConvolutionResponse::ConvolutionResponse(std::span<const float> response, std::size_t partition)
    : partition_(checkedPartition(partition)), length_(response.size()),
      late_(response.size() > partition ? (response.size() - 1) / partition : 0),
      taps_(std::min(partition, (response.size() + kLanes - 1) / kLanes * kLanes)), direct_(taps_),
      spectra_(late_ * 2 * partition), fft_(2 * partition) {
    // The first partition's taps, last first, so that a frame's output is
    // their product with the frames before it in the order they came.
    const std::size_t first = std::min(partition, length_);
    for (std::size_t k = 0; k < first; ++k) {
        direct_.data()[taps_ - 1 - k] = response[k];
    }
    // Each later partition, padded with as many zeros, transformed and scaled
    // by the inverse transform's 1 / (2 x partition) once here.
    const std::size_t size = 2 * partition;
    AlignedFloats padded(size);
    AlignedFloats work(size);
    const float scale = 1.0f / static_cast<float>(size);
    for (std::size_t p = 0; p < late_; ++p) {
        const std::span<const float> taps =
            response.subspan((p + 1) * partition)
                .first(std::min(partition, length_ - (p + 1) * partition));
        std::fill_n(padded.data(), size, 0.0f);
        std::ranges::transform(taps, padded.data(), [scale](float x) { return x * scale; });
        fft_.forward(padded.data(), spectra_.data() + (p * size), work.data());
    }
}

std::shared_ptr<const ConvolutionResponse>
ConvolutionResponse::make(std::span<const float> response, std::size_t partition) {
    return std::make_shared<const ConvolutionResponse>(response, partition);
}

Convolution::Convolution(std::shared_ptr<const ConvolutionResponse> response)
    : response_(std::move(response)), frames_(2 * response_->partition()),
      work_(2 * response_->partition()),
      inputs_(response_->latePartitions() * 2 * response_->partition()),
      sum_(2 * response_->partition()), lateOut_(2 * response_->partition()) {}

void Convolution::reset() noexcept {
    std::ranges::fill(frames_.span(), 0.0f);
    std::ranges::fill(inputs_.span(), 0.0f);
    std::ranges::fill(sum_.span(), 0.0f);
    std::ranges::fill(lateOut_.span(), 0.0f);
    position_ = 0;
    newest_ = 0;
    products_ = 0;
}

float Convolution::direct(std::size_t position) const noexcept {
    const ConvolutionResponse& r = *response_;
    // The taps' window ends at this frame: frames_[partition + position].
    const float* x = frames_.data() + r.partition_ + position + 1 - r.taps_;
    const float* h = r.direct_.data();
    f4::F4 sum = f4::all(0.0f);
    for (std::size_t k = 0; k < r.taps_; k += kLanes) {
        sum = sum + (f4::load(h + k) * f4::loadu(x + k));
    }
    return f4::sum(sum);
}

void Convolution::spread(std::size_t position) noexcept {
    const ConvolutionResponse& r = *response_;
    if (r.late_ < 2) {
        return;
    }
    // Partitions 2 to `late_` take the spectra of the partitions 1 to
    // late_ - 1 before this one, the newest first; partition 1 waits for
    // this one's, at its end. Always in the same order, so that the sum
    // does not depend on how the frames came.
    const std::size_t size = 2 * r.partition_;
    const std::size_t due = (r.late_ - 1) * position / r.partition_;
    for (; products_ < due; ++products_) {
        const std::size_t slot = (newest_ + r.late_ - products_) % r.late_;
        r.fft_.multiplyAdd(inputs_.data() + (slot * size),
                           r.spectra_.data() + ((products_ + 1) * size), sum_.data(), 1.0f);
    }
}

void Convolution::endPartition() noexcept {
    const ConvolutionResponse& r = *response_;
    const std::size_t partition = r.partition_;
    if (r.late_ > 0) {
        const std::size_t size = 2 * partition;
        newest_ = (newest_ + 1) % r.late_;
        float* spectrum = inputs_.data() + (newest_ * size);
        r.fft_.forward(frames_.data(), spectrum, work_.data());
        r.fft_.multiplyAdd(spectrum, r.spectra_.data(), sum_.data(), 1.0f);
        r.fft_.inverse(sum_.data(), lateOut_.data(), work_.data());
        std::fill_n(sum_.data(), size, 0.0f);
    }
    std::copy_n(frames_.data() + partition, partition, frames_.data());
    position_ = 0;
    products_ = 0;
}

void Convolution::process(std::span<const float> in, std::span<float> out) noexcept {
    const std::size_t partition = response_->partition_;
    float* const current = frames_.data() + partition;
    const float* const late = lateOut_.data() + partition;
    std::size_t done = 0;
    while (done < in.size()) {
        const std::size_t count = std::min(in.size() - done, partition - position_);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t at = position_ + i;
            current[at] = in[done + i];
            out[done + i] = direct(at) + late[at];
        }
        position_ += count;
        done += count;
        spread(position_);
        if (position_ == partition) {
            endPartition();
        }
    }
}

} // namespace ghostnote::audio::detail
