// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/track_sound.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace ghostnote::audio {

void InstrumentSound::legato(NoteStrike note, double cents) noexcept {
    glide(note, cents, 0.0);
}

std::int64_t InstrumentSound::leadOf(NoteStrike /*note*/) const noexcept {
    return 0;
}

void InstrumentSound::noteOnAhead(NoteStrike note, std::int64_t /*frames*/) noexcept {
    noteOn(note);
}

void InstrumentSound::noteOffAhead(NoteRef note) noexcept {
    noteOff(note);
}

bool InstrumentSound::drags(NoteStrike /*note*/, int /*key*/, bool /*up*/) const noexcept {
    return false;
}

void InstrumentSound::drag(NoteStrike note, double cents) noexcept {
    glide(note, cents, 0.0);
}

bool InstrumentSound::joins(NoteStrike /*note*/, int /*key*/, bool /*up*/) const noexcept {
    return false;
}

int InstrumentSound::scrapeKey() const noexcept {
    return -1;
}

void InstrumentSound::takeString(NoteStrike /*next*/) noexcept {}

void InstrumentSound::changeProgram(int /*program*/) noexcept {}

void InstrumentSound::position(std::int64_t /*frame*/) noexcept {}

void InstrumentSound::setMicrophones(std::span<const core::DrumMicrophone> /*levels*/) noexcept {}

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

std::int64_t WrappedSound::leadOf(NoteStrike note) const noexcept {
    return sound_->leadOf(note);
}

void WrappedSound::noteOnAhead(NoteStrike note, std::int64_t frames) noexcept {
    sound_->noteOnAhead(note, frames);
}

void WrappedSound::noteOffAhead(NoteRef note) noexcept {
    sound_->noteOffAhead(note);
}

void WrappedSound::noteOff(NoteRef note) noexcept {
    sound_->noteOff(note);
}

void WrappedSound::takeString(NoteStrike next) noexcept {
    sound_->takeString(next);
}

void WrappedSound::glide(NoteRef note, double cents, double seconds) noexcept {
    sound_->glide(note, cents, seconds);
}

void WrappedSound::pedal(NoteRef note, int pedal) noexcept {
    sound_->pedal(note, pedal);
}

void WrappedSound::legato(NoteStrike note, double cents) noexcept {
    sound_->legato(note, cents);
}

bool WrappedSound::drags(NoteStrike note, int key, bool up) const noexcept {
    return sound_->drags(note, key, up);
}

void WrappedSound::drag(NoteStrike note, double cents) noexcept {
    sound_->drag(note, cents);
}

bool WrappedSound::joins(NoteStrike note, int key, bool up) const noexcept {
    return sound_->joins(note, key, up);
}

int WrappedSound::scrapeKey() const noexcept {
    return sound_->scrapeKey();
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

void WrappedSound::setLevel(float gain) noexcept {
    sound_->setLevel(gain);
}

void WrappedSound::rehearse() {
    sound_->rehearse();
}

void WrappedSound::goLive() noexcept {
    sound_->goLive();
}

void WrappedSound::setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept {
    sound_->setMicrophones(levels);
}

std::size_t WrappedSound::activeVoices() const noexcept {
    return sound_->activeVoices();
}

namespace {

// A sound with its notes' strikes followed, on a clock of its own.
class FollowedSound : public WrappedSound {
public:
    using WrappedSound::WrappedSound;

    // The releases of the notes let go never come: a loop goes round first.
    void releaseAll() noexcept override {
        held_.clear();
        WrappedSound::releaseAll();
    }
    void reset() noexcept override {
        held_.clear();
        WrappedSound::reset();
    }
    void render(std::span<float> out) noexcept override {
        inner().render(out);
        frame_ += static_cast<std::int64_t>(out.size());
    }
    [[nodiscard]] bool stereo() const noexcept override { return inner().stereo(); }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        inner().renderStereo(left, right);
        frame_ += static_cast<std::int64_t>(left.size());
    }

protected:
    struct Nothing {};

    // Holds a note joined to one struck before a seek.
    void hold(NoteStrike joined) noexcept {
        if (held_.find(joined) == nullptr) {
            held_.add(joined, frame_);
        }
    }

    NoteTable<Nothing> held_;
    std::int64_t frame_ = 0; // of the next render
};

class StringedSound final : public FollowedSound {
public:
    using FollowedSound::FollowedSound;

    void noteOn(NoteStrike note) noexcept override {
        takeString(note);
        held_.add(note, frame_);
        inner().noteOn(note);
    }
    // The note its string was playing sounds on under the rub: the sound ends it.
    void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept override {
        held_.takeString(note, frame_, [](const auto&) {});
        held_.add(note, frame_);
        inner().noteOnAhead(note, frames);
    }
    void noteOffAhead(NoteRef note) noexcept override {
        held_.drop(note);
        inner().noteOffAhead(note);
    }
    void takeString(NoteStrike next) noexcept override {
        held_.takeString(next, frame_, [this](const auto& ended) { inner().noteOff(ended.note); });
        inner().takeString(next); // and what it goes on with of those let go before
    }
    void noteOff(NoteRef note) noexcept override {
        held_.drop(note);
        inner().noteOff(note);
    }
    void legato(NoteStrike note, double cents) noexcept override {
        hold(note);
        inner().legato(note, cents);
    }
};

class KeyedSound final : public FollowedSound {
public:
    using FollowedSound::FollowedSound;

    void noteOn(NoteStrike note) noexcept override {
        // A caller of no identity says itself when a key is let go.
        const auto* const held = note.id != 0 ? held_.onKey(note.key) : nullptr;
        const bool down = held != nullptr;
        const bool together = down && held->frame == frame_;
        held_.add(note, frame_);
        if (together) {
            return;
        }
        if (down) {
            inner().noteOff(note.key);
        }
        note.id = 0;
        inner().noteOn(note);
    }
    // One hand on a keyboard rubs no string.
    [[nodiscard]] std::int64_t leadOf(NoteStrike /*note*/) const noexcept override { return 0; }
    void noteOnAhead(NoteStrike note, std::int64_t /*frames*/) noexcept override { noteOn(note); }
    void noteOffAhead(NoteRef note) noexcept override { noteOff(note); }
    void noteOff(NoteRef note) noexcept override {
        // One never struck here, such as before a seek, is nobody's.
        const bool dropped = held_.drop(note);
        if (note.id == 0 || (dropped && held_.onKey(note.key) == nullptr)) {
            inner().noteOff(note.key);
        }
    }
    // The key's pitch, whichever of its notes moves it.
    void glide(NoteRef note, double cents, double seconds) noexcept override {
        inner().glide(note.key, cents, seconds);
    }
    // One hi-hat rings at a time: the pedal of one struck before it is over.
    void pedal(NoteRef note, int pedal) noexcept override {
        const auto* const latest = held_.onKey(note.key);
        if (latest != nullptr && latest->note.id == note.id) {
            inner().pedal(note.key, pedal);
        }
    }
    void legato(NoteStrike note, double cents) noexcept override {
        hold(note);
        note.id = 0;
        inner().legato(note, cents);
    }
    [[nodiscard]] bool drags(NoteStrike /*note*/, int /*key*/,
                             bool /*up*/) const noexcept override {
        return false;
    }
    void drag(NoteStrike note, double cents) noexcept override { glide(note, cents, 0.0); }
    [[nodiscard]] bool joins(NoteStrike /*note*/, int /*key*/,
                             bool /*up*/) const noexcept override {
        return false;
    }
    [[nodiscard]] int scrapeKey() const noexcept override { return -1; }
};

} // namespace

