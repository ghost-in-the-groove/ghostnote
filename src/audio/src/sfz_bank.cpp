// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/files/file_name.hpp>

#include "audio_budgets.hpp"
#include "sfz_path.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace ghostnote::audio {

/// A sample in memory, mono. Generators are one looping period, played at the
/// frequency of the region's key centre.
struct SfzSample {
    std::vector<float> frames;
    double rate = 0.0;      ///< frames per second (0 for a generator)
    bool generator = false; ///< loops over all its frames, pitched from its period
};

/// Everything a bank's sounds share: the regions, their samples, and which
/// regions each key can strike. Never changes once made.
struct SfzData {
    SfzData(std::size_t limit, std::shared_ptr<SampleBudget> together) noexcept
        : memory(limit, std::move(together)) {}

    SampleShare memory; ///< what its samples take
    std::string name;
    SfzProgram program;
    std::vector<SfzSample> samples;
    std::vector<std::uint32_t> regionSample; ///< per region
    /// Regions struck by a key going down.
    std::array<std::vector<std::uint32_t>, core::kMidiValues> onKey;
    /// Regions struck by a key coming up.
    std::array<std::vector<std::uint32_t>, core::kMidiValues> offKey;
    std::array<bool, core::kMidiValues> switches{}; ///< keys in a keyswitch range
    int defaultSwitch = -1;
    int stringController = -1;
    int strokeController = -1;
    // Optional sw_label conventions. Resolve once, off the audio thread.
    int hammer = -1, pull = -1, slideUp = -1, slideDown = -1;
    int slideIn = -1, slideOut = -1, pinch = -1, accent = -1;
    SfzTechniques techniques;
    std::vector<std::string> missing;
};

namespace {

constexpr std::size_t kVoices = 64;
constexpr std::size_t kGeneratorFrames = 2048;
constexpr double kSilent = 1e-4;   // -80 dB: a release ends here
constexpr double kFastOff = 0.006; // seconds a voice silenced by its group takes
constexpr double kMinRelease = 0.001;
constexpr double kMinPlaybackStep = 1.0 / 65536.0;
constexpr double kMaxPlaybackStep = 65536.0;
constexpr double kMaxGain = 10000.0;

double clampSampleRate(double rate) noexcept {
    if (!std::isfinite(rate) || rate <= 0.0) {
        return static_cast<double>(kDefaultSampleRate);
    }
    return std::clamp(rate, static_cast<double>(detail::kMinAudioSampleRate),
                      static_cast<double>(detail::kMaxAudioSampleRate));
}

double clampStep(double step) noexcept {
    if (!std::isfinite(step) || step <= 0.0) {
        return kMinPlaybackStep;
    }
    return std::clamp(step, kMinPlaybackStep, kMaxPlaybackStep);
}

// Wraps `position` into `[loopStart, loopEnd)` in O(1); returns negative when
// the loop bounds or position are unusable.
double wrapLoopPosition(double position, double loopStart, double loopEnd) noexcept {
    const double loopLength = loopEnd - loopStart;
    if (!std::isfinite(position) || !std::isfinite(loopStart) || !std::isfinite(loopEnd) ||
        loopLength <= 0.0) {
        return -1.0;
    }
    if (position < loopEnd) {
        return std::max(position, loopStart);
    }
    const double wrapped = loopStart + std::fmod(position - loopStart, loopLength);
    if (!std::isfinite(wrapped)) {
        return -1.0;
    }
    if (wrapped >= loopEnd) {
        return loopStart;
    }
    return std::max(wrapped, loopStart);
}

double keyFrequency(double key) noexcept {
    return 440.0 * std::exp2((key - 69.0) / 12.0);
}

double decibels(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

// The gain of a velocity on a region's curve: its amp_velcurve_N points with
// straight lines between them, or the square of the velocity.
double velocityCurve(const SfzRegion& region, int velocity) noexcept {
    const double v = core::clampMidi(velocity);
    if (region.ampVelcurve.empty()) {
        return (v * v) / (127.0 * 127.0);
    }
    double fromVelocity = 0.0;
    double fromGain = 0.0;
    for (const auto& [atVelocity, gain] : region.ampVelcurve) {
        if (v <= atVelocity) {
            const double span = atVelocity - fromVelocity;
            return span <= 0.0 ? gain : fromGain + (gain - fromGain) * (v - fromVelocity) / span;
        }
        fromVelocity = atVelocity;
        fromGain = gain;
    }
    const double span = 127.0 - fromVelocity;
    return span <= 0.0 ? fromGain : fromGain + (1.0 - fromGain) * (v - fromVelocity) / span;
}

double velocityGain(const SfzRegion& region, int velocity) noexcept {
    const double track = std::clamp(region.ampVeltrack / 100.0, -1.0, 1.0);
    const double curve =
        track >= 0.0 ? velocityCurve(region, velocity) : velocityCurve(region, 128 - velocity);
    const double amount = std::abs(track);
    return (1.0 - amount) + amount * curve;
}

// One coefficient per frame that takes a level down by `ratio` over `frames`.
double coefficient(double ratio, double frames) noexcept {
    return frames <= 1.0 ? 0.0 : std::exp(std::log(ratio) / frames);
}

enum class Stage : std::uint8_t { Off, Delay, Attack, Hold, Decay, Sustain, Release };

struct Voice {
    Stage stage = Stage::Off;
    std::uint16_t id = 0; ///< which strike of the key it plays (ADR-0486)
    int key = -1;
    bool held = false;      ///< its key is down and it follows the key
    bool loops = false;     ///< it wraps from loopEnd to loopStart...
    bool loopsHeld = false; ///< ...only while its key is held (loop_sustain)
    bool oneShot = false;   ///< it ignores its key coming up
    std::uint32_t region = 0;
    std::int64_t offBy = 0;
    bool offFast = true;
    std::uint64_t order = 0; ///< when it started, for taking the oldest
    const float* frames = nullptr;
    double end = 0.0; ///< one past the last frame it plays
    double loopStart = 0.0;
    double loopEnd = 0.0; ///< one past the last frame of the loop
    double position = 0.0;
    double step = 0.0;     ///< frames per output frame at its pitch now
    double baseStep = 0.0; ///< ...with no glide
    bool periodic = false; ///< a generator: its frames repeat both ways
    double centsTarget = 0.0;
    double offset = 0.0;     ///< cents it sounds above the key it answers to (a joined note)
    double stepFactor = 1.0; ///< a glide multiplies the step by this each frame
    std::int64_t glide = 0;  ///< frames of glide left
    float gain = 0.0f;
    // The envelope.
    double level = 0.0;
    std::int64_t stageLeft = 0;
    double attackStep = 0.0;
    std::int64_t holdFrames = 0;
    std::int64_t decayFrames = 0;
    double decayCoefficient = 0.0;
    double sustain = 1.0;
    double releaseCoefficient = 0.0;
    // A touch: a damping that shortens the note and a low-pass that darkens it.
    double damp = 1.0;
    double dampCoefficient = 1.0;
    float lowPass = 1.0f; ///< 1: open
    float filtered = 0.0f;
};

class SfzSound final : public InstrumentSound {
public:
    SfzSound(std::shared_ptr<const SfzData> data, double sampleRate, bool fretted)
        : data_(std::move(data)), rate_(clampSampleRate(sampleRate)), fretted_(fretted),
          sequence_(data_->program.regions.size(), 0), switch_(data_->defaultSwitch) {
        for (std::size_t cc = 0; cc < cc_.size(); ++cc) {
            cc_[cc] = data_->program.ccDefaults[cc];
        }
    }

    void configureDrums(const core::Instrument& instrument) {
        if (!data_->program.percussion) {
            return;
        }
        drums_ = std::make_unique<std::array<core::DrumLevel, 128>>();
        for (std::size_t n = 0; n < drums_->size(); ++n) {
            (*drums_)[n] = core::drumMix(instrument, static_cast<int>(n));
        }
    }
    void setLevel(float gain) noexcept override { level_ = gain; }
    bool stereo() const noexcept override { return drums_ != nullptr; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        if (!drums_) {
            InstrumentSound::renderStereo(left, right);
            return;
        }
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                continue;
            }
            const auto& level = (*drums_)[static_cast<std::size_t>(voice.key)];
            const float pan = std::clamp(static_cast<float>(level.pan) * 0.01f, -1.0f, 1.0f);
            play<true>(voice, left, right, pan);
        }
        frame_ += static_cast<std::int64_t>(left.size());
    }
    void noteOn(NoteStrike note) noexcept override {
        const int key = note.key;
        const Touch touch = note.touch;
        int velocity = note.velocity;
        Attack attack = note.attack.type();
        if (!core::isMidi(key)) {
            return;
        }
        if (data_->switches[static_cast<std::size_t>(key)]) {
            switch_ = key;
        }
        const bool othersHeld = notes_.size() > 0;
        const SfzTechnique* const technique = libraryTechnique(note);
        Played played = onString(note, playing(touch, technique));
        if (fretted_ && data_->strokeController >= 0) {
            const auto standing =
                data_->program.ccDefaults[static_cast<std::size_t>(data_->strokeController)];
            // Slaps, pops and taps are made with the fingers.
            const bool fingers =
                attack == Attack::Slap || attack == Attack::Pop || attack == Attack::Tap;
            played.strokeController = static_cast<std::int8_t>(data_->strokeController);
            played.stroke = static_cast<std::int8_t>(alternated(
                fingers ? Attack::Finger : attack,
                standing >= static_cast<int>(Attack::Finger) ? Attack::Finger : Attack::Down));
        }
        const auto ordinary = data_->program.defaultAttack;
        if (ordinary != Attack::Auto) {
            attack = touch == Touch::Harmonic ? Attack::Harmonic : alternated(attack, ordinary);
            played.attack = attack;
            if (attack == Attack::Harmonic) {
                played.touch = Touch::Normal;
            }
        }
        played.varied = note.varied;
        const Played requested = played;
        played.chance = note.varied ? draw() : 0.0;
        const auto tryStrike = [&] {
            // An unrecorded stroke uses the bank's own, and an unrecorded
            // string its default position: the string is given up last.
            const auto strikeOnString = [&](std::int8_t stringController) {
                played.stringController = stringController;
                played.strokeController = requested.strokeController;
                if (strike(note, velocity, played, othersHeld)) {
                    return true;
                }
                if (played.strokeController < 0) {
                    return false;
                }
                played.strokeController = -1;
                return strike(note, velocity, played, othersHeld);
            };
            return strikeOnString(requested.stringController) ||
                   (requested.stringController >= 0 && strikeOnString(-1));
        };
        int special = -1;
        if (fretted_ && note.artificial) {
            special = data_->pinch;
        } else if (fretted_ && touch == Touch::Normal && technique == nullptr &&
                   switch_ == data_->defaultSwitch) {
            special = note.slideIn ? data_->slideIn : (velocity == 127 ? data_->accent : -1);
        }
        bool struck = false;
        if (special >= 0) {
            played.keyswitch = special;
            played.touch = Touch::Normal;
            struck = tryStrike();
            if (!struck) {
                played.keyswitch = requested.keyswitch;
                played.touch = requested.touch;
            }
        }
        if (!struck) {
            struck = tryStrike();
        }
        // A plucked guitar may have one finger take per string, while a
        // bass can have separate index and middle takes.
        if (!struck && played.attack == Attack::Middle && ordinary != Attack::Finger) {
            played.attack = Attack::Finger;
            struck = tryStrike();
        }
        if (!struck && ordinary != Attack::Auto && played.attack != ordinary) {
            played.attack = ordinary;
            played.touch = touch;
            velocity = core::clampVelocity(velocity);
            if (attack == Attack::Slap || attack == Attack::Pop) {
                velocity = std::min(127, velocity + 16);
            }
            if (attack == Attack::Tap) {
                velocity = std::max(1, velocity * 3 / 4);
            }
            struck = tryStrike();
        }
        if (!struck && technique != nullptr) {
            // The library's technique has nothing for this key: imitate a
            // touch, play the rest plain.
            played = {.touch = touch,
                      .strokeController = requested.strokeController,
                      .stroke = requested.stroke,
                      .keyswitch = switch_,
                      .cc = -1,
                      .chance = played.chance,
                      .varied = played.varied};
            if (!strike(note, velocity, played, othersHeld) && played.strokeController >= 0) {
                played.strokeController = -1;
                strike(note, velocity, played, othersHeld);
            }
        }
        notes_.add(note, frame_, {.velocity = velocity, .lastKey = key, .played = played});
    }

