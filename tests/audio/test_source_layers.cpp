// SPDX-License-Identifier: AGPL-3.0-or-later
// The layers an octaver and a whammy pedal make of a track's notes (ADR-0410,
// section 7): each layer struck its interval away, a chord still a chord;
// the whammy's layer bending along the whammy bar's curve without being
// struck again; a layer costs voices; the same frames in playback as in the
// render, however the frames are cut into blocks; a seek and a loop landing
// where the pedal stands there.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "source_layers.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::audio::MixPoint;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::TrackSound;
using ghostnote::audio::detail::LayeredSound;
using ghostnote::audio::detail::SourceLayers;
using ghostnote::audio::detail::sourceLayersOf;
using namespace ghostnote::core;

namespace {

constexpr double kRate = 48000.0;
using Oct = OctaverParameter;
using Wha = WhammyParameter;

// A bank whose every note is a sine at its key's pitch, released at once.
std::shared_ptr<const ghostnote::audio::SoundBank> sineBank() {
    auto program =
        ghostnote::audio::parseSfz("<region> sample=*sine ampeg_release=0.01\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes here"));
                                   });
    REQUIRE(program.has_value());
    auto loaded = ghostnote::audio::SfzBank::load(*std::move(program), {}, "sine");
    REQUIRE(loaded.has_value());
    return *std::move(loaded);
}

double hertz(int key) {
    return 440.0 * std::exp2((key - 69) / 12.0);
}

Beat beat(NoteValue value, std::vector<int> keys, BendCurve whammy = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    result.effects.whammyBar = std::move(whammy);
    return result;
}

// One guitar track of `beats` in 4/4 at the default tempo, half a second a
// beat, through a rig of `blocks`.
Song songOf(std::vector<Beat> beats, std::vector<RigBlock> blocks) {
    Song s;
    s.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    s.appendMeasures(1);
    s.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    Rig rig{.id = 1, .name = "Pitch", .blocks = std::move(blocks)};
    for (const RigBlock& block : rig.blocks) {
        rig.nextBlock = std::max(rig.nextBlock, block.id + 1);
    }
    checkRig(rig);
    s.setRigs(0, {std::move(rig)});
    return s;
}

RigBlock octaver(double dry, double first, double firstLevel, double second = -24.0,
                 double secondLevel = 0.0) {
    Effect effect = Effect::of(EffectKind::Octaver);
    effect.values[Oct::kDry] = dry;
    effect.values[Oct::kFirst] = first;
    effect.values[Oct::kFirstLevel] = firstLevel;
    effect.values[Oct::kSecond] = second;
    effect.values[Oct::kSecondLevel] = secondLevel;
    return RigBlock{.id = 1, .effect = std::move(effect)};
}

RigBlock whammy(double heel, double toe, double position, double level = 100.0, double dry = 0.0,
                bool followsBar = false) {
    Effect effect = Effect::of(EffectKind::Whammy);
    effect.values[Wha::kHeel] = heel;
    effect.values[Wha::kToe] = toe;
    effect.values[Wha::kPosition] = position;
    effect.values[Wha::kLevel] = level;
    effect.values[Wha::kDry] = dry;
    RigBlock block{.id = 2, .effect = std::move(effect)};
    if (followsBar) {
        block.follows = {{.parameter = Wha::kPosition, .source = LaneSource::WhammyBar}};
    }
    return block;
}

// The render of `s` through the sine bank, its two sides added up.
std::vector<float> renderedMono(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.25, .bank = sineBank()});
    const std::vector<float> file = renderer.renderRest();
    std::vector<float> mono(file.size() / 2);
    for (std::size_t i = 0; i < mono.size(); ++i) {
        mono[i] = file[2 * i] + file[(2 * i) + 1];
    }
    return mono;
}

std::span<const float> between(const std::vector<float>& x, double from, double to) {
    const auto first = static_cast<std::size_t>(from * kRate);
    const auto last = std::min(x.size(), static_cast<std::size_t>(to * kRate));
    return std::span<const float>(x).subspan(first, last - first);
}

