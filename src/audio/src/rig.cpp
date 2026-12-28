// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig as the audio thread runs it (ADR-0410, section 4): a plan of
// steps made in one pass over its blocks, blocks in a row run as one chain in
// place, each path side by side in a buffer of its own, splits and mixes
// routing the frames between them, and delay lines putting paths in step
// where they meet.
#include <ghostnote/audio/rig.hpp>

#include "cabinet.hpp"
#include "capture_block.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <vector>

namespace ghostnote::audio {

namespace {

// Mono frames made two sides, half on each, as a stereo sound's are
// (ADR-0207): the two add up to the mono frames.
void widen(std::span<float> left, std::span<float> right) noexcept {
    for (std::size_t i = 0; i < left.size(); ++i) {
        const float half = 0.5f * left[i];
        left[i] = half;
        right[i] = half;
    }
}

// Two sides summed into `left`, the mono frames they add up to.
void sum(std::span<float> left, std::span<const float> right) noexcept {
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] += right[i];
    }
}

// The place in EffectTap::effect of a tap of the rig's own input or output.
constexpr std::size_t kWholeRig = std::numeric_limits<std::size_t>::max();

// Copies `left` and `right` (empty for mono frames, which go to both sides)
// into `tap` after the frames it holds, as far as it has room.
void copyInto(EffectTap& tap, std::span<const float> left, std::span<const float> right) noexcept {
    const std::size_t from = std::min(tap.frames, tap.left.size());
    const std::size_t n = std::min(left.size(), tap.left.size() - from);
    std::ranges::copy(left.first(n), tap.left.subspan(from).begin());
    std::ranges::copy((right.empty() ? left : right).first(n), tap.right.subspan(from).begin());
    tap.frames += n;
}

// The key of an output: 0 for the rig's input, 1 + 2b + port for block b's.
constexpr std::size_t outputKey(std::size_t block, std::size_t port) noexcept {
    return 1 + (2 * block) + port;
}
std::size_t sourceKey(const core::Rig& rig, const core::RigCable& cable) {
    return cable.from ? outputKey(*rig.indexOf(*cable.from), cable.fromPort) : 0;
}

// What a block of `width` does to `wide` frames reaching it.
struct Turned {
    bool widen = false;
    bool sum = false;
    bool out = false;
};
Turned turnOf(KindWidth width, bool wide) noexcept {
    if (width == KindWidth::TwoSides && !wide) {
        return {.widen = true, .sum = false, .out = true};
    }
    if (width == KindWidth::Mono && wide) {
        return {.widen = false, .sum = true, .out = false};
    }
    return {.widen = false, .sum = false, .out = wide};
}

// The parameters of `block` that follow a lane: those it was given, and a
// wah in its notes mode follows the notes lane with its position (ADR-0431).
std::vector<core::RigFollow> followsOf(const core::RigBlock& block) {
    if (core::madeAtSource(block.effect.kind)) {
        // Its layers follow their lanes in the track's sound (LayeredSound).
        return {};
    }
    std::vector<core::RigFollow> follows = block.follows;
    if (block.effect.kind == core::EffectKind::Wah &&
        static_cast<core::WahMode>(block.effect.values[core::WahParameter::kMode]) ==
            core::WahMode::Notes &&
        std::ranges::none_of(follows, [](const core::RigFollow& follow) {
            return follow.parameter == core::WahParameter::kPosition;
        })) {
        follows.push_back(
            {.parameter = core::WahParameter::kPosition, .source = core::LaneSource::Notes});
    }
    return follows;
}

} // namespace

KindWidth kindWidth(core::EffectKind kind) noexcept {
    return core::effectKindFacts(kind).width;
}

std::vector<BlockWidth> rigWidths(const core::Rig& rig, bool stereoIn,
                                  KindWidth (*widthOf)(core::EffectKind) noexcept) {
    std::vector<bool> wide(outputKey(rig.blocks.size(), 0), false);
    wide[0] = stereoIn;
    std::vector<BlockWidth> widths(rig.blocks.size());
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        BlockWidth& width = widths[b];
        for (const core::RigCable& cable : core::cablesInto(rig, b)) {
            width.twoSidesIn = width.twoSidesIn || wide[sourceKey(rig, cable)];
        }
        const core::EffectKind kind = rig.blocks[b].effect.kind;
        if (kind == core::EffectKind::Mix) {
            width.twoSidesOut = true; // each input panned onto two sides
        } else {
            const Turned turned = turnOf(widthOf(kind), width.twoSidesIn);
            width.widened = turned.widen;
            width.summed = turned.sum;
            width.twoSidesOut = turned.out;
        }
        for (std::size_t port = 0; port < core::blockOutputs(kind); ++port) {
            wide[outputKey(b, port)] = width.twoSidesOut;
        }
    }
    return widths;
}

// A split's or a mix's values as the control thread hands them over, and
// what the audio thread makes of them.
// The readings of a measured rig (measure()): one writer, the audio thread,
// and one reader, as the meters' rings (ADR-0386). A reading is the frames
// then each block's nanoseconds; one that finds no room is dropped, counted.
struct Rig::CostRing {
    CostRing(std::size_t blocks, std::size_t count)
        : width(blocks + 1), readings(std::max<std::size_t>(count, 1)), slots(width * readings, 0) {
    }

    // Audio thread.
    void push(std::uint64_t frames, std::span<const std::uint64_t> spent) noexcept {
        const std::uint64_t at = written.load(std::memory_order_relaxed);
        if (at - read.load(std::memory_order_acquire) == readings) {
            dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const std::span<std::uint64_t> slot =
            std::span(slots).subspan(static_cast<std::size_t>(at % readings) * width, width);
        slot[0] = frames;
        std::ranges::copy(spent, slot.begin() + 1);
        written.store(at + 1, std::memory_order_release);
    }

    std::size_t width;
    std::size_t readings;
    std::vector<std::uint64_t> slots;
    std::atomic<std::uint64_t> written{0};
    std::atomic<std::uint64_t> read{0};
    std::atomic<std::uint64_t> dropped{0};
};

struct Rig::Router {
    static constexpr std::uint32_t kNever = static_cast<std::uint32_t>(-1);

    Router(const core::Effect& effect, double sampleRate) : rate(sampleRate), off(effect.bypassed) {
        for (std::atomic<double>& one : held) {
            one.store(std::numeric_limits<double>::quiet_NaN(), std::memory_order_relaxed);
        }
        set(effect);
    }

    // Control thread: `effect`'s values, taken at the next block.
    void set(const core::Effect& effect) noexcept {
        for (std::size_t v = 0; v < values.size() && v < effect.values.size(); ++v) {
            values[v].store(effect.values[v], std::memory_order_relaxed);
        }
        bypassed.store(effect.bypassed, std::memory_order_relaxed);
        version.fetch_add(1, std::memory_order_release);
    }

    // Control thread: value `v` held by a hand, or let go with none
    // (Rig::hold()), as EffectProcessor::hold().
    void hold(std::size_t v, std::optional<double> value) noexcept {
        held[v].store(value.value_or(std::numeric_limits<double>::quiet_NaN()),
                      std::memory_order_release);
        version.fetch_add(1, std::memory_order_release);
    }

    // Audio thread, once fresh(): value `v`, where a hand holds it or as set.
    [[nodiscard]] double value(std::size_t v) const noexcept {
        const double hand = held[v].load(std::memory_order_acquire);
        return std::isnan(hand) ? values[v].load(std::memory_order_relaxed) : hand;
    }

    // Audio thread: whether new values came; snap is set on the first.
    bool fresh(bool& snap) noexcept {
        const std::uint32_t now = version.load(std::memory_order_acquire);
        if (now == taken) {
            return false;
        }
        snap = taken == kNever;
        taken = now;
        return true;
    }

    void reset() noexcept {
        for (detail::CrossoverState& side : sides) {
            side = {};
        }
    }

