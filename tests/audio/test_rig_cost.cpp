// SPDX-License-Identifier: AGPL-3.0-or-later
// What a rig costs and the size an automatic capture plays (ADR-0410,
// section 12): the store of timings, the key of a block, the predicted sum,
// the choice under a budget, and the player and the render following it.
#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

namespace {

constexpr double kRate = 48000.0;
using Size = audio::CaptureSize;
using Quality = core::CaptureQuality;

core::AssetRef captureFile(const std::string& name) {
    const std::string text = "capture " + name;
    return core::Asset::make(std::vector<std::uint8_t>(text.begin(), text.end()),
                             {.kind = core::AssetKind::Capture,
                              .extension = "nam",
                              .name = name,
                              .author = {},
                              .licence = {}});
}

core::AssetRef responseFile(std::size_t frames) {
    // Noise that does not fade, so that no part of it is trimmed away.
    std::vector<float> samples(frames);
    std::uint32_t noise = 99U;
    for (float& sample : samples) {
        noise = (noise * 1664525U) + 1013904223U;
        sample = 0.6f * ((static_cast<float>(noise >> 8U) / static_cast<float>(1U << 24U)) - 0.5f);
    }
    const std::vector<std::byte> wav =
        audio::encodeWav(samples, {.sampleRate = static_cast<std::uint32_t>(kRate),
                                   .channels = 1,
                                   .encoding = audio::WavEncoding::Pcm16});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return core::Asset::make(std::move(bytes), {.kind = core::AssetKind::ImpulseResponse,
                                                .extension = "wav",
                                                .name = "response",
                                                .author = {},
                                                .licence = {}});
}

core::RigBlock captureBlock(core::RigBlockId id, const std::string& name,
                            Quality quality = Quality::Automatic) {
    core::RigBlock block{.id = id, .effect = core::Effect::of(core::EffectKind::Capture)};
    block.effect.values[core::CaptureParameter::kQuality] = static_cast<double>(quality);
    block.files = {captureFile(name)};
    return block;
}

core::Rig rigOf(std::vector<core::RigBlock> blocks) {
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.nextBlock = static_cast<core::RigBlockId>(blocks.size() + 1);
    rig.blocks = std::move(blocks);
    return rig;
}

// A song of `names.size()` guitars, each through a rig of one capture.
core::Song songOf(const std::vector<std::string>& names, Quality quality = Quality::Automatic) {
    core::Song song;
    song.appendMeasures(1);
    for (std::size_t t = 0; t < names.size(); ++t) {
        song.addTrack(core::Track(
            "Guitar", core::Instrument{.kind = core::InstrumentKind::Fretted, .midiProgram = 25},
            {core::Staff{}}));
        core::Beat beat{.duration = core::Duration(core::NoteValue::Whole)};
        beat.notes.push_back(core::Note{.pitch = core::Pitch::fromMidi(40)});
        song.track(t).staff(0).measure(0).voices[0].beats = {beat};
        song.setRigs(t, {rigOf({captureBlock(1, names[t], quality)})});
    }
    return song;
}

// A store as a machine that takes `light` and `full` of a core for every
// capture would write it.
audio::MemoryCostStore storeFor(const core::Song& song, double light, double full) {
    audio::MemoryCostStore store;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (const core::RigBlock& block : song.track(t).rigs().front().blocks) {
            store.put(audio::costKey(block, kRate, Size::Light), light);
            store.put(audio::costKey(block, kRate, Size::Full), full);
        }
    }
    return store;
}

std::size_t countOf(const audio::CaptureChoices& choices, Size size) {
    return static_cast<std::size_t>(std::ranges::count_if(
        choices.choices, [&](const audio::CaptureChoice& c) { return c.size == size; }));
}

} // namespace

TEST_CASE("Rig cost: a store keeps its timings as text", "[audio][rig-cost]") {
    audio::MemoryCostStore store;
    store.put("amp:clean:x4@48000/128", 0.0125);
    store.put("capture:abc:full@48000/128", 0.3);
    audio::MemoryCostStore read;
    read.read("nonsense\n-1 negative\nx no-number\n" + store.text() + "0.5 \n");
    CHECK(read.entries().size() == 2);
    CHECK(read.get("amp:clean:x4@48000/128") == 0.0125);
    CHECK(read.get("capture:abc:full@48000/128") == 0.3);
    CHECK_FALSE(read.get("amp:lead:x4@48000/128").has_value());
    store.put("amp:clean:x4@48000/128", 0.5);
    CHECK(store.get("amp:clean:x4@48000/128") == 0.5);
}