// The amplitude of `frequency` in `x`, by the Goertzel algorithm.
double amplitudeAt(std::span<const float> x, double frequency) {
    const double w = 2.0 * std::numbers::pi * frequency / kRate;
    const double coefficient = 2.0 * std::cos(w);
    double s1 = 0.0;
    double s2 = 0.0;
    for (const float v : x) {
        const double s = static_cast<double>(v) + (coefficient * s1) - s2;
        s2 = s1;
        s1 = s;
    }
    const double power = (s1 * s1) + (s2 * s2) - (coefficient * s1 * s2);
    return 2.0 * std::sqrt(std::max(power, 0.0)) / static_cast<double>(x.size());
}

// What a sound was asked to do.
struct Call {
    char what = ' '; // n: note on, f: note off, g: glide, l: legato
    int key = 0;
    double cents = 0.0;
    double seconds = 0.0;
};

class Recording final : public TrackSound {
public:
    explicit Recording(std::vector<Call>& calls) : calls_(&calls) {}
    void noteOn(int key, int /*velocity*/, ghostnote::audio::Touch /*touch*/) noexcept override {
        calls_->push_back({.what = 'n', .key = key});
        ++voices_;
    }
    void noteOff(int key) noexcept override { calls_->push_back({.what = 'f', .key = key}); }
    void glide(int key, double cents, double seconds) noexcept override {
        calls_->push_back({.what = 'g', .key = key, .cents = cents, .seconds = seconds});
    }
    void legato(int key, double cents, int /*velocity*/) noexcept override {
        calls_->push_back({.what = 'l', .key = key, .cents = cents});
    }
    void releaseAll() noexcept override {}
    void reset() noexcept override {}
    void render(std::span<float> /*out*/) noexcept override {}
    [[nodiscard]] std::size_t activeVoices() const noexcept override { return voices_; }

private:
    std::vector<Call>* calls_;
    std::size_t voices_ = 0;
};

std::vector<std::unique_ptr<TrackSound>> recordings(std::vector<std::vector<Call>>& calls) {
    std::vector<std::unique_ptr<TrackSound>> sounds;
    for (std::vector<Call>& each : calls) {
        sounds.push_back(std::make_unique<Recording>(each));
    }
    return sounds;
}

Rig rigOf(std::vector<RigBlock> blocks) {
    Rig rig{.id = 1, .name = "Pitch", .blocks = std::move(blocks)};
    for (const RigBlock& block : rig.blocks) {
        rig.nextBlock = std::max(rig.nextBlock, block.id + 1);
    }
    return rig;
}

// Frames from the player in blocks of `block`, interleaved.
std::vector<float> played(Player& player, std::size_t count, std::size_t block) {
    std::vector<float> left(block);
    std::vector<float> right(block);
    std::vector<float> out;
    out.reserve(2 * count);
    for (std::size_t done = 0; done < count;) {
        const std::size_t n = std::min(block, count - done);
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
        done += n;
    }
    return out;
}

// A dive and back on every beat: the bar down an octave at its middle.
BendCurve dive() {
    return BendCurve({{0, 0}, {50, -1200}, {100, 0}});
}

} // namespace

