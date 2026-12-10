// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation effect (ADR-0344): its values made into the core's settings,
// one voicing a style, and the sound left as it came, bit for bit, when it is
// all dry.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"
#include "saturation_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using P = core::SaturationParameter;

// Frames over which a value that moves glides (the grid of ADR-0342's
// changes), and over which the sound crosses between the core and the dry
// frames left as they came.
constexpr auto kGlide = static_cast<std::size_t>(kGlideFrames);
constexpr std::size_t kFade = 64;

double gainOf(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

// How each style bends the sound: its curve, its bias and the filters around
// the curve. The emphasis (a shelf before the curve, undone after) decides
// which band drives it hardest.
struct Voicing {
    Curve curve = Curve::Soft;
    double drive = 1.0; // on the drive set: how readily it saturates
    double bias = 0.0;
    double lowShelf = 1.0;
    double highShelf = 1.0;
    double highLoss = 0.0;
    double bumpGain = 1.0;
};

constexpr std::array<Voicing, 7> kVoicings{{
    // Tube: soft and biased, so that the second harmonic comes first.
    {.curve = Curve::Soft, .bias = 0.6},
    // Tape: gentler, the highs emphasised into the curve, then a tape's high
    // loss and the head's bump in the lows.
    {.curve = Curve::Soft, .drive = 0.5, .highShelf = 2.0, .highLoss = 16000.0, .bumpGain = 1.41},
    // Warm: the lows driven most, a little bias, the top softened.
    {.curve = Curve::Soft, .bias = 0.2, .lowShelf = 2.0, .highLoss = 12000.0},
    // Clip: hard and symmetric, odd harmonics.
    {.curve = Curve::Hard},
    // Fuzz: the fuzz pedal's own settings (ADR-0411), taken from it.
    {.curve = Curve::Hard},
    // Fold: a sine, so that full scale at 0 dB reaches its top and anything
    // driven past it folds back; symmetric, odd harmonics reaching far up.
    {.curve = Curve::Fold, .drive = std::numbers::pi / 2.0},
    // Crush: a staircase whose steps the drive sets (crushBits()).
    {.curve = Curve::Steps},
}};
static_assert(kVoicings.size() == core::kEnumCount<core::SaturationStyle>);

constexpr double kCleanShelf = 0.25; // -12 dB into the curve, for the band kept clean
constexpr double kBumpFrequency = 70.0;

// The crush's bits for a drive of `driveDb`: 16 at 0 dB down to 2 at 48 dB,
// a bit fewer every 3.4 dB.
constexpr double kMostBits = 16.0;
constexpr double kFewestBits = 2.0;
constexpr double kMostDriveDb = 48.0;
double crushBits(double driveDb) noexcept {
    const double share = std::clamp(driveDb / kMostDriveDb, 0.0, 1.0);
    return kMostBits - ((kMostBits - kFewestBits) * share);
}

// The most a crush's level match raises it above what its steps alone give:
// with few bits a quiet sound rounds to almost nothing, and matching that
// would shout.
constexpr double kMostCrushLift = 4.0;

// The most a fuzz's level match raises it, as the pedal's (ADR-0411).
constexpr double kFuzzMostMakeup = 16.0;

} // namespace