    [[nodiscard]] bool ringing() const noexcept {
        if (mode != core::SplitMode::Frequency) {
            return false;
        }
        return std::ranges::any_of(sides, [](const detail::CrossoverState& s) {
            return s.split.ic1 != 0.0f || s.split.ic2 != 0.0f || s.low.ic1 != 0.0f ||
                   s.low.ic2 != 0.0f || s.high.ic1 != 0.0f || s.high.ic2 != 0.0f;
        });
    }

    // Audio thread: prepares any new split values and returns whether it still
    // computes (active, or gliding into bypass).
    bool prepareSplit() noexcept {
        using P = core::SplitParameter;
        if (bool snap = false; fresh(snap)) {
            off = bypassed.load(std::memory_order_relaxed);
            const auto nextMode = off ? core::SplitMode::Both
                                      : static_cast<core::SplitMode>(
                                            std::clamp<long>(std::lround(value(P::kMode)), 0, 2));
            if (nextMode == core::SplitMode::Frequency && mode != core::SplitMode::Frequency) {
                reset();
            }
            mode = nextMode;
            const double balance = off ? 0.0 : value(P::kBalance) / 100.0;
            const bool shares = nextMode == core::SplitMode::Balance;
            gains[0].retune(shares ? (1.0 - balance) / 2.0 : 1.0, snap);
            gains[1].retune(shares ? (1.0 + balance) / 2.0 : 1.0, snap);
            if (!off) {
                cut.tune(value(P::kCrossover), rate);
            }
        }
        return !off || gains[0].gliding() || gains[1].gliding();
    }

    // Audio thread: prepares any new mix values and returns whether it still
    // computes (active, or gliding into bypass).
    bool prepareMix(std::uint8_t used, const std::array<bool, kMixInputs>& intoWide) noexcept {
        using P = core::MixBlockParameter;
        if (bool snap = false; fresh(snap)) {
            off = bypassed.load(std::memory_order_relaxed);
            for (std::size_t port = 0; port < kMixInputs; ++port) {
                const double level = off ? 1.0 : std::pow(10.0, value(P::level(port)) / 20.0);
                const double pan = off ? 0.0 : value(P::pan(port)) / 100.0;
                // A mono input shared so that its sides add up to it; a stereo
                // one's other side turned down.
                const bool wide = intoWide[port];
                const double toLeft = wide ? std::min(1.0, 1.0 - pan) : (1.0 - pan) / 2.0;
                const double toRight = wide ? std::min(1.0, 1.0 + pan) : (1.0 + pan) / 2.0;
                gains[2 * port].retune(level * toLeft, snap);
                gains[(2 * port) + 1].retune(level * toRight, snap);
            }
        }
        if (!off) {
            return true;
        }
        for (std::size_t port = 0; port < kMixInputs; ++port) {
            if ((used & (1U << port)) != 0 &&
                (gains[2 * port].gliding() || gains[(2 * port) + 1].gliding())) {
                return true;
            }
        }
        return false;
    }

