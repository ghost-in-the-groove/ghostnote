// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fft.hpp"

#include <pffft/pffft.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <new>
#include <stdexcept>
#include <utility>

namespace ghostnote::audio::detail {

AlignedFloats::AlignedFloats(std::size_t count)
    : floats_(static_cast<float*>(::operator new[](std::max<std::size_t>(count, 1) * sizeof(float),
                                                   std::align_val_t{kAlignment}))),
      size_(count) {
    std::fill_n(floats_.get(), count, 0.0f);
}

Fft::Fft(std::size_t size) : size_(size) {
    if (size < 32 || !std::has_single_bit(size)) {
        throw std::invalid_argument("Fft: the size must be a power of two, 32 at least");
    }
    setup_ = pffft_new_setup(static_cast<int>(size), PFFFT_REAL);
    if (setup_ == nullptr) {
        throw std::bad_alloc();
    }
}

Fft::~Fft() {
    if (setup_ != nullptr) {
        pffft_destroy_setup(setup_);
    }
}

Fft::Fft(Fft&& other) noexcept
    : setup_(std::exchange(other.setup_, nullptr)), size_(std::exchange(other.size_, 0)) {}

Fft& Fft::operator=(Fft&& other) noexcept {
    if (this != &other) {
        if (setup_ != nullptr) {
            pffft_destroy_setup(setup_);
        }
        setup_ = std::exchange(other.setup_, nullptr);
        size_ = std::exchange(other.size_, 0);
    }
    return *this;
}

void Fft::forward(const float* in, float* out, float* work) const noexcept {
    pffft_transform(setup_, in, out, work, PFFFT_FORWARD);
}

void Fft::inverse(const float* in, float* out, float* work) const noexcept {
    pffft_transform(setup_, in, out, work, PFFFT_BACKWARD);
}

void Fft::multiplyAdd(const float* a, const float* b, float* sum, float scale) const noexcept {
    pffft_zconvolve_accumulate(setup_, a, b, sum, scale);
}

bool Fft::simd() noexcept {
    return pffft_simd_size() > 1;
}

} // namespace ghostnote::audio::detail