SaturationSettings saturationSettings(std::span<const double> values, bool exporting) noexcept {
    const auto style = static_cast<std::size_t>(values[P::kStyle]);
    const auto named = static_cast<core::SaturationStyle>(std::min(style, kVoicings.size() - 1));
    const Voicing& voicing = kVoicings[static_cast<std::size_t>(named)];
    const bool match = values[P::kMatch] != 0.0;
    SaturationSettings settings;
    if (named == core::SaturationStyle::Fuzz) {
        // The pedal's voicing: its curve, push, starved bias, cut and roll-off
        // (ADR-0411), at its default starve and tone, its level matched as
        // the pedal matches it.
        std::array<double, core::DrivePedalParameter::kStarve + 1> pedal{};
        pedal[core::DrivePedalParameter::kDrive] = values[P::kDrive];
        settings = drivePedalSettings(core::EffectKind::Fuzz, pedal, exporting);
    } else {
        settings.curve = voicing.curve;
        settings.drive = gainOf(values[P::kDrive]) * voicing.drive;
        settings.bias = voicing.bias;
        settings.highLoss = voicing.highLoss;
        settings.bumpGain = voicing.bumpGain;
        settings.bumpFrequency = kBumpFrequency;
    }
    const bool crush = named == core::SaturationStyle::Crush;
    double dbPerDriveDb = 1.0; // how the gain into the curve follows the drive in dB
    if (crush) {
        // The drive sets how many steps full scale holds, 2^(bits - 1) each
        // way; the makeup brings a step back to its size, then matches, at
        // most kMostCrushLift times that.
        settings.drive = std::exp2(crushBits(values[P::kDrive]) - 1.0);
        dbPerDriveDb = -(kMostBits - kFewestBits) / kMostDriveDb * 20.0 * std::log10(2.0);
    }
    settings.matched = match;
    settings.perDrive = crush;
    settings.mostLift = crush ? kMostCrushLift : 0.0;
    settings.mostMakeup = named == core::SaturationStyle::Fuzz ? kFuzzMostMakeup : 0.0;
    settings.makeup = 1.0;
    settings.makeup = makeupAt(settings, settings.drive);
    settings.lowShelf = voicing.lowShelf;
    settings.highShelf = voicing.highShelf;
    const auto clean = static_cast<core::SaturationClean>(static_cast<int>(values[P::kClean]));
    if (clean == core::SaturationClean::Lows) {
        settings.lowShelf *= kCleanShelf;
    } else if (clean == core::SaturationClean::Highs) {
        settings.highShelf *= kCleanShelf;
    }
    settings.tone = values[P::kTone] / 100.0;
    settings.mix = values[P::kMix] / 100.0;
    settings.output = gainOf(values[P::kOutput]);
    // The cuts and the dynamics (ADR-0425), on the shaped sound only.
    settings.wetLowCut = values[P::kLowCut];
    settings.wetHighCut = values[P::kHighCut] < P::kNoHighCut ? values[P::kHighCut] : 0.0;
    settings.dynamics = values[P::kDynamics] / 100.0 * dbPerDriveDb;
    const bool four = static_cast<core::Oversampling>(static_cast<int>(values[P::kOversampling])) ==
                      core::Oversampling::FourTimes;
    // An export takes the time to raise the rate four times.
    settings.factor = four || exporting ? 4 : 2;
    return settings;
}

namespace {

// The values of band `band` (0 the lows, 2 the highs; ADR-0425): the
// saturation's own, its drive and style the band's.
std::array<double, P::kCount> bandValues(std::span<const double> values,
                                         std::size_t band) noexcept {
    std::array<double, P::kCount> out{};
    std::copy_n(values.begin(), out.size(), out.begin());
    out[P::kDrive] = values[band == 0 ? P::kLowDrive : P::kHighDrive];
    out[P::kStyle] = values[band == 0 ? P::kLowStyle : P::kHighStyle];
    return out;
}

// A split's tan(pi f / rate), kept where its filters work (ADR-0389).
double splitTan(double frequency, double rate) noexcept {
    constexpr double kHighestShare = 0.45;
    const double f = std::clamp(frequency, kLowestCrossover, kHighestShare * rate);
    return std::tan(std::numbers::pi * f / rate);
}

// One side's splits, as the multiband dynamics' (ADR-0389): the lows below
// the low split, the rest split again at the high one, and the lows through
// the high split's allpass, so that the three add up flat.
struct Splits {
    CrossoverState low;
    CrossoverState high;
    CutState lowsAllpass;