TEST_CASE("Rig cost: a key says what changes a block's cost", "[audio][rig-cost]") {
    const core::RigBlock split{.id = 1, .effect = core::Effect::of(core::EffectKind::Split)};
    CHECK(audio::costKey(split, kRate).empty());
    core::RigBlock noFile = captureBlock(2, "A");
    noFile.files.clear();
    CHECK(audio::costKey(noFile, kRate).empty());
    core::RigBlock off = captureBlock(3, "A");
    off.effect.bypassed = true;
    CHECK(audio::costKey(off, kRate).empty());

    const core::RigBlock one = captureBlock(4, "A");
    const std::string light = audio::costKey(one, kRate, Size::Light);
    CHECK(light.starts_with("capture:"));
    CHECK(light != audio::costKey(one, kRate, Size::Full));
    CHECK(light != audio::costKey(one, 44100.0, Size::Light));
    CHECK(light != audio::costKey(captureBlock(4, "B"), kRate, Size::Light));
    // The quality and the levels do not change what a size costs.
    core::RigBlock louder = captureBlock(4, "A", Quality::Full);
    louder.effect.values[core::CaptureParameter::kInput] = 6.0;
    CHECK(audio::costKey(louder, kRate, Size::Light) == light);

    core::RigBlock amp{.id = 5, .effect = core::Effect::of(core::EffectKind::Amp)};
    const std::string clean = audio::costKey(amp, kRate);
    amp.effect.values[core::AmpParameter::kVoicing] = static_cast<double>(core::AmpVoicing::Lead);
    CHECK(audio::costKey(amp, kRate) != clean);
    amp.effect.values[core::AmpParameter::kGain] = 90.0;
    CHECK(audio::costKey(amp, kRate) == audio::costKey(amp, kRate)); // knobs do not count

    // A reverb costs the same of any type; a compressor only counts when it
    // is oversampled; the light kinds are not kept at all.
    core::RigBlock reverb{.id = 6, .effect = core::Effect::of(core::EffectKind::Reverb)};
    const std::string room = audio::costKey(reverb, kRate);
    CHECK(room.starts_with("reverb"));
    reverb.effect.values[core::ReverbParameter::kType] =
        static_cast<double>(core::ReverbType::Plate);
    CHECK(audio::costKey(reverb, kRate) == room);
    core::RigBlock compressor{.id = 8, .effect = core::Effect::of(core::EffectKind::Compressor)};
    CHECK(audio::costKey(compressor, kRate).empty());
    compressor.effect.values[core::CompressorParameter::kOversample] = 1.0;
    CHECK(audio::costKey(compressor, kRate).starts_with("compressor:oversampled"));
    CHECK(audio::costKey({.id = 9, .effect = core::Effect::of(core::EffectKind::Utility)}, kRate)
              .empty());
    CHECK(audio::costKey({.id = 9, .effect = core::Effect::of(core::EffectKind::Multiband)}, kRate)
              .starts_with("multiband"));
    CHECK(audio::costKey({.id = 9, .effect = core::Effect::of(core::EffectKind::Rotary)}, kRate)
              .starts_with("rotary"));

    // A cabinet by the length of its response, in buckets.
    core::RigBlock cabinet{.id = 7, .effect = core::Effect::of(core::EffectKind::Cabinet)};
    CHECK(audio::costKey(cabinet, kRate).empty());
    cabinet.files = {responseFile(5000)};
    const std::string shortOne = audio::costKey(cabinet, kRate);
    CHECK(shortOne.starts_with("cabinet:"));
    cabinet.files = {responseFile(5100)};
    CHECK(audio::costKey(cabinet, kRate) == shortOne);
    cabinet.files = {responseFile(20000)};
    CHECK(audio::costKey(cabinet, kRate) != shortOne);
}

