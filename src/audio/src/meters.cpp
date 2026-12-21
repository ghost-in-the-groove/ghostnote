// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters (ADR-0386): the taps the audio thread fills and the analysis a
// meter works out from them on its own thread.
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/core/transient_curve.hpp>

#include "meter_taps.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <complex>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
// The correlation's window, in 100 ms steps, as the momentary loudness's.
constexpr std::size_t kCorrelationSteps = 4;
// A side whose mean square is under this (-100 dBFS) is silent.
constexpr double kSilentSquare = 1e-10;
// The frames a meter takes from its ring at a time.
constexpr std::size_t kReadFrames = 1024;

double decibels(float factor) {
    return factor > 0.0f ? 20.0 * std::log10(static_cast<double>(factor)) : -kInfinity;
}

// The frames of a spectrum at `rate`: a power of two near a sixth of a
// second (8192 at 44.1 and 48 kHz).
std::size_t spectrumFrames(double rate) {
    return std::bit_ceil(std::max<std::size_t>(256, static_cast<std::size_t>(rate / 6.0)));
}

// The sums of a stretch of stereo frames that its correlation is made of.
struct Products {
    double ll = 0.0;
    double rr = 0.0;
    double lr = 0.0;
};

template <std::unsigned_integral T>
std::optional<T> parseUnsigned(std::string_view text, T minValue = 0,
                               T maxValue = std::numeric_limits<T>::max()) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    T value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < minValue ||
        value > maxValue) {
        return std::nullopt;
    }
    return value;
}

std::string_view takePart(std::string_view& rest, bool& hasMore) noexcept {
    const std::size_t colon = rest.find(':');
    if (colon == std::string_view::npos) {
        hasMore = false;
        const std::string_view part = rest;
        rest = {};
        return part;
    }
    hasMore = true;
    const std::string_view part = rest.substr(0, colon);
    rest = rest.substr(colon + 1);
    return part;
}

std::optional<core::ChainPlace> parseChainPrefix(std::string_view& rest, bool& hasMore,
                                                 ChainSyntax syntax) noexcept {
    const std::string_view first = takePart(rest, hasMore);
    if (const std::optional<core::Bus> bus = core::parseName<core::Bus>(first)) {
        return core::ChainPlace::ofBus(*bus);
    }
    if (first == "track") {
        if (!hasMore) {
            return std::nullopt;
        }
        const std::optional<std::size_t> track =
            parseUnsigned<std::size_t>(takePart(rest, hasMore));
        return track ? std::optional(core::ChainPlace::ofTrack(*track)) : std::nullopt;
    }
    if (syntax == ChainSyntax::AllowBareTrack) {
        if (const std::optional<std::size_t> track = parseUnsigned<std::size_t>(first)) {
            return core::ChainPlace::ofTrack(*track);
        }
    }
    return std::nullopt;
}

std::expected<MeterPoint, MeterPointError> parseRigSuffix(std::size_t track, std::string_view& rest,
                                                          bool hasMore) noexcept {
    if (!hasMore) {
        return std::unexpected(MeterPointError::Rig);
    }
    const std::optional<core::RigId> rigId = parseUnsigned<core::RigId>(takePart(rest, hasMore), 1);
    if (!rigId || !hasMore) {
        return std::unexpected(MeterPointError::Rig);
    }
    const std::string_view side = takePart(rest, hasMore);
    if (side == "in" || side == "out") {
        if (hasMore) {
            return std::unexpected(MeterPointError::Rig);
        }
        return side == "in" ? MeterPoint::rigInput(track, *rigId)
                            : MeterPoint::rigOutput(track, *rigId);
    }
    if ((side != "before" && side != "after") || !hasMore) {
        return std::unexpected(MeterPointError::Rig);
    }
    const std::optional<core::RigBlockId> blockId =
        parseUnsigned<core::RigBlockId>(takePart(rest, hasMore), 1);
    if (!blockId || hasMore) {
        return std::unexpected(MeterPointError::Rig);
    }
    return side == "before" ? MeterPoint::beforeBlock(track, *rigId, *blockId)
                            : MeterPoint::afterBlock(track, *rigId, *blockId);
}

} // namespace

MeterPoint MeterPoint::ofBus(core::Bus bus) noexcept {
    switch (bus) {
    case core::Bus::Reverb:
        return {.kind = Kind::Reverb, .track = 0};
    case core::Bus::Delay:
        return {.kind = Kind::Delay, .track = 0};
    case core::Bus::Master:
        break;
    }
    return master();
}

