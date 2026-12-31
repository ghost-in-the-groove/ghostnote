// SPDX-License-Identifier: AGPL-3.0-or-later
#include "program_set.hpp"

#include <algorithm>
#include <utility>

namespace ghostnote::audio::detail {
namespace {

// A track's sound over several programs (ADR-0208): one sound of the bank
// for each, the notes struck on the program chosen last.
class ProgramSet final : public SoundSet {
public:
    ProgramSet(std::span<const int> programs, std::vector<std::unique_ptr<TrackSound>> sounds)
        : SoundSet(std::move(sounds)), programs_(programs.begin(), programs.end()) {}

    void noteOn(NoteStrike note) noexcept override { strikeOn(active_, note); }

    void changeProgram(int program) noexcept override {
        const auto found = std::ranges::find(programs_, program);
        if (found != programs_.end()) {
            active_ = static_cast<std::size_t>(found - programs_.begin());
        }
    }

private:
    std::vector<int> programs_;
    std::size_t active_ = 0;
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
                                     bool driven) {
    const auto one = [&](const core::Instrument& played) {
        return bank.make(played, sampleRate, driven);
    };
    if (programs.size() <= 1) {
        return one(instrument);
    }
    std::vector<std::unique_ptr<TrackSound>> sounds;
    sounds.reserve(programs.size());
    for (const int program : programs) {
        sounds.push_back(one(playing(instrument, program)));
    }
    return std::make_unique<ProgramSet>(programs, std::move(sounds));
}

std::vector<const void*> sourcesOf(const SoundBank& bank, const core::Instrument& instrument,
                                   std::span<const int> programs) {
    std::vector<const void*> sources;
    sources.reserve(programs.size());
    for (const int program : programs) {
        const std::vector<const void*> from = bank.choose(playing(instrument, program)).sources;
        sources.insert(sources.end(), from.begin(), from.end());
    }
    return sources;
}

bool readAsPlayed(const SoundBank& bank, const core::Instrument& instrument,
                  std::span<const int> programs) {
    return std::ranges::any_of(
        programs, [&](int program) { return bank.choose(playing(instrument, program)).asPlayed; });
}

} // namespace ghostnote::audio::detail