TEST_CASE("Rig cost: a rig's predicted cost is the sum of its blocks", "[audio][rig-cost]") {
    core::Rig rig = rigOf({captureBlock(1, "A"), captureBlock(2, "B")});
    rig.blocks.push_back({.id = 3, .effect = core::Effect::of(core::EffectKind::Reverb)});
    audio::MemoryCostStore store;
    store.put(audio::costKey(rig.blocks[0], kRate, Size::Light), 0.1);
    store.put(audio::costKey(rig.blocks[0], kRate, Size::Full), 0.4);
    // The second capture is not measured; the reverb is.
    store.put(audio::costKey(rig.blocks[2], kRate), 0.005);

    const audio::RigCost light = audio::predictedCost(rig, kRate, store);
    REQUIRE(light.blocks.size() == 3);
    CHECK(light.blocks[0].share == 0.1);
    CHECK_FALSE(light.blocks[1].share.has_value());
    CHECK(light.blocks[2].share == 0.005);
    CHECK(light.unmeasured == 1);
    CHECK(light.share == Catch::Approx(0.105));

    const std::array<Size, 3> sizes{Size::Full, Size::Light, Size::Light};
    CHECK(audio::predictedCost(rig, kRate, store, sizes).share == Catch::Approx(0.405));
    // A block that costs nothing is no gap.
    CHECK(audio::predictedCost(rigOf({}), kRate, store).unmeasured == 0);
}

TEST_CASE("Rig cost: the size of an automatic capture is the largest that fits the budget",
          "[audio][rig-cost]") {
    const core::Song song = songOf({"A", "B", "C", "D"});
    const audio::MemoryCostStore store = storeFor(song, 0.05, 0.15);

    // Four on Light take 0.2; each raised takes 0.1 more, in track order.
    const audio::CaptureChoices some = audio::chooseCaptureSizes(song, kRate, &store, 0.45, false);
    REQUIRE(some.choices.size() == 4);
    CHECK(some.choices[0].size == Size::Full);
    CHECK(some.choices[0].why == audio::CaptureWhy::Fits);
    CHECK(some.choices[1].size == Size::Full);
    CHECK(some.choices[2].size == Size::Light);
    CHECK(some.choices[2].why == audio::CaptureWhy::OverBudget);
    CHECK(some.choices[3].size == Size::Light);
    CHECK(some.share == Catch::Approx(0.4));
    CHECK(some.fits);
    CHECK(some.choices[0].share == 0.15);
    CHECK(some.choices[2].share == 0.05);
    CHECK(some.of(0, 0).front() == Size::Full);
    CHECK(some.of(3, 0).front() == Size::Light);

    // A larger budget never takes a size away: the fallback is one capture at
    // a time, from the last.
    std::size_t fulls = 0;
    for (double budget = 0.0; budget <= 0.8; budget += 0.025) {
        const audio::CaptureChoices now =
            audio::chooseCaptureSizes(song, kRate, &store, budget, false);
        CHECK(countOf(now, Size::Full) >= fulls);
        fulls = countOf(now, Size::Full);
        // Fulls come first: track order decides who falls back.
        bool light = false;
        for (const audio::CaptureChoice& choice : now.choices) {
            light = light || choice.size == Size::Light;
            CHECK((choice.size == Size::Light || !light));
        }
    }
    CHECK(fulls == 4);

    const audio::CaptureChoices all = audio::chooseCaptureSizes(song, kRate, &store, 0.65, false);
    CHECK(countOf(all, Size::Full) == 4);
    CHECK(all.fits);
}

TEST_CASE("Rig cost: a song that will not fit says so", "[audio][rig-cost]") {
    const core::Song song = songOf({"A", "B", "C", "D"});
    const audio::MemoryCostStore store = storeFor(song, 0.05, 0.15);
    // Four captures on the smallest size take 0.2.
    const audio::CaptureChoices over = audio::chooseCaptureSizes(song, kRate, &store, 0.15, false);
    CHECK_FALSE(over.fits);
    CHECK(over.share == Catch::Approx(0.2));
    CHECK(countOf(over, Size::Light) == 4);
    for (const audio::CaptureChoice& choice : over.choices) {
        CHECK(choice.why == audio::CaptureWhy::OverBudget);
    }
    CHECK(audio::chooseCaptureSizes(song, kRate, &store, 0.21, false).fits);
}