    std::array<std::atomic<double>, 2 * kMixInputs> values{};
    std::array<std::atomic<double>, 2 * kMixInputs> held{};
    std::atomic<bool> bypassed{false};
    std::atomic<std::uint32_t> version{0};
    // The audio thread's.
    std::uint32_t taken = kNever;
    double rate = 0.0;
    bool off = false;
    core::SplitMode mode = core::SplitMode::Both;
    detail::Cut cut{};
    std::array<detail::CrossoverState, 2> sides{};
    // A split's two shares; a mix's left and right gain for each input.
    std::array<detail::Glide, 2 * kMixInputs> gains{};
};

namespace {

// `rig` as its blocks stand before anything moves (core::rigValues()): the
// parameters a macro drives at the macro's value, no changes during the song.
// Those are worked out into lanes (RigLanes::motion). A rig with none is
// itself, nothing copied; else the copy is kept in `own`.
const core::Rig& standingOf(const core::Rig& rig, std::optional<core::Rig>& own) {
    const bool moves =
        !rig.macros.empty() || std::ranges::any_of(rig.blocks, [](const core::RigBlock& block) {
            return !block.effect.changes.empty();
        });
    if (!moves) {
        return rig;
    }
    return own.emplace(core::rigValues(rig));
}

} // namespace

std::uint64_t RigClips::captured() const noexcept {
    std::uint64_t sum = 0;
    for (const BlockClips& block : blocks) {
        sum += block.captured;
    }
    return sum;
}

std::uint64_t RigClips::over() const noexcept {
    std::uint64_t sum = 0;
    for (const BlockClips& block : blocks) {
        sum += block.over;
    }
    return sum;
}

Rig::Rig() noexcept = default;

Rig::Rig(const core::Rig& given, double sampleRate, bool stereoIn,
         std::span<const TempoPoint> tempi, WidthOf widthOf, bool exporting,
         const CaptureSource* captures, const RigLanes& lanes)
    : blocks_(given.blocks.size()), stereoIn_(stereoIn), offered_(given.blocks.size()),
      captured_(given.blocks.size()), sampleRate_(sampleRate) {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    setInputLevel(1.0, rig.trim, true);
    spent_.assign(blocks_, 0);
    deepest_.resize(blocks_);
    over_.reserve(blocks_ + 1);
    for (std::size_t b = 0; b <= blocks_; ++b) {
        over_.push_back(std::make_shared<std::atomic<std::uint64_t>>(0));
    }
    const std::size_t n = rig.blocks.size();
    const std::size_t keys = outputKey(n, 0);
    // How many inputs still take each output; the rig's output takes the
    // last block's first.
    std::vector<std::size_t> users(keys, 0);
    std::vector<std::vector<core::RigCable>> into(n);
    for (std::size_t b = 0; b < n; ++b) {
        into[b] = core::cablesInto(rig, b);
        for (const core::RigCable& cable : into[b]) {
            ++users[sourceKey(rig, cable)];
        }
        kinds_.push_back(rig.blocks[b].effect.kind);
        ids_.push_back(rig.blocks[b].id);
        cables_.push_back(rig.blocks[b].from);
        follows_.push_back(followsOf(rig.blocks[b]));
    }
    outKey_ = n == 0 ? 0 : outputKey(n - 1, 0);
    ++users[outKey_];

    // Where each output is held, and which buffers hold one: buffer 0 is the
    // track's frames, the rig's input at first.
    struct Held {
        std::uint8_t buffer = 0;
        bool wide = false;
    };
    std::vector<Held> held(keys);
    held[0] = {.buffer = 0, .wide = stereoIn};
    std::vector<bool> busy{true};
    const auto take = [&busy]() {
        for (std::size_t b = 0; b < busy.size(); ++b) {
            if (!busy[b]) {
                busy[b] = true;
                return static_cast<std::uint8_t>(b);
            }
        }
        busy.push_back(true);
        return static_cast<std::uint8_t>(busy.size() - 1);
    };

    std::vector<std::vector<core::Effect>> effects;
    bool anyWide = stereoIn;
    for (std::size_t b = 0; b < n; ++b) {
        const core::RigBlock& block = rig.blocks[b];
        const core::EffectKind kind = block.effect.kind;
        const bool routes = kind == core::EffectKind::Split || kind == core::EffectKind::Mix;
        // A block taking alone the output of the chain just before it, which
        // nothing else takes, at the width it runs at: one more of that
        // chain, in place.
        if (!routes && into[b].size() == 1 && !steps_.empty()) {
            Step& last = steps_.back();
            const std::size_t key = sourceKey(rig, into[b].front());
            const Turned turned = turnOf(widthOf(kind), last.wide);
            if (last.op == Op::Chain && b > 0 && key == outputKey(b - 1, 0) &&
                last.first + last.count == b && users[key] == 1 && !turned.widen && !turned.sum) {
                ++last.count;
                effects.back().push_back(block.effect);
                users[key] = 0;
                held[outputKey(b, 0)] = held[key];
                continue;
            }
        }
        Step step;
        step.op = kind == core::EffectKind::Split ? Op::Split
                  : kind == core::EffectKind::Mix ? Op::Mix
                                                  : Op::Chain;
        step.first = b;
        step.count = 1;
        // Each input gathered into a buffer: that of an output nothing else
        // takes, the lowest, run in place; else one free.
        const std::size_t ports = core::blockInputs(kind);
        for (std::size_t port = 0; port < ports; ++port) {
            std::optional<std::uint8_t> target;
            bool wide = false;
            bool fed = false;
            for (const core::RigCable& cable : into[b]) {
                if (cable.toPort != port) {
                    continue;
                }
                fed = true;
                const std::size_t key = sourceKey(rig, cable);
                wide = wide || held[key].wide;
                if (users[key] == 1 && (!target || held[key].buffer < *target)) {
                    target = held[key].buffer;
                }
            }
            if (!fed) {
                continue; // a mix's input with nothing cabled into it
            }
            step.used = static_cast<std::uint8_t>(step.used | (1U << port));
            step.into[port] = target ? *target : take();
            step.intoWide[port] = wide;
            for (const core::RigCable& cable : into[b]) {
                if (cable.toPort == port) {
                    const std::size_t key = sourceKey(rig, cable);
                    step.feeds.push_back({.source = key,
                                          .port = static_cast<std::uint8_t>(port),
                                          .buffer = held[key].buffer,
                                          .wide = held[key].wide});
                }
            }
            anyWide = anyWide || wide;
        }
        // The outputs it took for the last time free their buffers, but for
        // those it runs in.
        const std::size_t first = static_cast<std::size_t>(std::countr_zero(step.used));
        const auto runsIn = [&step](std::uint8_t buffer) {
            for (std::size_t port = 0; port < kMixInputs; ++port) {
                if ((step.used & (1U << port)) != 0 && step.into[port] == buffer) {
                    return true;
                }
            }
            return false;
        };
        for (const core::RigCable& cable : into[b]) {
            const std::size_t key = sourceKey(rig, cable);
            if (--users[key] == 0 && !runsIn(held[key].buffer)) {
                busy[held[key].buffer] = false;
            }
        }
        step.buffer = step.into[first];
        if (step.op == Op::Chain) {
            const Turned turned = turnOf(widthOf(kind), step.intoWide[0]);
            step.turn = turned.widen ? Turn::Widen : turned.sum ? Turn::Sum : Turn::None;
            step.wide = turned.out;
            effects.push_back({block.effect});
        } else if (step.op == Op::Split) {
            step.wide = step.intoWide[0];
            if (users[outputKey(b, 1)] > 0) {
                step.split2 = true;
                step.second = take();
                held[outputKey(b, 1)] = {.buffer = step.second, .wide = step.wide};
            }
        } else {
            step.wide = true;
            // Its other inputs' buffers are free once it has mixed them in.
            for (std::size_t port = first + 1; port < kMixInputs; ++port) {
                if ((step.used & (1U << port)) != 0) {
                    busy[step.into[port]] = false;
                }
            }
        }
        held[outputKey(b, 0)] = {.buffer = step.buffer, .wide = step.wide};
        if (users[outputKey(b, 0)] == 0) {
            busy[step.buffer] = false; // a split whose second output alone goes on
        }
        anyWide = anyWide || step.wide;
        steps_.push_back(std::move(step));
    }
    outBuffer_ = held[outKey_].buffer;
    ends_ = held[outKey_].wide;
    // Ending mono over a stereo sound, it gives its frames widened.
    stereoOut_ = ends_ || stereoIn;

    std::size_t chain = 0;
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain = EffectChain(effects[chain++], sampleRate, {}, tempi);
            step.chain.countOver(std::span(over_).subspan(step.first, step.count));
            if (exporting) {
                step.chain.forExport();
            }
            moves_ = moves_ || step.chain.moves();
        } else {
            step.router = std::make_shared<Router>(rig.blocks[step.first].effect, sampleRate);
        }
    }
    offerResponses(rig);
    prepareCaptures(rig, captures, lanes.sizes);
    readScore(rig, lanes, exporting);

    // In place when it needs no buffer but the track's: a rig in a row,
    // unless it turns stereo and back over a mono sound with no right side.
    const bool ownRight = !stereoIn && !stereoOut_ && anyWide;
    chunked_ = busy.size() > 1 || ownRight;
    if (!chunked_) {
        return;
    }
    buffers_.assign(2 * kChunk * (busy.size() - 1), 0.0f);
    if (ownRight) {
        scratchRight_.assign(kChunk, 0.0f);
    }
    // Paths put in step: each block late by its values as made, an output
    // as late as the latest of what it takes plus its block; what comes
    // earlier into a step is put back in a delay line to meet the latest.
    if (busy.size() == 1) {
        return; // one path
    }
    latencies_.reserve(n);
    for (std::size_t b = 0; b < n; ++b) {
        const core::RigBlock& block = rig.blocks[b];
        std::int64_t late = EffectChain::latencyOf(std::span<const core::Effect>(&block.effect, 1),
                                                   sampleRate, exporting);
        // A capture is late by what it holds (none when it could not be
        // prepared, and it passes the sound through).
        if (block.effect.kind == core::EffectKind::Capture && !block.effect.bypassed) {
            const auto [runs, place] = placeOf(b);
            const detail::CaptureBlock* capture = runs != nullptr ? runs->capture(place) : nullptr;
            late += capture != nullptr ? capture->latency() : 0;
        }
        latencies_.push_back(late);
    }
    std::vector<std::int64_t> arrival(keys, 0);
    for (Step& step : steps_) {
        std::int64_t latest = 0;
        for (const Feed& feed : step.feeds) {
            latest = std::max(latest, arrival[feed.source]);
        }
        for (Feed& feed : step.feeds) {
            const std::int64_t back = latest - arrival[feed.source];
            if (back > 0) {
                feed.line = lines_.size();
                const auto frames = static_cast<std::size_t>(back);
                lines_.push_back({.left = std::vector<float>(frames, 0.0f),
                                  .right = std::vector<float>(feed.wide ? frames : 0, 0.0f)});
            }
        }
        std::int64_t out = latest;
        for (std::size_t b = step.first; b < step.first + step.count; ++b) {
            out += latencies_[b];
        }
        const std::size_t last = step.first + step.count - 1;
        for (std::size_t port = 0; port < core::blockOutputs(rig.blocks[last].effect.kind);
             ++port) {
            arrival[outputKey(last, port)] = out;
        }
    }
}