    // `x` into `bands`: with three, the lows, the middle and the highs; with
    // two, the lows and the rest.
    void run(const Cut& lowCut, const Cut& highCut, bool three, float x,
             std::array<float, 3>& bands) noexcept {
        float lows = 0.0f;
        float rest = 0.0f;
        low.run(lowCut, x, lows, rest);
        if (three) {
            high.run(highCut, rest, bands[1], bands[2]);
            bands[0] = lowsAllpass.allpass(highCut, lows);
        } else {
            bands[0] = lows;
            bands[1] = rest;
        }
    }
};

class Saturation final : public EffectProcessor {
public:
    Saturation(const core::Effect& effect, double sampleRate, bool exporting)
        : EffectProcessor(effect), rate_(sampleRate), core_(sampleRate, 4),
          exporting_(exporting) {
        // The bands' cores, for a saturation only: made now, since its bands
        // may change while it plays, and never on the audio thread.
        if (kind() == core::EffectKind::Saturation) {
            lowCore_ = std::make_unique<SaturationCore>(sampleRate, 4);
            highCore_ = std::make_unique<SaturationCore>(sampleRate, 4);
        }
        start();
    }

    void forExport() noexcept override {
        exporting_ = true;
        start();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        const std::size_t glide = first_ || snap ? 0 : kGlide;
        if (kind() != core::EffectKind::Saturation) {
            const SaturationSettings settings = drivePedalSettings(kind(), values, exporting_);
            core_.set(settings, glide);
            wantDirect_ = settings.mix == 0.0;
            gainTo_ = static_cast<float>(settings.output);
            return;
        }
        const SaturationSettings settings = saturationSettings(values, exporting_);
        core_.set(settings, glide);
        wantDirect_ = settings.mix == 0.0 && !core::saturationSilences(values);
        gainTo_ = static_cast<float>(settings.output);
        takeBands(values, glide);
    }

    [[nodiscard]] bool changes() const noexcept override {
        return !direct_ || wantDirect_ != direct_ || fade_ > 0 || gain_ != 1.0f || gainTo_ != 1.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        if (direct_ && wantDirect_) {
            return 0;
        }
        std::int64_t tail = core_.tailFrames();
        if (bands_ > 1) {
            tail = std::max(tail, lowCore_->tailFrames());
            if (bands_ == 3) {
                tail = std::max(tail, highCore_->tailFrames());
            }
            tail += splitTail_;
        }
        return tail;
    }

    // The core's latency at 0 Hz to the nearest frame (4 at 2x, 5 at 4x at
    // 44.1 and 48 kHz); every band's core is as late, the splits not at all.
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return direct_ ? 0 : std::llround(core_.latency());
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        // Into the dry frames once the mix has glided to 0; out of them, from
        // a reset core, as soon as it leaves 0: either way crossing over
        // kFade frames, the core's filters being a few frames late.
        if (wantDirect_ != direct_ && fade_ == 0 && (!wantDirect_ || settled())) {
            direct_ = wantDirect_;
            fade_ = kFade;
            if (!direct_) {
                resetCores();
            }
        }
        const std::size_t m = std::min(fade_, left.size());
        if (m > 0) {
            const bool stereo = !right.empty();
            std::copy_n(left.begin(), m, dryLeft_.begin());
            if (stereo) {
                std::copy_n(right.begin(), m, dryRight_.begin());
            }
            run(direct_ ? left.first(m) : left, direct_ && stereo ? right.first(m) : right);
            const std::size_t done = kFade - fade_;
            const auto blend = [&](std::span<float> frames, const std::array<float, kFade>& dry) {
                for (std::size_t i = 0; i < m; ++i) {
                    const float t = static_cast<float>(done + i + 1) / static_cast<float>(kFade);
                    const float coreShare = direct_ ? 1.0f - t : t;
                    frames[i] = (frames[i] * coreShare) + (dry[i] * gain_ * (1.0f - coreShare));
                }
            };
            blend(left, dryLeft_);
            if (stereo) {
                blend(right, dryRight_);
            }
            fade_ -= m;
            if (direct_) {
                directGain(left.subspan(m), right.empty() ? right : right.subspan(m));
            }
            return;
        }
        if (direct_) {
            directGain(left, right);
            return;
        }
        run(left, right);
    }