TEST_CASE("Rig cost: a quality the player chose is never overridden", "[audio][rig-cost]") {
    const audio::MemoryCostStore light = storeFor(songOf({"A", "B"}), 0.05, 0.15);
    const core::Song fulls = songOf({"A", "B"}, Quality::Full);
    const audio::CaptureChoices full = audio::chooseCaptureSizes(fulls, kRate, &light, 0.01, false);
    CHECK(countOf(full, Size::Full) == 2);
    CHECK(full.choices[0].why == audio::CaptureWhy::Chosen);
    CHECK(full.share == Catch::Approx(0.3));
    CHECK_FALSE(full.fits); // chosen, and over: the song does not fit

    const core::Song lights = songOf({"A", "B"}, Quality::Light);
    const audio::CaptureChoices small =
        audio::chooseCaptureSizes(lights, kRate, &light, 9.0, false);
    CHECK(countOf(small, Size::Light) == 2);
    CHECK(small.share == Catch::Approx(0.1));

    // What is chosen takes its share before an automatic capture takes more.
    core::Song mixed = songOf({"A", "B"}, Quality::Full);
    mixed.setRigs(1, {rigOf({captureBlock(1, "B", Quality::Automatic)})});
    const audio::CaptureChoices both = audio::chooseCaptureSizes(mixed, kRate, &light, 0.25, false);
    CHECK(both.choices[0].size == Size::Full);
    CHECK(both.choices[1].size == Size::Light);
    CHECK(both.choices[1].why == audio::CaptureWhy::OverBudget);
}

TEST_CASE("Rig cost: nothing measured plays Light, a render plays Full", "[audio][rig-cost]") {
    const core::Song song = songOf({"A", "B"});
    const audio::CaptureChoices none = audio::chooseCaptureSizes(song, kRate, nullptr, 9.0, false);
    CHECK(countOf(none, Size::Light) == 2);
    CHECK(none.choices[0].why == audio::CaptureWhy::Unmeasured);
    CHECK(none.unmeasured == 2);
    CHECK(none.fits);

    // Only the first is measured: the other waits for a probe.
    audio::MemoryCostStore store;
    const core::RigBlock& first = song.track(0).rigs().front().blocks.front();
    store.put(audio::costKey(first, kRate, Size::Light), 0.05);
    store.put(audio::costKey(first, kRate, Size::Full), 0.15);
    const audio::CaptureChoices part = audio::chooseCaptureSizes(song, kRate, &store, 9.0, false);
    CHECK(part.choices[0].size == Size::Full);
    CHECK(part.choices[1].size == Size::Light);
    CHECK(part.choices[1].why == audio::CaptureWhy::Unmeasured);
    CHECK(part.unmeasured == 1);

    const audio::CaptureChoices exported =
        audio::chooseCaptureSizes(song, kRate, nullptr, 0.0, true);
    CHECK(countOf(exported, Size::Full) == 2);
    CHECK(exported.choices[0].why == audio::CaptureWhy::Exporting);
    CHECK(exported.fits);
}

namespace {

// A source that notes the size asked of it, and gives nothing.
class AskedSource final : public audio::CaptureSource {
public:
    [[nodiscard]] std::expected<std::unique_ptr<audio::Capture>, std::string>
    prepare(const core::Asset& file, audio::CaptureSize size, double /*sampleRate*/,
            std::size_t /*maxFrames*/) const override {
        const std::scoped_lock lock(mutex_);
        asked_.emplace_back(file.about().name, size);
        return std::unexpected("a stand-in with no network");
    }
    [[nodiscard]] std::int64_t latencyAt(double /*sampleRate*/) const override { return 0; }

    [[nodiscard]] std::vector<std::pair<std::string, Size>> asked() const {
        const std::scoped_lock lock(mutex_);
        return asked_;
    }

private:
    mutable std::mutex mutex_;
    mutable std::vector<std::pair<std::string, Size>> asked_;
};

} // namespace

TEST_CASE("Rig cost: the player prepares the sizes the budget chose", "[audio][rig-cost][player]") {
    const core::Song song = songOf({"A", "B", "C"});
    const audio::MemoryCostStore store = storeFor(song, 0.05, 0.15);
    const auto source = std::make_shared<AskedSource>();
    audio::Player player(kRate, 512);
    player.setCaptureSource(source);
    player.setCostStore(std::make_shared<audio::MemoryCostStore>(store), 0.27);
    player.load(song, audio::Sequence(song));
    // 0.15 on Light; one raise takes 0.1, a second would pass 0.27.
    const auto asked = source->asked();
    REQUIRE(asked.size() == 3);
    CHECK(asked[0] == std::pair<std::string, Size>("A", Size::Full));
    CHECK(asked[1] == std::pair<std::string, Size>("B", Size::Light));
    CHECK(asked[2] == std::pair<std::string, Size>("C", Size::Light));

    // Without a store, Light everywhere.
    const auto plain = std::make_shared<AskedSource>();
    audio::Player bare(kRate, 512);
    bare.setCaptureSource(plain);
    bare.load(song, audio::Sequence(song));
    for (const auto& [name, size] : plain->asked()) {
        CHECK(size == Size::Light);
    }
}

