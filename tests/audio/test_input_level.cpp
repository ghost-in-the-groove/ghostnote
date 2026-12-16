// SPDX-License-Identifier: AGPL-3.0-or-later
// The level into a rig (ADR-0410, section 12): the probe of an instrument, the
// probes kept by bank and program, the player's trim over them, the clips a
// rig counts, and the render and the player agreeing on all of it.
#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

namespace {

constexpr double kRate = 48000.0;

// A sound that is another's times `factor`: a bank of another loudness.
class ScaledSound final : public audio::TrackSound {
public:
    ScaledSound(std::unique_ptr<audio::TrackSound> inner, float factor)
        : inner_(std::move(inner)), factor_(factor) {}
    void noteOn(int key, int velocity, audio::Touch touch) noexcept override {
        inner_->noteOn(key, velocity, touch);
    }
    void noteOff(int key) noexcept override { inner_->noteOff(key); }
    void glide(int key, double cents, double seconds) noexcept override {
        inner_->glide(key, cents, seconds);
    }
    void changeProgram(int program) noexcept override { inner_->changeProgram(program); }
    void releaseAll() noexcept override { inner_->releaseAll(); }
    void reset() noexcept override { inner_->reset(); }
    void render(std::span<float> out) noexcept override {
        std::vector<float> own(out.size(), 0.0f);
        inner_->render(own);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] += factor_ * own[i];
        }
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return inner_->activeVoices();
    }

private:
    std::unique_ptr<audio::TrackSound> inner_;
    float factor_;
};

class ScaledBank final : public audio::SoundBank {
public:
    explicit ScaledBank(float factor) : factor_(factor) {}
    [[nodiscard]] std::unique_ptr<audio::TrackSound> sound(const core::Instrument& instrument,
                                                           double rate) const override {
        return std::make_unique<ScaledSound>(audio::builtinBank()->sound(instrument, rate),
                                             factor_);
    }
    [[nodiscard]] std::string soundName(const core::Instrument& instrument) const override {
        return audio::builtinBank()->soundName(instrument);
    }

private:
    float factor_;
};

core::Rig rigWithUtility(double trim = 0.0) {
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks = {core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Utility)}};
    rig.nextBlock = 2;
    rig.trim = trim;
    return rig;
}

// A song of `tracks` guitars each playing a long note through a rig of one
// utility block, which leaves the sound as it is.
core::Song songOf(std::size_t tracks, double trim = 0.0) {
    core::Song song;
    song.appendMeasures(2);
    for (std::size_t t = 0; t < tracks; ++t) {
        song.addTrack(core::Track(
            "Guitar", core::Instrument{.kind = core::InstrumentKind::Fretted, .midiProgram = 25},
            {core::Staff{}}));
        for (std::size_t m = 0; m < 2; ++m) {
            core::Beat beat{.duration = core::Duration(core::NoteValue::Whole)};
            beat.notes.push_back(core::Note{.pitch = core::Pitch::fromMidi(m == 0 ? 52 : 59)});
            song.track(t).staff(0).measure(m).voices[0].beats = {beat};
        }
        song.setRigs(t, {rigWithUtility(trim)});
    }
    return song;
}

double rmsOf(const std::vector<float>& samples) {
    double sum = 0.0;
    for (const float x : samples) {
        sum += static_cast<double>(x) * static_cast<double>(x);
    }
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(samples.size(), 1)));
}

double dbOf(double ratio) {
    return 20.0 * std::log10(ratio);
}

// The song through the offline render, no master, a bank and the probes kept.
std::vector<float> rendered(const core::Song& song, std::shared_ptr<const audio::SoundBank> bank,
                            std::shared_ptr<audio::InputLevels> levels = {}) {
    audio::OfflineRenderer renderer(song, audio::Sequence(song),
                                    {.sampleRate = kRate,
                                     .bank = std::move(bank),
                                     .levels = std::move(levels),
                                     .master = false});
    return renderer.renderRest();
}

