// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/core/instrument.hpp>

#include "saturation_core.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace ghostnote::audio {

namespace {

// How each drive sounds, as settings of the saturation core: where its input
// high-pass cuts, its gain into the curve and the curve's bias, where the
// cabinet rolls off, and its level. Two times the curve's peak (the DC
// blocker can double a step) times the level stays under 1.
detail::SaturationSettings voicing(DriveKind kind) noexcept {
    const bool overdrive = kind == DriveKind::Overdrive;
    detail::SaturationSettings settings;
    settings.curve = detail::Curve::Soft;
    settings.lowCut = overdrive ? 120.0 : 160.0;
    settings.drive = overdrive ? 8.0 : 40.0;
    settings.bias = overdrive ? 0.25 : 0.05;
    settings.dcCut = 20.0; // the DC the biased curve leaves
    settings.highLoss = overdrive ? 5000.0 : 4000.0;
    settings.highLossPoles = 2;
    settings.output = 0.4;
    settings.factor = 2;
    return settings;
}

// The sound of a track through a drive: the sound renders into a block of
// its own, which is driven and added. An amplifier has one input: a stereo
// sound goes into it mixed, and comes out in the middle.
class DrivenSound final : public WrappedSound {
public:
    DrivenSound(std::unique_ptr<TrackSound> sound, DriveKind kind, double sampleRate)
        : WrappedSound(std::move(sound)), drive_(kind, sampleRate) {}

    void reset() noexcept override {
        WrappedSound::reset();
        drive_.reset();
    }

    // After the drive, which the sound's own level would push harder.
    void setLevel(float gain) noexcept override { level_ = gain; }

    // The drive's own tail lasts a few milliseconds after the sound's, too
    // quiet to keep a paused player running (activeVoices()).
    void render(std::span<float> out) noexcept override {
        while (!out.empty()) {
            const std::span<float> block =
                std::span(block_).first(std::min(out.size(), block_.size()));
            std::ranges::fill(block, 0.0f);
            inner().render(block);
            drive_.process(block);
            for (std::size_t i = 0; i < block.size(); ++i) {
                out[i] += level_ * block[i];
            }
            out = out.subspan(block.size());
        }
    }

    [[nodiscard]] bool stereo() const noexcept override { return false; }

    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        renderInMiddle(*this, left, right);
    }

private:
    Drive drive_;
    float level_ = 1.0f;
    std::array<float, 256> block_{};
};

} // namespace

std::optional<DriveKind> driveFor(const core::Instrument& instrument) noexcept {
    if (instrument.kind == core::InstrumentKind::Percussion) {
        return std::nullopt;
    }
    switch (instrument.midiProgram) {
    case 29:
        return DriveKind::Overdrive;
    case 30:
        return DriveKind::Distortion;
    default:
        return std::nullopt;
    }
}

std::string_view driveName(DriveKind kind) noexcept {
    return kind == DriveKind::Overdrive ? "overdrive" : "distortion";
}

bool namesADrive(std::string_view name) noexcept {
    // Lower case, letters and digits only: "Hi-Gain" reads as "higain".
    std::array<char, 128> folded{};
    std::size_t length = 0;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0 && length < folded.size()) {
            folded[length++] = static_cast<char>(std::tolower(u));
        }
    }
    const std::string_view text(folded.data(), length);
    constexpr std::array<std::string_view, 6> kWords{"drive", "distort", "crunch",
                                                     "fuzz",  "gain",    "dirty"};
    return std::ranges::any_of(kWords, [text](std::string_view word) {
        return text.find(word) != std::string_view::npos;
    });
}

Drive::Drive(DriveKind kind, double sampleRate)
    : kind_(kind), core_(std::make_unique<detail::SaturationCore>(sampleRate, 2)) {
    core_->set(voicing(kind), 0);
}

Drive::~Drive() = default;
Drive::Drive(Drive&&) noexcept = default;
Drive& Drive::operator=(Drive&&) noexcept = default;

void Drive::reset() noexcept {
    core_->reset();
    quiet_ = 0;
    asleep_ = true;
}

void Drive::process(std::span<float> samples) noexcept {
    // Asleep on silence: once its input has been silent for its tail, it
    // stops and gives silence, and the next sound wakes it from a reset
    // state. Where it sleeps and wakes is counted sample by sample, so the
    // output depends on the samples alone, not on how they are split.
    const std::int64_t tail = core_->tailFrames();
    const std::size_t n = samples.size();
    std::size_t at = 0;
    while (at < n) {
        if (asleep_) {
            while (at < n && samples[at] == 0.0f) {
                ++at;
            }
            if (at == n) {
                return;
            }
            core_->reset();
            asleep_ = false;
            quiet_ = 0;
        }
        std::size_t end = at;
        while (end < n && quiet_ < tail) {
            quiet_ = samples[end] == 0.0f ? quiet_ + 1 : 0;
            ++end;
        }
        core_->process(samples.subspan(at, end - at), {});
        at = end;
        asleep_ = quiet_ >= tail;
    }
}

std::unique_ptr<TrackSound> drivenSound(std::unique_ptr<TrackSound> sound, DriveKind kind,
                                        double sampleRate) {
    return std::make_unique<DrivenSound>(std::move(sound), kind, sampleRate);
}

} // namespace ghostnote::audio
