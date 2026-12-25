// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig's capture block (ADR-0410, section 9), run with a stand-in for the
// captures NeuralAmpModelerCore plays: what ghostnote_audio does around any
// capture (its source, its levels, its sleep, its latency, the structure).
#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

namespace {

constexpr double kRate = 48000.0;
using CapP = core::CaptureParameter;

// A stand-in capture: tanh of the last kReach frames of its input weighted,
// so that it gives exact silence kReach frames after its input fell silent,
// late by `latency` frames.
class StandIn final : public audio::Capture {
public:
    static constexpr std::size_t kReach = 64;

    StandIn(std::int64_t latency, std::optional<double> loudness, audio::CaptureSize size)
        : latency_(latency), loudness_(loudness),
          drive_(size == audio::CaptureSize::Full ? 4.0f : 2.0f),
          delay_(static_cast<std::size_t>(latency) + 1, 0.0f) {
        about_.name = "Stand-in";
    }

    void process(std::span<float> frames) noexcept override {
        for (float& sample : frames) {
            quiet_ = sample == 0.0f ? quiet_ + 1 : 0;
            history_[at_] = sample;
            at_ = (at_ + 1) % kReach;
            float sum = 0.0f;
            for (std::size_t k = 0; k < kReach; ++k) {
                sum += history_[(at_ + k) % kReach] * (static_cast<float>(k + 1) / kReach);
            }
            delay_[put_] = std::tanh(drive_ * sum / 8.0f);
            put_ = (put_ + 1) % delay_.size();
            sample = delay_[put_];
        }
        processed += frames.size();
    }

    void settle() noexcept override {
        std::array<float, 32> zeros{};
        while (quiet_ < settleFrames()) {
            zeros.fill(0.0f);
            const auto count =
                static_cast<std::size_t>(std::min<std::int64_t>(32, settleFrames() - quiet_));
            settled += count;
            process(std::span(zeros).first(count));
        }
    }

    [[nodiscard]] std::size_t maxFrames() const noexcept override { return 100; }
    [[nodiscard]] std::int64_t settleFrames() const noexcept override {
        return static_cast<std::int64_t>(kReach) + latency_;
    }
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override { return latency_; }
    [[nodiscard]] float restOutput() const noexcept override { return 0.0f; }
    [[nodiscard]] std::optional<double> loudness() const noexcept override { return loudness_; }
    [[nodiscard]] const audio::CaptureAbout& about() const noexcept override { return about_; }

    std::size_t processed = 0;
    std::size_t settled = 0; // frames of silence settle() ran

private:
    std::int64_t latency_;
    std::optional<double> loudness_;
    float drive_;
    std::array<float, kReach> history_{};
    std::size_t at_ = 0;
    std::vector<float> delay_;
    std::size_t put_ = 0;
    std::int64_t quiet_ = 1 << 20;
    audio::CaptureAbout about_{};
};

// Plays a file whose bytes begin with "capture"; late by 37 frames at a rate
// other than 48 kHz, as resamplers around a capture would make it.
class StandInSource final : public audio::CaptureSource {
public:
    static constexpr std::int64_t kLate = 37;

    std::optional<double> loudness{};
    mutable std::vector<audio::CaptureSize> asked;
    mutable std::vector<StandIn*> made;

    [[nodiscard]] std::expected<std::unique_ptr<audio::Capture>, std::string>
    prepare(const core::Asset& file, audio::CaptureSize size, double sampleRate,
            std::size_t maxFrames) const override {
        asked.push_back(size);
        const auto bytes = file.bytes();
        if (maxFrames == 0 || bytes.size() < 7 ||
            std::string(bytes.begin(), bytes.begin() + 7) != "capture") {
            return std::unexpected(file.about().name + " is not a capture");
        }
        auto capture = std::make_unique<StandIn>(latencyAt(sampleRate), loudness, size);
        made.push_back(capture.get());
        return capture;
    }

