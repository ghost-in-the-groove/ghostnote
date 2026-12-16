// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/names.hpp>

#include "cabinet.hpp"
#include "convolution.hpp"
#include "decimal.hpp"
#include "track_engine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <memory>
#include <numbers>
#include <utility>

namespace ghostnote::audio {

namespace {

// A cabinet's response length is kept in buckets of this many frames: the
// convolution costs by partitions, and a few buckets keep the keys few.
constexpr std::size_t kCabinetBucket = 4096;
// How long, in seconds of sound, each timed run lasts, and how many runs are
// made, of which the shortest is kept.
constexpr double kProbeSeconds = 0.25;
constexpr int kProbeRuns = 3;
// Blocks run before the timed ones, so that every buffer and every filter is
// in its place.
constexpr int kWarmBlocks = 8;
// How many blocks pass between two looks at the flag that gives a run up.
constexpr int kStopEvery = 8;
// The amp's oversampling when playing (an export raises it, AmpCoreOptions).
constexpr std::size_t kAmpFactor = 4;

std::string_view choiceName(const core::EffectParameter& parameter, double value) noexcept {
    const auto place = static_cast<std::size_t>(value);
    return place < parameter.choices.size() ? parameter.choices[place] : std::string_view();
}

// The kind and what changes what it costs, without a rate: empty for a kind
// that costs under 0.2 % of a core (measured, docs/performance.md: the others
// are at most 0.14 % of a core; the reverb, the rotary speaker, the multiband,
// the amp and an oversampled compressor 0.23 to 0.53 %).
std::string shapeOf(const core::Effect& effect) {
    const std::span<const core::EffectParameter> parameters = core::effectParameters(effect.kind);
    const auto valueOf = [&](std::string_view name) {
        for (std::size_t p = 0; p < parameters.size() && p < effect.values.size(); ++p) {
            if (parameters[p].name == name) {
                return effect.values[p];
            }
        }
        return 0.0;
    };
    switch (effect.kind) {
    case core::EffectKind::Reverb: // its type changes nothing: 0.51 to 0.53 %
    case core::EffectKind::Multiband:
    case core::EffectKind::Rotary:
        return std::string(core::nameOf(effect.kind));
    case core::EffectKind::Amp: {
        const auto voicing = static_cast<std::size_t>(valueOf("voicing"));
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            if (parameters[p].name == "voicing") {
                return std::format("amp:{}:x{}",
                                   choiceName(parameters[p], static_cast<double>(voicing)),
                                   kAmpFactor);
            }
        }
        return "amp";
    }
    case core::EffectKind::Compressor:
        return valueOf("oversample") != 0.0 ? "compressor:oversampled" : std::string();
    default:
        return {};
    }
}

std::string suffixOf(double sampleRate) {
    return std::format("@{:.0f}/{}", sampleRate, kCostBlockFrames);
}

// A cabinet's response length in frames, bucketed; none when its files do
// not make a response.
std::optional<std::size_t> cabinetBucket(const core::RigBlock& block, double sampleRate) {
    if (!core::playsAFile(block)) {
        return std::nullopt;
    }
    const auto response = detail::cabinetResponse(
        block.files, block.effect.values[core::CabinetParameter::kBlend], sampleRate);
    if (!response || *response == nullptr) {
        return std::nullopt;
    }
    return ((*response)->length() + kCabinetBucket - 1) / kCabinetBucket * kCabinetBucket;
}

// A sound like a guitar's, which never falls silent: a few partials, a slow
// swell and a little noise, so that no block sleeps and every one works.
void guitarLike(std::span<float> out, double sampleRate, std::size_t& at) {
    std::uint32_t noise = 12345U + static_cast<std::uint32_t>(at);
    for (float& sample : out) {
        const double t = static_cast<double>(at++) / sampleRate;
        double sum = 0.0;
        for (int partial = 1; partial <= 5; ++partial) {
            sum += std::sin(2.0 * std::numbers::pi * 110.0 * partial * t) / partial;
        }
        noise = (noise * 1664525U) + 1013904223U;
        const double hiss = (static_cast<double>(noise >> 8U) / (1U << 24U)) - 0.5;
        const double swell = 0.6 + (0.4 * std::sin(2.0 * std::numbers::pi * 2.0 * t));
        sample = static_cast<float>((0.25 * swell * sum) + (0.02 * hiss));
    }
}

// A flat response of `frames` frames at `rate`, as a file a cabinet plays.
core::AssetRef responseOf(std::size_t frames, double sampleRate) {
    std::vector<float> samples(frames);
    std::uint32_t noise = 777U;
    for (float& sample : samples) {
        noise = (noise * 1664525U) + 1013904223U;
        sample = 0.5f * (static_cast<float>(noise >> 8U) / static_cast<float>(1U << 24U) - 0.5f);
    }
    const std::vector<std::byte> wav =
        encodeWav(samples, {.sampleRate = static_cast<std::uint32_t>(sampleRate),
                            .channels = 1,
                            .encoding = WavEncoding::Pcm16});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return core::Asset::make(std::move(bytes), {.kind = core::AssetKind::ImpulseResponse,
                                                .extension = "wav",
                                                .name = {},
                                                .author = {},
                                                .licence = {}});
}

// The share of a core `block` takes: made as a rig of one block, run over
// kCostBlockFrames-frame blocks of a guitar-like sound.
std::optional<double> timeBlock(const core::RigBlock& block, double sampleRate,
                                const CaptureSource* captures, CaptureSize size,
                                std::optional<std::size_t> cabinetFrames,
                                const std::atomic<bool>* stop) {
    core::RigBlock probe{.id = 1, .effect = core::Effect::of(block.effect.kind)};
    // What changes the cost, from the block: its parameters apart from
    // these stay at their defaults, so that a figure does not depend on
    // which block was timed first.
    const std::span<const core::EffectParameter> parameters =
        core::effectParameters(block.effect.kind);
    for (std::size_t p = 0; p < parameters.size() && p < block.effect.values.size(); ++p) {
        const std::string_view name = parameters[p].name;
        if (name == "voicing" || name == "type" || name == "oversample") {
            // What changes the cost (and the type, to time every kind alike).
            probe.effect.values[p] = block.effect.values[p];
        }
    }
    probe.files = block.files;
    if (cabinetFrames) {
        probe.files = {responseOf(*cabinetFrames, sampleRate)};
    }
    core::Rig rig{.id = 1, .name = "cost"};
    rig.blocks.push_back(std::move(probe));
    rig.nextBlock = 2;
    const std::array<CaptureSize, 1> sizes{size};
    Rig engine(rig, sampleRate, false, {}, kindWidth, false, captures, {.sizes = sizes});
    if (!engine.problems().empty()) {
        return std::nullopt;
    }
    std::vector<float> sound(kCostBlockFrames);
    // A rig that makes two sides gets a buffer for the second.
    std::vector<float> right(engine.stereo() ? kCostBlockFrames : 0);
    std::size_t at = 0;
    const auto run = [&] {
        guitarLike(sound, sampleRate, at);
        engine.process(sound, right);
    };
    for (int i = 0; i < kWarmBlocks; ++i) {
        run();
    }
    const auto blocks = static_cast<int>(
        std::ceil(kProbeSeconds * sampleRate / static_cast<double>(kCostBlockFrames)));
    double best = 0.0;
    for (int attempt = 0; attempt < kProbeRuns; ++attempt) {
        std::chrono::nanoseconds spent{0};
        for (int i = 0; i < blocks; ++i) {
            if (stop != nullptr && (i % kStopEvery) == 0 && stop->load(std::memory_order_relaxed)) {
                return std::nullopt;
            }
            guitarLike(sound, sampleRate, at);
            const auto begin = std::chrono::steady_clock::now();
            engine.process(sound, right);
            spent += std::chrono::steady_clock::now() - begin;
        }
        const double share =
            std::chrono::duration<double>(spent).count() /
            (static_cast<double>(blocks) * static_cast<double>(kCostBlockFrames) / sampleRate);
        best = attempt == 0 ? share : std::min(best, share);
    }
    return best;
}

core::CaptureQuality qualityOf(const core::Effect& effect) noexcept {
    return static_cast<core::CaptureQuality>(effect.values[core::CaptureParameter::kQuality]);
}

} // namespace