void Rig::readScore(const core::Rig& rig, const RigLanes& lanes, bool exporting) {
    const bool gates = std::ranges::any_of(rig.blocks, [](const core::RigBlock& block) {
        return block.effect.kind == core::EffectKind::Gate;
    });
    const bool follows = std::ranges::any_of(
        rig.blocks, [](const core::RigBlock& block) { return !followsOf(block).empty(); });
    const bool moving = !lanes.motion.empty();
    scored_ = gates || follows || moving;
    if (!scored_) {
        return;
    }
    early_ = lanes.early;
    motion_.assign(lanes.motion.begin(), lanes.motion.end());
    read_[std::to_underlying(core::LaneSource::Notes)] = gates;
    for (const core::RigBlock& block : rig.blocks) {
        for (const core::RigFollow& follow : followsOf(block)) {
            read_[std::to_underlying(follow.source)] = true;
            followed_[std::to_underlying(follow.source)] = true;
        }
    }
    for (std::size_t s = 0; s < read_.size(); ++s) {
        const auto& lane = lanes.of(static_cast<core::LaneSource>(s));
        given_[s] = read_[s] && lane.has_value();
    }
    // A gate leaves the sound as it is without the notes; a parameter
    // follows only a lane it is given.
    if (gates && lanes.notes) {
        spans_ = detail::noteSpansOf(*lanes.notes, sampleRate_);
    }
    for (const core::RigBlock& block : rig.blocks) {
        for (const core::RigFollow& follow : followsOf(block)) {
            const std::size_t s = std::to_underlying(follow.source);
            if (given_[s] && held_[s].empty()) {
                held_[s].assign(lanes.of(follow.source)->begin(), lanes.of(follow.source)->end());
            }
        }
    }
    if (!gates && !moving && std::ranges::none_of(given_, [](bool given) { return given; })) {
        return;
    }
    // How late the sound is where each block takes it, along its longest
    // path, as the paths are put in step (the frames its latencies add up
    // to before it): the sound there is that of the song `early - late`
    // frames on.
    const std::size_t n = rig.blocks.size();
    std::vector<std::int64_t> late(n, 0);
    std::vector<std::int64_t> arrival(outputKey(n, 0), 0);
    for (const Step& step : steps_) {
        std::int64_t out = 0;
        for (const Feed& feed : step.feeds) {
            out = std::max(out, arrival[feed.source]);
        }
        for (std::size_t b = step.first; b < step.first + step.count; ++b) {
            late[b] = out;
            if (!latencies_.empty()) {
                out += latencies_[b];
                continue;
            }
            const core::RigBlock& block = rig.blocks[b];
            out += EffectChain::latencyOf(std::span<const core::Effect>(&block.effect, 1),
                                          sampleRate_, exporting);
            if (block.effect.kind == core::EffectKind::Capture && !block.effect.bypassed) {
                const auto [runs, place] = placeOf(b);
                const detail::CaptureBlock* capture =
                    runs != nullptr ? runs->capture(place) : nullptr;
                out += capture != nullptr ? capture->latency() : 0;
            }
        }
        const std::size_t last = step.first + step.count - 1;
        for (std::size_t port = 0; port < core::blockOutputs(rig.blocks[last].effect.kind);
             ++port) {
            arrival[outputKey(last, port)] = out;
        }
    }
    for (Step& step : steps_) {
        if (step.op != Op::Chain) {
            continue;
        }
        for (std::size_t b = step.first; b < step.first + step.count; ++b) {
            const core::RigBlock& block = rig.blocks[b];
            const std::int64_t lead = std::max<std::int64_t>(lanes.early - late[b], 0);
            if (block.effect.kind == core::EffectKind::Gate && spans_) {
                step.chain.keyTo(b - step.first, spans_, lead);
            }
            for (const core::RigFollow& follow : followsOf(block)) {
                const std::size_t s = std::to_underlying(follow.source);
                if (!given_[s] || held_[s].empty()) {
                    continue; // no lane, or one with no points
                }
                const core::EffectParameter& parameter =
                    core::effectParameters(block.effect.kind)[follow.parameter];
                step.chain.follow(b - step.first, follow.parameter, *lanes.of(follow.source), lead,
                                  parameter.min, parameter.max);
            }
            // What a macro, a snapshot or its own changes make of it.
            for (const RigMotionLane& lane : motion_) {
                if (lane.block == block.id) {
                    step.chain.lane(b - step.first, lane.parameter, lane.points, lead);
                }
            }
        }
        moves_ = moves_ || step.chain.moves();
    }
}

Rig::~Rig() = default;
Rig::Rig(Rig&&) noexcept = default;
Rig& Rig::operator=(Rig&&) noexcept = default;

Rig::CabinetKey Rig::cabinetKey(const core::RigBlock& block) {
    CabinetKey key;
    if (block.effect.kind != core::EffectKind::Cabinet) {
        return key;
    }
    // Those it plays: a file found again changes them, though its hash is the
    // one the block had.
    for (const core::AssetRef& file : core::playedFiles(block)) {
        key.files.push_back(file->hash());
    }
    // The blend matters only between two responses.
    key.blend = key.files.size() > 1 ? block.effect.values[core::CabinetParameter::kBlend] : 0.0;
    return key;
}

Rig::CaptureKey Rig::captureKey(const core::RigBlock& block, CaptureSize chosen) {
    CaptureKey key;
    if (block.effect.kind != core::EffectKind::Capture) {
        return key;
    }
    if (core::playsAFile(block)) {
        key.file = block.files.front()->hash();
    }
    key.quality =
        static_cast<core::CaptureQuality>(block.effect.values[core::CaptureParameter::kQuality]);
    switch (key.quality) {
    case core::CaptureQuality::Light:
        key.size = CaptureSize::Light;
        break;
    case core::CaptureQuality::Full:
        key.size = CaptureSize::Full;
        break;
    case core::CaptureQuality::Automatic:
        key.size = chosen; // chosen when the song is prepared (task 12)
        break;
    }
    return key;
}

bool Rig::sameCapture(const CaptureKey& held, const CaptureKey& key) noexcept {
    return held.file == key.file && held.quality == key.quality &&
           (key.quality == core::CaptureQuality::Automatic || held.size == key.size);
}

void Rig::prepareCaptures(const core::Rig& rig, const CaptureSource* captures,
                          std::span<const CaptureSize> sizes) {
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        const core::RigBlock& block = rig.blocks[b];
        if (block.effect.kind != core::EffectKind::Capture) {
            continue;
        }
        captured_[b] = captureKey(block, b < sizes.size() ? sizes[b] : CaptureSize::Light);
        if (!core::playsAFile(block)) {
            continue; // passes the sound through, as every block with no file
        }
        if (captures == nullptr) {
            problems_.push_back(std::format("block {}: captures are not available", block.id));
            continue;
        }
        const auto [chain, place] = placeOf(b);
        detail::CaptureBlock* holder = chain != nullptr ? chain->capture(place) : nullptr;
        if (holder == nullptr) {
            continue;
        }
        auto prepared =
            captures->prepare(*block.files.front(), captured_[b].size, sampleRate_, kCaptureFrames);
        if (!prepared) {
            problems_.push_back(std::format("block {}: {}", block.id, prepared.error()));
            continue;
        }
        holder->hold(std::move(*prepared));
    }
}

std::pair<EffectChain*, std::size_t> Rig::placeOf(std::size_t block) noexcept {
    for (Step& step : steps_) {
        if (step.op == Op::Chain && step.first <= block && block < step.first + step.count) {
            return {&step.chain, block - step.first};
        }
    }
    return {nullptr, 0};
}

std::pair<const EffectChain*, std::size_t> Rig::placeOf(std::size_t block) const noexcept {
    for (const Step& step : steps_) {
        if (step.op == Op::Chain && step.first <= block && block < step.first + step.count) {
            return {&step.chain, block - step.first};
        }
    }
    return {nullptr, 0};
}

Rig::Step* Rig::routerOf(std::size_t block) noexcept {
    const auto found = std::ranges::find_if(
        steps_, [block](const Step& step) { return step.op != Op::Chain && step.first == block; });
    return found == steps_.end() ? nullptr : &*found;
}

const Rig::Step* Rig::routerOf(std::size_t block) const noexcept {
    const auto found = std::ranges::find_if(
        steps_, [block](const Step& step) { return step.op != Op::Chain && step.first == block; });
    return found == steps_.end() ? nullptr : &*found;
}

