// SPDX-License-Identifier: AGPL-3.0-or-later
#include "program_set.hpp"

#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace ghostnote::audio::detail {
namespace {

constexpr int kKeys = core::kMidiMax + 1;

// A track's sound over several programs (ADR-0208): one sound of the bank
// for each. Notes are struck on the program chosen last; a key's release,
// glides and legato go to the sound that struck it, and every sound renders,
// so notes struck before a change ring on through it.
class ProgramSet final : public TrackSound {
public:
    struct Member {
        int program = 0;
        std::unique_ptr<TrackSound> sound;
    };

    explicit ProgramSet(std::vector<Member> members)
        : members_(std::move(members)),
          stereo_(
              std::ranges::all_of(members_, [](const Member& m) { return m.sound->stereo(); })) {}

    void noteOn(int key, int velocity, Touch touch) noexcept override {
        noteOnString(key, velocity, touch, 0);
    }

    void noteOnString(int key, int velocity, Touch touch, int string) noexcept override {
        noteOnAttack(key, velocity, touch, string, Attack::Auto);
    }
    void noteOnAttack(int key, int velocity, Touch touch, int string,
                      Stroke attack) noexcept override {
        if (key >= 0 && key < kKeys) {
            struck_[static_cast<std::size_t>(key)] = static_cast<std::uint8_t>(active_);
        }
        members_[active_].sound->noteOnAttack(key, velocity, touch, string, attack);
    }

    void noteOff(int key) noexcept override { holder(key).noteOff(key); }

    void glide(int key, double cents, double seconds) noexcept override {
        holder(key).glide(key, cents, seconds);
    }

    void legato(int key, double cents, int velocity) noexcept override {
        holder(key).legato(key, cents, velocity);
    }

    void changeProgram(int program) noexcept override {
        const auto found = std::ranges::find(members_, program, &Member::program);
        if (found != members_.end()) {
            active_ = static_cast<std::size_t>(found - members_.begin());
        }
    }

    void releaseAll() noexcept override {
        for (const Member& member : members_) {
            member.sound->releaseAll();
        }
    }

    void reset() noexcept override {
        for (const Member& member : members_) {
            member.sound->reset();
        }
    }

    void render(std::span<float> out) noexcept override {
        for (const Member& member : members_) {
            member.sound->render(out);
        }
    }

    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }

    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        for (const Member& member : members_) {
            member.sound->renderStereo(left, right);
        }
    }

    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        std::size_t voices = 0;
        for (const Member& member : members_) {
            voices += member.sound->activeVoices();
        }
        return voices;
    }

private:
    // The sound that struck `key` last.
    [[nodiscard]] TrackSound& holder(int key) const noexcept {
        const std::size_t member =
            key >= 0 && key < kKeys ? struck_[static_cast<std::size_t>(key)] : active_;
        return *members_[std::min(member, members_.size() - 1)].sound;
    }

    std::vector<Member> members_;
    bool stereo_;
    std::size_t active_ = 0;
    std::array<std::uint8_t, kKeys> struck_{};
};

core::Instrument playing(const core::Instrument& instrument, int program) {
    core::Instrument result = instrument;
    result.midiProgram = program;
    return result;
}

} // namespace

std::vector<int> programsOf(const core::Instrument& instrument, std::span<const MixPoint> points) {
    std::vector<int> programs{instrument.midiProgram};
    for (const MixPoint& point : points) {
        const int program = static_cast<int>(point.value);
        if (std::ranges::find(programs, program) == programs.end()) {
            programs.push_back(program);
        }
    }
    return programs;
}

std::unique_ptr<TrackSound> soundFor(const SoundBank& bank, const core::Instrument& instrument,
                                     std::span<const int> programs, double sampleRate,
                                     bool undriven) {
    const auto one = [&](const core::Instrument& played) {
        return undriven ? bank.undrivenSound(played, sampleRate) : bank.sound(played, sampleRate);
    };
    if (programs.size() <= 1) {
        return one(instrument);
    }
    std::vector<ProgramSet::Member> members;
    members.reserve(programs.size());
    for (const int program : programs) {
        members.push_back({.program = program, .sound = one(playing(instrument, program))});
    }
    return std::make_unique<ProgramSet>(std::move(members));
}

std::vector<const void*> sourcesOf(const SoundBank& bank, const core::Instrument& instrument,
                                   std::span<const int> programs) {
    std::vector<const void*> sources;
    sources.reserve(programs.size());
    for (const int program : programs) {
        sources.push_back(bank.source(playing(instrument, program)));
    }
    return sources;
}

} // namespace ghostnote::audio::detail