TEST_CASE("source layers: one sound for each pair of layers whose level is not 0",
          "[audio][rig][pitch]") {
    CHECK(sourceLayersOf(nullptr, std::nullopt).plain());
    const Rig empty = rigOf({});
    CHECK(sourceLayersOf(&empty, std::nullopt).plain());
    // The octaver as made: the dry sound and an octave down.
    const Rig made = rigOf({RigBlock{.id = 1, .effect = Effect::of(EffectKind::Octaver)}});
    const SourceLayers octave = sourceLayersOf(&made, std::nullopt);
    REQUIRE(octave.layers.size() == 2);
    CHECK(octave.layers[0] == SourceLayers::Layer{.interval = 0.0, .whammy = false, .level = 1.0});
    CHECK(octave.layers[1] ==
          SourceLayers::Layer{.interval = -12.0, .whammy = false, .level = 1.0});
    // With a whammy as made, its dry sound off: each octaver's layer through it.
    const Rig both = rigOf({octaver(100.0, -12.0, 50.0), whammy(0.0, 12.0, 100.0)});
    const SourceLayers through = sourceLayersOf(&both, std::nullopt);
    REQUIRE(through.layers.size() == 2);
    CHECK(through.layers[1] ==
          SourceLayers::Layer{.interval = -12.0, .whammy = true, .level = 0.5});
    // Bypassed, it makes nothing; a whammy at the dry sound alone, nothing.
    Rig bypassed = both;
    bypassed.blocks[0].effect.bypassed = true;
    bypassed.blocks[1].effect.bypassed = true;
    CHECK(sourceLayersOf(&bypassed, std::nullopt).plain());
    const Rig dryWhammy = rigOf({whammy(0.0, 12.0, 50.0, 0.0, 100.0)});
    CHECK(sourceLayersOf(&dryWhammy, std::nullopt).plain());
    // Levels and the position by hand keep the shape; an interval does not.
    SourceLayers softer = through;
    softer.layers[1].level = 0.25;
    softer.position = 0.3;
    CHECK(softer.sameShape(through));
    SourceLayers fifth = through;
    fifth.layers[1].interval = -7.0;
    CHECK_FALSE(fifth.sameShape(through));
}

TEST_CASE("source layers: each layer's notes are struck its interval away, and move with them",
          "[audio][rig][pitch]") {
    const Rig rig = rigOf({octaver(100.0, -12.0, 100.0, -24.0, 50.0)});
    const SourceLayers layers = sourceLayersOf(&rig, std::nullopt);
    REQUIRE(layers.layers.size() == 3);
    std::vector<std::vector<Call>> calls(3);
    LayeredSound sound(recordings(calls), layers, kRate);
    sound.noteOn(60, 100, {});
    sound.glide(60, 200.0, 0.1);
    sound.noteOff(60);
    for (std::size_t m = 0; m < 3; ++m) {
        const int key = 60 - (12 * static_cast<int>(m));
        REQUIRE(calls[m].size() == 3);
        CHECK(calls[m][0].what == 'n');
        CHECK(calls[m][0].key == key);
        CHECK(calls[m][1].what == 'g');
        CHECK(calls[m][1].key == key);
        CHECK(calls[m][1].cents == 200.0);
        CHECK(calls[m][1].seconds == 0.1);
        CHECK(calls[m][2].what == 'f');
        CHECK(calls[m][2].key == key);
    }
    // A key the interval takes off the keyboard is not struck on that layer.
    sound.noteOn(20, 100, {});
    CHECK(calls[0].back().key == 20);
    CHECK(calls[1].back().key == 8);
    CHECK(calls[2].back().what == 'f'); // nothing new
    CHECK(sound.activeVoices() == 5);
}

TEST_CASE("source layers: a whammy by hand is struck the nearest key, the rest glided",
          "[audio][rig][pitch]") {
    // Half way from the dry pitch to a fifth up: 3.5 semitones, struck 4 up,
    // 50 cents under it.
    const Rig rig = rigOf({whammy(0.0, 7.0, 50.0)});
    const SourceLayers layers = sourceLayersOf(&rig, std::nullopt);
    REQUIRE(layers.layers.size() == 1);
    std::vector<std::vector<Call>> calls(1);
    LayeredSound sound(recordings(calls), layers, kRate);
    std::vector<float> out(64);
    sound.render(out);
    sound.noteOn(60, 100, {});
    REQUIRE(calls[0].size() == 2);
    CHECK(calls[0][0].key == 64);
    CHECK(calls[0][1].what == 'g');
    CHECK(calls[0][1].cents == -50.0);
    CHECK(calls[0][1].seconds == 0.0);
    // A bend of the note itself goes on top.
    sound.glide(60, 100.0, 0.0);
    CHECK(calls[0].back().cents == 50.0);
}