MeterPoint MeterPoint::of(const core::ChainPlace& place) noexcept {
    return place.track ? ofTrack(*place.track) : ofBus(place.bus);
}

MeterPoint MeterPoint::before(const core::ChainPlace& place, core::EffectId effect) noexcept {
    MeterPoint point = of(place);
    point.inside = Inside::Before;
    point.effect = effect;
    return point;
}

MeterPoint MeterPoint::after(const core::ChainPlace& place, core::EffectId effect) noexcept {
    MeterPoint point = of(place);
    point.inside = Inside::After;
    point.effect = effect;
    return point;
}

core::ChainPlace MeterPoint::place() const noexcept {
    switch (kind) {
    case Kind::Reverb:
        return core::ChainPlace::ofBus(core::Bus::Reverb);
    case Kind::Delay:
        return core::ChainPlace::ofBus(core::Bus::Delay);
    case Kind::Track:
        return core::ChainPlace::ofTrack(track);
    case Kind::Master:
        break;
    }
    return core::ChainPlace::ofBus(core::Bus::Master);
}

std::optional<core::ChainPlace> parseChainPlace(std::string_view text,
                                                ChainSyntax syntax) noexcept {
    bool hasMore = false;
    std::string_view rest = text;
    const std::optional<core::ChainPlace> place = parseChainPrefix(rest, hasMore, syntax);
    return place && !hasMore ? place : std::nullopt;
}

std::string formatChainPlace(const core::ChainPlace& place) {
    if (place.track) {
        return std::format("track:{}", *place.track);
    }
    return std::string(core::nameOf(place.bus));
}

std::expected<MeterPoint, MeterPointError> parseMeterPoint(std::string_view text,
                                                           ChainSyntax syntax) noexcept {
    bool hasMore = false;
    std::string_view rest = text;
    const std::optional<core::ChainPlace> chain = parseChainPrefix(rest, hasMore, syntax);
    if (!chain) {
        return std::unexpected(MeterPointError::Chain);
    }
    if (!hasMore) {
        return MeterPoint::of(*chain);
    }
    const std::string_view part = takePart(rest, hasMore);
    if (part == "rig") {
        if (!chain->track) {
            return std::unexpected(MeterPointError::Rig);
        }
        return parseRigSuffix(*chain->track, rest, hasMore);
    }
    if ((part != "before" && part != "after") || !hasMore) {
        return std::unexpected(MeterPointError::InsideChain);
    }
    const std::optional<core::EffectId> effectId =
        parseUnsigned<core::EffectId>(takePart(rest, hasMore), 1, core::kMaxEffectId);
    if (!effectId || hasMore) {
        return std::unexpected(MeterPointError::InsideChain);
    }
    return part == "before" ? MeterPoint::before(*chain, *effectId)
                            : MeterPoint::after(*chain, *effectId);
}

std::string formatMeterPoint(const MeterPoint& point) {
    if (point.inside == MeterPoint::Inside::No) {
        if (point.effect != 0 || point.rig != 0 || point.block != 0) {
            return {};
        }
        return formatChainPlace(point.place());
    }
    const std::string_view side = point.inside == MeterPoint::Inside::Before ? "before" : "after";
    if (point.rig == 0) {
        if (point.effect == 0 || point.effect > core::kMaxEffectId || point.block != 0) {
            return {};
        }
        if (point.kind == MeterPoint::Kind::Track) {
            return std::format("track:{}:{}:{}", point.track, side, point.effect);
        }
        return std::format("{}:{}:{}", core::nameOf(point.place().bus), side, point.effect);
    }
    if (point.kind != MeterPoint::Kind::Track || point.effect != 0) {
        return {};
    }
    if (point.block == 0) {
        const std::string_view end = point.inside == MeterPoint::Inside::Before ? "in" : "out";
        return std::format("track:{}:rig:{}:{}", point.track, point.rig, end);
    }
    return std::format("track:{}:rig:{}:{}:{}", point.track, point.rig, side, point.block);
}

double spectrumCentre(std::size_t band) noexcept {
    return 1000.0 * std::exp2((static_cast<double>(band) - 17.0) / 3.0);
}

// ---- The analysis -----------------------------------------------------