    [[nodiscard]] std::int64_t latencyAt(double sampleRate) const override {
        return sampleRate == kRate ? 0 : kLate;
    }
};

core::AssetRef fileOf(std::string text, std::string name = "Amp") {
    return core::Asset::make(std::vector<std::uint8_t>(text.begin(), text.end()),
                             {.kind = core::AssetKind::Capture,
                              .extension = "nam",
                              .name = std::move(name),
                              .author = {},
                              .licence = {}});
}

core::Effect captureEffect(double input = 0.0, double level = 0.0,
                           core::CaptureQuality quality = core::CaptureQuality::Automatic) {
    core::Effect effect = core::Effect::of(core::EffectKind::Capture);
    effect.values[CapP::kInput] = input;
    effect.values[CapP::kLevel] = level;
    effect.values[CapP::kQuality] = static_cast<double>(quality);
    return effect;
}

core::Rig captureRig(std::vector<core::AssetRef> files, core::Effect effect = captureEffect()) {
    core::Rig rig{.id = 1, .name = "Amp"};
    rig.blocks.push_back({.id = 1, .effect = std::move(effect), .files = std::move(files)});
    rig.nextBlock = 2;
    return rig;
}

// Frames that sound, with stretches of silence longer than a capture's reach.
std::vector<float> frames(std::size_t n) {
    std::vector<float> out(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        if ((i / 500) % 3 != 2) {
            out[i] = 0.4f * std::sin(static_cast<float>(i) * 0.03f);
        }
    }
    return out;
}

void run(audio::Rig& rig, std::span<float> left, std::size_t block) {
    for (std::size_t at = 0; at < left.size(); at += block) {
        rig.process(left.subspan(at, std::min(block, left.size() - at)), {});
    }
}

// What the stand-in gives for `input` from silence, by itself.
std::vector<float> direct(std::span<const float> input, float inGain = 1.0f, float outGain = 1.0f) {
    StandIn capture(0, std::nullopt, audio::CaptureSize::Light);
    std::vector<float> out(input.begin(), input.end());
    for (float& sample : out) {
        sample *= inGain;
    }
    for (std::size_t at = 0; at < out.size(); at += 100) {
        capture.process(std::span(out).subspan(at, std::min<std::size_t>(100, out.size() - at)));
    }
    for (float& sample : out) {
        sample *= outGain;
    }
    return out;
}

float largestDifference(std::span<const float> a, std::span<const float> b) {
    float worst = 0.0f;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        worst = std::max(worst, std::abs(a[i] - b[i]));
    }
    return worst;
}

} // namespace

TEST_CASE("Capture block: with no source of captures it passes the sound through and says so",
          "[audio][capture]") {
    CHECK(audio::kindWidth(core::EffectKind::Capture) == audio::KindWidth::Mono);
    audio::Rig rig(captureRig({fileOf("capture")}), kRate, false);
    REQUIRE(rig.problems().size() == 1);
    CHECK(rig.problems()[0] == "block 1: captures are not available");
    std::vector<float> sound = frames(3000);
    const std::vector<float> dry = sound;
    run(rig, sound, 128);
    CHECK(sound == dry);
}

TEST_CASE("Capture block: a block with no file, or a file that is not a capture, passes",
          "[audio][capture]") {
    const StandInSource source;
    audio::Rig none(captureRig({}), kRate, false, {}, audio::kindWidth, false, &source);
    CHECK(none.problems().empty());
    audio::Rig broken(captureRig({fileOf("nothing", "Broken")}), kRate, false, {}, audio::kindWidth,
                      false, &source);
    REQUIRE(broken.problems().size() == 1);
    CHECK(broken.problems()[0] == "block 1: Broken is not a capture");
    for (audio::Rig* rig : {&none, &broken}) {
        std::vector<float> sound = frames(2000);
        const std::vector<float> dry = sound;
        run(*rig, sound, 256);
        CHECK(sound == dry);
    }
    // Its bypass, turned while the sound goes through, changes nothing.
    core::Rig off = captureRig({});
    off.blocks[0].effect.bypassed = true;
    std::vector<float> sound(600, 0.3f);
    run(none, std::span(sound).first(200), 100);
    REQUIRE(none.update(off));
    run(none, std::span(sound).subspan(200, 200), 100);
    REQUIRE(none.update(captureRig({})));
    run(none, std::span(sound).last(200), 100);
    CHECK(std::ranges::all_of(sound, [](float x) { return std::abs(x - 0.3f) < 1e-6f; }));
}

TEST_CASE("Capture block: its capture plays in mono between its input and its level",
          "[audio][capture]") {
    StandInSource source;
    const std::vector<float> input = frames(4000);
    SECTION("at its values") {
        audio::Rig rig(captureRig({fileOf("capture")}, captureEffect(6.0, -3.0)), kRate, false, {},
                       audio::kindWidth, false, &source);
        CHECK(rig.problems().empty());
        std::vector<float> sound = input;
        run(rig, sound, 128);
        const auto gain = [](double db) {
            return static_cast<float>(std::pow(10.0, db / 20.0));
        };
        CHECK(largestDifference(sound, direct(input, gain(6.0), gain(-3.0))) < 1e-5f);
    }
    SECTION("its loudness brought to the others'") {
        source.loudness = -6.0;
        audio::Rig rig(captureRig({fileOf("capture")}), kRate, false, {}, audio::kindWidth, false,
                       &source);
        std::vector<float> sound = input;
        run(rig, sound, 128);
        const auto down =
            static_cast<float>(std::pow(10.0, (audio::kCaptureLoudness + 6.0) / 20.0));
        CHECK(largestDifference(sound, direct(input, 1.0f, down)) < 1e-5f);
    }
    SECTION("two sides summed into it, the track kept stereo") {
        audio::Rig rig(captureRig({fileOf("capture")}), kRate, true, {}, audio::kindWidth, false,
                       &source);
        CHECK(rig.stereo());
        std::vector<float> left = input;
        std::vector<float> right(input.size(), 0.0f);
        rig.process(std::span(left).first(1000), std::span(right).first(1000));
        CHECK(std::equal(left.begin(), left.begin() + 1000, right.begin()));
    }
}