// A capture that gives what it is given, to count what reaches it.
class PassCapture final : public audio::Capture {
public:
    void process(std::span<float>) noexcept override {}
    void settle() noexcept override {}
    [[nodiscard]] std::size_t maxFrames() const noexcept override { return 128; }
    [[nodiscard]] std::int64_t settleFrames() const noexcept override { return 0; }
    [[nodiscard]] std::int64_t latencyFrames() const noexcept override { return 0; }
    [[nodiscard]] float restOutput() const noexcept override { return 0.0f; }
    [[nodiscard]] std::optional<double> loudness() const noexcept override { return std::nullopt; }
    [[nodiscard]] const audio::CaptureAbout& about() const noexcept override { return about_; }

private:
    audio::CaptureAbout about_{};
};

class PassSource final : public audio::CaptureSource {
public:
    [[nodiscard]] std::expected<std::unique_ptr<audio::Capture>, std::string>
    prepare(const core::Asset&, audio::CaptureSize, double, std::size_t) const override {
        return std::make_unique<PassCapture>();
    }
    [[nodiscard]] std::int64_t latencyAt(double) const override { return 0; }
};

core::Rig captureRig(double inputDb) {
    core::Rig rig{.id = 1, .name = "Rig"};
    core::RigBlock block{.id = 1, .effect = core::Effect::of(core::EffectKind::Capture)};
    block.effect.values[core::CaptureParameter::kInput] = inputDb;
    block.effect.values[core::CaptureParameter::kQuality] =
        static_cast<double>(core::CaptureQuality::Light);
    const std::string text = "capture";
    block.files = {core::Asset::make(std::vector<std::uint8_t>(text.begin(), text.end()),
                                     {.kind = core::AssetKind::Capture,
                                      .extension = "nam",
                                      .name = "c",
                                      .author = {},
                                      .licence = {}})};
    rig.blocks = {block};
    rig.nextBlock = 2;
    return rig;
}

} // namespace

TEST_CASE("input level: a probe brings loud notes to the reference whatever the bank",
          "[audio][input-level]") {
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    const std::vector<int> programs{25};
    const ScaledBank loud(1.0f);
    const ScaledBank quiet(0.1f);
    const audio::InputLevel a = audio::probeInputLevel(loud, guitar, programs);
    const audio::InputLevel b = audio::probeInputLevel(quiet, guitar, programs);
    // What each measured, brought up by its gain, is the reference.
    CHECK(a.measuredDb + dbOf(a.gain) == Catch::Approx(audio::kRigReferenceDb).margin(0.01));
    CHECK(b.measuredDb + dbOf(b.gain) == Catch::Approx(audio::kRigReferenceDb).margin(0.01));
    // The bank 20 dB down measured 20 dB lower and gets 20 dB more gain.
    CHECK(a.measuredDb - b.measuredDb == Catch::Approx(20.0).margin(0.01));
    CHECK(dbOf(b.gain) - dbOf(a.gain) == Catch::Approx(20.0).margin(0.01));
    // Again: the same (a deterministic probe).
    CHECK(audio::probeInputLevel(loud, guitar, programs).gain == a.gain);
}

TEST_CASE("input level: a silent sound gets no gain and a faint one a bounded one",
          "[audio][input-level]") {
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    const std::vector<int> programs{25};
    const ScaledBank silent(0.0f);
    const audio::InputLevel none = audio::probeInputLevel(silent, guitar, programs);
    CHECK(none.gain == 1.0);
    CHECK(none.silent);
    CHECK_FALSE(none.limited);
    const ScaledBank faint(1.0e-4f);
    const audio::InputLevel more = audio::probeInputLevel(faint, guitar, programs);
    CHECK(dbOf(more.gain) == Catch::Approx(audio::kMaxProbeGainDb).margin(1e-9));
    CHECK(more.limited);
    CHECK_FALSE(more.silent);
    const audio::InputLevel within = audio::probeInputLevel(ScaledBank(0.25f), guitar, programs);
    CHECK_FALSE(within.limited);
    CHECK_FALSE(within.silent);
}