std::optional<double> MemoryCostStore::get(std::string_view key) const {
    const auto found = entries_.find(key);
    return found == entries_.end() ? std::nullopt : std::optional<double>(found->second);
}

void MemoryCostStore::put(std::string_view key, double share) {
    entries_.insert_or_assign(std::string(key), share);
}

std::string MemoryCostStore::text() const {
    std::string out;
    for (const auto& [key, share] : entries_) {
        out += std::format("{:.9f} {}\n", share, key);
    }
    return out;
}

void MemoryCostStore::read(std::string_view text) {
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const std::size_t space = line.find(' ');
        if (space == std::string_view::npos || space + 1 >= line.size()) {
            continue;
        }
        const std::optional<double> share = detail::parseDecimal(line.substr(0, space));
        if (!share || !(*share >= 0.0)) {
            continue;
        }
        put(line.substr(space + 1), *share);
    }
}

std::optional<double> measureBlock(const core::RigBlock& block, double sampleRate,
                                   const CaptureSource* captures, CaptureSize size,
                                   const std::atomic<bool>* stop) {
    const std::optional<std::size_t> bucket = block.effect.kind == core::EffectKind::Cabinet
                                                  ? cabinetBucket(block, sampleRate)
                                                  : std::nullopt;
    return timeBlock(block, sampleRate, captures, size, bucket, stop);
}