TEST_CASE("Capture block: asleep without a reset, silence in stays silence out",
          "[audio][capture]") {
    const StandInSource source;
    audio::Rig rig(captureRig({fileOf("capture")}), kRate, false, {}, audio::kindWidth, false,
                   &source);
    REQUIRE(source.made.size() == 1);
    const StandIn& capture = *source.made.front();
    std::vector<float> sound = frames(6000);
    const std::vector<float> input = sound;
    run(rig, sound, 128);
    // Each silent stretch: the capture rings for its reach, then silence;
    // the chain sleeps there and waking costs no settling.
    for (std::size_t at = 1000 + StandIn::kReach; at < 1500; ++at) {
        CHECK(sound[at] == 0.0f);
    }
    CHECK(capture.settled == 0);
    CHECK(capture.processed < input.size());
    CHECK(sound == direct(input));
}

TEST_CASE("Capture block: put to sleep while it sounds, it settles before it plays again",
          "[audio][capture]") {
    const StandInSource source;
    audio::Rig rig(captureRig({fileOf("capture")}), kRate, false, {}, audio::kindWidth, false,
                   &source);
    const StandIn& capture = *source.made.front();
    std::vector<float> sound = frames(400);
    run(rig, sound, 128);
    rig.sleep(); // a seek
    std::vector<float> again = frames(400);
    run(rig, again, 128);
    CHECK(capture.settled == StandIn::kReach);
    CHECK(again == direct(frames(400)));
}

TEST_CASE("Capture block: the same samples however the frames are cut into blocks",
          "[audio][capture]") {
    const StandInSource source;
    const std::vector<float> input = frames(5000);
    std::vector<float> whole = input;
    audio::Rig first(captureRig({fileOf("capture")}), 44100.0, false, {}, audio::kindWidth, false,
                     &source);
    run(first, whole, 512);
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{37}, std::size_t{100}, std::size_t{333}}) {
        INFO("blocks of " << block);
        audio::Rig rig(captureRig({fileOf("capture")}), 44100.0, false, {}, audio::kindWidth, false,
                       &source);
        std::vector<float> cut = input;
        run(rig, cut, block);
        CHECK(cut == whole);
    }
}

TEST_CASE("Capture block: its latency counts in the rig's, known without its file",
          "[audio][capture]") {
    const StandInSource source;
    const core::Rig rig = captureRig({fileOf("capture")});
    CHECK(audio::Rig::latencyOf(rig, 44100.0, false, &source) == StandInSource::kLate);
    CHECK(audio::Rig::latencyOf(rig, kRate, false, &source) == 0);
    CHECK(audio::Rig::latencyOf(rig, 44100.0) == 0); // no source: it passes
    CHECK(audio::Rig::latencyOf(captureRig({}), 44100.0, false, &source) == 0);
    core::Rig bypassed = rig;
    bypassed.blocks[0].effect.bypassed = true;
    CHECK(audio::Rig::latencyOf(bypassed, 44100.0, false, &source) == 0);
    const audio::Rig made(rig, 44100.0, false, {}, audio::kindWidth, false, &source);
    CHECK(made.latency() == StandInSource::kLate);
}

TEST_CASE("Capture block: a new file or size is a change of structure, its levels are not",
          "[audio][capture]") {
    const StandInSource source;
    const core::Rig rig = captureRig({fileOf("capture")});
    const audio::Rig made(rig, kRate, false, {}, audio::kindWidth, false, &source);
    CHECK(source.asked == std::vector{audio::CaptureSize::Light}); // automatic plays Light
    core::Rig louder = rig;
    louder.blocks[0].effect.values[CapP::kLevel] = 6.0;
    louder.blocks[0].effect.values[CapP::kInput] = -3.0;
    CHECK(made.fits(louder));
    CHECK(made.carries(louder, false, {}));
    core::Rig full = rig;
    full.blocks[0].effect.values[CapP::kQuality] = static_cast<double>(core::CaptureQuality::Full);
    CHECK_FALSE(made.fits(full));
    CHECK_FALSE(made.carries(full, false, {}));
    core::Rig other = rig;
    other.blocks[0].files = {fileOf("capture, another")};
    CHECK_FALSE(made.fits(other));
    CHECK_FALSE(made.carries(other, false, {}));
    const audio::Rig fuller(full, kRate, false, {}, audio::kindWidth, false, &source);
    CHECK(source.asked.back() == audio::CaptureSize::Full);
}