TEST_CASE("input level: the player tells what each rig's probe found and its trim",
          "[audio][input-level][player]") {
    core::Song song = songOf(1, -3.0);
    const audio::Sequence sequence(song);
    audio::Player player(kRate, 512);
    CHECK(player.rigLevels().empty());
    player.setSoundBank(std::make_shared<ScaledBank>(0.25f));
    player.load(song, sequence);
    const std::vector<audio::RigLevel> levels = player.rigLevels();
    REQUIRE(levels.size() == 1);
    CHECK(levels[0].track == 0);
    CHECK(levels[0].rig == 1);
    CHECK(levels[0].trimDb == -3.0);
    CHECK_FALSE(levels[0].probe.limited);
    CHECK(levels[0].probe.measuredDb + dbOf(levels[0].probe.gain) ==
          Catch::Approx(audio::kRigReferenceDb).margin(1e-9));

    // A trim handed over while it plays is told too.
    song.setRigs(0, {rigWithUtility(2.5)});
    REQUIRE(player.updateEffects(song));
    CHECK(player.rigLevels()[0].trimDb == 2.5);

    // A bank too faint for the probe's gain, and one that is silent.
    player.setSoundBank(std::make_shared<ScaledBank>(1.0e-4f));
    player.load(song, sequence);
    CHECK(player.rigLevels()[0].probe.limited);
    player.setSoundBank(std::make_shared<ScaledBank>(0.0f));
    player.load(song, sequence);
    CHECK(player.rigLevels()[0].probe.silent);
    CHECK(player.rigLevels()[0].probe.gain == 1.0);
}

TEST_CASE("input level: a rig's clips name the block that went over, until reset",
          "[audio][input-level][clips]") {
    // 0.5 in: 12 dB up gives 2 (over), a bypassed block passes that on, a
    // neutral one too, and 12 dB down brings it back inside.
    using U = core::UtilityParameter;
    const auto utility = [](core::RigBlockId id, double gain, bool bypassed = false) {
        core::RigBlock block{.id = id, .effect = core::Effect::of(core::EffectKind::Utility)};
        block.effect.values[U::kGain] = gain;
        block.effect.bypassed = bypassed;
        return block;
    };
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks = {utility(4, 12.0), utility(2, 6.0, true), utility(7, 0.0), utility(1, -12.0)};
    rig.nextBlock = 8;
    audio::Rig engine(rig, kRate, false);
    const std::size_t frames = 1000;
    std::vector<float> left(frames, 0.5f);
    engine.process(left, {});
    audio::RigClips clips = engine.clips(3, 1);
    CHECK(clips.track == 3);
    CHECK(clips.rig == 1);
    CHECK(clips.input == 0);
    CHECK(clips.over() == frames);
    CHECK(clips.captured() == 0);
    CHECK(clips.blocks ==
          std::vector<audio::BlockClips>{
              {.block = 4, .over = frames}, {.block = 2}, {.block = 7}, {.block = 1}});

    // A signal back inside leaves it told; the input and the block are then
    // reset each on its own.
    engine.setInputLevel(4.0, 0.0, true);
    std::ranges::fill(left, 0.5f);
    engine.process(left, {});
    engine.setInputLevel(1.0, 0.0, true);
    std::ranges::fill(left, 0.1f);
    engine.process(left, {});
    clips = engine.clips(3, 1);
    CHECK(clips.input == frames);
    CHECK(clips.blocks[0].over == 2 * frames);
    CHECK(clips.blocks[1].over == 0);
    engine.resetClips(core::RigBlockId{0});
    CHECK(engine.inputClips() == 0);
    CHECK(engine.overClips(0) == 2 * frames);
    engine.resetClips(core::RigBlockId{2});
    CHECK(engine.overClips(0) == 2 * frames);

    // Made anew with a block added before it, the rig goes on counting for
    // the blocks it kept; what the one before it clips meanwhile is counted
    // there too.
    core::Rig more = rig;
    more.blocks.insert(more.blocks.begin(), utility(8, -1.0));
    audio::Rig made(more, kRate, false);
    CHECK(made.keep(engine, more) == 4);
    CHECK(made.overClips(0) == 0);
    CHECK(made.overClips(1) == 2 * frames);
    std::ranges::fill(left, 0.9f);
    made.process(left, {});
    CHECK(made.overClips(1) == 3 * frames);
    CHECK(engine.overClips(0) == 3 * frames);
    made.resetClips();
    CHECK(made.clips(0, 1).over() == 0);
    CHECK(engine.clips(0, 1).over() == 0);
}

