// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/block_timer.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

BlockTiming summarizeBlockTimings(std::span<const std::uint64_t> durationsNs,
                                  std::uint64_t totalCount, std::uint64_t worstNs,
                                  std::uint64_t overruns, double sampleRate,
                                  std::size_t blockSize) {
    constexpr double kNsPerUs = 1000.0;
    BlockTiming result;
    result.count = totalCount;
    result.sampled = durationsNs.size();
    result.sampleRate = sampleRate > 0.0 ? sampleRate : 0.0;
    result.blockSize = blockSize;
    if (result.sampleRate > 0.0 && result.blockSize > 0) {
        result.budgetUs = (static_cast<double>(result.blockSize) / result.sampleRate) * 1'000'000.0;
    }
    if (totalCount == 0) {
        return result;
    }
    result.overruns = overruns;
    std::uint64_t effectiveWorstNs = worstNs;
    if (!durationsNs.empty()) {
        std::vector<std::uint64_t> sorted(durationsNs.begin(), durationsNs.end());
        std::ranges::sort(sorted);
        const std::size_t n = sorted.size();
        const std::uint64_t medianNsDoubled =
            n % 2 == 1 ? sorted[n / 2] * std::uint64_t{2} : sorted[(n / 2) - 1] + sorted[n / 2];
        result.medianUs = (static_cast<double>(medianNsDoubled) / 2.0) / kNsPerUs;
        const auto rank = static_cast<std::size_t>(std::ceil(0.99 * static_cast<double>(n)));
        const std::uint64_t p99Ns = sorted[std::max<std::size_t>(rank, 1) - 1];
        result.p99Us = static_cast<double>(p99Ns) / kNsPerUs;
        effectiveWorstNs = std::max(effectiveWorstNs, sorted.back());
    }
    result.worstUs = static_cast<double>(effectiveWorstNs) / kNsPerUs;
    if (result.budgetUs > 0.0) {
        result.medianPercent = (result.medianUs / result.budgetUs) * 100.0;
        result.p99Percent = (result.p99Us / result.budgetUs) * 100.0;
        result.worstPercent = (result.worstUs / result.budgetUs) * 100.0;
    }
    return result;
}

std::string formatBlockTiming(const BlockTiming& timing) {
    return std::format("audio-blocks: {} blocks @ {:.0f} Hz, {} frames (budget {:.1f} us): "
                       "median {:.1f} us ({:.1f} %), 99th percentile {:.1f} us ({:.1f} %), "
                       "worst {:.1f} us ({:.1f} %), {} overruns",
                       timing.count, timing.sampleRate, timing.blockSize, timing.budgetUs,
                       timing.medianUs, timing.medianPercent, timing.p99Us, timing.p99Percent,
                       timing.worstUs, timing.worstPercent, timing.overruns);
}

std::string formatFirstSampleTiming(const FirstSampleTiming& timing) {
    const double latencyMs = timing.latencyUs / 1000.0;
    if (timing.outputLatencyFrames > 0 && timing.sampleRate > 0.0) {
        return std::format("first-sample: {:.2f} ms ({:.1f} us, {} frames @ {:.0f} Hz; "
                           "device latency {} frames / {:.1f} ms)",
                           latencyMs, timing.latencyUs, timing.framesWait, timing.sampleRate,
                           timing.outputLatencyFrames, timing.outputLatencyMs);
    }
    return std::format("first-sample: {:.2f} ms ({:.1f} us, {} frames @ {:.0f} Hz)", latencyMs,
                       timing.latencyUs, timing.framesWait, timing.sampleRate);
}

} // namespace ghostnote::audio
