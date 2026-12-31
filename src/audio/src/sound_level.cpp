// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <mutex>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr int kVelocity = 80; // mf, what a note without a dynamic plays at
constexpr std::size_t kBlock = 256;
constexpr std::size_t kBeat = 24'000; // half a second at kProbeRate
// The highest peak a sound is raised to, in dB: a wood block as loud as a
// violin by the meter would stand out of any mix. A kit is all peaks.
constexpr double kPeak = -6.0;
constexpr double kKitPeak = -3.0;

// The lowest note of the phrase of General MIDI `program`: about where it
// plays its part, by families of eight but for the low ones of a family.
int lowKeyOf(int program) noexcept {
    switch (program) {
    case 42: // cello
    case 57: // trombone
    case 67: // baritone saxophone
        return 45;
    case 43: // contrabass
    case 58: // tuba
        return 33;
    case 47: // timpani
    case 70: // bassoon
        return 41;
    default:
        break;
    }
    constexpr std::array<int, 16> kFamilies{55, 72, 55, 52, 33, 60, 55, 58,
                                            62, 72, 67, 55, 55, 60, 60, 60};
    return kFamilies[static_cast<std::size_t>(program / 8)];
}

// Whether the family of `program` plays chords as often as lines: pianos,
// organs, guitars, ensembles and pads.
bool playsChords(int program) noexcept {
    const int family = program / 8;
    return family == 0 || family == 2 || family == 3 || family == 6 || family == 11;
}

// Plays a sound and hears it as a track in the middle of the mix is.
class Listener {
public:
    explicit Listener(TrackSound& sound) : sound_(sound) {}

    // Strikes `keys` together and lets them go after `beats`.
    void play(std::initializer_list<int> keys, std::size_t beats = 1) {
        const std::uint16_t first = id_;
        for (const int key : keys) {
            sound_.noteOn(struck(key));
        }
        listen(beats * kBeat);
        id_ = first;
        for (const int key : keys) {
            sound_.noteOff(struck(key));
        }
    }

    [[nodiscard]] double gain(double ceiling, double target = kSoundLoudness) const {
        const double loudness = meter_.integrated();
        return std::isfinite(loudness) ? loudnessGain(loudness, peak_, target, ceiling) : 1.0;
    }

private:
    [[nodiscard]] NoteStrike struck(int key) noexcept {
        NoteStrike note(key, kVelocity);
        note.id = ++id_;
        return note;
    }

    void listen(std::size_t frames) {
        std::array<float, kBlock> left{};
        std::array<float, kBlock> right{};
        std::array<float, 2 * kBlock> both{};
        for (std::size_t at = 0; at < frames; at += kBlock) {
            const std::size_t n = std::min(kBlock, frames - at);
            left.fill(0.0f);
            right.fill(0.0f);
            sound_.renderStereo(std::span(left).first(n), std::span(right).first(n));
            for (std::size_t i = 0; i < n; ++i) {
                // Each channel at twice its side's level (ADR-0207).
                both[2 * i] = 2.0f * left[i];
                both[(2 * i) + 1] = 2.0f * right[i];
                peak_ = std::max({peak_, std::abs(both[2 * i]), std::abs(both[(2 * i) + 1])});
            }
            meter_.add(std::span<const float>(both).first(2 * n));
        }
    }

    TrackSound& sound_;
    LoudnessMeter meter_{kProbeRate};
    float peak_ = 0.0f;
    std::uint16_t id_ = 0;
};

double measuredGain(const SoundBank& bank, core::Instrument instrument, bool driven) {
    // Without the levels the track gives its drums and their microphones, by the kit it plays.
    if (instrument.kit) {
        core::DrumKit kit = *instrument.kit;
        kit.levels = {};
        kit.microphones = {};
        instrument.kit = core::SharedOptional(std::move(kit));
    }
    const std::unique_ptr<TrackSound> sound = bank.make(instrument, kProbeRate, driven);
    Listener listener(*sound);
    if (instrument.kind == core::InstrumentKind::Percussion) {
        constexpr int kKick = 36;
        constexpr int kSnare = 38;
        constexpr int kHat = 42;
        for (int bar = 0; bar < 2; ++bar) {
            listener.play({kKick, kHat});
            listener.play({kSnare, kHat});
        }
        return listener.gain(kKitPeak);
    }
    const int program = core::clampMidi(instrument.midiProgram);
    const int low = lowKeyOf(program);
    for (const int step : {0, 4, 7, 12}) {
        listener.play({low + step});
    }
    if (playsChords(program)) {
        listener.play({low, low + 7, low + 12}, 2);
    } else {
        listener.play({low + 4}, 2);
    }
    return listener.gain(kPeak, kSoundLoudness + (driveFor(instrument) ? kDrivenLift : 0.0));
}

class LevelledBank final : public SoundBank {
public:
    explicit LevelledBank(std::shared_ptr<const SoundBank> bank) : bank_(std::move(bank)) {}

    [[nodiscard]] SoundChoice choose(const core::Instrument& instrument) const override {
        return bank_->choose(instrument);
    }

    [[nodiscard]] std::unique_ptr<TrackSound> make(const core::Instrument& instrument,
                                                   double sampleRate, bool driven) const override {
        // First the sound that plays: while it lives, the one measured shares
        // its samples instead of reading them again.
        std::unique_ptr<TrackSound> sound = bank_->make(instrument, sampleRate, driven);
        sound->setLevel(static_cast<float>(gainOf(instrument, driven)));
        return sound;
    }

private:
    [[nodiscard]] double gainOf(const core::Instrument& instrument, bool driven) const {
        SoundChoice choice = bank_->choose(instrument);
        Key key{std::move(choice.sources),
                std::move(choice.name),
                instrument.kind,
                instrument.midiProgram,
                instrument.kit && instrument.kit->brushes,
                driven && choice.drive};
        Measured* measured = nullptr; // a map's elements stay where they are
        {
            const std::scoped_lock lock(mutex_);
            measured = &gains_.try_emplace(std::move(key)).first->second;
        }
        // Outside the lock, as tracks are made on several threads: those of
        // one instrument wait for the first to measure it, the others do not.
        std::call_once(measured->once,
                       [&] { measured->gain = measuredGain(*bank_, instrument, driven); });
        return measured->gain;
    }

    struct Measured {
        std::once_flag once{};
        double gain = 1.0;
    };
    using Key =
        std::tuple<std::vector<const void*>, std::string, core::InstrumentKind, int, bool, bool>;

    std::shared_ptr<const SoundBank> bank_;
    mutable std::mutex mutex_;
    mutable std::map<Key, Measured> gains_;
};

} // namespace

std::shared_ptr<const SoundBank> levelledBank(std::shared_ptr<const SoundBank> bank) {
    return std::make_shared<LevelledBank>(bank ? std::move(bank) : builtinBank());
}

} // namespace ghostnote::audio
