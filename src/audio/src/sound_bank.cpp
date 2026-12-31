// SPDX-License-Identifier: AGPL-3.0-or-later
// The built-in synthesizer as a sound bank (ADR-0043).
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace ghostnote::audio {

namespace {

// Whether the kit of `instrument` stands any drum off the middle.
bool placesDrums(const core::Instrument& instrument) {
    return instrument.kind == core::InstrumentKind::Percussion && instrument.kit &&
           std::ranges::any_of(instrument.kit->levels,
                               [](const core::DrumLevel& level) { return level.pan != 0; });
}

class BuiltinSound final : public InstrumentSound {
public:
    BuiltinSound(const core::Instrument& instrument, double sampleRate)
        : synth_(timbreFor(instrument), sampleRate),
          drums_(instrument.kind == core::InstrumentKind::Percussion) {
        if (drums_) {
            instrument_.kit = instrument.kit;
        }
        stereo_ = placesDrums(instrument);
    }
    bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        if (stereo_) {
            synth_.renderDrums(left, right);
        } else {
            InstrumentSound::renderStereo(left, right);
        }
    }

    void noteOn(NoteStrike note) noexcept override {
        if (drums_) {
            const auto mix = core::drumMix(instrument_, note.key);
            if (!mix.mute && mix.volume > 0) {
                synth_.strikeDrum(note.key, note.velocity, static_cast<float>(mix.volume) / 100.0f,
                                  static_cast<float>(mix.pan) / 100.0f,
                                  instrument_.kit && instrument_.kit->brushes);
            }
            return;
        }
        synth_.noteOn(note.key, note.velocity, note.touch, note.id);
    }
    void noteOff(NoteRef note) noexcept override { synth_.noteOff(note); }
    void glide(NoteRef note, double cents, double seconds) noexcept override {
        synth_.glide(note, cents, seconds);
    }
    void releaseAll() noexcept override { synth_.releaseAll(); }
    void reset() noexcept override { synth_.reset(); }
    void setLevel(float gain) noexcept override { synth_.setLevel(gain); }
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
    [[nodiscard]] SoundChoice choose(const core::Instrument& instrument) const override {
        return {.name = std::string(timbreName(timbreFor(instrument))),
                .origin = SoundOrigin::Builtin,
                .stereo = placesDrums(instrument),
                .sources = {this}};
    }

    [[nodiscard]] std::unique_ptr<TrackSound>
    make(const core::Instrument& instrument, double sampleRate, bool /*driven*/) const override {
        auto sound = std::make_unique<BuiltinSound>(instrument, sampleRate);
        const Timbre timbre = timbreFor(instrument);
        const bool strings =
            timbre == Timbre::Guitar || timbre == Timbre::Overdrive || timbre == Timbre::Bass;
        return strings ? soundByString(std::move(sound)) : soundByKey(std::move(sound));
    }
};

} // namespace

std::string_view soundReasonName(SoundReason reason) noexcept {
    switch (reason) {
    case SoundReason::Own:
        return "own";
    case SoundReason::Nearest:
        return "nearest";
    case SoundReason::Unavailable:
        return "unavailable";
    }
    return "own";
}

std::string SoundChoice::title(bool driven) const {
    return driven && drive ? std::format("{} + {}", name, driveName(*drive)) : name;
}

std::shared_ptr<const SoundBank> builtinBank() {
    static const std::shared_ptr<const SoundBank> bank = std::make_shared<BuiltinBank>();
    return bank;
}

bool soundsInStereo(const SoundBank& bank, const core::Track& track) {
    core::Instrument playing = track.instrument();
    bool stereo = bank.choose(playing).stereo;
    for (const core::MixChange& change : track.mixChanges()) {
        if (change.parameter == core::MixParameter::Program) {
            playing.midiProgram = static_cast<int>(change.value);
            stereo = stereo || bank.choose(playing).stereo;
        }
    }
    return stereo || std::ranges::any_of(track.rigs(), [](const core::Rig& rig) {
               return !rig.blocks.empty() && rigWidths(rig, false).back().twoSidesOut;
           });
}

} // namespace ghostnote::audio
