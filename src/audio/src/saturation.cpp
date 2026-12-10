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

class Saturation final : public EffectProcessor {
public:
    Saturation(const core::Effect& effect, double sampleRate, bool exporting)
        : EffectProcessor(effect), core_(sampleRate, 4), exporting_(exporting) {
        start();
    }

    void forExport() noexcept override {
        exporting_ = true;
        start();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        const SaturationSettings settings = kind() == core::EffectKind::Saturation
                                                ? saturationSettings(values, exporting_)
                                                : drivePedalSettings(kind(), values, exporting_);
        core_.set(settings, first_ || snap ? 0 : kGlide);
        wantDirect_ = settings.mix == 0.0;
        gainTo_ = static_cast<float>(settings.output);
    }

    [[nodiscard]] bool changes() const noexcept override {
        return !direct_ || wantDirect_ != direct_ || fade_ > 0 || gain_ != 1.0f || gainTo_ != 1.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        return direct_ && wantDirect_ ? 0 : core_.tailFrames();
    }

    // The core's latency at 0 Hz to the nearest frame (4 at 2x, 5 at 4x at
    // 44.1 and 48 kHz).
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return direct_ ? 0 : std::llround(core_.latency());
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        // Into the dry frames once the mix has glided to 0; out of them, from
        // a reset core, as soon as it leaves 0: either way crossing over
        // kFade frames, the core's filters being a few frames late.
        if (wantDirect_ != direct_ && fade_ == 0 && (!wantDirect_ || core_.settled())) {
            direct_ = wantDirect_;
            fade_ = kFade;
            if (!direct_) {
                core_.reset();
            }
        }
        const std::size_t m = std::min(fade_, left.size());
        if (m > 0) {
            const bool stereo = !right.empty();
            std::copy_n(left.begin(), m, dryLeft_.begin());
            if (stereo) {
                std::copy_n(right.begin(), m, dryRight_.begin());
            }
            core_.process(direct_ ? left.first(m) : left,
                          direct_ && stereo ? right.first(m) : right);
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
        core_.process(left, right);
    }

    void clear() noexcept override {
        core_.reset();
        fade_ = 0;
        direct_ = wantDirect_;
    }

private:
    // Stands at the values it was given, at once.
    void start() noexcept {
        first_ = true;
        takeFirst();
        direct_ = wantDirect_;
        gain_ = gainTo_;
        first_ = false;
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

    SaturationCore core_;
    bool exporting_;
    bool first_ = true;
    bool wantDirect_ = false; // all dry, as last taken
    bool direct_ = false;     // the frames left as they came, gained
    std::size_t fade_ = 0;    // frames of a crossing still to come
    float gain_ = 1.0f;       // the output gain on dry frames, as it stands
    float gainTo_ = 1.0f;     // and where it goes
    std::array<float, kFade> dryLeft_{};
    std::array<float, kFade> dryRight_{};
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