    void clear() noexcept override {
        resetCores();
        fade_ = 0;
        direct_ = wantDirect_;
    }

private:
    static constexpr std::size_t kPiece = 128; // frames split into bands at a time

    // Stands at the values it was given, at once.
    void start() noexcept {
        first_ = true;
        takeFirst();
        direct_ = wantDirect_;
        gain_ = gainTo_;
        first_ = false;
    }

    // The bands of `values` (ADR-0425): how many, their cores' settings, the
    // splits and which are heard. A band that starts to be heard starts from
    // a reset state, at once; the splits and what is heard glide.
    void takeBands(std::span<const double> values, std::size_t glide) noexcept {
        const std::size_t bands = core::saturationBands(values);
        const bool snap = glide == 0;
        if (bands > 1) {
            const bool split = bands_ == 1;
            const bool startLow = split || snap;
            const bool startHigh = bands == 3 && (bands_ < 3 || snap);
            lowCore_->set(saturationSettings(bandValues(values, 0), exporting_),
                          startLow ? 0 : glide);
            if (bands == 3) {
                highCore_->set(saturationSettings(bandValues(values, 2), exporting_),
                               startHigh ? 0 : glide);
            }
            lowTan_.retune(splitTan(values[P::kLowSplit], rate_), split || snap);
            highTan_.retune(splitTan(values[P::kHighSplit], rate_), split || snap);
            if (split && !first_) {
                lowCore_->reset();
                splits_ = {};
            }
            if (bands_ < 3 && bands == 3 && !first_) {
                highCore_->reset();
                for (Splits& side : splits_) {
                    side.high = {};
                    side.lowsAllpass = {};
                }
            }
            splitTail_ = crossoverTail(std::max(kLowestCrossover, values[P::kLowSplit]), rate_);
        } else {
            splitTail_ = 0;
        }
        bands_ = bands;
        // Which bands are heard: the one soloed, if it has it, or those not
        // muted; muting and soloing glide.
        const auto solo = static_cast<std::size_t>(values[P::kSolo]);
        const bool soloed = solo != 0 && solo <= bands;
        const std::array<double, 3> mutes{values[P::kLowMute], values[P::kMidMute],
                                          values[P::kHighMute]};
        for (std::size_t band = 0; band < heard_.size(); ++band) {
            const bool heard = soloed ? solo == band + 1 : mutes[band] == 0.0;
            heard_[band].retune(heard ? 1.0 : 0.0, snap);
        }
    }

    // Whether every core in use stands where its values put it.
    [[nodiscard]] bool settled() const noexcept {
        return core_.settled() && (bands_ < 2 || lowCore_->settled()) &&
               (bands_ < 3 || highCore_->settled());
    }

    void resetCores() noexcept {
        core_.reset();
        if (lowCore_) {
            lowCore_->reset();
            highCore_->reset();
        }
        splits_ = {};
    }