std::string costKey(const core::RigBlock& block, double sampleRate, CaptureSize size) {
    const core::Effect& effect = block.effect;
    if (effect.bypassed) {
        return {};
    }
    switch (effect.kind) {
    case core::EffectKind::Split:
    case core::EffectKind::Mix:
        return {}; // routers: a copy or a sum
    case core::EffectKind::Capture:
        if (!core::playsAFile(block)) {
            return {};
        }
        return std::format("capture:{}:{}{}",
                           core::hexOf(block.files.front()->hash()).substr(0, 12),
                           size == CaptureSize::Full ? "full" : "light", suffixOf(sampleRate));
    case core::EffectKind::Cabinet: {
        const std::optional<std::size_t> bucket = cabinetBucket(block, sampleRate);
        if (!bucket) {
            return {};
        }
        return std::format("cabinet:{}{}", *bucket, suffixOf(sampleRate));
    }
    default: {
        const std::string shape = shapeOf(effect);
        return shape.empty() ? shape : shape + suffixOf(sampleRate);
    }
    }
}

RigCost predictedCost(const core::Rig& rig, double sampleRate, const CostStore& store,
                      std::span<const CaptureSize> sizes) {
    RigCost cost;
    cost.blocks.reserve(rig.blocks.size());
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        const core::RigBlock& block = rig.blocks[b];
        BlockCost entry{
            .block = block.id,
            .key = costKey(block, sampleRate, b < sizes.size() ? sizes[b] : CaptureSize::Light)};
        if (entry.key.empty()) {
            entry.share = 0.0;
        } else {
            entry.share = store.get(entry.key);
            if (entry.share) {
                cost.share += *entry.share;
            } else {
                ++cost.unmeasured;
            }
        }
        cost.blocks.push_back(std::move(entry));
    }
    return cost;
}

std::vector<std::string> probeCosts(CostStore& store, const core::Rig& rig, double sampleRate,
                                    const CaptureSource* captures) {
    std::vector<std::string> timed;
    const auto probe = [&](const core::RigBlock& block, CaptureSize size) {
        const std::string key = costKey(block, sampleRate, size);
        if (key.empty() || store.get(key)) {
            return;
        }
        const std::optional<double> share = measureBlock(block, sampleRate, captures, size);
        if (share) {
            store.put(key, *share);
            timed.push_back(key);
        }
    };
    for (const core::RigBlock& block : rig.blocks) {
        probe(block, CaptureSize::Light);
        if (block.effect.kind == core::EffectKind::Capture) {
            probe(block, CaptureSize::Full);
        }
    }
    return timed;
}

std::string_view nameOf(CaptureWhy why) noexcept {
    switch (why) {
    case CaptureWhy::Chosen:
        return "chosen";
    case CaptureWhy::Exporting:
        return "exporting";
    case CaptureWhy::Unmeasured:
        return "unmeasured";
    case CaptureWhy::Fits:
        return "fits";
    case CaptureWhy::OverBudget:
        return "over-budget";
    }
    return "chosen";
}