TEST_CASE("source layers: a layer's pitch is its interval away; a chord stays a chord",
          "[audio][rig][pitch]") {
    // A3 (220 Hz) alone an octave down, then two octaves down.
    const std::vector<float> octave =
        renderedMono(songOf({beat(NoteValue::Whole, {57})}, {octaver(0.0, -12.0, 100.0)}));
    const auto held = between(octave, 0.5, 1.5);
    CHECK(amplitudeAt(held, hertz(45)) > 0.01);
    CHECK(amplitudeAt(held, hertz(45)) > 30.0 * amplitudeAt(held, hertz(57)));
    const std::vector<float> two = renderedMono(
        songOf({beat(NoteValue::Whole, {57})}, {octaver(0.0, -12.0, 0.0, -24.0, 100.0)}));
    CHECK(amplitudeAt(between(two, 0.5, 1.5), hertz(33)) >
          30.0 * amplitudeAt(between(two, 0.5, 1.5), hertz(45)));
    // The dry sound and the layer beside it, each at its level.
    const std::vector<float> beside =
        renderedMono(songOf({beat(NoteValue::Whole, {57})}, {octaver(100.0, -12.0, 50.0)}));
    const double dry = amplitudeAt(between(beside, 0.5, 1.5), hertz(57));
    const double low = amplitudeAt(between(beside, 0.5, 1.5), hertz(45));
    CHECK(low / dry > 0.4);
    CHECK(low / dry < 0.6);

    // C major an octave down: each of its notes there, none of them where
    // it was written, nothing between.
    const std::vector<float> chord =
        renderedMono(songOf({beat(NoteValue::Whole, {60, 64, 67})}, {octaver(0.0, -12.0, 100.0)}));
    const auto window = between(chord, 0.5, 1.5);
    for (const int key : {48, 52, 55}) {
        INFO("key " << key);
        CHECK(amplitudeAt(window, hertz(key)) > 0.01);
        CHECK(amplitudeAt(window, hertz(key)) > 30.0 * amplitudeAt(window, hertz(key + 12)));
        CHECK(amplitudeAt(window, hertz(key)) > 30.0 * amplitudeAt(window, hertz(key + 1)));
    }
    // A fifth up by a whammy half way, 3.5 semitones: 50 cents off a key.
    const std::vector<float> half =
        renderedMono(songOf({beat(NoteValue::Whole, {57})}, {whammy(0.0, 7.0, 50.0)}));
    const double between35 = 220.0 * std::exp2(3.5 / 12.0);
    CHECK(amplitudeAt(between(half, 0.5, 1.5), between35) >
          10.0 * amplitudeAt(between(half, 0.5, 1.5), hertz(61)));
}

TEST_CASE("source layers: a layer adds the voices of its notes", "[audio][rig][pitch]") {
    const auto bank = sineBank();
    const Instrument guitar =
        Track::fromPreset(*findInstrumentPreset("electric-guitar")).instrument();
    const std::vector<int> programs{guitar.midiProgram};
    const Rig rig = rigOf({octaver(100.0, -12.0, 100.0, -24.0, 100.0)});
    const SourceLayers layers = sourceLayersOf(&rig, std::nullopt);
    const std::unique_ptr<TrackSound> plain = ghostnote::audio::detail::layeredSoundFor(
        *bank, guitar, programs, kRate, true, SourceLayers{});
    const std::unique_ptr<TrackSound> layered =
        ghostnote::audio::detail::layeredSoundFor(*bank, guitar, programs, kRate, true, layers);
    REQUIRE(dynamic_cast<LayeredSound*>(plain.get()) == nullptr);
    REQUIRE(dynamic_cast<LayeredSound*>(layered.get()) != nullptr);
    CHECK(dynamic_cast<LayeredSound&>(*layered).layerCount() == 3);
    std::vector<float> out(256);
    for (const int key : {48, 52, 55}) {
        plain->noteOn(key, 100, {});
        layered->noteOn(key, 100, {});
    }
    plain->render(out);
    layered->render(out);
    REQUIRE(plain->activeVoices() > 0);
    CHECK(layered->activeVoices() == 3 * plain->activeVoices());
    // Every layer plays the bank's one copy of the samples.
    CHECK(bank->source(guitar) != nullptr);
}