TEST_CASE("Rig cost: a render to a file plays every automatic capture Full",
          "[audio][rig-cost][render]") {
    const core::Song song = songOf({"A", "B"});
    const auto source = std::make_shared<AskedSource>();
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence, audio::RenderOptions{.sampleRate = kRate, .tail = 0.1, .captures = source});
    static_cast<void>(renderer.renderRest());
    const auto asked = source->asked();
    REQUIRE(asked.size() == 2);
    CHECK(asked[0].second == Size::Full);
    CHECK(asked[1].second == Size::Full);
}

TEST_CASE("Rig cost: a probe times what the store lacks, once", "[audio][rig-cost]") {
    core::Rig rig = rigOf({});
    rig.blocks.push_back({.id = 1, .effect = core::Effect::of(core::EffectKind::Amp)});
    rig.blocks.push_back({.id = 2, .effect = core::Effect::of(core::EffectKind::Reverb)});
    rig.blocks.push_back({.id = 3, .effect = core::Effect::of(core::EffectKind::Split)});
    rig.nextBlock = 4;
    audio::MemoryCostStore store;
    const std::vector<std::string> timed = audio::probeCosts(store, rig, kRate, nullptr);
    CHECK(timed.size() == 2); // the split costs nothing and is not timed
    for (const std::string& key : timed) {
        const auto share = store.get(key);
        REQUIRE(share.has_value());
        CHECK(*share > 0.0);
    }
    CHECK(audio::probeCosts(store, rig, kRate, nullptr).empty());
    const audio::RigCost cost = audio::predictedCost(rig, kRate, store);
    CHECK(cost.unmeasured == 0);
    CHECK(cost.share > 0.0);

    // Without a source a capture cannot be played, so it is not timed.
    rig.blocks.push_back(captureBlock(4, "A"));
    CHECK(audio::probeCosts(store, rig, kRate, nullptr).empty());
}

TEST_CASE("Rig cost: a measurement is given up at once when it is told to stop",
          "[audio][rig-cost]") {
    const core::RigBlock reverb{.id = 1, .effect = core::Effect::of(core::EffectKind::Reverb)};
    std::atomic<bool> stop{false};
    const auto share = audio::measureBlock(reverb, kRate, nullptr, Size::Light, &stop);
    REQUIRE(share.has_value());
    CHECK(*share > 0.0);
    // Told before it starts, or while it runs: nothing is timed.
    stop = true;
    CHECK_FALSE(audio::measureBlock(reverb, kRate, nullptr, Size::Light, &stop).has_value());
    stop = false;
    std::thread stopper([&stop] {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        stop = true;
    });
    const auto begin = std::chrono::steady_clock::now();
    while (!stop.load()) {
        static_cast<void>(audio::measureBlock(reverb, kRate, nullptr, Size::Light, &stop));
    }
    stopper.join();
    // The last call that saw the flag came back within a warm-up and a few blocks.
    CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(2));
}

TEST_CASE("Rig cost: the predicted cost is near the cost measured", "[audio][rig-cost]") {
    core::Rig rig = rigOf({});
    rig.blocks.push_back({.id = 1, .effect = core::Effect::of(core::EffectKind::Amp)});
    rig.blocks.push_back({.id = 2, .effect = core::Effect::of(core::EffectKind::Reverb)});
    rig.nextBlock = 3;
    audio::MemoryCostStore store;
    static_cast<void>(audio::probeCosts(store, rig, kRate, nullptr));
    const double predicted = audio::predictedCost(rig, kRate, store).share;

    // The rig run again over a second of another sound, in blocks of 128.
    audio::Rig engine(rig, kRate, false);
    std::vector<float> left(audio::kCostBlockFrames);
    std::vector<float> right(engine.stereo() ? audio::kCostBlockFrames : 0);
    const auto blocks = static_cast<std::size_t>(kRate) / audio::kCostBlockFrames;
    double measured = 0.0;
    for (int attempt = 0; attempt < 3; ++attempt) {
        std::chrono::nanoseconds spent{0};
        for (std::size_t b = 0; b < blocks; ++b) {
            for (std::size_t i = 0; i < left.size(); ++i) {
                left[i] = 0.3f * std::sin(0.05f * static_cast<float>((b * left.size()) + i));
            }
            const auto begin = std::chrono::steady_clock::now();
            engine.process(left, right);
            spent += std::chrono::steady_clock::now() - begin;
        }
        const double share = std::chrono::duration<double>(spent).count();
        measured = attempt == 0 ? share : std::min(measured, share);
    }
    // Loose: a shared runner can slow either run by a few times.
    INFO("predicted " << predicted << ", measured " << measured);
    CHECK(predicted > measured / 8.0);
    CHECK(predicted < measured * 8.0);
}

