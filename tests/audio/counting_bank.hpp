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

    [[nodiscard]] std::unique_ptr<TrackSound> sound(const core::Instrument& instrument,
                                                    double sampleRate) const override {
        ++made_;
        return std::make_unique<Counted>(bank_->sound(instrument, sampleRate),
                                         frames_[program(instrument)], onReset);
    }

    [[nodiscard]] std::string soundName(const core::Instrument& instrument) const override {
        return bank_->soundName(instrument);
    }

    /// How many sounds the bank has made.
    [[nodiscard]] std::size_t made() const noexcept { return made_.load(); }

    /// The frames rendered so far by the sounds of instruments of `program`.
    [[nodiscard]] std::size_t frames(int program) const noexcept {
        return frames_[static_cast<std::size_t>(program)].load();
    }

    std::function<void()> onReset;

private:
    class Counted final : public TrackSound {
    public:
        Counted(std::unique_ptr<TrackSound> sound, std::atomic<std::size_t>& frames,
                const std::function<void()>& onReset) noexcept
            : sound_(std::move(sound)), frames_(frames), onReset_(onReset) {}

        void noteOn(int key, int velocity, Touch touch) noexcept override {
            sound_->noteOn(key, velocity, touch);
        }
        void noteOff(int key) noexcept override { sound_->noteOff(key); }
        void glide(int key, double cents, double seconds) noexcept override {
            sound_->glide(key, cents, seconds);
        }
        void legato(int key, double cents, int velocity) noexcept override {
            sound_->legato(key, cents, velocity);
        }
        void changeProgram(int program) noexcept override { sound_->changeProgram(program); }
        void releaseAll() noexcept override { sound_->releaseAll(); }
        void reset() noexcept override {
            if (onReset_) {
                onReset_();
            }
            sound_->reset();
        }
        void render(std::span<float> out) noexcept override {
            frames_ += out.size();
            sound_->render(out);
        }
        [[nodiscard]] bool stereo() const noexcept override { return sound_->stereo(); }
        void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
            frames_ += left.size();
            sound_->renderStereo(left, right);
        }
        [[nodiscard]] std::size_t activeVoices() const noexcept override {
            return sound_->activeVoices();
        }

    private:
        std::unique_ptr<TrackSound> sound_;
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