CaptureChoices chooseCaptureSizes(const core::Song& song, double sampleRate, const CostStore* store,
                                  double budget, bool exporting) {
    CaptureChoices out;
    out.budget = budget;
    out.sizes.resize(song.trackCount());
    // Each rig a track plays, in track order: what its blocks cost apart
    // from the automatic captures decided below.
    struct Played {
        std::size_t track = 0;
        double fixed = 0.0;
    };
    // An automatic capture still to be given a size, in track, rig and block
    // order, with the cost it has at each size.
    struct Candidate {
        std::size_t choice = 0;
        std::size_t played = 0;
        double light = 0.0;
        double full = 0.0;
        bool large = false;
    };
    std::vector<Played> played;
    std::vector<Candidate> candidates;
    const auto cost = [&](const core::RigBlock& block, CaptureSize size) -> std::optional<double> {
        const std::string key = costKey(block, sampleRate, size);
        if (key.empty()) {
            return 0.0;
        }
        return store != nullptr ? store->get(key) : std::nullopt;
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        out.sizes[t].resize(track.rigs().size());
        for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
            const core::Rig& rig = track.rigs()[r];
            played.push_back({.track = t});
            out.sizes[t][r].assign(rig.blocks.size(), CaptureSize::Light);
            for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
                const core::RigBlock& block = rig.blocks[b];
                const bool capture = block.effect.kind == core::EffectKind::Capture &&
                                     !block.effect.bypassed && core::playsAFile(block);
                if (!capture) {
                    if (const auto share = cost(block, CaptureSize::Light)) {
                        played.back().fixed += *share;
                    } else {
                        ++out.unmeasured;
                    }
                    continue;
                }
                CaptureChoice choice{.track = t, .rig = rig.id, .place = b, .block = block.id};
                // An automatic capture decided below counts at Light until then.
                bool deferred = false;
                switch (qualityOf(block.effect)) {
                case core::CaptureQuality::Light:
                case core::CaptureQuality::Full: {
                    choice.size = qualityOf(block.effect) == core::CaptureQuality::Full
                                      ? CaptureSize::Full
                                      : CaptureSize::Light;
                    choice.why = CaptureWhy::Chosen;
                    choice.share = cost(block, choice.size);
                    break;
                }
                case core::CaptureQuality::Automatic: {
                    const std::optional<double> light = cost(block, CaptureSize::Light);
                    const std::optional<double> full = cost(block, CaptureSize::Full);
                    if (exporting) {
                        choice.size = CaptureSize::Full;
                        choice.why = CaptureWhy::Exporting;
                        choice.share = full;
                    } else if (!light || !full) {
                        choice.why = CaptureWhy::Unmeasured;
                        choice.share = light;
                    } else {
                        // Decided below, once every light cost is in.
                        choice.share = *light;
                        deferred = true;
                        candidates.push_back({.choice = out.choices.size(),
                                              .played = played.size() - 1,
                                              .light = *light,
                                              .full = *full});
                    }
                    break;
                }
                }
                if (!deferred) {
                    if (choice.share) {
                        played.back().fixed += *choice.share;
                    } else {
                        ++out.unmeasured;
                    }
                }
                out.sizes[t][r][b] = choice.size;
                out.choices.push_back(choice);
            }
        }
    }
    // The song's rigs together (ADR-0432): of a track's, only those that can
    // sound at once count, the rig in force and the one before it ringing on
    // after a change; so a track counts its two dearest.
    std::vector<double> shares(played.size());
    const auto total = [&] {
        for (std::size_t p = 0; p < played.size(); ++p) {
            shares[p] = played[p].fixed;
        }
        for (const Candidate& candidate : candidates) {
            shares[candidate.played] += candidate.large ? candidate.full : candidate.light;
        }
        double sum = 0.0;
        for (std::size_t p = 0; p < played.size();) {
            double first = 0.0;
            double second = 0.0;
            const std::size_t track = played[p].track;
            for (; p < played.size() && played[p].track == track; ++p) {
                if (shares[p] > first) {
                    second = first;
                    first = shares[p];
                } else {
                    second = std::max(second, shares[p]);
                }
            }
            sum += first + second;
        }
        return sum;
    };
    // Each automatic capture, in order, takes the larger size when the sum
    // stays within the budget with the captures after it at Light.
    for (Candidate& candidate : candidates) {
        CaptureChoice& choice = out.choices[candidate.choice];
        candidate.large = true;
        if (total() <= budget) {
            choice.size = CaptureSize::Full;
            choice.why = CaptureWhy::Fits;
            choice.share = candidate.full;
        } else {
            candidate.large = false;
            choice.size = CaptureSize::Light;
            choice.why = CaptureWhy::OverBudget;
            choice.share = candidate.light;
        }
        const core::Track& track = song.track(choice.track);
        const auto r = static_cast<std::size_t>(
            std::ranges::find(track.rigs(), choice.rig, &core::Rig::id) - track.rigs().begin());
        out.sizes[choice.track][r][choice.place] = choice.size;
    }
    out.share = total();
    out.fits = exporting || out.share <= budget;
    return out;
}

} // namespace ghostnote::audio