std::size_t Rig::keep(const Rig& donor, const core::Rig& given) {
    if (donor.sampleRate_ != sampleRate_ || over_.empty() || donor.over_.empty()) {
        return 0;
    }
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    if (rig.blocks.size() != blocks_) {
        return 0; // not the rig it was made of
    }
    std::size_t kept = 0;
    // What clipped stays told: the same counts, which the donor may still be
    // adding to. The chains find them where they were.
    over_.back() = donor.over_.back();
    for (std::size_t b = 0; b < blocks_; ++b) {
        const auto found = std::ranges::find(donor.ids_, ids_[b]);
        if (found == donor.ids_.end()) {
            continue; // a block the change added
        }
        const auto from = static_cast<std::size_t>(found - donor.ids_.begin());
        const core::EffectKind kind = kinds_[b];
        if (donor.kinds_[from] != kind) {
            continue;
        }
        over_[b] = donor.over_[from];
        const core::Effect& effect = rig.blocks[b].effect;
        if (kind == core::EffectKind::Split || kind == core::EffectKind::Mix) {
            Step* mine = routerOf(b);
            const Step* theirs = donor.routerOf(from);
            if (mine != nullptr && theirs != nullptr && theirs->router) {
                mine->router = theirs->router;
                mine->router->set(effect);
                ++kept;
            }
            continue;
        }
        // What a block was made of from its files and is not a value: a
        // capture's file and size, a cabinet's responses. The rest (a
        // delay's room for the tempo, a block keyed by the notes) the chain
        // weighs as it keeps any effect.
        if ((kind == core::EffectKind::Capture && !(donor.captured_[from] == captured_[b])) ||
            (kind == core::EffectKind::Cabinet && !(donor.offered_[from] == offered_[b]))) {
            continue;
        }
        const auto [chain, place] = placeOf(b);
        const auto [theirs, at] = donor.placeOf(from);
        if (chain == nullptr || theirs == nullptr || !chain->keep(place, *theirs, at)) {
            continue;
        }
        chain->set(place, effect);
        ++kept;
    }
    return kept;
}

void Rig::offerResponses(const core::Rig& given) {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    for (std::size_t b = 0; b < rig.blocks.size() && b < blocks_; ++b) {
        const core::RigBlock& block = rig.blocks[b];
        if (block.effect.kind != core::EffectKind::Cabinet) {
            continue;
        }
        CabinetKey key = cabinetKey(block);
        const auto [chain, place] = placeOf(b);
        detail::Cabinet* cabinet = chain != nullptr ? chain->cabinet(place) : nullptr;
        if (cabinet == nullptr || (cabinet->offered() && offered_[b] == key)) {
            continue;
        }
        std::shared_ptr<const detail::ConvolutionResponse> response;
        if (core::playsAFile(block)) {
            auto made = detail::cabinetResponse(
                block.files, block.effect.values[core::CabinetParameter::kBlend], sampleRate_);
            if (made) {
                response = std::move(*made);
            }
        }
        cabinet->offer(std::move(response));
        offered_[b] = std::move(key);
    }
}

bool Rig::fits(const core::Rig& given) const noexcept {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    if (!holdsKinds(rig)) {
        return false;
    }
    for (std::size_t b = 0; b < blocks_; ++b) {
        if (rig.blocks[b].effect.kind == core::EffectKind::Cabinet &&
            !(cabinetKey(rig.blocks[b]) == offered_[b])) {
            return false;
        }
        // The size an automatic quality plays is not a question of values:
        // it is decided with the song (carries()).
        if (rig.blocks[b].effect.kind == core::EffectKind::Capture &&
            !sameCapture(captured_[b], captureKey(rig.blocks[b], captured_[b].size))) {
            return false;
        }
    }
    return true;
}

bool Rig::holdsKinds(const core::Rig& rig) const noexcept {
    if (rig.blocks.size() != blocks_) {
        return false;
    }
    for (std::size_t b = 0; b < blocks_; ++b) {
        // By identifier too: what is held, metered, timed and counted of a
        // block is found by it, so one put in another's place is another.
        if (rig.blocks[b].id != ids_[b] || rig.blocks[b].effect.kind != kinds_[b] ||
            rig.blocks[b].from != cables_[b] || followsOf(rig.blocks[b]) != follows_[b]) {
            return false;
        }
    }
    return true;
}

bool Rig::update(const core::Rig& given) noexcept {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    if (!fits(rig)) {
        return false;
    }
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            for (std::size_t e = 0; e < step.count; ++e) {
                step.chain.set(e, rig.blocks[step.first + e].effect);
            }
        } else {
            step.router->set(rig.blocks[step.first].effect);
        }
    }
    setInputLevel(probeGain_.value.load(std::memory_order_relaxed), rig.trim);
    return true;
}

bool Rig::holdable(core::EffectKind kind, std::size_t parameter) noexcept {
    if (core::madeAtSource(kind) || parameter >= core::effectParameters(kind).size()) {
        return false;
    }
    switch (kind) {
    case core::EffectKind::Cabinet:
        return parameter != core::CabinetParameter::kBlend;
    case core::EffectKind::Capture:
        return parameter != core::CaptureParameter::kQuality;
    case core::EffectKind::Wah:
        return parameter != core::WahParameter::kMode;
    default:
        return true;
    }
}

bool Rig::hold(core::RigBlockId block, std::size_t parameter,
               std::optional<double> value) noexcept {
    const auto found = std::ranges::find(ids_, block);
    if (found == ids_.end()) {
        return false;
    }
    const auto b = static_cast<std::size_t>(found - ids_.begin());
    if (!holdable(kinds_[b], parameter) ||
        (value && !core::effectParameters(kinds_[b])[parameter].allows(*value))) {
        return false;
    }
    if (Step* routes = routerOf(b)) {
        routes->router->hold(parameter, value);
        return true;
    }
    const auto [chain, place] = placeOf(b);
    if (chain == nullptr) {
        return false;
    }
    chain->hold(place, parameter, value);
    return true;
}

void Rig::holdTrim(std::optional<double> trimDb) noexcept {
    heldTrim_.value.store(trimDb ? std::pow(10.0, *trimDb / 20.0)
                                 : std::numeric_limits<double>::quiet_NaN(),
                          std::memory_order_relaxed);
}

bool Rig::carries(const core::Rig& given, bool stereoIn, std::span<const TempoPoint> tempi,
                  const RigLanes& lanes) const {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    if (stereoIn != stereoIn_ || !holdsKinds(rig) || !std::ranges::equal(motion_, lanes.motion)) {
        return false;
    }
    for (std::size_t b = 0; b < blocks_; ++b) {
        if (rig.blocks[b].effect.kind == core::EffectKind::Capture &&
            !(captureKey(rig.blocks[b],
                         b < lanes.sizes.size() ? lanes.sizes[b] : CaptureSize::Light) ==
              captured_[b])) {
            return false;
        }
    }
    // What it read from the score, and how early its sound is made, are those
    // of now.
    if (scored_) {
        if (lanes.early != early_) {
            return false;
        }
        for (std::size_t s = 0; s < read_.size(); ++s) {
            if (!read_[s]) {
                continue;
            }
            const auto& lane = lanes.of(static_cast<core::LaneSource>(s));
            if (lane.has_value() != given_[s]) {
                return false;
            }
            if (lane && followed_[s] && !std::ranges::equal(held_[s], *lane)) {
                return false;
            }
        }
        if (spans_ && lanes.notes && !detail::sameNoteSpans(*spans_, *lanes.notes, sampleRate_)) {
            return false;
        }
    }
    std::vector<core::Effect> effects;
    for (const Step& step : steps_) {
        if (step.op != Op::Chain) {
            continue;
        }
        effects.clear();
        for (std::size_t e = 0; e < step.count; ++e) {
            effects.push_back(rig.blocks[step.first + e].effect);
        }
        if (!step.chain.carries(effects, {}, tempi)) {
            return false;
        }
    }
    return true;
}

void Rig::measure(bool on, std::size_t readings) {
    if (on && ownRing_ == nullptr) {
        ownRing_ = std::make_unique<CostRing>(blocks_, readings);
        ring_.value.store(ownRing_.get(), std::memory_order_release);
    }
    measuring_.value.store(on, std::memory_order_release);
}

MeasuredRig Rig::takeCosts() {
    MeasuredRig costs;
    takeCosts(costs);
    return costs;
}