// What the spectrum needs besides its frames, made at its first call: a
// Hann window, the tables of a complex FFT of half its length (which takes
// the even frames as the real part and the odd ones as the imaginary), and
// each band's share of each bin.
struct SpectrumTables {
    explicit SpectrumTables(std::size_t size, double rate)
        : window(size), reversed(size / 2), twiddles(size / 4), turns(size / 2 + 1),
          work(size / 2) {
        const std::size_t n = size;
        const std::size_t m = n / 2;
        double squares = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                                   static_cast<double>(n)));
            window[i] = static_cast<float>(w);
            squares += w * w;
        }
        const auto bits = static_cast<unsigned>(std::countr_zero(m));
        for (std::size_t i = 0; i < m; ++i) {
            std::size_t r = 0;
            for (unsigned b = 0; b < bits; ++b) {
                r |= ((i >> b) & 1U) << (bits - 1 - b);
            }
            reversed[i] = static_cast<std::uint32_t>(r);
        }
        for (std::size_t j = 0; j < m / 2; ++j) {
            twiddles[j] = std::polar(1.0, -2.0 * std::numbers::pi * static_cast<double>(j) /
                                              static_cast<double>(m));
        }
        for (std::size_t k = 0; k <= m; ++k) {
            turns[k] = std::polar(1.0, -2.0 * std::numbers::pi * static_cast<double>(k) /
                                           static_cast<double>(n));
        }
        // A sine of amplitude A sums to A squared over the bins of one side.
        scale = 4.0 / (static_cast<double>(n) * squares);
        // Bin k holds the frequencies within half a bin of k times the bin's
        // width; a band takes the share of each bin inside its edges.
        const double width = rate / static_cast<double>(n);
        for (std::size_t band = 0; band < kSpectrumBands; ++band) {
            const double low = spectrumCentre(band) * std::exp2(-1.0 / 6.0);
            const double high = spectrumCentre(band) * std::exp2(1.0 / 6.0);
            const auto first = static_cast<std::size_t>(std::max(0.0, std::floor(low / width)));
            const auto last = std::min(m, static_cast<std::size_t>(std::ceil(high / width)));
            for (std::size_t k = first; k <= last; ++k) {
                const double from = std::max(low, (static_cast<double>(k) - 0.5) * width);
                const double to = std::min(high, (static_cast<double>(k) + 0.5) * width);
                if (to > from) {
                    shares.push_back({.band = band, .bin = k, .share = (to - from) / width});
                }
            }
        }
    }

    // The power of each bin from 0 to n / 2 of `x` (n frames, oldest first),
    // windowed and scaled, into `into`.
    void powers(std::span<const float> x, std::span<double> into) {
        const std::size_t m = work.size();
        for (std::size_t i = 0; i < m; ++i) {
            const std::size_t at = reversed[i];
            work[i] = {static_cast<double>(x[2 * at] * window[2 * at]),
                       static_cast<double>(x[(2 * at) + 1] * window[(2 * at) + 1])};
        }
        for (std::size_t length = 2; length <= m; length <<= 1U) {
            const std::size_t half = length / 2;
            const std::size_t stride = m / length;
            for (std::size_t start = 0; start < m; start += length) {
                for (std::size_t k = 0; k < half; ++k) {
                    const std::complex<double> b = work[start + k + half] * twiddles[k * stride];
                    work[start + k + half] = work[start + k] - b;
                    work[start + k] += b;
                }
            }
        }
        // The even frames' spectrum and the odd frames', apart, then put
        // together as one of n real frames.
        for (std::size_t k = 0; k <= m; ++k) {
            const std::complex<double> z = work[k % m];
            const std::complex<double> mirrored = std::conj(work[(m - k) % m]);
            const std::complex<double> even = 0.5 * (z + mirrored);
            const std::complex<double> odd = std::complex<double>(0.0, -0.5) * (z - mirrored);
            into[k] = std::norm(even + (turns[k] * odd)) * scale;
        }
    }

    struct Share {
        std::size_t band = 0;
        std::size_t bin = 0;
        double share = 0.0;
    };

    std::vector<float> window;
    std::vector<std::uint32_t> reversed;
    std::vector<std::complex<double>> twiddles;
    std::vector<std::complex<double>> turns;
    std::vector<std::complex<double>> work;
    std::vector<Share> shares;
    std::vector<double> power;
    std::vector<float> frames; // the history, oldest first
    double scale = 1.0;
};