TEST_CASE("input level: the clips of a block on a path, and of the mix it ends in",
          "[audio][input-level][clips]") {
    // 0.8 down two paths, one of them 12 dB up: over by itself, and in the
    // mix, which gives half of each path on either side (1.99).
    const auto blockOf = [](core::RigBlockId id, core::EffectKind kind,
                            std::vector<core::RigCable> from) {
        return core::RigBlock{.id = id, .effect = core::Effect::of(kind), .from = std::move(from)};
    };
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks = {
        blockOf(1, core::EffectKind::Split, {core::RigCable::ofInput()}),
        blockOf(2, core::EffectKind::Utility, {{.from = 1}}),
        blockOf(3, core::EffectKind::Utility, {{.from = 1, .fromPort = 1}}),
        blockOf(4, core::EffectKind::Mix, {{.from = 2}, {.from = 3, .toPort = 1}}),
    };
    rig.blocks[2].effect.values[core::UtilityParameter::kGain] = 12.0;
    rig.nextBlock = 5;
    audio::Rig engine(rig, kRate, false);
    const std::size_t frames = 600; // more than a chunk of 256
    std::vector<float> left(frames, 0.8f);
    std::vector<float> right(frames);
    engine.process(left, right);
    const audio::RigClips clips = engine.clips(0, 1);
    CHECK(clips.input == 0);
    CHECK(clips.blocks == std::vector<audio::BlockClips>{{.block = 1},
                                                         {.block = 2},
                                                         {.block = 3, .over = frames},
                                                         {.block = 4, .over = 2 * frames}});
}

TEST_CASE("input level: the player's clips by rig and block stand through an edit, until reset",
          "[audio][input-level][clips][player]") {
    core::Song song = songOf(2);
    core::Rig loud = rigWithUtility();
    loud.blocks[0].effect.values[core::UtilityParameter::kGain] = 24.0;
    song.setRigs(1, {loud});
    audio::Player player(kRate, 512);
    player.load(song, audio::Sequence(song));
    player.play();
    std::vector<float> left(512);
    std::vector<float> right(512);
    for (int b = 0; b < 40; ++b) {
        player.render(left, right);
    }
    const std::vector<audio::RigClips> clips = player.rigClips();
    REQUIRE(clips.size() == 2);
    CHECK(clips[0].blocks == std::vector<audio::BlockClips>{{.block = 1}});
    CHECK(clips[1].track == 1);
    CHECK(clips[1].input == 0);
    REQUIRE(clips[1].blocks[0].over > 0);

    // A block added before it: the rig is made anew, and still tells it.
    loud.blocks.insert(loud.blocks.begin(),
                       {.id = 2, .effect = core::Effect::of(core::EffectKind::Utility)});
    loud.nextBlock = 3;
    song.setRigs(1, {loud});
    player.load(song, audio::Sequence(song));
    const std::vector<audio::RigClips> after = player.rigClips();
    REQUIRE(after[1].blocks.size() == 2);
    CHECK(after[1].blocks[0].over == 0);
    CHECK(after[1].blocks[1].over >= clips[1].blocks[0].over);

    player.resetRigClips(1, 9); // no such rig
    player.resetRigClips(5, 1); // no such track
    player.resetRigClips(0, 1);
    CHECK(player.rigClips()[1].over() > 0);
    player.resetRigClips(1, 1, core::RigBlockId{1});
    CHECK(player.rigClips()[1].over() == 0);
}