void Rig::takeCosts(MeasuredRig& costs) {
    if (costs.blocks.size() != blocks_) {
        costs = {};
        costs.blocks.resize(blocks_);
        for (std::size_t b = 0; b < blocks_; ++b) {
            costs.blocks[b].id = ids_[b];
            costs.blocks[b].kind = kinds_[b];
        }
    }
    CostRing* ring = ring_.value.load(std::memory_order_acquire);
    if (ring == nullptr) {
        return;
    }
    std::vector<std::uint64_t> nanos(blocks_, 0);
    const std::uint64_t until = ring->written.load(std::memory_order_acquire);
    for (std::uint64_t at = ring->read.load(std::memory_order_relaxed); at < until; ++at) {
        const std::span<const std::uint64_t> slot =
            std::span(ring->slots)
                .subspan(static_cast<std::size_t>(at % ring->readings) * ring->width, ring->width);
        costs.frames += slot[0];
        for (std::size_t b = 0; b < blocks_; ++b) {
            nanos[b] += slot[b + 1];
        }
    }
    ring->read.store(until, std::memory_order_release);
    costs.dropped = ring->dropped.load(std::memory_order_relaxed);
    const double real = static_cast<double>(costs.frames) / sampleRate_;
    for (std::size_t b = 0; b < blocks_; ++b) {
        costs.blocks[b].seconds += static_cast<double>(nanos[b]) * 1.0e-9;
        costs.blocks[b].share = real > 0.0 ? costs.blocks[b].seconds / real : 0.0;
    }
}

void Rig::startTiming() noexcept {
    timing_ = ring_.value.load(std::memory_order_acquire);
    if (timing_ == nullptr) {
        return; // turned on, its ring not yet seen here
    }
    if (!timed_) {
        // Timed anew: what was added up before it was turned off is dropped.
        std::ranges::fill(spent_, 0);
        spentFrames_ = 0;
        timed_ = true;
    }
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain.timeInto(std::span(spent_).subspan(step.first, step.count));
        }
    }
}

void Rig::endTiming(std::size_t frames) noexcept {
    if (timing_ == nullptr) {
        timed_ = false;
        return;
    }
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain.timeInto({});
        }
    }
    spentFrames_ += frames;
    // A reading about every 50 ms of frames.
    if (spentFrames_ >= costFrames(sampleRate_)) {
        timing_->push(spentFrames_, spent_);
        std::ranges::fill(spent_, 0);
        spentFrames_ = 0;
    }
    timing_ = nullptr;
}

std::span<float> Rig::leftOf(std::uint8_t b, std::size_t n) noexcept {
    if (b == 0) {
        return left0_.first(n);
    }
    return std::span<float>(buffers_).subspan((b - 1U) * 2 * kChunk, n);
}

std::span<float> Rig::rightOf(std::uint8_t b, std::size_t n) noexcept {
    if (b == 0) {
        return right0_.empty() ? std::span<float>(scratchRight_).first(n) : right0_.first(n);
    }
    return std::span<float>(buffers_).subspan(((b - 1U) * 2 * kChunk) + kChunk, n);
}

void Rig::gather(Step& step, std::uint8_t port, std::size_t n) noexcept {
    const std::uint8_t target = step.into[port];
    const bool wide = step.intoWide[port];
    const std::span<float> left = leftOf(target, n);
    const std::span<float> right = wide ? rightOf(target, n) : std::span<float>();
    // The output it runs in first, in place: put back, widened.
    bool based = false;
    for (const Feed& feed : step.feeds) {
        if (feed.port != port || feed.buffer != target) {
            continue;
        }
        based = true;
        if (feed.line != kNoLine) {
            Line& line = lines_[feed.line];
            bool sounds = false;
            for (std::size_t i = 0; i < n; ++i) {
                const float x = left[i];
                left[i] = line.left[line.at];
                line.left[line.at] = x;
                if (feed.wide) {
                    const float y = right[i];
                    right[i] = line.right[line.at];
                    line.right[line.at] = y;
                    sounds = sounds || y != 0.0f;
                }
                sounds = sounds || x != 0.0f;
                line.at = line.at + 1 == line.left.size() ? 0 : line.at + 1;
            }
            const auto frames = static_cast<std::int64_t>(line.left.size());
            line.held = sounds
                            ? frames
                            : std::max<std::int64_t>(line.held - static_cast<std::int64_t>(n), 0);
        }
        if (!feed.wide && wide) {
            widen(left, right);
        }
    }
    if (!based) {
        std::ranges::fill(left, 0.0f);
        std::ranges::fill(right, 0.0f);
    }
    // The others added, each put back and widened as it needs.
    for (const Feed& feed : step.feeds) {
        if (feed.port != port || feed.buffer == target) {
            continue;
        }
        const std::span<const float> fromLeft = leftOf(feed.buffer, n);
        const std::span<const float> fromRight =
            feed.wide ? rightOf(feed.buffer, n) : std::span<float>();
        const float share = feed.wide || !wide ? 1.0f : 0.5f;
        if (feed.line == kNoLine) {
            for (std::size_t i = 0; i < n; ++i) {
                const float x = fromLeft[i];
                left[i] += share * x;
                if (wide) {
                    right[i] += feed.wide ? fromRight[i] : share * x;
                }
            }
            continue;
        }
        Line& line = lines_[feed.line];
        bool sounds = false;
        for (std::size_t i = 0; i < n; ++i) {
            const float x = line.left[line.at];
            line.left[line.at] = fromLeft[i];
            sounds = sounds || fromLeft[i] != 0.0f;
            left[i] += share * x;
            if (feed.wide) {
                const float y = line.right[line.at];
                line.right[line.at] = fromRight[i];
                sounds = sounds || fromRight[i] != 0.0f;
                right[i] += y;
            } else if (wide) {
                right[i] += share * x;
            }
            line.at = line.at + 1 == line.left.size() ? 0 : line.at + 1;
        }
        const auto frames = static_cast<std::int64_t>(line.left.size());
        line.held =
            sounds ? frames : std::max<std::int64_t>(line.held - static_cast<std::int64_t>(n), 0);
    }
}

void Rig::runSplit(Step& step, std::size_t n) noexcept {
    Router& router = *step.router;
    const std::span<float> left = leftOf(step.buffer, n);
    const std::span<float> right = step.wide ? rightOf(step.buffer, n) : std::span<float>();
    std::span<float> secondLeft;
    std::span<float> secondRight;
    if (step.split2) {
        secondLeft = leftOf(step.second, n);
        secondRight = step.wide ? rightOf(step.second, n) : std::span<float>();
    }
    if (router.off && !router.gains[0].gliding() && !router.gains[1].gliding()) {
        if (step.split2) {
            std::ranges::copy(left, secondLeft.begin());
            if (step.wide) {
                std::ranges::copy(right, secondRight.begin());
            }
        }
        return;
    }
    if (router.mode == core::SplitMode::Frequency) {
        for (std::size_t i = 0; i < n; ++i) {
            float below = 0.0f;
            float above = 0.0f;
            router.sides[0].run(router.cut, left[i], below, above);
            left[i] = below;
            if (step.split2) {
                secondLeft[i] = above;
            }
            if (step.wide) {
                router.sides[1].run(router.cut, right[i], below, above);
                right[i] = below;
                if (step.split2) {
                    secondRight[i] = above;
                }
            }
        }
        return;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const float first = router.gains[0].next();
        const float second = router.gains[1].next();
        if (step.split2) {
            secondLeft[i] = second * left[i];
            if (step.wide) {
                secondRight[i] = second * right[i];
            }
        }
        left[i] *= first;
        if (step.wide) {
            right[i] *= first;
        }
    }
}