    void noteOff(NoteRef note) noexcept override {
        const int key = note.key;
        if (!core::isMidi(key)) {
            return;
        }
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                voice.held = false;
                if (!voice.oneShot) {
                    release(voice);
                }
            }
        }
        const auto* const entry = notes_.find(note);
        if (entry == nullptr) {
            return;
        }
        const double held =
            std::clamp(static_cast<double>(frame_ - entry->frame) / rate_, 0.0, 86400.0);
        const auto [velocity, lastKey, played] = entry->value;
        notes_.drop(note);
        for (const std::uint32_t r : data_->offKey[static_cast<std::size_t>(lastKey)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (matches(r, region, velocity, played)) {
                const double decay = decibels(-region.rtDecay * held);
                if (std::isfinite(decay) && decay > 0.0) {
                    start(r, note, lastKey, velocity, played, decay, false);
                }
            }
        }
    }

    void glide(NoteRef note, double cents, double seconds) noexcept override {
        if (!std::isfinite(cents) || !std::isfinite(seconds)) {
            return;
        }
        const double clampedCents = std::clamp(cents, -12700.0, 12700.0);
        const double frames = std::round(std::clamp(seconds, 0.0, 60.0) * rate_);
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off || !follows(voice, note) ||
                !std::isfinite(voice.baseStep) || voice.baseStep <= 0.0 ||
                !std::isfinite(voice.step) || voice.step <= 0.0) {
                continue;
            }
            // A joined note sounds above the key: the glide is from its own.
            const double target = std::clamp(clampedCents - voice.offset, -12700.0, 12700.0);
            voice.centsTarget = target;
            if (frames < 1.0) {
                voice.glide = 0;
                voice.step = clampStep(voice.baseStep * std::exp2(target / 1200.0));
            } else {
                // From where the pitch is now, which may be halfway through
                // another glide: a straight line in cents is a constant factor
                // on the step each frame.
                const double now = std::log2(voice.step / voice.baseStep) * 1200.0;
                const double factor = std::exp2((target - now) / 1200.0 / frames);
                if (!std::isfinite(factor) || factor <= 0.0) {
                    voice.glide = 0;
                    voice.step = clampStep(voice.baseStep * std::exp2(target / 1200.0));
                } else {
                    voice.stepFactor = factor;
                    voice.glide = static_cast<std::int64_t>(frames);
                }
            }
        }
        // A slide off adds one unpitched scrape over the departing string.
        if (fretted_ && data_->slideOut >= 0 && frames > 0) {
            auto* const entry = notes_.find(note);
            if (entry != nullptr && entry->note.slideOut &&
                std::abs(clampedCents - 100.0 * (entry->value.lastKey - note.key)) >= 100.0) {
                Played out = entry->value.played;
                out.keyswitch = data_->slideOut;
                std::array<std::uint32_t, kVoices> regions{};
                const int key = entry->value.lastKey;
                const int velocity = entry->value.velocity;
                const auto count = joinedRegions(key, velocity, out, false, regions);
                for (const auto r : std::span(regions).first(count)) {
                    start(r, note, key, velocity, out, 1.0, false);
                }
                if (count > 0) {
                    entry->note.slideOut = false;
                    entry->value.played = out;
                }
            }
        }
    }

    void legato(NoteStrike note, double cents) noexcept override {
        if (!std::isfinite(cents)) {
            return;
        }
        const int key = note.key;
        const int velocity = note.velocity;
        const double clampedCents = std::clamp(cents, -12700.0, 12700.0);
        const int target = key + static_cast<int>(std::lround(clampedCents / 100.0));
        if (!core::isMidi(key) || !core::isMidi(target)) {
            glide(note, clampedCents, 0.0);
            return;
        }
        // The library's legato keyswitch, else its regions for a key going
        // down while another is held, played as the picked note was.
        // A joined note draws a random number of its own (lorand, hirand).
        // One joined to a note struck before a seek knows its string still.
        auto* const entry = notes_.find(note);
        Played picked = entry != nullptr ? entry->value.played
                                         : onString(note, playing(Touch::Normal, nullptr));
        if (entry == nullptr) {
            picked.attack = data_->program.defaultAttack;
            picked.varied = note.varied;
        }
        picked.chance = picked.varied ? draw() : 0.0;
        const SfzTechnique& technique = data_->techniques.legato;
        std::array<std::uint32_t, kVoices> regions{};
        const int previous = entry != nullptr ? entry->value.lastKey : key;
        int direction = -1;
        if (fretted_ && target != previous) {
            direction = note.slideJoin ? (target > previous ? data_->slideUp : data_->slideDown)
                                       : (target > previous ? data_->hammer : data_->pull);
        }
        for (const int selector : {direction, technique.keyswitch}) {
            if (selector < 0) {
                continue;
            }
            const Played played{.touch = Touch::Normal,
                                .stringController = picked.stringController,
                                .string = picked.string,
                                .strokeController = picked.strokeController,
                                .stroke = picked.stroke,
                                .keyswitch = selector,
                                .cc = picked.cc,
                                .chance = picked.chance,
                                .varied = picked.varied};
            const std::size_t count = joinedRegions(target, velocity, played, false, regions);
            if (count > 0) {
                join(note, target, clampedCents, velocity, played, std::span(regions).first(count));
                if (entry != nullptr && direction >= 0) {
                    entry->value.lastKey = target;
                    entry->value.velocity = velocity;
                    entry->note.slideOut = note.slideOut;
                }
                return;
            }
        }
        const std::size_t count = joinedRegions(target, velocity, picked, true, regions);
        if (count == 0) {
            glide(note, clampedCents, 0.0);
            return;
        }
        join(note, target, clampedCents, velocity, picked, std::span(regions).first(count));
    }

    void releaseAll() noexcept override {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && voice.stage != Stage::Release) {
                voice.held = false;
                release(voice);
            }
        }
        notes_.clear();
    }

    void reset() noexcept override {
        for (Voice& voice : voices_) {
            voice.stage = Stage::Off;
        }
        lastStroke_ = -1;
        alternate_ = false;
        notes_.clear();
    }

    void render(std::span<float> out) noexcept override {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off) {
                play(voice, out);
            }
        }
        frame_ += static_cast<std::int64_t>(out.size());
    }

    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(std::ranges::count_if(
            voices_, [](const Voice& voice) { return voice.stage != Stage::Off; }));
    }