TEST_CASE("source layers: the whammy bar is a lane, 0.5 at rest, along each beat's curve",
          "[audio][sequence][pitch]") {
    const Song s = songOf({beat(NoteValue::Half, {57}, dive()), beat(NoteValue::Half, {57})},
                          {whammy(-24.0, 24.0, 50.0, 100.0, 0.0, true)});
    const Sequence sequence(s);
    const auto lane = sequence.scoreLane(0, LaneSource::WhammyBar);
    REQUIRE(lane.has_value());
    // Down an octave (a quarter of the way to two octaves either side) at
    // half a second, at rest again at a second.
    REQUIRE(lane->size() >= 3);
    CHECK(lane->front().time == 0.0);
    CHECK(lane->front().value == 0.5);
    const auto at = [&](double seconds) {
        return ghostnote::audio::mixValueAt(*lane, seconds, 0.5);
    };
    CHECK(std::abs(at(0.5) - 0.25) < 1e-9);
    CHECK(std::abs(at(0.25) - 0.375) < 1e-9);
    CHECK(at(1.0) == 0.5);
    CHECK(at(1.5) == 0.5);
    // A rig that follows nothing there has no such lane.
    const Song plain = songOf({beat(NoteValue::Whole, {57}, dive())}, {whammy(0.0, 12.0, 50.0)});
    CHECK_FALSE(Sequence(plain).scoreLane(0, LaneSource::WhammyBar).has_value());
}

TEST_CASE("source layers: the whammy's layer bends along the bar's curve, struck once",
          "[audio][rig][pitch]") {
    // The bar up an octave at the middle of a whole note and held there: a
    // pedal from two octaves down to two up follows it exactly.
    const BendCurve up({{0, 0}, {50, 1200}, {100, 1200}});
    const Song s =
        songOf({beat(NoteValue::Whole, {57}, up)}, {whammy(-24.0, 24.0, 50.0, 100.0, 0.0, true)});
    const std::vector<float> file = renderedMono(s);
    const auto top = between(file, 1.2, 1.9);
    CHECK(amplitudeAt(top, 440.0) > 0.01);
    CHECK(amplitudeAt(top, 440.0) > 30.0 * amplitudeAt(top, 220.0));
    const auto start = between(file, 0.0, 0.05);
    CHECK(amplitudeAt(start, 225.0) > amplitudeAt(start, 300.0));
    // The bar moves the pedal, not the notes: at the dry sound alone, the
    // note stays where it is written.
    const std::vector<float> dry = renderedMono(
        songOf({beat(NoteValue::Whole, {57}, up)}, {whammy(-24.0, 24.0, 50.0, 0.0, 100.0, true)}));
    CHECK(amplitudeAt(between(dry, 1.2, 1.9), 220.0) >
          30.0 * amplitudeAt(between(dry, 1.2, 1.9), 440.0));

    // Struck once, then glided a grid's step at a time, smoothly up.
    SourceLayers layers{.layers = {{.interval = 0.0, .whammy = true, .level = 1.0}},
                        .heel = -24.0,
                        .toe = 24.0,
                        .position = 0.5,
                        .lane = {{.time = 0.0, .value = 0.5, .gradual = true},
                                 {.time = 1.0, .value = 0.75, .gradual = false}}};
    std::vector<std::vector<Call>> calls(1);
    LayeredSound sound(recordings(calls), layers, kRate);
    sound.position(0);
    std::vector<float> out(300);
    sound.render(std::span(out).first(10));
    sound.noteOn(57, 100, {});
    for (int i = 0; i < 200; ++i) {
        sound.render(out);
    }
    CHECK(std::ranges::count(calls[0], 'n', &Call::what) == 1);
    double last = -1e9;
    std::size_t glides = 0;
    for (const Call& call : calls[0]) {
        if (call.what == 'g') {
            CHECK(call.cents >= last);
            CHECK(call.seconds <= 256.0 / kRate);
            last = call.cents;
            ++glides;
        }
    }
    CHECK(glides > 150);
    CHECK(std::abs(last - 1200.0) < 1e-6);
}