TEST_CASE("input level: two banks of different loudness arrive at the same level",
          "[audio][input-level][render]") {
    const core::Song song = songOf(1);
    const std::vector<float> loud = rendered(song, std::make_shared<ScaledBank>(1.0f));
    const std::vector<float> quiet = rendered(song, std::make_shared<ScaledBank>(0.2f));
    REQUIRE(loud.size() == quiet.size());
    const double was = rmsOf(loud);
    REQUIRE(was > 1.0e-4);
    // The rig took both to the reference: the same level out of a block that
    // leaves it alone, to a tenth of a dB.
    CHECK(dbOf(rmsOf(quiet) / was) == Catch::Approx(0.0).margin(0.1));
    // And without a rig the banks stay as they are, 14 dB apart.
    core::Song bare = song;
    bare.setRigs(0, {});
    const double bareLoud = rmsOf(rendered(bare, std::make_shared<ScaledBank>(1.0f)));
    const double bareQuiet = rmsOf(rendered(bare, std::make_shared<ScaledBank>(0.2f)));
    CHECK(dbOf(bareLoud / bareQuiet) == Catch::Approx(13.98).margin(0.1));
}

TEST_CASE("input level: the probes are kept by bank and program", "[audio][input-level]") {
    const auto bank = std::make_shared<ScaledBank>(0.5f);
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    audio::InputLevels levels;
    const audio::InputLevel first = levels.of(*bank, guitar, std::vector<int>{25});
    CHECK(levels.probes() == 1);
    CHECK(levels.hits() == 0);
    const audio::InputLevel again = levels.of(*bank, guitar, std::vector<int>{25});
    CHECK(levels.probes() == 1);
    CHECK(levels.hits() == 1);
    CHECK(again.gain == first.gain);
    // Another program, or another bank, is another probe.
    static_cast<void>(levels.of(*bank, guitar, std::vector<int>{27}));
    CHECK(levels.probes() == 2);
    const ScaledBank other(0.5f);
    static_cast<void>(levels.of(other, guitar, std::vector<int>{25}));
    CHECK(levels.probes() == 3);
    levels.forget();
    static_cast<void>(levels.of(*bank, guitar, std::vector<int>{25}));
    CHECK(levels.probes() == 4);
}

TEST_CASE("input level: a second track and a second render do not probe again",
          "[audio][input-level][render]") {
    const core::Song song = songOf(3);
    const auto levels = std::make_shared<audio::InputLevels>();
    const auto bank = std::make_shared<ScaledBank>(0.3f);
    static_cast<void>(rendered(song, bank, levels));
    CHECK(levels->probes() == 1); // three tracks, one instrument
    CHECK(levels->hits() == 2);
    static_cast<void>(rendered(song, bank, levels));
    CHECK(levels->probes() == 1);
    CHECK(levels->hits() == 5);
}

TEST_CASE("input level: the player's trim adds to the probe's gain", "[audio][input-level]") {
    // The rig as a value: the trim multiplies the probe's gain.
    core::Rig rig = rigWithUtility(6.0);
    audio::Rig made(rig, kRate, false);
    CHECK(made.inputGain() == Catch::Approx(std::pow(10.0, 6.0 / 20.0)).epsilon(1e-6));
    made.setInputLevel(0.5, -6.0);
    CHECK(dbOf(made.inputGain()) == Catch::Approx(dbOf(0.5) - 6.0).margin(1e-4));

    // And in a render: 6 dB of trim is twice the level out.
    const auto bank = std::make_shared<ScaledBank>(0.4f);
    const double flat = rmsOf(rendered(songOf(1, 0.0), bank));
    const double up = rmsOf(rendered(songOf(1, 6.0), bank));
    CHECK(dbOf(up / flat) == Catch::Approx(6.0).margin(0.05));
    const double down = rmsOf(rendered(songOf(1, -12.0), bank));
    CHECK(dbOf(down / flat) == Catch::Approx(-12.0).margin(0.05));
}