void Rig::runMix(Step& step, std::size_t n) noexcept {
    Router& router = *step.router;
    const std::span<float> left = leftOf(step.buffer, n);
    const std::span<float> right = rightOf(step.buffer, n);
    bool gliding = false;
    if (router.off) {
        for (std::size_t port = 0; port < kMixInputs; ++port) {
            if ((step.used & (1U << port)) != 0 &&
                (router.gains[2 * port].gliding() || router.gains[(2 * port) + 1].gliding())) {
                gliding = true;
                break;
            }
        }
    }
    if (router.off && !gliding) {
        bool first = true;
        for (std::size_t port = 0; port < kMixInputs; ++port) {
            if ((step.used & (1U << port)) == 0) {
                continue;
            }
            const bool wide = step.intoWide[port];
            if (first) {
                first = false;
                if (!wide) {
                    widen(left, right);
                }
                continue;
            }
            const std::span<const float> fromLeft = leftOf(step.into[port], n);
            if (wide) {
                sum(left, fromLeft);
                sum(right, rightOf(step.into[port], n));
            } else {
                for (std::size_t i = 0; i < n; ++i) {
                    const float half = 0.5f * fromLeft[i];
                    left[i] += half;
                    right[i] += half;
                }
            }
        }
        return;
    }
    bool first = true;
    for (std::size_t port = 0; port < kMixInputs; ++port) {
        if ((step.used & (1U << port)) == 0) {
            continue;
        }
        detail::Glide& toLeft = router.gains[2 * port];
        detail::Glide& toRight = router.gains[(2 * port) + 1];
        const bool wide = step.intoWide[port];
        if (first) {
            // The output's own input, in place.
            first = false;
            for (std::size_t i = 0; i < n; ++i) {
                const float x = left[i];
                const float y = wide ? right[i] : x;
                left[i] = toLeft.next() * x;
                right[i] = toRight.next() * y;
            }
            continue;
        }
        const std::span<const float> fromLeft = leftOf(step.into[port], n);
        const std::span<const float> fromRight =
            wide ? std::span<const float>(rightOf(step.into[port], n)) : fromLeft;
        for (std::size_t i = 0; i < n; ++i) {
            left[i] += toLeft.next() * fromLeft[i];
            right[i] += toRight.next() * fromRight[i];
        }
    }
}

template <typename Run>
void Rig::runPlan(std::span<float> left, std::span<float> right, Run&& run) noexcept {
    left0_ = left;
    right0_ = right;
    const std::size_t n = left.size();
    for (Step& step : steps_) {
        for (std::size_t port = 0; port < kMixInputs; ++port) {
            if ((step.used & (1U << port)) != 0) {
                gather(step, static_cast<std::uint8_t>(port), n);
            }
        }
        switch (step.op) {
        case Op::Chain: {
            const std::span<float> l = leftOf(step.buffer, n);
            if (step.turn == Turn::Widen) {
                widen(l, rightOf(step.buffer, n));
            } else if (step.turn == Turn::Sum) {
                sum(l, rightOf(step.buffer, n));
            }
            run(step.chain, l, step.wide ? rightOf(step.buffer, n) : std::span<float>());
            break;
        }
        case Op::Split:
        case Op::Mix: {
            if (taps_ != nullptr) {
                copyAround(step, false, n);
            }
            const bool active = step.op == Op::Split
                                    ? step.router->prepareSplit()
                                    : step.router->prepareMix(step.used, step.intoWide);
            const auto start = (timing_ != nullptr && active)
                                   ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
            if (step.op == Op::Split) {
                runSplit(step, n);
            } else {
                runMix(step, n);
            }
            if (timing_ != nullptr && active) {
                spent_[step.first] +=
                    static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                   std::chrono::steady_clock::now() - start)
                                                   .count());
            }
            if (taps_ != nullptr) {
                copyAround(step, true, n);
            }
            if (step.op == Op::Mix && !step.router->off) {
                const std::uint64_t over = detail::overFullScale(leftOf(step.buffer, n)) +
                                           detail::overFullScale(rightOf(step.buffer, n));
                if (over != 0) {
                    over_[step.first]->fetch_add(over, std::memory_order_relaxed);
                }
            }
            break;
        }
        }
    }
    if (outBuffer_ != 0) {
        std::ranges::copy(leftOf(outBuffer_, n), left.begin());
        if (ends_) {
            std::ranges::copy(rightOf(outBuffer_, n), right.begin());
        }
    }
    if (!ends_ && stereoOut_) {
        widen(left, right);
    }
}

void Rig::takeInput(std::span<float> left, std::span<float> right) noexcept {
    float to = gainTo_.value.load(std::memory_order_relaxed);
    if (const double hand = heldTrim_.value.load(std::memory_order_relaxed); !std::isnan(hand)) {
        to = static_cast<float>(probeGain_.value.load(std::memory_order_relaxed) * hand);
        if (!ran_) {
            gainNow_ = to; // made anew while it is held: it stands there
        }
    }
    ran_ = true;
    const std::size_t n = left.size();
    if (to == gainNow_) {
        if (to != 1.0f) {
            for (float& x : left) {
                x *= to;
            }
            for (float& x : right) {
                x *= to;
            }
        }
    } else {
        // A new level glides in over this block, so that a trim never clicks.
        const float step = (to - gainNow_) / static_cast<float>(std::max<std::size_t>(n, 1));
        float g = gainNow_;
        for (std::size_t i = 0; i < n; ++i) {
            g += step;
            left[i] *= g;
            if (i < right.size()) {
                right[i] *= g;
            }
        }
        gainNow_ = to;
    }
    const std::uint64_t over = detail::overFullScale(left) + detail::overFullScale(right);
    if (over != 0 && !over_.empty()) {
        over_.back()->fetch_add(over, std::memory_order_relaxed);
    }
}

void Rig::setInputLevel(double probeGain, double trimDb, bool now) noexcept {
    // No block, no amp to feed: the sound as it comes (ADR-0435).
    if (blocks_ == 0) {
        probeGain = 1.0;
    }
    const auto gain = static_cast<float>(probeGain * std::pow(10.0, trimDb / 20.0));
    probeGain_.value.store(probeGain, std::memory_order_relaxed);
    trim_.value.store(trimDb, std::memory_order_relaxed);
    gainTo_.value.store(gain, std::memory_order_relaxed);
    if (now) {
        gainNow_ = gain;
    }
}

std::uint64_t Rig::captureClips(std::size_t block) const noexcept {
    if (block >= blocks_) {
        return 0;
    }
    for (const Step& step : steps_) {
        if (step.op != Op::Chain || block < step.first || block >= step.first + step.count) {
            continue;
        }
        const detail::CaptureBlock* capture = step.chain.captureOf(block - step.first);
        return capture != nullptr ? capture->clips() : 0;
    }
    return 0;
}

std::uint64_t Rig::captureClips() const noexcept {
    std::uint64_t sum = 0;
    for (std::size_t b = 0; b < blocks_; ++b) {
        sum += captureClips(b);
    }
    return sum;
}

RigClips Rig::clips(std::size_t track, core::RigId rig) const {
    RigClips all{.track = track, .rig = rig, .input = inputClips()};
    all.blocks.reserve(blocks_);
    for (std::size_t b = 0; b < blocks_; ++b) {
        all.blocks.push_back({.block = ids_[b], .over = overClips(b), .captured = captureClips(b)});
    }
    return all;
}

void Rig::resetClips(std::optional<core::RigBlockId> only) noexcept {
    if (over_.empty()) {
        return;
    }
    if (!only || *only == 0) {
        over_.back()->store(0, std::memory_order_relaxed);
    }
    for (std::size_t b = 0; b < blocks_; ++b) {
        if (only && *only != ids_[b]) {
            continue;
        }
        over_[b]->store(0, std::memory_order_relaxed);
        const auto [chain, place] = placeOf(b);
        if (detail::CaptureBlock* capture = chain != nullptr ? chain->capture(place) : nullptr) {
            capture->resetClips();
        }
    }
}

std::size_t Rig::bands(std::size_t block) const noexcept {
    const auto [chain, place] = placeOf(block);
    return chain != nullptr ? chain->bands(place) : 1;
}