struct MeterAnalysis::Parts {
    explicit Parts(double sampleRate)
        : rate(sampleRate), loudness(sampleRate),
          stepFrames(std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(rate / 10.0)))),
          history(spectrumFrames(sampleRate), 0.0f) {}

    double rate;
    LoudnessMeter loudness;
    TruePeakMeter truePeak;
    float leftPeak = 0.0f;
    float rightPeak = 0.0f;
    float peakHeld = 0.0f;
    float truePeakHeld = 0.0f;
    // The correlation's 100 ms steps: the one under way and the last whole
    // ones, the oldest overwritten.
    std::size_t stepFrames;
    std::size_t inStep = 0;
    Products step{};
    std::array<Products, kCorrelationSteps> steps{};
    std::size_t wholeSteps = 0;
    // The sides' mean over the spectrum's frames, a ring: `at` the oldest.
    std::vector<float> history;
    std::size_t at = 0;
    std::uint64_t frames = 0;
    std::uint64_t dropped = 0;
    std::unique_ptr<SpectrumTables> tables;
    // A transient shaper's followers, run over the frames while set: its
    // values, one detector a side, and the extremes since the last reading.
    std::optional<FollowerSettings> listening;
    core::TransientSteps followSteps;
    std::array<core::TransientFollowers, 2> followers{};
    double fastest = 0.0; // power
    double slowest = 0.0;
    double deepest = 0.0; // the gain furthest from none, in dB
    double apart = 0.0;   // the difference of the followers then, or last

    // The followers moved on by one frame. The logarithm is only taken once a
    // ratio is out of the dead zone, where there is a gain to find.
    void follow(double l, double r) noexcept {
        const double link = listening->link / 100.0;
        const double pl = l * l;
        const double pr = r * r;
        const double both = std::max(pl, pr);
        double asked = 0.0;
        double apartNow = 0.0;
        for (std::size_t side = 0; side < 2; ++side) {
            const double own = side == 0 ? pl : pr;
            core::TransientFollowers& f = followers[side];
            core::advanceFollowers(f, followSteps, (link * both) + ((1.0 - link) * own));
            fastest = std::max(fastest, f.fast);
            slowest = std::max(slowest, f.slow);
            const double ratio =
                (f.fast + core::kTransientFloorPower) / (f.slow + core::kTransientFloorPower);
            if (ratio <= quiet && ratio >= 1.0 / quiet) {
                continue; // within the dead zone: no gain
            }
            const double difference = core::followersDifferenceDb(f);
            const double gain =
                core::transientGainDb(difference, listening->attack, listening->sustain);
            if (std::abs(gain) > std::abs(asked)) {
                asked = gain;
                apartNow = difference;
            }
        }
        if (std::abs(asked) > std::abs(deepest)) {
            deepest = asked;
            apart = apartNow;
        }
    }

    // The ratio of the followers that is the dead zone's edge.
    double quiet = std::pow(10.0, core::kTransientDeadDb / 10.0);

    [[nodiscard]] double correlation() const noexcept {
        Products sum{};
        std::size_t count = 0;
        if (wholeSteps == 0) {
            sum = step;
            count = inStep;
        } else {
            for (std::size_t s = 0; s < std::min(wholeSteps, kCorrelationSteps); ++s) {
                sum.ll += steps[s].ll;
                sum.rr += steps[s].rr;
                sum.lr += steps[s].lr;
                count += stepFrames;
            }
        }
        const double silent = kSilentSquare * static_cast<double>(count);
        if (count == 0 || sum.ll <= silent || sum.rr <= silent) {
            return 0.0;
        }
        return std::clamp(sum.lr / std::sqrt(sum.ll * sum.rr), -1.0, 1.0);
    }
};

MeterAnalysis::MeterAnalysis(double sampleRate) : parts_(std::make_unique<Parts>(sampleRate)) {}
MeterAnalysis::~MeterAnalysis() = default;

void MeterAnalysis::follow(const std::optional<FollowerSettings>& settings) {
    Parts& p = *parts_;
    if (settings == p.listening) {
        return;
    }
    p.listening = settings;
    if (settings) {
        p.followSteps = core::TransientSteps::at(settings->speed, p.rate);
    }
    p.fastest = p.slowest = p.deepest = p.apart = 0.0;
}
MeterAnalysis::MeterAnalysis(MeterAnalysis&&) noexcept = default;
MeterAnalysis& MeterAnalysis::operator=(MeterAnalysis&&) noexcept = default;

