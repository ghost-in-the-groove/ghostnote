// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace ghostnote::audio {

void InstrumentSound::legato(int key, double cents, int /*velocity*/) noexcept {
    glide(key, cents, 0.0);
}

void InstrumentSound::changeProgram(int /*program*/) noexcept {}

void InstrumentSound::position(std::int64_t /*frame*/) noexcept {}

bool InstrumentSound::stereo() const noexcept {
    return false;
}

void renderInMiddle(TrackSound& sound, std::span<float> left, std::span<float> right) noexcept {
    std::array<float, 256> block{};
    while (!left.empty()) {
        const std::span<float> mono = std::span(block).first(std::min(left.size(), block.size()));
        std::ranges::fill(mono, 0.0f);
        sound.render(mono);
        for (std::size_t i = 0; i < mono.size(); ++i) {
            const float half = 0.5f * mono[i];
            left[i] += half;
            right[i] += half;
        }
        left = left.subspan(mono.size());
        right = right.subspan(mono.size());
    }
}

void InstrumentSound::renderStereo(std::span<float> left, std::span<float> right) noexcept {
    renderInMiddle(*this, left, right);
}

WrappedSound::WrappedSound(std::unique_ptr<TrackSound> sound) noexcept : sound_(std::move(sound)) {}

void WrappedSound::noteOn(NoteStrike note) noexcept {
    sound_->noteOn(note);
}

void WrappedSound::noteOff(int key) noexcept {
    sound_->noteOff(key);
}

void WrappedSound::glide(int key, double cents, double seconds) noexcept {
    sound_->glide(key, cents, seconds);
}

void WrappedSound::legato(int key, double cents, int velocity) noexcept {
    sound_->legato(key, cents, velocity);
}

void WrappedSound::changeProgram(int program) noexcept {
    sound_->changeProgram(program);
}

void WrappedSound::position(std::int64_t frame) noexcept {
    sound_->position(frame);
}

void WrappedSound::releaseAll() noexcept {
    sound_->releaseAll();
}

void WrappedSound::reset() noexcept {
    sound_->reset();
}

std::size_t WrappedSound::activeVoices() const noexcept {
    return sound_->activeVoices();
}

SoundSet::SoundSet(std::vector<std::unique_ptr<TrackSound>> sounds)
    : sounds_(std::move(sounds)), struck_(core::kMidiValues, 0),
      stereo_(std::ranges::any_of(sounds_, [](const auto& sound) { return sound->stereo(); })) {}

void SoundSet::strikeOn(std::size_t index, NoteStrike note) noexcept {
    if (core::isMidi(note.key)) {
        struck_[static_cast<std::size_t>(note.key)] = static_cast<std::uint8_t>(index);
    }
    sounds_[index]->noteOn(note);
}

TrackSound& SoundSet::holder(int key) const noexcept {
    return *sounds_[core::isMidi(key) ? struck_[static_cast<std::size_t>(key)] : 0];
}

void SoundSet::noteOff(int key) noexcept {
    holder(key).noteOff(key);
}

void SoundSet::glide(int key, double cents, double seconds) noexcept {
    holder(key).glide(key, cents, seconds);
}

void SoundSet::legato(int key, double cents, int velocity) noexcept {
    holder(key).legato(key, cents, velocity);
}

void SoundSet::position(std::int64_t frame) noexcept {
    for (const auto& sound : sounds_) {
        sound->position(frame);
    }
}

void SoundSet::releaseAll() noexcept {
    for (const auto& sound : sounds_) {
        sound->releaseAll();
    }
}

void SoundSet::reset() noexcept {
    for (const auto& sound : sounds_) {
        sound->reset();
    }
}

void SoundSet::render(std::span<float> out) noexcept {
    for (const auto& sound : sounds_) {
        sound->render(out);
    }
}

void SoundSet::renderStereo(std::span<float> left, std::span<float> right) noexcept {
    for (const auto& sound : sounds_) {
        sound->renderStereo(left, right);
    }
}

std::size_t SoundSet::activeVoices() const noexcept {
    std::size_t voices = 0;
    for (const auto& sound : sounds_) {
        voices += sound->activeVoices();
    }
    return voices;
}

} // namespace ghostnote::audio
