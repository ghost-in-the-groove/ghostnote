// SPDX-License-Identifier: AGPL-3.0-or-later
// A sound bank for tests that counts what each track's sound renders: the
// sounds of another bank (the built-in synthesizer's unless told), with the
// frames they render counted by the General MIDI program of their instrument.
#pragma once

#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>

namespace ghostnote::audio::test {

class CountingBank final : public SoundBank {
public:
    explicit CountingBank(std::shared_ptr<const SoundBank> bank = builtinBank())
        : bank_(std::move(bank)) {}

    [[nodiscard]] std::unique_ptr<TrackSound> make(const core::Instrument& instrument,
                                                   double sampleRate, bool driven) const override {
        ++made_;
        return std::make_unique<Counted>(bank_->make(instrument, sampleRate, driven),
                                         frames_[program(instrument)], onReset);
    }

    [[nodiscard]] SoundChoice choose(const core::Instrument& instrument) const override {
        return {.name = bank_->choose(instrument).name, .sources = {this}};
    }

    /// How many sounds the bank has made.
    [[nodiscard]] std::size_t made() const noexcept { return made_.load(); }

    /// The frames rendered so far by the sounds of instruments of `program`.
    [[nodiscard]] std::size_t frames(int program) const noexcept {
        return frames_[static_cast<std::size_t>(program)].load();
    }

    std::function<void()> onReset;

private:
    class Counted final : public WrappedSound {
    public:
        Counted(std::unique_ptr<TrackSound> sound, std::atomic<std::size_t>& frames,
                const std::function<void()>& reset) noexcept
            : WrappedSound(std::move(sound)), frames_(frames), onReset_(reset) {}

        void reset() noexcept override {
            if (onReset_) {
                onReset_();
            }
            WrappedSound::reset();
        }
        void render(std::span<float> out) noexcept override {
            frames_ += out.size();
            inner().render(out);
        }
        [[nodiscard]] bool stereo() const noexcept override { return inner().stereo(); }
        void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
            frames_ += left.size();
            inner().renderStereo(left, right);
        }

    private:
        std::atomic<std::size_t>& frames_;
        const std::function<void()>& onReset_;
    };

    [[nodiscard]] static std::size_t program(const core::Instrument& instrument) noexcept {
        return static_cast<std::size_t>(instrument.midiProgram) % 128U;
    }

    std::shared_ptr<const SoundBank> bank_;
    mutable std::array<std::atomic<std::size_t>, 128> frames_{};
    mutable std::atomic<std::size_t> made_{0};
};

} // namespace ghostnote::audio::test