namespace {

// A guitar over two measures, playing through a rig of one capture.
core::Song captureSong() {
    core::Song song;
    song.addTrack(core::Track(
        "Guitar", core::Instrument{.kind = core::InstrumentKind::Fretted, .midiProgram = 25},
        {core::Staff{}}));
    song.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        core::Beat beat{.duration = core::Duration(core::NoteValue::Half)};
        beat.notes.push_back(core::Note{.pitch = core::Pitch::fromMidi(40)});
        song.track(0).staff(0).measure(m).voices[0].beats = {
            beat, core::Beat{.duration = core::Duration(core::NoteValue::Half)}};
    }
    // Light, as the player and the render both play it: an automatic quality
    // plays Full in a render to a file (ADR-0410, section 12).
    core::Effect effect = captureEffect();
    effect.values[CapP::kQuality] = static_cast<double>(core::CaptureQuality::Light);
    song.setRigs(0, {captureRig({fileOf("capture")}, effect)});
    return song;
}

std::vector<float> rendered(const core::Song& song,
                            std::shared_ptr<const audio::CaptureSource> captures) {
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence,
        audio::RenderOptions{.sampleRate = kRate, .tail = 0.5, .captures = std::move(captures)});
    return renderer.renderRest();
}

} // namespace

TEST_CASE("Capture block: the player and the render get their captures from their source",
          "[audio][capture][player]") {
    const core::Song song = captureSong();
    const auto source = std::make_shared<const StandInSource>();
    const std::vector<float> file = rendered(song, source);
    CHECK(file != rendered(song, nullptr));
    audio::Player player(kRate, 512);
    player.setCaptureSource(source);
    player.load(song, audio::Sequence(song));
    player.play();
    std::vector<float> left(256);
    std::vector<float> right(256);
    std::vector<float> played;
    while (played.size() < file.size()) {
        player.render(left, right);
        for (std::size_t i = 0; i < left.size() && played.size() < file.size(); ++i) {
            played.push_back(left[i]);
            played.push_back(right[i]);
        }
    }
    CHECK(played == file);
}

TEST_CASE("Capture block: with its file missing the sound passes as if it were off",
          "[audio][capture][missing]") {
    const auto source = std::make_shared<const StandInSource>();
    const core::AssetRef file = fileOf("capture");
    const core::AssetRef missing = core::Asset::withoutBytes(file->hash(), file->about());
    // Its gains, which would be heard if it played.
    const core::Rig lost = captureRig({missing}, captureEffect(6.0, -9.0));
    audio::Rig engine(lost, 44100.0, false, {}, audio::kindWidth, false, source.get());
    CHECK(source->asked.empty());
    CHECK(engine.problems().empty());
    CHECK(engine.latency() == 0);
    CHECK(audio::Rig::latencyOf(lost, 44100.0, false, source.get()) == 0);
    std::vector<float> sound = frames(3000);
    run(engine, sound, 128);
    CHECK(sound == frames(3000));

    // Found, it is another structure though its hash is the one it had: the
    // song is loaded again.
    const core::Rig found = captureRig({file}, captureEffect(6.0, -9.0));
    CHECK(engine.fits(lost));
    CHECK(engine.carries(lost, false, {}));
    CHECK_FALSE(engine.fits(found));
    CHECK_FALSE(engine.carries(found, false, {}));

    // A whole song: the render with the file missing is the one with the
    // block off, and the one before and after with the file there are not.
    core::Song song = captureSong();
    const std::vector<float> whole = rendered(song, source);
    std::vector<core::Rig> rigs = song.track(0).rigs();
    rigs[0].blocks[0].effect.bypassed = true;
    song.setRigs(0, rigs);
    const std::vector<float> off = rendered(song, source);
    rigs[0].blocks[0].effect.bypassed = false;
    rigs[0].blocks[0].files = {missing};
    song.setRigs(0, rigs);
    CHECK(rendered(song, source) == off);
    CHECK(whole != off);
    rigs[0].blocks[0].files = {file};
    song.setRigs(0, rigs);
    CHECK(rendered(song, source) == whole);
}