std::unique_ptr<TrackSound> soundByString(std::unique_ptr<TrackSound> sound) {
    return std::make_unique<StringedSound>(std::move(sound));
}

std::unique_ptr<TrackSound> soundByKey(std::unique_ptr<TrackSound> sound) {
    return std::make_unique<KeyedSound>(std::move(sound));
}

SoundSet::SoundSet(std::vector<std::unique_ptr<TrackSound>> sounds)
    : sounds_(std::move(sounds)),
      stereo_(std::ranges::any_of(sounds_, [](const auto& sound) { return sound->stereo(); })) {}

std::int64_t SoundSet::leadOf(NoteStrike /*note*/) const noexcept {
    return 0;
}

void SoundSet::noteOnAhead(NoteStrike note, std::int64_t /*frames*/) noexcept {
    noteOn(note);
}

void SoundSet::noteOffAhead(NoteRef note) noexcept {
    noteOff(note);
}

void SoundSet::strikeOn(std::size_t index, NoteStrike note) noexcept {
    last_ = static_cast<std::uint8_t>(index);
    struck_.add(note, 0, last_);
    for (std::size_t i = 0; i < sounds_.size(); ++i) {
        if (i != index) {
            sounds_[i]->takeString(note);
        }
    }
    sounds_[index]->noteOn(note);
}

void SoundSet::takeString(NoteStrike next) noexcept {
    for (const auto& sound : sounds_) {
        sound->takeString(next);
    }
}

TrackSound& SoundSet::holder(NoteRef note) noexcept {
    const auto* const struck = struck_.find(note);
    return *sounds_[struck != nullptr ? struck->value : last_];
}

void SoundSet::noteOff(NoteRef note) noexcept {
    holder(note).noteOff(note);
    struck_.drop(note);
}

void SoundSet::glide(NoteRef note, double cents, double seconds) noexcept {
    holder(note).glide(note, cents, seconds);
}

void SoundSet::pedal(NoteRef note, int pedal) noexcept {
    holder(note).pedal(note, pedal);
}

void SoundSet::legato(NoteStrike note, double cents) noexcept {
    if (struck_.find(note) == nullptr) {
        struck_.add(note, 0, last_); // joined to one struck before a seek
    }
    holder(note).legato(note, cents);
}

bool SoundSet::drags(NoteStrike /*note*/, int /*key*/, bool /*up*/) const noexcept {
    return false;
}

void SoundSet::drag(NoteStrike note, double cents) noexcept {
    glide(note, cents, 0.0);
}

bool SoundSet::joins(NoteStrike /*note*/, int /*key*/, bool /*up*/) const noexcept {
    return false;
}

int SoundSet::scrapeKey() const noexcept {
    return -1;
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
    struck_.clear();
    for (const auto& sound : sounds_) {
        sound->reset();
    }
}

void SoundSet::setLevel(float gain) noexcept {
    for (const auto& sound : sounds_) {
        sound->setLevel(gain);
    }
}

void SoundSet::rehearse() {
    for (const auto& sound : sounds_) {
        sound->rehearse();
    }
}

void SoundSet::goLive() noexcept {
    for (const auto& sound : sounds_) {
        sound->goLive();
    }
}

void SoundSet::setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept {
    for (const auto& sound : sounds_) {
        sound->setMicrophones(levels);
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
