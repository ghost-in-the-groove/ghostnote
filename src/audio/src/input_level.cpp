// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/input_level.hpp>

#include "program_set.hpp"
#include "track_engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr std::size_t kNoteFrames = 24000; // half a second at kProbeRate
constexpr std::size_t kBlockFrames = 512;
constexpr int kVelocity = 110;
constexpr double kSilent = 1.0e-12; // mean power below which a sound is silent

// A few keys across the instrument's range.
std::array<int, 4> keysOf(core::InstrumentKind kind) noexcept {
    switch (kind) {
    case core::InstrumentKind::Fretted:
        return {40, 52, 64, 76}; // E2 up to E5
    case core::InstrumentKind::Percussion:
        return {36, 38, 42, 49};
    case core::InstrumentKind::Keyboard:
    case core::InstrumentKind::Pitched:
        break;
    }
    return {48, 60, 72, 84};
}

} // namespace

InputLevel probeInputLevel(const SoundBank& bank, const core::Instrument& instrument,
                           std::span<const int> programs) {
    const std::unique_ptr<TrackSound> sound =
        detail::soundFor(bank, instrument, programs, kProbeRate, true);
    const bool stereo = sound->stereo();
    std::vector<float> left(kBlockFrames);
    std::vector<float> right(stereo ? kBlockFrames : 0);
    double power = 0.0;
    std::size_t samples = 0;
    for (const int key : keysOf(instrument.kind)) {
        sound->reset();
        sound->noteOn(key, kVelocity, Touch::Normal);
        for (std::size_t at = 0; at < kNoteFrames; at += kBlockFrames) {
            const std::size_t n = std::min(kBlockFrames, kNoteFrames - at);
            std::fill(left.begin(), left.end(), 0.0f);
            std::fill(right.begin(), right.end(), 0.0f);
            if (stereo) {
                sound->renderStereo(std::span(left).first(n), std::span(right).first(n));
            } else {
                sound->render(std::span(left).first(n));
            }
            for (std::size_t i = 0; i < n; ++i) {
                power += static_cast<double>(left[i]) * static_cast<double>(left[i]);
                if (stereo) {
                    power += static_cast<double>(right[i]) * static_cast<double>(right[i]);
                }
            }
            samples += stereo ? 2 * n : n;
        }
    }
    sound->reset();
    InputLevel level;
    const double mean = samples > 0 ? power / static_cast<double>(samples) : 0.0;
    if (!(mean > kSilent)) {
        level.silent = true;
        return level;
    }
    level.measuredDb = 10.0 * std::log10(mean);
    const double wanted = kRigReferenceDb - level.measuredDb;
    const double db = std::clamp(wanted, -kMaxProbeGainDb, kMaxProbeGainDb);
    level.limited = db != wanted;
    level.gain = std::pow(10.0, db / 20.0);
    return level;
}

InputLevel InputLevels::of(const SoundBank& bank, const core::Instrument& instrument,
                           std::span<const int> programs) {
    Key key{.bank = &bank,
            .kind = instrument.kind,
            .programs = std::vector<int>(programs.begin(), programs.end()),
            .sources = detail::sourcesOf(bank, instrument, programs)};
    {
        const std::scoped_lock lock(mutex_);
        const auto found = kept_.find(key);
        if (found != kept_.end()) {
            ++hits_;
            return found->second;
        }
    }
    // Probed outside the lock: two threads asking at once may each probe, and
    // the answer is the same.
    const InputLevel level = probeInputLevel(bank, instrument, programs);
    ++probes_;
    const std::scoped_lock lock(mutex_);
    kept_.insert_or_assign(std::move(key), level);
    return level;
}

std::vector<std::optional<InputLevel>> songInputLevels(const core::Song& song,
                                                       const Sequence& sequence,
                                                       const SoundBank& bank, InputLevels* kept) {
    InputLevels fresh;
    InputLevels& levels = kept != nullptr ? *kept : fresh;
    std::vector<std::optional<InputLevel>> out(song.trackCount());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (detail::playedRig(song.track(t)) == nullptr) {
            continue;
        }
        const core::Instrument& instrument = song.track(t).instrument();
        const std::vector<int> programs =
            detail::programsOf(instrument, sequence.mixPoints(t, core::MixParameter::Program));
        out[t] = levels.of(bank, instrument, programs);
    }
    return out;
}

void InputLevels::forget() {
    const std::scoped_lock lock(mutex_);
    kept_.clear();
}

} // namespace ghostnote::audio