TEST_CASE("input level: a rig counts the samples that clip at its input and before a capture",
          "[audio][input-level][clips]") {
    const auto source = std::make_shared<PassSource>();
    const std::size_t frames = 1000;

    // 0.6 at unity gain: nothing clips at the input; +12 dB into the capture
    // makes 2.4 there.
    audio::Rig rig(captureRig(12.0), kRate, false, {}, audio::kindWidth, false, source.get());
    std::vector<float> left(frames, 0.6f);
    rig.process(left, {});
    CHECK(rig.inputClips() == 0);
    CHECK(rig.captureClips(0) == frames);
    CHECK(rig.captureClips() == frames);
    CHECK(rig.captureClips(7) == 0);

    // At twice the gain the input clips too (1.2); each block's counts add.
    rig.setInputLevel(2.0, 0.0, true);
    std::ranges::fill(left, 0.6f);
    rig.process(left, {});
    CHECK(rig.inputClips() == frames);
    CHECK(rig.captureClips() == 2 * frames);

    // A signal that stays inside counts nothing: 0.3 at +12 dB is 1.2 at the
    // capture only through the gain, so take the capture's gain away.
    audio::Rig quiet(captureRig(0.0), kRate, false, {}, audio::kindWidth, false, source.get());
    std::ranges::fill(left, 0.9f);
    quiet.process(left, {});
    CHECK(quiet.inputClips() == 0);
    CHECK(quiet.captureClips() == 0);
}

TEST_CASE("input level: a rig's samples are the same however the frames are split",
          "[audio][input-level]") {
    const std::size_t frames = 4800;
    std::vector<float> signal(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        signal[i] = 0.7f * std::sin(0.05f * static_cast<float>(i));
    }
    const auto run = [&](std::size_t block) {
        audio::Rig rig(rigWithUtility(), kRate, false);
        rig.setInputLevel(1.7, 3.0, true);
        std::vector<float> out = signal;
        for (std::size_t at = 0; at < frames; at += block) {
            rig.process(std::span<float>(out).subspan(at, std::min(block, frames - at)), {});
        }
        return std::pair{out, rig.inputClips()};
    };
    const auto whole = run(frames);
    for (const std::size_t block : {64U, 480U, 1000U, 4799U}) {
        const auto split = run(block);
        CHECK(split.first == whole.first);
        CHECK(split.second == whole.second);
    }
    CHECK(whole.second > 0); // 0.7 x 2.4 passes full scale
}

TEST_CASE("input level: the render plays what playback plays", "[audio][input-level][player]") {
    const core::Song song = songOf(2, 3.0);
    const audio::Sequence sequence(song);
    const auto bank = std::make_shared<ScaledBank>(0.25f);
    audio::OfflineRenderer renderer(song, sequence, {.sampleRate = kRate, .bank = bank});
    const std::vector<float> file = renderer.renderRest();

    audio::Player player(kRate, 512);
    player.setSoundBank(bank);
    player.load(song, sequence);
    player.play();
    std::vector<float> played;
    std::vector<float> left(512);
    std::vector<float> right(512);
    const std::size_t frames = file.size() / 2;
    for (std::size_t done = 0; done < frames; done += 512) {
        const std::size_t n = std::min<std::size_t>(512, frames - done);
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            played.push_back(left[i]);
            played.push_back(right[i]);
        }
    }
    REQUIRE(played.size() == file.size());
    // Both through the master's soft limiter (ADR-0252).
    std::size_t differing = 0;
    for (std::size_t i = 0; i < file.size(); ++i) {
        differing += static_cast<std::size_t>(file[i] != played[i]);
    }
    CHECK(differing == 0);
    // Both rigs counted the same clips.
    const std::vector<audio::RigClips> fromPlayer = player.rigClips();
    const std::vector<audio::RigClips> fromRender = renderer.rigClips();
    REQUIRE(fromPlayer.size() == 2);
    CHECK(fromPlayer == fromRender);
}