private:
    // How a note is played: the touch the sampler imitates (Normal when the
    // library plays it), the keyswitch its regions answer to, and a
    // controller the library's technique turns up for it.
    struct Played {
        Attack attack = Attack::Auto;
        Touch touch = Touch::Normal;
        std::int8_t stringController = -1;
        std::int8_t string = 0;
        std::int8_t strokeController = -1;
        std::int8_t stroke = 0; ///< as Attack counts them: 1 down, 2 up, 3 and 4 the fingers
        int keyswitch = -1;
        int cc = -1;
        double chance = 0.0; ///< the note's random number in [0, 1) (lorand, hirand)
        bool varied = true;  ///< false: the first take, with nothing drawn (ADR-0495)

        // A controller's value for this note.
        [[nodiscard]] int value(const std::array<int, core::kMidiValues>& values,
                                int controller) const noexcept {
            if (controller == stringController) {
                return string;
            }
            if (controller == strokeController) {
                return stroke;
            }
            return controller == cc ? core::kMidiMax : values[static_cast<std::size_t>(controller)];
        }
    };

    // What a note held was struck with, for its release and those joined to it.
    struct Held {
        int velocity = 0;
        int lastKey = 0;
        Played played{};
    };

    // Whether `voice` plays `note`, still held.
    [[nodiscard]] static bool follows(const Voice& voice, NoteRef note) noexcept {
        return voice.held && voice.key == note.key && voice.id == note.id;
    }

    // `played` on the string of `note`, where the library tells strings apart.
    [[nodiscard]] Played onString(const NoteStrike& note, Played played) const noexcept {
        if (fretted_ && data_->stringController >= 0 && note.string > 0) {
            played.stringController = static_cast<std::int8_t>(data_->stringController);
            played.string = note.string;
        }
        return played;
    }

    // The stroke of a note struck now: the one written, or else down and up, or
    // the two fingers, by turns. Notes struck at one time share a turn.
    Attack alternated(Attack written, Attack ordinary) noexcept {
        if (written == Attack::Auto) {
            if (lastStroke_ != frame_) {
                alternate_ = lastStroke_ >= 0 && !alternate_;
                lastStroke_ = frame_;
            }
            return alternate_ && ordinary == Attack::Down     ? Attack::Up
                   : alternate_ && ordinary == Attack::Finger ? Attack::Middle
                                                              : ordinary;
        }
        if (written == Attack::Up || written == Attack::Down) {
            lastStroke_ = frame_;
            alternate_ = written == Attack::Up;
        }
        return written;
    }

    // The library's control for the technique of `note`; null when it has none,
    // or the note is plain.
    [[nodiscard]] const SfzTechnique* libraryTechnique(const NoteStrike& note) const noexcept {
        const core::Technique technique = techniqueOf(note);
        if (technique == core::Technique::Plain) {
            return nullptr;
        }
        const SfzTechnique& found = data_->techniques.of(technique);
        return found.found() ? &found : nullptr;
    }

    [[nodiscard]] Played playing(Touch touch, const SfzTechnique* technique) const noexcept {
        if (technique == nullptr) {
            return {.touch = touch, .keyswitch = switch_, .cc = -1, .chance = 0.0};
        }
        return {.touch = Touch::Normal,
                .keyswitch = technique->keyswitch >= 0 ? technique->keyswitch : switch_,
                .cc = technique->cc,
                .chance = 0.0};
    }

    // Starts the regions a key going down plays, played this way; false when
    // no region answers.
    bool strike(NoteRef note, int velocity, const Played& played, bool othersHeld) noexcept {
        bool struck = false;
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(note.key)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (!matches(r, region, velocity, played)) {
                continue;
            }
            // Every string of a fretted track is picked, chords included:
            // its notes are first notes, and legato only when joined
            // (legato()).
            const bool asLegato = othersHeld && !fretted_;
            if ((region.trigger == SfzTrigger::First && asLegato) ||
                (region.trigger == SfzTrigger::Legato && !asLegato)) {
                continue;
            }
            struck = true;
            start(r, note, note.key, velocity, played, 1.0, true);
        }
        return struck;
    }

    // The regions a note joined on `target` plays, played this way: every
    // one but the release regions, or only the legato ones. Takes the
    // regions' turns in their round robins.
    std::size_t joinedRegions(int target, int velocity, const Played& played, bool legatoOnly,
                              std::span<std::uint32_t> regions) noexcept {
        std::size_t count = 0;
        for (const std::uint32_t r : data_->onKey[static_cast<std::size_t>(target)]) {
            const SfzRegion& region = data_->program.regions[r];
            if (count == regions.size() || region.trigger == SfzTrigger::Release ||
                (legatoOnly && region.trigger != SfzTrigger::Legato) ||
                !matches(r, region, velocity, played)) {
                continue;
            }
            regions[count++] = r;
        }
        return count;
    }

    // Ends what `note` plays at once and starts `regions` on `target` in its
    // place, answering to `note`, `cents` above its key.
    void join(NoteRef note, int target, double cents, int velocity, const Played& played,
              std::span<const std::uint32_t> regions) noexcept {
        for (Voice& voice : voices_) {
            if (voice.stage != Stage::Off && follows(voice, note)) {
                voice.held = false;
                voice.releaseCoefficient = coefficient(kSilent, kFastOff * rate_);
                voice.stage = Stage::Release;
            }
        }
        const double offset = 100.0 * (target - note.key);
        for (const std::uint32_t r : regions) {
            Voice* voice = start(r, note, target, velocity, played, 1.0, true);
            if (voice == nullptr) {
                continue;
            }
            voice->offset = offset;
            voice->centsTarget = std::clamp(cents - offset, -12700.0, 12700.0);
            voice->step = clampStep(voice->baseStep * std::exp2(voice->centsTarget / 1200.0));
        }
    }

    // Whether a region plays a note of this velocity now: its velocity range,
    // controllers, keyswitch and turn in its round robin.
    bool matches(std::uint32_t r, const SfzRegion& region, int velocity,
                 const Played& played) noexcept {
        if (region.attack != played.attack || velocity < region.loVel || velocity > region.hiVel) {
            return false;
        }
        for (const SfzCcRange& range : region.ccRanges) {
            if (core::isMidi(range.cc)) {
                const int value = played.value(cc_, range.cc);
                if (value < range.lo || value > range.hi) {
                    return false;
                }
            }
        }
        if (region.swLast >= 0 && region.swLast != played.keyswitch) {
            return false;
        }
        if (played.chance < region.loRand || played.chance >= region.hiRand) {
            return false;
        }
        if (region.seqLength > 1 && !played.varied) {
            return region.seqPosition == 1;
        }
        if (region.seqLength > 1) {
            const std::uint32_t turn = sequence_[r]++;
            return static_cast<int>(turn % static_cast<std::uint32_t>(region.seqLength)) ==
                   region.seqPosition - 1;
        }
        return true;
    }

    // Starts a region on `key` for `note`; the voice it took, or null when the
    // region is silent.
    Voice* start(std::uint32_t r, NoteRef note, int key, int velocity, const Played& played,
                 double extraGain, bool held) noexcept {
        const SfzRegion& region = data_->program.regions[r];
        const Touch touch = played.touch;
        if (region.group != 0) {
            for (Voice& other : voices_) {
                if (other.stage != Stage::Off && other.offBy == region.group) {
                    other.held = false;
                    if (other.offFast) {
                        other.releaseCoefficient = coefficient(kSilent, kFastOff * rate_);
                        other.stage = Stage::Release;
                    } else {
                        release(other);
                    }
                }
            }
        }
        // A region its controllers turn down to nothing (a unison layer while
        // its switch is off) takes no voice.
        double audible = region.amplitude;
        for (const SfzCcModulation& modulation : region.ccModulations) {
            if (modulation.target == SfzTarget::Amplitude) {
                audible *= modulation.depth * played.value(cc_, modulation.cc);
            }
        }
        if (!(audible > 0.0) || !(extraGain > 0.0) || !std::isfinite(audible) ||
            !std::isfinite(extraGain)) {
            return nullptr;
        }
        const SfzSample& sample = data_->samples[data_->regionSample[r]];
        if (sample.frames.empty()) {
            return nullptr;
        }
        const auto frames = static_cast<double>(sample.frames.size());
        Voice& voice = freeVoice();
        voice = Voice{};
        voice.key = note.key;
        voice.id = note.id;
        voice.held = held;
        voice.region = r;
        voice.offBy = region.offBy;
        voice.offFast = region.offFast;
        voice.order = ++order_;
        voice.frames = sample.frames.data();

        double sampleRate = clampSampleRate(sample.rate);
        if (sample.generator) {
            sampleRate = static_cast<double>(kGeneratorFrames) *
                         keyFrequency(core::clampMidi(region.keyCenter));
            voice.end = frames;
            voice.loops = true;
            voice.periodic = true;
            voice.loopStart = 0.0;
            voice.loopEnd = frames;
        } else {
            voice.end =
                region.end >= 0 ? std::min(frames, static_cast<double>(region.end) + 1.0) : frames;
            if (voice.end <= 0.0) {
                return nullptr;
            }
            double offset = static_cast<double>(region.offset);
            if (played.varied && region.offsetRandom > 0) {
                offset += std::floor(random() * static_cast<double>(region.offsetRandom + 1));
            }
            voice.position = std::clamp(offset, 0.0, voice.end);
            const bool looping = region.loopMode == SfzLoopMode::Continuous ||
                                 region.loopMode == SfzLoopMode::Sustain;
            voice.loopStart =
                region.loopStart >= 0
                    ? std::clamp(static_cast<double>(region.loopStart), 0.0, voice.end)
                    : 0.0;
            voice.loopEnd =
                region.loopEnd >= 0
                    ? std::clamp(static_cast<double>(region.loopEnd) + 1.0, 0.0, voice.end)
                    : voice.end;
            voice.loops = looping && voice.loopEnd - voice.loopStart >= 2.0;
            voice.loopsHeld = region.loopMode == SfzLoopMode::Sustain;
            voice.oneShot = region.loopMode == SfzLoopMode::OneShot;
            if (voice.loops && voice.position >= voice.loopEnd) {
                voice.position = wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (voice.position < 0.0) {
                    return nullptr;
                }
            } else if (!voice.loops && voice.position >= voice.end) {
                return nullptr;
            }
        }
        // What the controllers move, at their values now.
        double amplitude = region.amplitude / 100.0;
        double volume = region.volume;
        double tune = region.tune;
        double delay = region.ampegDelay;
        double attackTime = region.ampegAttack;
        double hold = region.ampegHold;
        double decay = region.ampegDecay;
        double sustain = region.ampegSustain;
        double releaseTime = region.ampegRelease;
        for (const SfzCcModulation& modulation : region.ccModulations) {
            const double amount = modulation.depth * played.value(cc_, modulation.cc) / 127.0;
            switch (modulation.target) {
            case SfzTarget::Amplitude:
                amplitude *= amount / 100.0;
                break;
            case SfzTarget::Volume:
                volume += amount;
                break;
            case SfzTarget::Tune:
                tune += amount;
                break;
            case SfzTarget::AmpegDelay:
                delay += amount;
                break;
            case SfzTarget::AmpegAttack:
                attackTime += amount;
                break;
            case SfzTarget::AmpegHold:
                hold += amount;
                break;
            case SfzTarget::AmpegDecay:
                decay += amount;
                break;
            case SfzTarget::AmpegSustain:
                sustain += amount;
                break;
            case SfzTarget::AmpegRelease:
                releaseTime += amount;
                break;
            }
        }
        // Drawn only where asked for, so every other library keeps its takes.
        if (played.varied && region.ampRandom > 0.0) {
            volume += random() * region.ampRandom;
        }
        if (played.varied && region.pitchRandom > 0.0) {
            tune += (2.0 * random() - 1.0) * region.pitchRandom;
        }
        amplitude = clampTargetValue(SfzTarget::Amplitude, amplitude);
        volume = clampTargetValue(SfzTarget::Volume, volume);
        tune = clampTargetValue(SfzTarget::Tune, tune);
        delay = clampTargetValue(SfzTarget::AmpegDelay, delay);
        attackTime = clampTargetValue(SfzTarget::AmpegAttack, attackTime);
        hold = clampTargetValue(SfzTarget::AmpegHold, hold);
        decay = clampTargetValue(SfzTarget::AmpegDecay, decay);
        sustain = clampTargetValue(SfzTarget::AmpegSustain, sustain);
        releaseTime = clampTargetValue(SfzTarget::AmpegRelease, releaseTime);

        const double rawSemitones = (key - region.keyCenter) * region.pitchKeytrack / 100.0 +
                                    region.transpose + tune / 100.0;
        if (!std::isfinite(rawSemitones)) {
            return nullptr;
        }
        const double semitones = std::clamp(rawSemitones, -144.0, 144.0);
        const double rawStep = sampleRate / rate_ * std::exp2(semitones / 12.0);
        if (!std::isfinite(rawStep) || rawStep <= 0.0) {
            return nullptr;
        }
        voice.baseStep = clampStep(rawStep);
        voice.step = voice.baseStep;

        const double keyTrackDb =
            std::clamp(region.ampKeytrack * (key - region.ampKeycenter), -144.0, 48.0);
        double gain = decibels(volume) * amplitude * velocityGain(region, velocity) *
                      decibels(keyTrackDb) * extraGain;
        if (!std::isfinite(gain) || gain < 0.0) {
            return nullptr;
        }
        gain = std::clamp(gain, 0.0, kMaxGain);
        double t60 = 0.0;
        double cutoff = 0.0;
        switch (touch) {
        case Touch::Normal:
            break;
        case Touch::PalmMute: // the picking hand damps the string: darker and short
            t60 = 0.3;
            cutoff = 900.0;
            gain *= 0.85;
            break;
        case Touch::Dead: // a muted string: a click that dies at once
            t60 = 0.04;
            cutoff = 2500.0;
            gain *= 0.6;
            break;
        case Touch::Harmonic: // a node touched: only the partial, softer
            gain *= 0.8;
            break;
        }
        if (drums_) {
            const auto& level = (*drums_)[static_cast<std::size_t>(key)];
            gain *= level.mute ? 0.0 : level.volume * 0.01;
        }
        voice.gain = level_ * static_cast<float>(gain);
        if (t60 > 0.0) {
            voice.dampCoefficient = coefficient(1e-3, t60 * rate_);
        }
        if (cutoff > 0.0) {
            voice.lowPass =
                static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * cutoff / rate_));
        }

        // The envelope, in frames.
        const auto framesOf = [this](double seconds) {
            return static_cast<std::int64_t>(std::llround(std::max(seconds, 0.0) * rate_));
        };
        voice.sustain = std::clamp(sustain / 100.0, 0.0, 1.0);
        const std::int64_t attack = framesOf(attackTime);
        voice.attackStep = attack > 0 ? 1.0 / static_cast<double>(attack) : 1.0;
        voice.holdFrames = framesOf(hold);
        voice.decayFrames = framesOf(decay);
        voice.decayCoefficient = coefficient(1e-3, static_cast<double>(voice.decayFrames));
        voice.releaseCoefficient = coefficient(kSilent, std::max(releaseTime, kMinRelease) * rate_);
        voice.stageLeft = framesOf(delay);
        voice.stage = voice.stageLeft > 0 ? Stage::Delay : Stage::Attack;
        // A release region has no key to wait for: one that would loop for
        // ever (a generator, a loop) is let go as soon as it starts.
        if (!held && voice.loops && !voice.loopsHeld) {
            release(voice);
        }
        return &voice;
    }

    // The voice a new note takes: a silent one, or else the quietest released
    // one, or else the oldest.
    Voice& freeVoice() noexcept {
        Voice* best = nullptr;
        for (Voice& voice : voices_) {
            if (voice.stage == Stage::Off) {
                return voice;
            }
            if (voice.stage == Stage::Release &&
                (best == nullptr || best->stage != Stage::Release || voice.level < best->level)) {
                best = &voice;
            } else if (best == nullptr ||
                       (best->stage != Stage::Release && voice.order < best->order)) {
                best = &voice;
            }
        }
        return *best;
    }

    // The next number of the sound's own generator, in [0, 1): the same
    // sequence for every sound, so that the output depends only on the calls
    // (xorshift64*).
    double random() noexcept {
        random_ ^= random_ >> 12U;
        random_ ^= random_ << 25U;
        random_ ^= random_ >> 27U;
        const std::uint64_t bits = random_ * 0x2545F4914F6CDD1DULL;
        return static_cast<double>(bits >> 11U) * 0x1.0p-53;
    }

    // A note's own number: at least a quarter of the way round from the last
    // one, so that of four takes chosen by chance none comes twice running.
    double draw() noexcept {
        chance_ += 0.25 + 0.5 * random();
        chance_ -= std::floor(chance_);
        return chance_;
    }

    static void release(Voice& voice) noexcept {
        if (voice.stage != Stage::Off) {
            voice.stage = Stage::Release;
        }
    }

    // The envelope's level for the next frame.
    static double envelope(Voice& voice) noexcept {
        switch (voice.stage) {
        case Stage::Off:
            return 0.0;
        case Stage::Delay:
            if (--voice.stageLeft <= 0) {
                voice.stage = Stage::Attack;
            }
            return 0.0;
        case Stage::Attack:
            voice.level += voice.attackStep;
            if (voice.level >= 1.0) {
                voice.level = 1.0;
                voice.stage = Stage::Hold;
                voice.stageLeft = voice.holdFrames;
            }
            return voice.level;
        case Stage::Hold:
            if (--voice.stageLeft < 0) {
                voice.stage = Stage::Decay;
                voice.stageLeft = voice.decayFrames;
            }
            return voice.level;
        case Stage::Decay:
            voice.level = voice.sustain + (voice.level - voice.sustain) * voice.decayCoefficient;
            if (--voice.stageLeft <= 0) {
                voice.level = voice.sustain;
                voice.stage = Stage::Sustain;
            }
            return voice.level;
        case Stage::Sustain:
            if (voice.sustain <= 0.0) {
                voice.stage = Stage::Off;
            }
            return voice.level;
        case Stage::Release:
            voice.level *= voice.releaseCoefficient;
            if (voice.level < kSilent) {
                voice.stage = Stage::Off;
                return 0.0;
            }
            return voice.level;
        }
        return 0.0;
    }

    // The sample at a fractional position: four-point Hermite between the
    // frames around it, which wrap at the loop while it loops.
    float at(const Voice& voice, double position, bool looping) const noexcept {
        if (voice.frames == nullptr || !std::isfinite(position) || position < 0.0 ||
            !std::isfinite(voice.end) || voice.end <= 0.0 || position >= voice.end) {
            return 0.0f;
        }
        // A position is never negative, so truncating floors it.
        const auto index = static_cast<std::size_t>(position);
        const auto base = static_cast<double>(index);
        const auto t = static_cast<float>(position - base);
        float y0 = 0.0f;
        float y1 = 0.0f;
        float y2 = 0.0f;
        float y3 = 0.0f;
        if (index >= 1 && base + 2.0 < (looping ? voice.loopEnd : voice.end)) {
            // Inside the sample, and the loop: four frames in a row, as nearly
            // every frame of a note reads them.
            const float* frames = voice.frames + (index - 1);
            y0 = frames[0];
            y1 = frames[1];
            y2 = frames[2];
            y3 = frames[3];
        } else {
            const auto frame = [&](double spot) -> float {
                if (looping && spot >= voice.loopEnd) {
                    spot = wrapLoopPosition(spot, voice.loopStart, voice.loopEnd);
                } else if (voice.periodic && spot < 0.0) {
                    spot += voice.loopEnd; // a generator's period has no start
                }
                if (!std::isfinite(spot) || spot < 0.0 || spot >= voice.end) {
                    return 0.0f;
                }
                return voice.frames[static_cast<std::size_t>(spot)];
            };
            y0 = frame(base - 1.0);
            y1 = frame(base);
            y2 = frame(base + 1.0);
            y3 = frame(base + 2.0);
        }
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        const float value = ((c3 * t + c2) * t + c1) * t + y1;
        return std::isfinite(value) ? value : 0.0f;
    }

    template <bool Stereo = false>
    void play(Voice& voice, std::span<float> out, std::span<float> right = {},
              float pan = 0.0f) const noexcept {
        std::size_t atRight = 0;
        const bool looping = voice.loops && (!voice.loopsHeld || voice.held);
        for (float& sample : out) {
            if (voice.frames == nullptr || !std::isfinite(voice.position) || voice.position < 0.0 ||
                !std::isfinite(voice.step) || voice.step <= 0.0 || !std::isfinite(voice.end) ||
                voice.end <= 0.0) {
                voice.stage = Stage::Off;
                return;
            }
            if (looping && voice.position >= voice.loopEnd) {
                const double wrapped =
                    wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (wrapped < 0.0) {
                    voice.stage = Stage::Off;
                    return;
                }
                voice.position = wrapped;
            } else if (!looping && voice.position >= voice.end) {
                voice.stage = Stage::Off;
                return;
            }
            const double level = envelope(voice);
            if (voice.stage == Stage::Off) {
                return;
            }
            float value = at(voice, voice.position, looping) * voice.gain *
                          static_cast<float>(level * voice.damp);
            if (voice.lowPass < 1.0f) {
                voice.filtered += voice.lowPass * (value - voice.filtered);
                value = voice.filtered;
            }
            if (!std::isfinite(value)) {
                voice.stage = Stage::Off;
                return;
            }
            if constexpr (Stereo) {
                sample += value * (1.0f - pan) * 0.5f;
                right[atRight++] += value * (1.0f + pan) * 0.5f;
            } else {
                sample += value;
            }
            voice.damp *= voice.dampCoefficient;
            if (voice.glide > 0) {
                voice.step = clampStep(voice.step * voice.stepFactor);
                if (--voice.glide == 0) {
                    voice.step = clampStep(voice.baseStep * std::exp2(voice.centsTarget / 1200.0));
                }
            }
            voice.position += voice.step;
            if (looping && voice.position >= voice.loopEnd) {
                const double wrapped =
                    wrapLoopPosition(voice.position, voice.loopStart, voice.loopEnd);
                if (wrapped < 0.0) {
                    voice.stage = Stage::Off;
                    return;
                }
                voice.position = wrapped;
            } else if (!looping &&
                       (!std::isfinite(voice.position) || voice.position >= voice.end)) {
                voice.stage = Stage::Off;
                return;
            }
            if (voice.damp < kSilent * kSilent) {
                voice.stage = Stage::Off;
                return;
            }
        }
    }

    std::shared_ptr<const SfzData> data_;
    double rate_;
    std::unique_ptr<std::array<core::DrumLevel, 128>> drums_;
    float level_ = 1.0f; ///< of every voice struck
    bool fretted_;       ///< every note is picked: legato only when joined
    std::array<Voice, kVoices> voices_{};
    std::int64_t lastStroke_ = -1;
    bool alternate_ = false;
    std::vector<std::uint32_t> sequence_; ///< per region: notes it has matched
    std::array<int, core::kMidiValues> cc_{};
    int switch_ = -1;
    NoteTable<Held> notes_; ///< the notes held
    std::int64_t frame_ = 0;
    std::uint64_t order_ = 0;
    std::uint64_t random_ = 0x9E3779B97F4A7C15ULL;
    double chance_ = 0.0; ///< the last note's own number, of draw()
};