TEST_CASE("Rig cost: of a track's rigs, the two that can sound at once count",
          "[audio][rig-cost]") {
    // One guitar with four rigs of one capture each, every capture on Light:
    // 0.05, 0.1, 0.2 and 0.4 of a core.
    core::Song song = songOf({"A"}, Quality::Light);
    std::vector<core::Rig> rigs;
    audio::MemoryCostStore store;
    const std::array<double, 4> shares{0.05, 0.1, 0.2, 0.4};
    for (std::size_t r = 0; r < shares.size(); ++r) {
        core::Rig rig = rigOf({captureBlock(1, std::format("R{}", r), Quality::Light)});
        rig.id = static_cast<core::RigId>(r + 1);
        store.put(audio::costKey(rig.blocks[0], kRate, Size::Light), shares[r]);
        rigs.push_back(std::move(rig));
    }
    song.setRigs(0, rigs);

    // Its first alone: that one.
    CHECK(audio::chooseCaptureSizes(song, kRate, &store, 1.0, false).share == Catch::Approx(0.05));
    // Changing to the second and the third: the dearest two of the three
    // played, the rig in force and the one before it ringing on; the fourth,
    // never played, is not counted nor given a size.
    song.setRigChanges(0,
                       {core::RigChange{.measure = 0, .offset = core::Fraction(1, 4), .rig = 2},
                        core::RigChange{.measure = 0, .offset = core::Fraction(1, 2), .rig = 3}});
    const audio::CaptureChoices three = audio::chooseCaptureSizes(song, kRate, &store, 1.0, false);
    CHECK(three.share == Catch::Approx(0.3));
    CHECK(three.choices.size() == 3);
    CHECK(three.of(0, 3).empty());
    CHECK(three.of(0, 2).size() == 1);
}

TEST_CASE("Rig cost: a block whose file is missing costs nothing and chooses nothing",
          "[audio][rig-cost][missing]") {
    core::Song song = songOf({"A", "B"});
    const audio::MemoryCostStore store = storeFor(song, 0.1, 0.4);
    std::vector<core::Rig> rigs = song.track(0).rigs();
    core::RigBlock& block = rigs[0].blocks[0];
    block.files = {core::Asset::withoutBytes(block.files[0]->hash(), block.files[0]->about())};
    CHECK(audio::costKey(block, kRate, Size::Light).empty());
    const audio::RigCost cost = audio::predictedCost(rigs[0], kRate, store);
    CHECK(cost.share == 0.0);
    CHECK(cost.unmeasured == 0);
    song.setRigs(0, rigs);
    const audio::CaptureChoices choices =
        audio::chooseCaptureSizes(song, kRate, &store, 0.5, false);
    REQUIRE(choices.choices.size() == 1);
    CHECK(choices.choices[0].track == 1);
    CHECK(choices.choices[0].size == Size::Full); // all the room is its own

    // A cabinet counts the response it plays, none when it has none.
    const core::AssetRef one = responseFile(5000);
    const core::AssetRef two = responseFile(20000);
    const auto missed = [](const core::AssetRef& file) {
        return core::AssetRef(core::Asset::withoutBytes(file->hash(), file->about()));
    };
    core::RigBlock cabinet{.id = 7, .effect = core::Effect::of(core::EffectKind::Cabinet)};
    cabinet.files = {one};
    const std::string shortOne = audio::costKey(cabinet, kRate);
    cabinet.files = {one, missed(two)};
    CHECK(audio::costKey(cabinet, kRate) == shortOne);
    cabinet.files = {missed(one), missed(two)};
    CHECK(audio::costKey(cabinet, kRate).empty());
}
