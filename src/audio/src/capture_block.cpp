// SPDX-License-Identifier: AGPL-3.0-or-later
#include "capture_block.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace ghostnote::audio::detail {

namespace {

using CapP = core::CaptureParameter;

} // namespace

CaptureBlock::CaptureBlock(const core::Effect& effect, double sampleRate)
    : EffectProcessor(effect) {
    static_cast<void>(sampleRate);
    takeFirst();
}

CaptureBlock::~CaptureBlock() = default;

void CaptureBlock::hold(std::unique_ptr<Capture> capture) noexcept {
    capture_ = std::move(capture);
    const std::optional<double> loudness = capture_ ? capture_->loudness() : std::nullopt;
    levelling_ = loudness ? static_cast<float>(dbToGain(kCaptureLoudness - *loudness)) : 1.0f;
    out_.retune(static_cast<double>(levelling_ * static_cast<float>(dbToGain(level_))), true);
}

void CaptureBlock::take(std::span<const double> values, bool snap) noexcept {
    input_ = values[CapP::kInput];
    level_ = values[CapP::kLevel];
    in_.retune(dbToGain(input_), snap);
    out_.retune(static_cast<double>(levelling_ * static_cast<float>(dbToGain(level_))), snap);
}

std::int64_t CaptureBlock::tailFrames() const noexcept {
    return capture_ ? capture_->settleFrames() : 0;
}

std::int64_t CaptureBlock::latencyFrames() const noexcept {
    return capture_ ? capture_->latencyFrames() : 0;
}

void CaptureBlock::process(std::span<float> left, std::span<float> right) noexcept {
    static_cast<void>(right); // a capture runs in mono (kindWidth())
    if (!capture_) {
        return; // run by the fade of its bypass even so
    }
    const std::size_t most = capture_->maxFrames();
    for (std::size_t at = 0; at < left.size(); at += most) {
        const std::span<float> piece = left.subspan(at, std::min(most, left.size() - at));
        std::uint64_t over = 0;
        for (float& sample : piece) {
            sample *= in_.next();
            over += static_cast<std::uint64_t>(std::abs(sample) > 1.0f);
        }
        if (over != 0) {
            clips_.fetch_add(over, std::memory_order_relaxed);
        }
        capture_->process(piece);
        for (float& sample : piece) {
            sample *= out_.next();
        }
    }
}

void CaptureBlock::clear() noexcept {
    if (capture_) {
        capture_->settle();
    }
}

} // namespace ghostnote::audio::detail
