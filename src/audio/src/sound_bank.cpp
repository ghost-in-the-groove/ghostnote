// SPDX-License-Identifier: AGPL-3.0-or-later
// The built-in synthesizer as a sound bank (ADR-0043).
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include <utility>

namespace ghostnote::audio {

namespace {

class BuiltinSound final : public TrackSound {
public:
    BuiltinSound(const core::Instrument& instrument, double sampleRate)
        : synth_(timbreFor(instrument), sampleRate),
          drums_(instrument.kind == core::InstrumentKind::Percussion) {
        if (drums_) {
            instrument_.kit = instrument.kit;
        }
        if (instrument_.kit) {
            for (const auto& level : instrument_.kit->levels) {
                stereo_ |= level.pan != 0;
            }
        }
    }
    bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        if (stereo_) {
            synth_.renderDrums(left, right);
        } else {
            render(left);
        }
    }

    void noteOn(int key, int velocity, Touch touch) noexcept override {
        if (drums_) {
            const auto mix = core::drumMix(instrument_, key);
            if (!mix.mute && mix.volume > 0) {
                synth_.strikeDrum(key, velocity, static_cast<float>(mix.volume) / 100.0f,
                                  static_cast<float>(mix.pan) / 100.0f,
                                  instrument_.kit && instrument_.kit->brushes);
            }
            return;
        }
        synth_.noteOn(key, velocity, touch);
    }
    void noteOff(int key) noexcept override { synth_.noteOff(key); }
    void glide(int key, double cents, double seconds) noexcept override {
        synth_.glide(key, cents, seconds);
    }
    void releaseAll() noexcept override { synth_.releaseAll(); }
    void reset() noexcept override { synth_.reset(); }
    void render(std::span<float> out) noexcept override { synth_.render(out); }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return synth_.activeVoices();
    }

private:
    Synth synth_;
    bool drums_;
    bool stereo_ = false;
    core::Instrument instrument_{};
};

class BuiltinBank final : public SoundBank {
public:
    [[nodiscard]] std::unique_ptr<TrackSound> sound(const core::Instrument& instrument,
                                                    double sampleRate) const override {
        return std::make_unique<BuiltinSound>(instrument, sampleRate);
    }

    [[nodiscard]] std::string soundName(const core::Instrument& instrument) const override {
        return std::string(timbreName(timbreFor(instrument)));
    }
};

} // namespace

const void* SoundBank::source(const core::Instrument& /*instrument*/) const noexcept {
    return this;
}

std::shared_ptr<const SoundBank> builtinBank() {
    static const std::shared_ptr<const SoundBank> bank = std::make_shared<BuiltinBank>();
    return bank;
}

} // namespace ghostnote::audio
