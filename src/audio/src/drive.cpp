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
// its own, which is driven and added.
class DrivenSound final : public TrackSound {
public:
    DrivenSound(std::unique_ptr<TrackSound> sound, DriveKind kind, double sampleRate)
        : sound_(std::move(sound)), drive_(kind, sampleRate) {}

    void noteOn(int key, int velocity, Touch touch) noexcept override {
        sound_->noteOn(key, velocity, touch);
    }
    void noteOnString(int key, int velocity, Touch touch, int string) noexcept override {
        noteOnAttack(key, velocity, touch, string, Attack::Auto);
    }
    void noteOnAttack(int key, int velocity, Touch touch, int string,
                      Stroke attack) noexcept override {
        sound_->noteOnAttack(key, velocity, touch, string, attack);
    }
    void noteOff(int key) noexcept override { sound_->noteOff(key); }
    void glide(int key, double cents, double seconds) noexcept override {
        sound_->glide(key, cents, seconds);
    }
    void legato(int key, double cents, int velocity) noexcept override {
        sound_->legato(key, cents, velocity);
    }
    void releaseAll() noexcept override { sound_->releaseAll(); }
    void reset() noexcept override {
        sound_->reset();
        drive_.reset();
    }

    void render(std::span<float> out) noexcept override {
        while (!out.empty()) {
            const std::size_t n = std::min(out.size(), block_.size());
            const std::span<float> block(block_.data(), n);
            std::ranges::fill(block, 0.0f);
            sound_->render(block);
            drive_.process(block);
            for (std::size_t i = 0; i < n; ++i) {
                out[i] += block[i];
            }
            out = out.subspan(n);
        }
    }

    // The drive's own tail lasts a few milliseconds after the sound's, too
    // quiet to keep a paused player running.
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return sound_->activeVoices();
    }

private:
    std::unique_ptr<TrackSound> sound_;
    Drive drive_;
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