    // `left` and `right` through the core, or split into bands, each through
    // its own core, and added up again as each is heard.
    void run(std::span<float> left, std::span<float> right) noexcept {
        if (bands_ == 1) {
            core_.process(left, right);
            return;
        }
        const bool stereo = !right.empty();
        const bool three = bands_ == 3;
        for (std::size_t at = 0; at < left.size(); at += kPiece) {
            const std::size_t n = std::min(kPiece, left.size() - at);
            const std::span<float> l = left.subspan(at, n);
            const std::span<float> r = stereo ? right.subspan(at, n) : right;
            // The splits, retuned a frame at a time while they glide: the
            // middle band left in place.
            Cut lowCut = Cut::at(static_cast<double>(lowTan_.now));
            Cut highCut = Cut::at(static_cast<double>(highTan_.now));
            for (std::size_t i = 0; i < n; ++i) {
                if (lowTan_.gliding()) {
                    lowCut = Cut::at(static_cast<double>(lowTan_.next()));
                }
                if (highTan_.gliding()) {
                    highCut = Cut::at(static_cast<double>(highTan_.next()));
                }
                std::array<float, 3> bands{};
                splits_[0].run(lowCut, highCut, three, l[i], bands);
                lowLeft_[i] = bands[0];
                l[i] = bands[1];
                highLeft_[i] = bands[2];
                if (stereo) {
                    splits_[1].run(lowCut, highCut, three, r[i], bands);
                    lowRight_[i] = bands[0];
                    r[i] = bands[1];
                    highRight_[i] = bands[2];
                }
            }
            const auto first = [n](std::array<float, kPiece>& frames) {
                return std::span<float>(frames).first(n);
            };
            lowCore_->process(first(lowLeft_), stereo ? first(lowRight_) : std::span<float>());
            core_.process(l, r);
            if (three) {
                highCore_->process(first(highLeft_),
                                   stereo ? first(highRight_) : std::span<float>());
            }
            for (std::size_t i = 0; i < n; ++i) {
                const float low = heard_[0].next();
                const float mid = heard_[1].next();
                const float high = three ? heard_[2].next() : 0.0f;
                l[i] = (low * lowLeft_[i]) + (mid * l[i]) + (high * highLeft_[i]);
                if (stereo) {
                    r[i] = (low * lowRight_[i]) + (mid * r[i]) + (high * highRight_[i]);
                }
            }
        }
    }

    // The output gain alone, gliding over the block when it moved.
    void directGain(std::span<float> left, std::span<float> right) noexcept {
        const float from = gain_;
        const float to = gainTo_;
        gain_ = to;
        if (from == to) {
            if (to != 1.0f) {
                for (float& s : left) {
                    s *= to;
                }
                for (float& s : right) {
                    s *= to;
                }
            }
            return;
        }
        const std::size_t n = left.size();
        for (std::size_t i = 0; i < n; ++i) {
            const float g =
                from + ((to - from) * static_cast<float>(i + 1) / static_cast<float>(n));
            left[i] *= g;
            if (!right.empty()) {
                right[i] *= g;
            }
        }
    }

    double rate_;
    SaturationCore core_; // the whole sound's, or the middle band's
    std::unique_ptr<SaturationCore> lowCore_;
    std::unique_ptr<SaturationCore> highCore_;
    bool exporting_;
    bool first_ = true;
    bool wantDirect_ = false; // all dry, as last taken
    bool direct_ = false;     // the frames left as they came, gained
    std::size_t fade_ = 0;    // frames of a crossing still to come
    float gain_ = 1.0f;       // the output gain on dry frames, as it stands
    float gainTo_ = 1.0f;     // and where it goes
    std::array<float, kFade> dryLeft_{};
    std::array<float, kFade> dryRight_{};
    // The bands (ADR-0425).
    std::size_t bands_ = 1;
    Glide lowTan_;
    Glide highTan_;
    std::array<Glide, 3> heard_{}; // each band's share heard, 0 or 1
    std::array<Splits, 2> splits_{};
    std::int64_t splitTail_ = 0;
    std::array<float, kPiece> lowLeft_{};
    std::array<float, kPiece> lowRight_{};
    std::array<float, kPiece> highLeft_{};
    std::array<float, kPiece> highRight_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeSaturation(const core::Effect& effect, double sampleRate,
                                                bool exporting) {
    return std::make_unique<Saturation>(effect, sampleRate, exporting);
}

std::unique_ptr<EffectProcessor> makeDrivePedal(const core::Effect& effect, double sampleRate,
                                                bool exporting) {
    return std::make_unique<Saturation>(effect, sampleRate, exporting);
}

} // namespace ghostnote::audio::detail