// A sample file as a bank keeps it: its channels averaged. No frames for a
// file that could not be read or holds none.
struct ReadSample {
    std::vector<float> frames;
    double rate = 0.0;
};

std::string togetherMessage(const SampleBudget& memory) {
    return std::format("the sampled instruments open together exceed {} MiB of memory",
                       memory.limit() >> 20U);
}

// The samples a program names, read on every core (the program's worker
// pool). Each task averages its file's channels as soon as it is decoded,
// so the decoded channels of a file are let go before the task reads
// another: loading holds the final samples and only the files in flight.
// Each file takes its bytes of `share` once decoded, and none is read after
// one that does not fit or once `limits` say to stop.
struct ReadSamplesResult {
    std::vector<ReadSample> samples;
    std::string error; // empty when all were read or are missing
};

ReadSamplesResult readSamples(const std::vector<std::filesystem::path>& paths,
                              const LoadLimits& limits, SampleShare& share, std::size_t maxBytes) {
    enum class Ended : std::uint8_t { Read, Stopped, OverOwn, OverTogether };
    ReadSamplesResult result;
    result.samples.resize(paths.size());
    std::atomic<Ended> ended{Ended::Read};
    core::forEachIndex(
        0, paths.size(), core::threadsFor(0, paths.size(), 2, paths.size()), [&](std::size_t i) {
            if (ended.load(std::memory_order_relaxed) != Ended::Read) {
                return;
            }
            if (limits.stop()) {
                ended.store(Ended::Stopped, std::memory_order_relaxed);
                return;
            }
            if (auto wav = readAudioFile(paths[i]); wav && wav->frames() > 0) {
                const double rate = wav->format.sampleRate;
                std::vector<float> mono = std::move(*wav).intoMono();
                const auto taken = share.take(mono.size() * sizeof(float));
                if (taken != SampleShare::Taken::Yes) {
                    ended.store(taken == SampleShare::Taken::OverOwn ? Ended::OverOwn
                                                                     : Ended::OverTogether,
                                std::memory_order_relaxed);
                    return;
                }
                result.samples[i].rate = rate;
                result.samples[i].frames = std::move(mono);
            }
        });
    switch (ended.load(std::memory_order_relaxed)) {
    case Ended::Read:
        break;
    case Ended::Stopped:
        result.error = "no longer wanted";
        break;
    case Ended::OverOwn:
        result.error = std::format("SFZ bank exceeds the {} byte sample limit", maxBytes);
        break;
    case Ended::OverTogether:
        result.error = togetherMessage(*limits.memory);
        break;
    }
    return result;
}