bool Rig::tap(EffectTap& tap, core::RigBlockId block) noexcept {
    if (block == 0) {
        tap.effect = kWholeRig;
        if (tap.after) {
            std::ranges::fill(deepest_, BandReductions{});
            for (Step& step : steps_) {
                if (step.op == Op::Chain) {
                    step.chain.reductionsInto(std::span(deepest_).subspan(step.first, step.count));
                }
            }
        }
    } else {
        const auto found = std::ranges::find(ids_, block);
        if (found == ids_.end()) {
            return false;
        }
        const auto b = static_cast<std::size_t>(found - ids_.begin());
        if (const auto [chain, place] = placeOf(b); chain != nullptr) {
            tap.effect = place;
            chain->tap(&tap);
            return true;
        }
        tap.effect = b; // a split or a mix
    }
    tap.next = taps_;
    taps_ = &tap;
    return true;
}

void Rig::untap() noexcept {
    taps_ = nullptr;
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain.untap();
            step.chain.reductionsInto({});
        }
    }
}

void Rig::copyWhole(bool after, std::span<const float> left,
                    std::span<const float> right) noexcept {
    for (EffectTap* tap = taps_; tap != nullptr; tap = tap->next) {
        if (tap->effect == kWholeRig && tap->after == after) {
            copyInto(*tap, left, right);
        }
    }
}

void Rig::copyAround(const Step& step, bool after, std::size_t n) noexcept {
    for (EffectTap* tap = taps_; tap != nullptr; tap = tap->next) {
        if (tap->effect != step.first || tap->after != after) {
            continue;
        }
        if (step.op == Op::Split || after) {
            copyInto(*tap, leftOf(step.buffer, n),
                     step.wide ? rightOf(step.buffer, n) : std::span<float>());
            continue;
        }
        // What reaches a mix: its inputs together, at no level and no pan of
        // its own, as it gives them when bypassed.
        const std::size_t from = std::min(tap->frames, tap->left.size());
        const std::size_t room = std::min(n, tap->left.size() - from);
        const std::span<float> left = tap->left.subspan(from, room);
        const std::span<float> right = tap->right.subspan(from, room);
        std::ranges::fill(left, 0.0f);
        std::ranges::fill(right, 0.0f);
        for (std::size_t port = 0; port < kMixInputs; ++port) {
            if ((step.used & (1U << port)) == 0) {
                continue;
            }
            const bool wide = step.intoWide[port];
            const float share = wide ? 1.0f : 0.5f;
            const std::span<const float> fromLeft = leftOf(step.into[port], n);
            const std::span<const float> fromRight =
                wide ? std::span<const float>(rightOf(step.into[port], n)) : fromLeft;
            for (std::size_t i = 0; i < room; ++i) {
                left[i] += share * fromLeft[i];
                right[i] += share * fromRight[i];
            }
        }
        tap->frames += room;
    }
}

template <typename Run>
void Rig::runChunks(std::span<float> left, std::span<float> right, Run&& run) noexcept {
    // Its blocks timed only while it is measured: off, one relaxed load.
    const bool timed = measuring_.value.load(std::memory_order_relaxed);
    if (timed) {
        startTiming();
    }
    runTimed(left, right, std::forward<Run>(run));
    if (timed || timed_) {
        endTiming(left.size());
    }
}

template <typename Run>
void Rig::runTimed(std::span<float> left, std::span<float> right, Run&& run) noexcept {
    takeInput(left, right);
    if (taps_ != nullptr) {
        // A mono sound's right side holds nothing yet.
        copyWhole(false, left, stereoIn_ ? right : std::span<float>());
    }
    if (!chunked_) {
        runPlan(left, right, [&run](EffectChain& chain, std::span<float> l, std::span<float> r) {
            run(chain, l, r, std::size_t{0});
        });
    } else {
        for (std::size_t at = 0; at < left.size(); at += kChunk) {
            const std::size_t n = std::min(kChunk, left.size() - at);
            runPlan(left.subspan(at, n), right.empty() ? right : right.subspan(at, n),
                    [&run, at](EffectChain& chain, std::span<float> l, std::span<float> r) {
                        run(chain, l, r, at);
                    });
        }
    }
    if (taps_ != nullptr) {
        copyWhole(true, left, stereoOut_ ? right : std::span<float>());
    }
}

void Rig::process(std::span<float> left, std::span<float> right) noexcept {
    runChunks(left, right,
              [](EffectChain& chain, std::span<float> l, std::span<float> r, std::size_t) noexcept {
                  chain.process(l, r);
              });
}

void Rig::process(std::span<float> left, std::span<float> right, std::int64_t frame,
                  bool held) noexcept {
    runChunks(
        left, right,
        [&](EffectChain& chain, std::span<float> l, std::span<float> r, std::size_t at) noexcept {
            chain.process(l, r, held ? frame : frame + static_cast<std::int64_t>(at), held);
        });
}

void Rig::sleep() noexcept {
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain.sleep();
        } else {
            step.router->reset();
        }
    }
    for (Line& line : lines_) {
        std::ranges::fill(line.left, 0.0f);
        std::ranges::fill(line.right, 0.0f);
        line.at = 0;
        line.held = 0;
    }
}

bool Rig::awake() const noexcept {
    return std::ranges::any_of(steps_,
                               [](const Step& step) {
                                   return step.op == Op::Chain ? step.chain.awake()
                                                               : step.router->ringing();
                               }) ||
           std::ranges::any_of(lines_, [](const Line& line) { return line.held > 0; });
}

std::int64_t Rig::latency() const noexcept {
    // Along its longest path, as its chains' values stand.
    std::array<std::int64_t, outputKey(core::kMaxRigBlocks, 0)> arrival{};
    for (const Step& step : steps_) {
        std::int64_t out = 0;
        for (const Feed& feed : step.feeds) {
            out = std::max(out, arrival[feed.source]);
        }
        if (step.op == Op::Chain) {
            out += step.chain.latency();
        }
        const std::size_t last = step.first + step.count - 1;
        arrival[outputKey(last, 0)] = out;
        arrival[outputKey(last, 1)] = out;
    }
    return arrival[outKey_];
}

std::int64_t Rig::pathLatency(const core::Rig& rig, std::span<const std::int64_t> latencies) {
    std::vector<std::int64_t> arrival(outputKey(rig.blocks.size(), 0), 0);
    for (std::size_t b = 0; b < rig.blocks.size(); ++b) {
        std::int64_t latest = 0;
        for (const core::RigCable& cable : core::cablesInto(rig, b)) {
            latest = std::max(latest, arrival[sourceKey(rig, cable)]);
        }
        for (std::size_t port = 0; port < core::blockOutputs(rig.blocks[b].effect.kind); ++port) {
            arrival[outputKey(b, port)] = latest + latencies[b];
        }
    }
    return rig.blocks.empty() ? 0 : arrival[outputKey(rig.blocks.size() - 1, 0)];
}

std::int64_t Rig::latencyOf(const core::Rig& given, double sampleRate, bool exporting,
                            const CaptureSource* captures) {
    std::optional<core::Rig> own;
    const core::Rig& rig = standingOf(given, own);
    std::vector<std::int64_t> latencies;
    latencies.reserve(rig.blocks.size());
    for (const core::RigBlock& block : rig.blocks) {
        std::int64_t late = EffectChain::latencyOf(std::span<const core::Effect>(&block.effect, 1),
                                                   sampleRate, exporting);
        // A capture is late by its source's way through, known without its
        // file.
        if (block.effect.kind == core::EffectKind::Capture && !block.effect.bypassed &&
            core::playsAFile(block) && captures != nullptr) {
            late += captures->latencyAt(sampleRate);
        }
        latencies.push_back(late);
    }
    return pathLatency(rig, latencies);
}

void Rig::forExport() noexcept {
    for (Step& step : steps_) {
        if (step.op == Op::Chain) {
            step.chain.forExport();
        }
    }
}

std::size_t Rig::sections() const noexcept {
    return static_cast<std::size_t>(
        std::ranges::count_if(steps_, [](const Step& step) { return step.op == Op::Chain; }));
}

} // namespace ghostnote::audio