void MeterAnalysis::add(std::span<const float> interleaved) {
    Parts& p = *parts_;
    p.loudness.add(interleaved);
    p.truePeak.add(interleaved);
    const std::size_t frames = interleaved.size() / 2;
    float left = p.leftPeak;
    float right = p.rightPeak;
    Products step = p.step;
    const std::size_t size = p.history.size();
    for (std::size_t i = 0; i < frames; ++i) {
        const float l = interleaved[2 * i];
        const float r = interleaved[(2 * i) + 1];
        left = std::max(left, std::abs(l));
        right = std::max(right, std::abs(r));
        const auto dl = static_cast<double>(l);
        const auto dr = static_cast<double>(r);
        step.ll += dl * dl;
        step.rr += dr * dr;
        step.lr += dl * dr;
        if (p.listening) {
            p.follow(dl, dr);
        }
        if (++p.inStep == p.stepFrames) {
            p.steps[p.wholeSteps % kCorrelationSteps] = step;
            ++p.wholeSteps;
            step = {};
            p.inStep = 0;
        }
        p.history[p.at] = 0.5f * (l + r);
        p.at = p.at + 1 == size ? 0 : p.at + 1;
    }
    p.leftPeak = left;
    p.rightPeak = right;
    p.step = step;
    p.frames += frames;
}

void MeterAnalysis::missed(std::uint64_t frames) noexcept {
    parts_->dropped += frames;
}

MeterReading MeterAnalysis::take() noexcept {
    Parts& p = *parts_;
    const float peak = std::max(p.leftPeak, p.rightPeak);
    const float truePeak = std::max(p.truePeak.takePeak(), peak);
    p.peakHeld = std::max(p.peakHeld, peak);
    p.truePeakHeld = std::max(p.truePeakHeld, truePeak);
    MeterReading reading{.momentary = p.loudness.momentary(),
                         .shortTerm = p.loudness.shortTerm(),
                         .integrated = -kInfinity,
                         .peak = decibels(peak),
                         .leftPeak = decibels(p.leftPeak),
                         .rightPeak = decibels(p.rightPeak),
                         .truePeak = decibels(truePeak),
                         .peakHeld = decibels(p.peakHeld),
                         .truePeakHeld = decibels(p.truePeakHeld),
                         .correlation = p.correlation(),
                         .frames = p.frames,
                         .dropped = p.dropped,
                         .gainReduction = {},
                         .effects = 0,
                         .followers = {}};
    try {
        reading.integrated = p.loudness.integrated(); // it allocates its blocks
    } catch (...) {
        reading.integrated = -kInfinity;
    }
    p.leftPeak = p.rightPeak = 0.0f;
    if (p.listening) {
        reading.followers = {
            .listening = true,
            .fast = core::followerDb(p.fastest),
            .slow = core::followerDb(p.slowest),
            .gain = p.deepest,
            .difference = p.deepest != 0.0 ? p.apart : core::followersDifferenceDb(p.followers[0])};
        p.fastest = p.slowest = p.deepest = p.apart = 0.0;
    }
    return reading;
}

void MeterAnalysis::spectrum(std::span<float, kSpectrumBands> bands) {
    Parts& p = *parts_;
    const std::size_t n = p.history.size();
    if (!p.tables) {
        p.tables = std::make_unique<SpectrumTables>(n, p.rate);
        p.tables->power.resize((n / 2) + 1);
        p.tables->frames.resize(n);
    }
    SpectrumTables& t = *p.tables;
    // The history from its oldest frame.
    std::copy(p.history.begin() + static_cast<std::ptrdiff_t>(p.at), p.history.end(),
              t.frames.begin());
    std::copy_n(p.history.begin(), p.at, t.frames.begin() + static_cast<std::ptrdiff_t>(n - p.at));
    t.powers(t.frames, t.power);
    std::array<double, kSpectrumBands> sums{};
    for (const SpectrumTables::Share& share : t.shares) {
        sums[share.band] += t.power[share.bin] * share.share;
    }
    for (std::size_t band = 0; band < kSpectrumBands; ++band) {
        bands[band] = sums[band] > 0.0 ? static_cast<float>(10.0 * std::log10(sums[band]))
                                       : -std::numeric_limits<float>::infinity();
    }
}

// ---- The taps ---------------------------------------------------------