// Whether a library's name for a control holds one of `words`, in any case.
bool names(std::string_view label, std::initializer_list<std::string_view> words) {
    std::string lower(label);
    std::ranges::transform(lower, lower.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return std::ranges::any_of(
        words, [&lower](std::string_view word) { return lower.find(word) != std::string::npos; });
}

// Whether a region's choice or its sound depends on controller `cc`.
bool listensTo(const SfzProgram& program, int cc) {
    return std::ranges::any_of(program.regions, [cc](const SfzRegion& region) {
        return std::ranges::any_of(region.ccRanges,
                                   [cc](const SfzCcRange& range) { return range.cc == cc; }) ||
               std::ranges::any_of(region.ccModulations, [cc](const SfzCcModulation& modulation) {
                   return modulation.cc == cc;
               });
    });
}

// The library's keyswitches and controllers for the techniques, by their names:
// the first keyswitch named for each, and for a palm mute without one, a
// controller named for muting that some region listens to.
SfzTechniques findTechniques(const SfzProgram& program) {
    SfzTechniques found;
    // The keyswitch plain notes play on: the one the library starts on.
    int started = -1;
    for (const SfzRegion& region : program.regions) {
        if (region.swDefault >= 0) {
            started = region.swDefault;
            break;
        }
    }
    for (const SfzRegion& region : program.regions) {
        if (region.swLast < 0) {
            continue;
        }
        SfzTechnique* technique = nullptr;
        if (names(region.swLabel, {"harm"})) {
            technique = &found.of(core::Technique::Harmonic);
        } else if (names(region.swLabel, {"dead", "ghost"})) {
            technique = &found.of(core::Technique::Dead);
        } else if (names(region.swLabel, {"palm", "mute"})) {
            technique = &found.of(core::Technique::PalmMute);
        } else if (names(region.swLabel, {"legato", "hammer", "pull", "slur"})) {
            technique = &found.legato;
        } else if (names(region.swLabel, {"slap"})) {
            technique = &found.of(core::Technique::Slap);
        } else if (names(region.swLabel, {"pop"})) {
            technique = &found.of(core::Technique::Pop);
        } else if (names(region.swLabel, {"tap"})) {
            technique = &found.of(core::Technique::Tap);
        } else if (region.swLast == started ||
                   names(region.swLabel, {"sustain", "normal", "open", "plain"})) {
            // The keyswitch of plain notes, which brings them back (ADR-0445).
            technique = &found.of(core::Technique::Plain);
        }
        if (technique != nullptr && !technique->found()) {
            *technique = {.keyswitch = region.swLast, .cc = -1, .label = region.swLabel};
        }
    }
    SfzTechnique& palmMute = found.of(core::Technique::PalmMute);
    for (int cc = 0; cc <= core::kMidiMax && !palmMute.found(); ++cc) {
        const std::string& label = program.ccLabels[static_cast<std::size_t>(cc)];
        if (names(label, {"palm", "mut"}) && listensTo(program, cc)) {
            palmMute = {.keyswitch = -1, .cc = cc, .label = label};
        }
    }
    return found;
}

std::vector<float> generator(std::string_view name) {
    if (name == "*sine") {
        std::vector<float> frames(kGeneratorFrames);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            frames[i] =
                static_cast<float>(std::sin(2.0 * std::numbers::pi * static_cast<double>(i) /
                                            static_cast<double>(kGeneratorFrames)));
        }
        return frames;
    }
    if (name == "*silence") {
        return std::vector<float>(kGeneratorFrames, 0.0f);
    }
    return {};
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
finishBank(std::shared_ptr<SfzData> data, SfzProgram program,
           std::span<const std::uint32_t> sampleOfRegion);

std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankImpl(SfzProgram program, const detail::SfzRoot* preopenedRoot,
                const std::filesystem::path& folder, std::string name,
                const detail::SfzBudget& budget, const LoadLimits& limits) {
    if (program.regions.size() > budget.maxRegions) {
        return std::unexpected(
            std::format("SFZ bank exceeds the {} region limit", budget.maxRegions));
    }
    auto data = std::make_shared<SfzData>(budget.maxBytes, limits.memory);
    data->name = std::move(name);

    // Deduplicate sample names after lexically_normal() (and generator names verbatim).
    std::map<std::string, std::uint32_t> keyIndexOf;
    std::vector<std::string> uniqueKeys;
    std::vector<std::uint32_t> regionKey(program.regions.size(), 0);
    for (std::size_t r = 0; r < program.regions.size(); ++r) {
        const std::string& rawSample = program.regions[r].sample;
        std::string key =
            rawSample.starts_with('*') ? rawSample : detail::normalizeLexicalSamplePath(rawSample);
        const auto [it, inserted] =
            keyIndexOf.try_emplace(key, static_cast<std::uint32_t>(uniqueKeys.size()));
        if (inserted) {
            uniqueKeys.push_back(std::move(key));
        }
        regionKey[r] = it->second;
    }

    // Resolve paths and deduplicate again by canonical resolved path so aliases/symlinks
    // pointing to the same file are decoded and stored once.
    std::vector<std::filesystem::path> files;
    std::map<std::filesystem::path, std::size_t> fileIndexOf;
    std::vector<std::size_t> fileOf(uniqueKeys.size(), uniqueKeys.size());
    const bool hasFileSamples = std::ranges::any_of(
        uniqueKeys, [](const std::string& sampleName) { return !sampleName.starts_with('*'); });
    std::optional<detail::SfzRoot> ownedRoot;
    const detail::SfzRoot* root = preopenedRoot;
    if (root == nullptr && hasFileSamples) {
        if (auto opened = detail::SfzRoot::open(folder); opened) {
            ownedRoot = std::move(*opened);
            root = &*ownedRoot;
        }
    }
    for (std::size_t i = 0; i < uniqueKeys.size(); ++i) {
        if (!uniqueKeys[i].starts_with('*') && root != nullptr) {
            if (auto resolved = root->resolve(uniqueKeys[i]); resolved) {
                const auto [it, inserted] = fileIndexOf.try_emplace(*resolved, files.size());
                if (inserted) {
                    files.push_back(*resolved);
                }
                fileOf[i] = it->second;
            }
        }
    }
    if (files.size() > budget.maxSamples) {
        return std::unexpected(
            std::format("SFZ bank exceeds the {} sample file limit", budget.maxSamples));
    }

    auto read = readSamples(files, limits, data->memory, budget.maxBytes);
    if (!read.error.empty()) {
        return std::unexpected(std::move(read.error));
    }

    std::vector<std::uint32_t> sampleOfFile(files.size(), UINT32_MAX);
    std::vector<std::uint32_t> sampleOfKey(uniqueKeys.size(), UINT32_MAX);
    std::vector<bool> usableKey(uniqueKeys.size(), false);
    for (std::size_t i = 0; i < uniqueKeys.size(); ++i) {
        if (uniqueKeys[i].starts_with('*')) {
            std::vector<float> frames = generator(uniqueKeys[i]);
            if (!frames.empty()) {
                sampleOfKey[i] = static_cast<std::uint32_t>(data->samples.size());
                data->samples.push_back(
                    SfzSample{.frames = std::move(frames), .rate = 0.0, .generator = true});
                usableKey[i] = true;
            }
        } else if (fileOf[i] < read.samples.size()) {
            const std::size_t fileIdx = fileOf[i];
            if (sampleOfFile[fileIdx] != UINT32_MAX) {
                sampleOfKey[i] = sampleOfFile[fileIdx];
                usableKey[i] = true;
            } else if (!read.samples[fileIdx].frames.empty()) {
                const std::uint32_t sampleIdx = static_cast<std::uint32_t>(data->samples.size());
                SfzSample sample;
                sample.frames = std::move(read.samples[fileIdx].frames);
                sample.rate = clampSampleRate(read.samples[fileIdx].rate);
                data->samples.push_back(std::move(sample));
                sampleOfFile[fileIdx] = sampleIdx;
                sampleOfKey[i] = sampleIdx;
                usableKey[i] = true;
            }
        }
    }

    for (auto& index : regionKey) {
        index = usableKey[index] ? sampleOfKey[index] : UINT32_MAX;
    }
    return finishBank(std::move(data), std::move(program), regionKey);
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
finishBank(std::shared_ptr<SfzData> data, SfzProgram kept,
           std::span<const std::uint32_t> sampleOfRegion) {
    // The regions whose sample was read, and the keys that strike them.
    auto regions = std::move(kept.regions);
    kept.regions.clear();
    kept.regions.reserve(regions.size());
    std::set<std::string> missing;
    for (std::size_t idx = 0; idx < regions.size(); ++idx) {
        auto& rawRegion = regions[idx];
        if (sampleOfRegion[idx] == UINT32_MAX) {
            missing.insert(rawRegion.sample);
            continue;
        }
        if (rawRegion.end == 0) {
            continue;
        }
        SfzRegion region = std::move(rawRegion);
        clampRegionBounds(region);
        const auto r = static_cast<std::uint32_t>(kept.regions.size());
        data->regionSample.push_back(sampleOfRegion[idx]);
        const int lo = core::clampMidi(region.loKey);
        const int hi = core::clampMidi(region.hiKey);
        for (int key = lo; key <= hi; ++key) {
            auto& list = region.trigger == SfzTrigger::Release
                             ? data->offKey[static_cast<std::size_t>(key)]
                             : data->onKey[static_cast<std::size_t>(key)];
            list.push_back(r);
        }
        if (region.swLoKey >= 0 && region.swHiKey >= region.swLoKey) {
            for (int key = region.swLoKey; key <= std::min(region.swHiKey, core::kMidiMax); ++key) {
                data->switches[static_cast<std::size_t>(key)] = true;
            }
        }
        if (core::isMidi(region.swLast)) {
            data->switches[static_cast<std::size_t>(region.swLast)] = true;
            const auto select = [&](std::string_view label, int& key) {
                if (key < 0 && region.swLabel == label) {
                    key = region.swLast;
                }
            };
            select("HammerOn", data->hammer);
            select("PullOff", data->pull);
            select("SlideUp", data->slideUp);
            select("SlideDown", data->slideDown);
            select("SlideIn", data->slideIn);
            select("SlideOut", data->slideOut);
            select("Pinch", data->pinch);
            select("Accent", data->accent);
        }
        if (data->defaultSwitch < 0 && region.swDefault >= 0) {
            data->defaultSwitch = region.swDefault;
        }
        kept.regions.push_back(std::move(region));
    }
    data->missing.assign(missing.begin(), missing.end());
    if (kept.regions.empty()) {
        return std::unexpected(data->missing.empty() ? std::string("no region with a sample")
                                                     : std::format("no sample could be read: {}",
                                                                   data->missing.front()));
    }
    std::vector<bool> usedSample(data->samples.size(), false);
    for (const std::uint32_t sampleIdx : data->regionSample) {
        usedSample[sampleIdx] = true;
    }
    for (std::size_t i = 0; i < data->samples.size(); ++i) {
        if (!usedSample[i] && !data->samples[i].frames.empty()) {
            if (!data->samples[i].generator) {
                data->memory.give(data->samples[i].frames.size() * sizeof(float));
            }
            data->samples[i] = SfzSample{};
        }
    }
    data->techniques = sfzTechniques(kept);
    const auto& labels = kept.ccLabels;
    const auto labelled = [&](std::string_view label) {
        const auto it = std::ranges::find(labels, label);
        return it != labels.end() ? static_cast<int>(it - labels.begin()) : -1;
    };
    data->stringController = labelled("StringNumber");
    data->strokeController = labelled("Stroke");
    data->program = std::move(kept);
    return std::make_shared<const SfzBank>(std::move(data));
}

} // namespace

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::fromSamples(SfzProgram program, std::map<std::string, MonoRecording> samples,
                     std::string name, const LoadLimits& limits) {
    const detail::SfzBudget budget;
    if (program.regions.size() > budget.maxRegions || samples.size() > budget.maxSamples) {
        return std::unexpected("instrument exceeds sampler limits");
    }
    auto data = std::make_shared<SfzData>(budget.maxBytes, limits.memory);
    data->name = std::move(name);
    std::map<std::string, std::uint32_t> ids;
    data->samples.reserve(samples.size());
    for (auto& [key, recording] : samples) {
        if (recording.frames.empty() || !std::isfinite(recording.rate) || recording.rate <= 0) {
            return std::unexpected("invalid recording");
        }
        switch (data->memory.take(recording.frames.size() * sizeof(float))) {
        case SampleShare::Taken::Yes:
            break;
        case SampleShare::Taken::OverOwn:
            return std::unexpected("sampler memory limit reached");
        case SampleShare::Taken::OverTogether:
            return std::unexpected(togetherMessage(*limits.memory));
        }
        ids.emplace(key, static_cast<std::uint32_t>(data->samples.size()));
        data->samples.push_back(
            {.frames = std::move(recording.frames), .rate = clampSampleRate(recording.rate)});
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(program.regions.size());
    for (const auto& region : program.regions) {
        auto found = ids.find(region.sample);
        if (found == ids.end()) {
            return std::unexpected("recording missing from instrument");
        }
        indices.push_back(found->second);
    }
    return finishBank(std::move(data), std::move(program), indices);
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::open(const std::filesystem::path& path, const LoadLimits& limits) {
    return detail::openSfzBankBounded(path, {}, limits);
}

namespace detail {

std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankBounded(SfzProgram program, const std::filesystem::path& folder, std::string name,
                   const SfzBudget& budget, const LoadLimits& limits) {
    return loadSfzBankImpl(std::move(program), nullptr, folder, std::move(name), budget, limits);
}

std::expected<std::shared_ptr<const SfzBank>, std::string>
openSfzBankBounded(const std::filesystem::path& path, const SfzBudget& budget,
                   const LoadLimits& limits) {
    auto read = readSfzWithRoot(path, budget);
    if (!read) {
        return std::unexpected(std::move(read.error()));
    }
    auto bank = loadSfzBankImpl(std::move(read->program), &read->root, {}, files::utf8(path.stem()),
                                budget, limits);
    if (!bank) {
        return std::unexpected(std::format("{}: {}", files::genericUtf8(path), bank.error()));
    }
    return bank;
}

} // namespace detail

std::expected<std::shared_ptr<const SfzBank>, std::string>
SfzBank::load(SfzProgram program, const std::filesystem::path& folder, std::string name,
              const LoadLimits& limits) {
    return detail::loadSfzBankBounded(std::move(program), folder, std::move(name), {}, limits);
}

SfzBank::SfzBank(std::shared_ptr<const SfzData> data) : data_(std::move(data)) {}

std::weak_ptr<const void> SfzBank::samples() const noexcept {
    return data_;
}

core::TrackTechniques SfzTechniques::controls() const noexcept {
    core::TrackTechniques written;
    for (std::size_t i = 0; i < techniques.size(); ++i) {
        written.controls[i] = {.keyswitch = static_cast<std::int16_t>(techniques[i].keyswitch),
                               .cc = static_cast<std::int16_t>(techniques[i].cc)};
    }
    return written;
}

SfzTechniques sfzTechniques(const SfzProgram& program) {
    return findTechniques(program);
}

std::expected<SfzTechniques, std::string> readSfzTechniques(const std::filesystem::path& path) {
    auto program = readSfz(path);
    if (!program) {
        return std::unexpected(program.error());
    }
    return sfzTechniques(*program);
}

bool sfzPlays(SfzTracks tracks, const core::Instrument& instrument) noexcept {
    if (instrument.kind == core::InstrumentKind::Percussion) {
        return false;
    }
    switch (tracks) {
    case SfzTracks::Pitched:
        return true;
    case SfzTracks::Guitars:
        return instrument.midiProgram >= 24 && instrument.midiProgram <= 31;
    case SfzTracks::Basses:
        return instrument.midiProgram >= 32 && instrument.midiProgram <= 39;
    }
    return false;
}

std::string_view sfzTracksName(SfzTracks tracks) noexcept {
    switch (tracks) {
    case SfzTracks::Pitched:
        return "pitched";
    case SfzTracks::Guitars:
        return "guitars";
    case SfzTracks::Basses:
        return "basses";
    }
    return "pitched";
}

std::optional<SfzTracks> sfzTracksFromName(std::string_view name) noexcept {
    for (const SfzTracks tracks : {SfzTracks::Pitched, SfzTracks::Guitars, SfzTracks::Basses}) {
        if (name == sfzTracksName(tracks)) {
            return tracks;
        }
    }
    return std::nullopt;
}

const std::string& SfzBank::name() const noexcept {
    return data_->name;
}

const SfzProgram& SfzBank::program() const noexcept {
    return data_->program;
}

const std::vector<std::string>& SfzBank::missingSamples() const noexcept {
    return data_->missing;
}

std::size_t SfzBank::sampleCount() const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(
        data_->samples, [](const SfzSample& s) { return !s.generator && !s.frames.empty(); }));
}

std::size_t SfzBank::sampleBytes() const noexcept {
    return data_->memory.bytes();
}

const SfzTechniques& SfzBank::techniques() const noexcept {
    return data_->techniques;
}

SoundChoice SfzBank::choose(const core::Instrument& instrument) const {
    return {.name = data_->name,
            .origin = SoundOrigin::Library,
            .library = data_->name,
            .drive = namesADrive(data_->name) ? std::nullopt : driveFor(instrument),
            .techniques = data_->techniques.controls(),
            .missingSamples = data_->missing.size(),
            .sources = {data_.get()}};
}

std::unique_ptr<TrackSound> SfzBank::make(const core::Instrument& instrument, double sampleRate,
                                          bool driven) const {
    const double safeRate = clampSampleRate(sampleRate);
    auto sound = std::make_unique<SfzSound>(data_, safeRate,
                                            instrument.kind == core::InstrumentKind::Fretted);
    sound->configureDrums(instrument);
    std::unique_ptr<TrackSound> answering = instrument.kind == core::InstrumentKind::Fretted
                                                ? soundByString(std::move(sound))
                                                : soundByKey(std::move(sound));
    if (const auto drive = driveFor(instrument); driven && drive && !namesADrive(data_->name)) {
        return drivenSound(std::move(answering), *drive, safeRate);
    }
    return answering;
}

} // namespace ghostnote::audio
