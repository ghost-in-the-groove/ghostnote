// SPDX-License-Identifier: AGPL-3.0-or-later
// The FFT of ghostnote_audio (ADR-0410): real transforms by pffft, hidden
// behind this header, so that no other file of Ghostnote names it.
#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <span>

struct PFFFT_Setup;

namespace ghostnote::audio::detail {

/// Floats aligned for the transforms and the four lanes (64 bytes), zeroed
/// when made. Not real-time safe to make.
class AlignedFloats {
public:
    static constexpr std::size_t kAlignment = 64;

    AlignedFloats() = default;
    explicit AlignedFloats(std::size_t count);

    [[nodiscard]] float* data() noexcept { return floats_.get(); }
    [[nodiscard]] const float* data() const noexcept { return floats_.get(); }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::span<float> span() noexcept { return {floats_.get(), size_}; }
    [[nodiscard]] std::span<const float> span() const noexcept { return {floats_.get(), size_}; }

private:
    struct Free {
        void operator()(float* p) const noexcept {
            ::operator delete[](p, std::align_val_t{kAlignment});
        }
    };
    std::unique_ptr<float[], Free> floats_;
    std::size_t size_ = 0;
};

/// The real FFT of `size()` frames, forward and back. A spectrum is kept in
/// the transform's own order, which only multiplyAdd() reads: it is not
/// laid out bin by bin. Every buffer is size() floats, aligned (AlignedFloats).
/// Made once, off the audio thread; its transforms are const and real-time
/// safe, so several users may share one, each with its own `work`.
class Fft {
public:
    /// The transform of `size` frames: a power of two, 32 at least. Not
    /// real-time safe.
    explicit Fft(std::size_t size);
    ~Fft();
    Fft(const Fft&) = delete;
    Fft& operator=(const Fft&) = delete;
    Fft(Fft&& other) noexcept;
    Fft& operator=(Fft&& other) noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    /// The spectrum of the frames `in` into `out`.
    void forward(const float* in, float* out, float* work) const noexcept;

    /// The frames of the spectrum `in` into `out`, size() times as loud as
    /// those forward() took: unscaled.
    void inverse(const float* in, float* out, float* work) const noexcept;

    /// `sum` += `a` times `b` times `scale`, bin by bin: the product of two
    /// spectra, as a convolution of their frames.
    void multiplyAdd(const float* a, const float* b, float* sum, float scale) const noexcept;

    /// Whether the transforms run in SIMD lanes (pffft's), for the reports.
    [[nodiscard]] static bool simd() noexcept;

private:
    PFFFT_Setup* setup_ = nullptr;
    std::size_t size_ = 0;
};

} // namespace ghostnote::audio::detail