TEST_CASE("source layers: the same frames in playback as in the render, in any blocks",
          "[audio][rig][pitch][player]") {
    const Song s =
        songOf({beat(NoteValue::Quarter, {57}, dive()), beat(NoteValue::Quarter, {60}),
                beat(NoteValue::Quarter, {60, 64}, dive()), beat(NoteValue::Quarter, {57})},
               {octaver(100.0, -12.0, 60.0), whammy(-24.0, 24.0, 50.0, 80.0, 0.0, true)});
    const Sequence sequence(s);
    const auto bank = sineBank();
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.25, .bank = bank});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0F; }));
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
        Player player(kRate, 1024);
        player.setSoundBank(bank);
        player.load(s, sequence);
        player.play();
        CHECK(played(player, file.size() / 2, block) == file);
    }
}

TEST_CASE("source layers: a seek and a loop land where the pedal stands",
          "[audio][rig][pitch][player]") {
    const Song s =
        songOf({beat(NoteValue::Quarter, {57}, dive()), beat(NoteValue::Quarter, {57}, dive()),
                beat(NoteValue::Quarter, {57}, dive()), beat(NoteValue::Quarter, {57}, dive())},
               {whammy(-24.0, 24.0, 50.0, 100.0, 0.0, true)});
    const Sequence sequence(s);
    const auto bank = sineBank();
    // From a seek, as a render of the range from there.
    RenderOptions options{.sampleRate = kRate, .tail = 0.25, .bank = bank};
    options.range = std::pair{1.0, 2.0};
    OfflineRenderer renderer(s, sequence, options);
    const std::vector<float> file = renderer.renderRest();
    Player player(kRate, 1024);
    player.setSoundBank(bank);
    player.load(s, sequence);
    player.seek(1.0);
    player.play();
    const std::vector<float> got = played(player, static_cast<std::size_t>(kRate), 512);
    REQUIRE(got.size() <= file.size());
    CHECK(std::equal(got.begin(), got.end(), file.begin()));

    // Each pass of a loop over the second and third beats as the first,
    // past the release of the note the loop's end cut.
    Player looping(kRate, 1024);
    looping.setSoundBank(bank);
    looping.load(s, sequence);
    looping.setLoop(0.5, 1.5);
    looping.seek(0.5);
    looping.play();
    const std::vector<float> passes = played(looping, 2 * static_cast<std::size_t>(kRate), 512);
    const std::size_t pass = 2 * static_cast<std::size_t>(kRate);
    const std::size_t settled = 2 * static_cast<std::size_t>(0.05 * kRate);
    for (std::size_t i = settled; i < pass; ++i) {
        if (passes[i] != passes[pass + i]) {
            FAIL("passes differ at frame " << (i / 2));
        }
    }
}

TEST_CASE("source layers: a level or the position by hand change live, an interval needs a load",
          "[audio][rig][pitch][player]") {
    const Song s = songOf({beat(NoteValue::Whole, {57})}, {octaver(100.0, -12.0, 50.0)});
    Player player(kRate, 1024);
    player.setSoundBank(sineBank());
    player.load(s, Sequence(s));
    Song louder = s;
    Rig rig = louder.track(0).rigs().front();
    rig.blocks[0].effect.values[Oct::kFirstLevel] = 100.0;
    louder.setRigs(0, {rig});
    CHECK(player.updateEffects(louder));
    Song fifth = s;
    rig = fifth.track(0).rigs().front();
    rig.blocks[0].effect.values[Oct::kFirst] = -7.0;
    fifth.setRigs(0, {rig});
    CHECK_FALSE(player.updateEffects(fifth));
    // A layer whose level comes up from 0 is a sound to make.
    Song second = s;
    rig = second.track(0).rigs().front();
    rig.blocks[0].effect.values[Oct::kSecondLevel] = 30.0;
    second.setRigs(0, {rig});
    CHECK_FALSE(player.updateEffects(second));
}