namespace detail {

MeterTaps::MeterTaps(double sampleRate, std::size_t maxBlockFrames)
    : rate_(sampleRate),
      capacity_(
          std::bit_ceil(std::max(static_cast<std::size_t>(sampleRate * 0.15), 2 * maxBlockFrames))),
      blockFrames_(maxBlockFrames) {}

namespace {

// A point as a key holds it, the effect or the rig and the block it listens
// around aside: its kind in the low four bits of a byte, where in its chain or
// its rig in the next two.
constexpr std::uint64_t kInsideShift = 4;

MeterPoint pointFrom(std::uint64_t key, core::EffectId effect, core::RigId rig,
                     core::RigBlockId block) noexcept {
    const auto byte = static_cast<std::uint8_t>((key >> 32U) & 0xFFU);
    MeterPoint point;
    point.kind = static_cast<MeterPoint::Kind>(byte & 0x0FU);
    point.inside = static_cast<MeterPoint::Inside>((byte >> kInsideShift) & 0x03U);
    point.track = static_cast<std::size_t>(key & 0xFFFF'FFFFU);
    if (point.inside != MeterPoint::Inside::No) {
        point.effect = effect;
        point.rig = rig;
        point.block = block;
    }
    return point;
}

} // namespace

std::uint64_t MeterTaps::key(MeterPoint point, std::uint32_t generation) noexcept {
    const auto kind = static_cast<std::uint64_t>(point.kind) |
                      (static_cast<std::uint64_t>(point.inside) << kInsideShift);
    const auto track = static_cast<std::uint64_t>(point.track & 0xFFFF'FFFFU);
    // A generation of 24 bits that skips 0, so that a key is never 0.
    const std::uint64_t turn = (generation & 0xFF'FFFFU) == 0 ? 1 : (generation & 0xFF'FFFFU);
    return (turn << 40U) | (kind << 32U) | track;
}

std::optional<Meter> MeterTaps::meter(const std::shared_ptr<MeterTaps>& taps, MeterPoint point) {
    for (std::size_t t = 0; t < kMeterTaps; ++t) {
        bool free = false;
        if (!taps->claimed_[t].compare_exchange_strong(free, true, std::memory_order_acq_rel)) {
            continue;
        }
        if (!taps->taps_[t]) {
            taps->taps_[t] = std::make_unique<Tap>(taps->capacity_);
        }
        // Asked for before the tap's bit is set, so that the audio thread
        // never sees the bit without the point.
        Tap& tap = *taps->taps_[t];
        if (point.inside != MeterPoint::Inside::No && tap.insideLeft.empty()) {
            // Made once and never moved: a block of the audio thread's may
            // still be copying into them for a meter gone before.
            tap.insideLeft.assign(taps->blockFrames_, 0.0f);
            tap.insideRight.assign(taps->blockFrames_, 0.0f);
        }
        tap.effect.store(point.effect, std::memory_order_relaxed);
        tap.rig.store(point.rig, std::memory_order_relaxed);
        tap.block.store(point.block, std::memory_order_relaxed);
        ++tap.generation;
        const std::uint64_t want = key(point, tap.generation);
        const std::size_t dropped = tap.ring.dropped();
        tap.want.store(want, std::memory_order_release);
        taps->reading_.fetch_or(1U << t, std::memory_order_acq_rel);
        return Meter(taps, t, point, taps->rate_, want, dropped);
    }
    return std::nullopt;
}

void MeterTaps::release(std::size_t t) noexcept {
    taps_[t]->want.store(0, std::memory_order_release);
    reading_.fetch_and(~(1U << t), std::memory_order_acq_rel);
    // What it left unread would keep the next meter's first frames out; at
    // most a block written after this is left, which that meter skips.
    taps_[t]->ring.clear();
    claimed_[t].store(false, std::memory_order_release);
}

MeterTaps::Block MeterTaps::begin() noexcept {
    Block block;
    const std::uint32_t reading = reading_.load(std::memory_order_acquire);
    if (reading == 0) {
        return block;
    }
    block.taps_ = this;
    for (std::uint32_t left = reading; left != 0; left &= left - 1) {
        const auto t = static_cast<std::size_t>(std::countr_zero(left));
        Tap& tap = *taps_[t];
        const std::uint64_t want = tap.want.load(std::memory_order_acquire);
        if (want == 0) {
            continue; // let go meanwhile
        }
        if (want != tap.served) {
            // A meter that has just taken the tap: its frames start here.
            tap.served = want;
            tap.point = pointOf(want);
            tap.inside = pointFrom(want, tap.effect.load(std::memory_order_relaxed),
                                   tap.rig.load(std::memory_order_relaxed),
                                   tap.block.load(std::memory_order_relaxed));
            tap.since.store(tap.ring.written(), std::memory_order_relaxed);
            for (std::array<std::atomic<float>, kMeteredBands>& effect : tap.reduction) {
                for (std::atomic<float>& reduction : effect) {
                    reduction.store(0.0f, std::memory_order_relaxed);
                }
            }
            for (std::atomic<core::RigBlockId>& named : tap.blocks) {
                named.store(0, std::memory_order_relaxed);
            }
            tap.serving.store(want, std::memory_order_release);
        }
        block.reading_ |= 1U << t;
        if (tap.inside.inside != MeterPoint::Inside::No) {
            block.inside_ |= 1U << t;
        }
    }
    return block;
}

namespace {

// The deepest of what `deepest` holds since the meter last read it and
// `reduction`: the reader only ever puts 0 back, so this gives up after at
// most one more try. Released, so that a reader that takes it sees the
// identifier stored before it.
void raise(std::atomic<float>& deepest, float reduction) noexcept {
    float held = deepest.load(std::memory_order_relaxed);
    while (reduction > held &&
           !deepest.compare_exchange_strong(held, reduction, std::memory_order_release,
                                            std::memory_order_relaxed)) {
    }
}

} // namespace

void MeterTaps::Block::hookOnRig(Tap& tap, Rig* rig) noexcept {
    tap.hookedRig = nullptr;
    if (rig == nullptr) {
        return; // a rig the track does not play: silence
    }
    tap.link = {.effect = 0,
                .after = tap.inside.inside == MeterPoint::Inside::After,
                .left = std::span(tap.insideLeft),
                .right = std::span(tap.insideRight),
                .frames = 0,
                .next = nullptr};
    if (rig->tap(tap.link, tap.inside.block)) {
        tap.hookedRig = rig;
    }
}

void MeterTaps::Block::takeReductions(Tap& tap) noexcept {
    const Rig& rig = *tap.hookedRig;
    const std::size_t blocks = std::min(rig.blockIds().size(), kMeteredEffects);
    for (std::size_t e = 0; e < blocks; ++e) {
        const core::RigBlockId id = rig.blockIds()[e];
        if (tap.blocks[e].load(std::memory_order_relaxed) != id) {
            for (std::atomic<float>& reduction : tap.reduction[e]) {
                reduction.store(0.0f, std::memory_order_relaxed);
            }
            tap.blocks[e].store(id, std::memory_order_release);
        }
        const std::size_t bands = std::min(rig.bands(e), kMeteredBands);
        for (std::size_t b = 0; b < bands; ++b) {
            raise(tap.reduction[e][b], rig.reductions()[e][b]);
        }
        tap.bands[e].store(bands, std::memory_order_relaxed);
    }
    tap.effects.store(blocks, std::memory_order_relaxed);
}

void MeterTaps::Block::hookOn(Tap& tap, const ChainFound& found) noexcept {
    tap.hooked = nullptr;
    if (found.chain == nullptr || tap.inside.effect == 0) {
        return;
    }
    const auto at = std::ranges::find(found.ids, tap.inside.effect);
    const auto place = static_cast<std::size_t>(at - found.ids.begin());
    if (at == found.ids.end() || place >= found.chain->size()) {
        return; // not in the chain the song plays: silence
    }
    tap.link = {.effect = place,
                .after = tap.inside.inside == MeterPoint::Inside::After,
                .left = std::span(tap.insideLeft),
                .right = std::span(tap.insideRight),
                .frames = 0,
                .next = nullptr};
    found.chain->tap(&tap.link);
    tap.hooked = found.chain;
}

void MeterTaps::Block::feed(MeterPoint point, std::span<const float> left,
                            std::span<const float> right, const EffectChain& chain) noexcept {
    const std::uint64_t key = pointOf(MeterTaps::key(point, 1));
    for (std::uint32_t rest = reading_; rest != 0; rest &= rest - 1) {
        const auto t = static_cast<std::size_t>(std::countr_zero(rest));
        Tap& tap = *taps_->taps_[t];
        if (tap.point != key) {
            continue;
        }
        tap.ring.writeFrames(left, right, left.size());
        const std::size_t effects = std::min(chain.size(), kMeteredEffects);
        for (std::size_t e = 0; e < effects; ++e) {
            const std::size_t bands = std::min(chain.bands(e), kMeteredBands);
            for (std::size_t b = 0; b < bands; ++b) {
                raise(tap.reduction[e][b], chain.bandReduction(e, b));
            }
            tap.bands[e].store(bands, std::memory_order_relaxed);
        }
        tap.effects.store(effects, std::memory_order_relaxed);
        fed_ |= 1U << t;
    }
}

void MeterTaps::Block::end(std::size_t frames) noexcept {
    for (std::uint32_t rest = inside_; rest != 0; rest &= rest - 1) {
        const auto t = static_cast<std::size_t>(std::countr_zero(rest));
        Tap& tap = *taps_->taps_[t];
        std::size_t copied = 0;
        const bool rigs = tap.hookedRig != nullptr && tap.link.after && tap.inside.block == 0;
        if (rigs) {
            takeReductions(tap);
        }
        if (tap.hooked != nullptr || tap.hookedRig != nullptr) {
            if (tap.hooked != nullptr) {
                tap.hooked->untap();
            } else {
                tap.hookedRig->untap();
            }
            tap.hooked = nullptr;
            tap.hookedRig = nullptr;
            copied = std::min(tap.link.frames, frames);
            tap.ring.writeFrames(std::span(tap.insideLeft).first(copied),
                                 std::span(tap.insideRight).first(copied), copied);
        }
        if (copied < frames) {
            tap.ring.writeFrames({}, {}, frames - copied);
        }
        if (!rigs) {
            tap.effects.store(0, std::memory_order_relaxed);
        }
        fed_ |= 1U << t;
    }
    for (std::uint32_t rest = reading_ & ~fed_; rest != 0; rest &= rest - 1) {
        const auto t = static_cast<std::size_t>(std::countr_zero(rest));
        Tap& tap = *taps_->taps_[t];
        tap.ring.writeFrames({}, {}, frames);
        tap.effects.store(0, std::memory_order_relaxed);
    }
}

} // namespace detail

// ---- A meter ----------------------------------------------------------

Meter::Meter(std::shared_ptr<detail::MeterTaps> taps, std::size_t tap, MeterPoint point,
             double sampleRate, std::uint64_t want, std::size_t dropped)
    : taps_(std::move(taps)), tap_(tap), point_(point),
      analysis_(std::make_unique<MeterAnalysis>(sampleRate)), want_(want), dropped_(dropped) {}

Meter::~Meter() {
    if (taps_) {
        taps_->release(tap_);
    }
}

Meter::Meter(Meter&& other) noexcept
    : taps_(std::move(other.taps_)), tap_(other.tap_), point_(other.point_),
      analysis_(std::move(other.analysis_)), want_(other.want_), dropped_(other.dropped_),
      served_(other.served_) {}

Meter& Meter::operator=(Meter&& other) noexcept {
    if (this != &other) {
        if (taps_) {
            taps_->release(tap_);
        }
        taps_ = std::move(other.taps_);
        tap_ = other.tap_;
        point_ = other.point_;
        analysis_ = std::move(other.analysis_);
        want_ = other.want_;
        dropped_ = other.dropped_;
        served_ = other.served_;
    }
    return *this;
}

MeterReading Meter::read() {
    detail::MeterTaps::Tap& tap = taps_->tap(tap_);
    if (!served_) {
        if (tap.serving.load(std::memory_order_acquire) != want_) {
            return analysis_->take(); // the audio thread has not begun yet
        }
        served_ = true;
        tap.ring.skipTo(tap.since.load(std::memory_order_relaxed));
    }
    std::array<float, 2 * kReadFrames> frames{};
    for (;;) {
        const std::size_t got = tap.ring.read(frames);
        if (got == 0) {
            break;
        }
        analysis_->add(std::span(frames).first(got));
    }
    const std::size_t dropped = tap.ring.dropped();
    analysis_->missed((dropped - dropped_) / 2);
    dropped_ = dropped;
    MeterReading reading = analysis_->take();
    reading.effects = tap.effects.load(std::memory_order_relaxed);
    for (std::size_t e = 0; e < reading.effects; ++e) {
        const core::RigBlockId block = tap.blocks[e].load(std::memory_order_acquire);
        reading.bands[e] = tap.bands[e].load(std::memory_order_relaxed);
        float deepest = 0.0f;
        for (std::size_t b = 0; b < reading.bands[e]; ++b) {
            const float taken = tap.reduction[e][b].exchange(0.0f, std::memory_order_acquire);
            reading.bandReduction[e][b] = taken;
            deepest = std::max(deepest, taken);
        }
        reading.blocks[e] = block;
        if (tap.blocks[e].load(std::memory_order_relaxed) != block) {
            // Another block took the place meanwhile: whose it was is not
            // known, so it is nobody's.
            reading.bandReduction[e] = {};
            deepest = 0.0f;
        }
        reading.gainReduction[e] = deepest;
    }
    return reading;
}

void Meter::spectrum(std::span<float, kSpectrumBands> bands) {
    analysis_->spectrum(bands);
}

void Meter::follow(const std::optional<FollowerSettings>& settings) {
    analysis_->follow(settings);
}

} // namespace ghostnote::audio
