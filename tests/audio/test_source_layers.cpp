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
#include <catch2/catch_approx.hpp>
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
using ghostnote::audio::detail::sourceLane;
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
    char what = ' '; // n: note on, f: note off, g: glide, l: legato, r: reset
    int key = 0;
    double cents = 0.0;
    double seconds = 0.0;
    int written = 0;
};

class Recording final : public ghostnote::audio::InstrumentSound {
public:
    explicit Recording(std::vector<Call>& calls) : calls_(&calls) {}
    void noteOn(ghostnote::audio::NoteStrike note) noexcept override {
        calls_->push_back({.what = 'n', .key = note.key, .written = note.written});
        ++voices_;
    }
    void noteOff(ghostnote::audio::NoteRef note) noexcept override {
        calls_->push_back({.what = 'f', .key = note.key});
    }
    void glide(ghostnote::audio::NoteRef note, double cents, double seconds) noexcept override {
        calls_->push_back({.what = 'g', .key = note.key, .cents = cents, .seconds = seconds});
    }
    void legato(ghostnote::audio::NoteStrike note, double cents) noexcept override {
        calls_->push_back({.what = 'l', .key = note.key, .cents = cents});
    }
    void releaseAll() noexcept override {}
    void reset() noexcept override {
        calls_->push_back({.what = 'r'});
        voices_ = 0;
    }
    void setLevel(float /*gain*/) noexcept override {}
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

// songOf()'s song with a second rig, of `later`, in force from `at` into
// its measure.
Song changing(std::vector<Beat> beats, std::vector<RigBlock> first, std::vector<RigBlock> later,
              Fraction at = Fraction(1, 2)) {
    Song s = songOf(std::move(beats), std::move(first));
    Rig second = rigOf(std::move(later));
    second.id = 2;
    second.name = "Later";
    checkRig(second);
    s.setRigs(0, {s.track(0).rigs().front(), std::move(second)});
    s.setRigChanges(0, {RigChange{.measure = 0, .offset = at, .rig = 2}});
    return s;
}

// Runs `sound` over `frames` frames in blocks of 1000.
void run(TrackSound& sound, std::size_t frames) {
    std::vector<float> out(1000);
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min(out.size(), frames - done);
        sound.render(std::span<float>(out).first(n));
        done += n;
    }
}

std::size_t count(const std::vector<Call>& calls, char what) {
    return static_cast<std::size_t>(std::ranges::count(calls, what, &Call::what));
}

RigBlock echo(double ms) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[DelayParameter::kTime] = ms;
    effect.values[DelayParameter::kFeedback] = 0.0;
    effect.values[DelayParameter::kMix] = 100.0;
    return RigBlock{.id = 3, .effect = std::move(effect)};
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
    sound.noteOn({60, 100});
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
    sound.noteOn({20, 100});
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
    sound.noteOn({60, 100});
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
        *bank, guitar, programs, kRate, false, SourceLayers{});
    const std::unique_ptr<TrackSound> layered =
        ghostnote::audio::detail::layeredSoundFor(*bank, guitar, programs, kRate, false, layers);
    REQUIRE(dynamic_cast<LayeredSound*>(plain.get()) == nullptr);
    REQUIRE(dynamic_cast<LayeredSound*>(layered.get()) != nullptr);
    CHECK(dynamic_cast<LayeredSound&>(*layered).layerCount() == 3);
    std::vector<float> out(256);
    for (const int key : {48, 52, 55}) {
        plain->noteOn({key, 100});
        layered->noteOn({key, 100});
    }
    plain->render(out);
    layered->render(out);
    REQUIRE(plain->activeVoices() > 0);
    CHECK(layered->activeVoices() == 3 * plain->activeVoices());
    // Every layer plays the bank's one copy of the samples.
    CHECK(bank->choose(guitar).sources.size() == 1);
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
    sound.noteOn({57, 100});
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

TEST_CASE("source layers: a later rig's octaver layers the notes from the change, held ones struck",
          "[audio][rig][pitch][changes]") {
    // A note held over a change at one second, from a rig without an
    // octaver to one with it.
    const Song s = changing({beat(NoteValue::Whole, {69})}, {}, {octaver(100.0, -12.0, 100.0)});
    const std::vector<float> x = renderedMono(s);
    const auto before = between(x, 0.3, 0.9);
    const auto after = between(x, 1.1, 1.7);
    CHECK(amplitudeAt(before, hertz(57)) < 0.01 * amplitudeAt(before, hertz(69)));
    CHECK(amplitudeAt(after, hertz(57)) > 0.5 * amplitudeAt(after, hertz(69)));

    // The layer holds no voice before the change, and strikes the note held
    // when its rig's share starts to rise.
    const Sequence sequence(s);
    const ghostnote::audio::detail::TrackLayers layers =
        ghostnote::audio::detail::trackLayersOf(s.track(0), &sequence, 0);
    REQUIRE(layers.members.size() == 2);
    std::vector<std::vector<Call>> calls(2);
    LayeredSound sound(recordings(calls), layers, kRate);
    sound.position(0);
    sound.noteOn({69, 100});
    ghostnote::audio::NoteStrike joined(69, 90);
    joined.written = 80;
    sound.legato(joined, 0.0);
    run(sound, 47000);
    CHECK(sound.awakeLayers() == 1);
    CHECK(count(calls[1], 'n') == 0);
    run(sound, 2000);
    CHECK(sound.awakeLayers() == 2);
    REQUIRE(count(calls[1], 'n') == 1);
    CHECK(std::ranges::find(calls[1], 'n', &Call::what)->key == 57);
    CHECK(std::ranges::find(calls[1], 'n', &Call::what)->written == 80);
    CHECK(count(calls[0], 'n') == 1);
}

TEST_CASE("source layers: a change between octavers moves the layers with the rigs' inputs",
          "[audio][rig][pitch][changes]") {
    const Song s = changing({beat(NoteValue::Whole, {69})}, {octaver(100.0, -12.0, 100.0)},
                            {octaver(100.0, 12.0, 100.0)});
    const std::vector<float> x = renderedMono(s);
    const auto before = between(x, 0.3, 0.9);
    const auto after = between(x, 1.1, 1.7);
    const double dry = amplitudeAt(before, hertz(69));
    CHECK(amplitudeAt(before, hertz(57)) > 0.5 * dry);
    CHECK(amplitudeAt(before, hertz(81)) < 0.01 * dry);
    CHECK(amplitudeAt(after, hertz(81)) > 0.5 * dry);
    CHECK(amplitudeAt(after, hertz(57)) < 0.01 * dry);
    CHECK(amplitudeAt(after, hertz(69)) == Catch::Approx(dry).epsilon(0.05));

    // The dry sound is one, shared; the layer of the rig before is cut once
    // its share is down, so that the voices stay those of the rig in force.
    const Sequence sequence(s);
    const ghostnote::audio::detail::TrackLayers layers =
        ghostnote::audio::detail::trackLayersOf(s.track(0), &sequence, 0);
    REQUIRE(layers.members.size() == 3);
    std::vector<std::vector<Call>> calls(3);
    LayeredSound sound(recordings(calls), layers, kRate);
    sound.position(0);
    sound.noteOn({69, 100});
    run(sound, 47000);
    CHECK(sound.activeVoices() == 2);
    run(sound, 2000);
    CHECK(sound.awakeLayers() == 2);
    CHECK(sound.activeVoices() == 2);
    CHECK(count(calls[1], 'r') == 1);
    CHECK(count(calls[0], 'n') == 1);

    // Two rigs asking for the same interval share its sound.
    const Song same = changing({beat(NoteValue::Whole, {69})}, {octaver(100.0, -12.0, 100.0)},
                               {octaver(50.0, -12.0, 70.0, -24.0, 40.0)});
    const ghostnote::audio::detail::TrackLayers shared =
        ghostnote::audio::detail::trackLayersOf(same.track(0), nullptr, 0);
    CHECK(shared.members.size() == 3);
    CHECK(shared.rigs[0].levels == std::vector<double>{1.0, 1.0, 0.0});
    CHECK(shared.rigs[1].levels == std::vector<double>{0.5, 0.7, 0.4});
}

TEST_CASE("source layers: the layers of the rig before ring on in its tail, not its voices",
          "[audio][rig][pitch][changes]") {
    // Only the octave down, echoed once 0.3 s later, then a rig without
    // either from one second.
    const Song s =
        changing({beat(NoteValue::Whole, {69})}, {octaver(0.0, -12.0, 100.0), echo(300.0)}, {});
    const std::vector<float> x = renderedMono(s);
    const double echoed = amplitudeAt(between(x, 0.5, 0.9), hertz(57));
    REQUIRE(echoed > 0.05);
    // The echo of what went in before the change rings on...
    CHECK(amplitudeAt(between(x, 1.05, 1.25), hertz(57)) > 0.5 * echoed);
    // ...then nothing of the layer is left.
    CHECK(amplitudeAt(between(x, 1.4, 1.9), hertz(57)) < 0.01 * echoed);
    CHECK(amplitudeAt(between(x, 1.4, 1.9), hertz(69)) > 0.05);
}

TEST_CASE("source layers: the whammy bar moves the pedal of the rig in force, else the notes",
          "[audio][rig][pitch][changes]") {
    // A dive on each half: the first under a whammy that follows the bar,
    // the second under a rig without one.
    const Song s =
        changing({beat(NoteValue::Half, {69}, dive()), beat(NoteValue::Half, {69}, dive())},
                 {whammy(-24.0, 24.0, 50.0, 100.0, 100.0, true)}, {});
    const std::vector<float> x = renderedMono(s);
    const double unbent = amplitudeAt(between(x, 0.48, 0.52), hertz(69));
    CHECK(unbent > 0.1);
    CHECK(amplitudeAt(between(x, 1.48, 1.52), hertz(69)) < 0.2 * unbent);
}

TEST_CASE("source layers: across changes of rig, playback is the render in any blocks and seeks",
          "[audio][rig][pitch][changes][player]") {
    const Song s =
        changing({beat(NoteValue::Quarter, {57}, dive()), beat(NoteValue::Quarter, {60, 64}),
                  beat(NoteValue::Quarter, {60, 64}, dive()), beat(NoteValue::Quarter, {57})},
                 {octaver(100.0, -12.0, 60.0)},
                 {octaver(80.0, 7.0, 50.0), whammy(-24.0, 24.0, 50.0, 80.0, 0.0, true)});
    const Sequence sequence(s);
    const auto bank = sineBank();
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.25, .bank = bank});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float v) { return v != 0.0F; }));
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
        Player player(kRate, 1024);
        player.setSoundBank(bank);
        player.load(s, sequence);
        player.play();
        CHECK(played(player, file.size() / 2, block) == file);
    }
    // A seek lands on the rig in force there, before the change and after.
    for (const double from : {0.75, 1.25}) {
        INFO("from " << from);
        RenderOptions options{.sampleRate = kRate, .tail = 0.25, .bank = bank};
        options.range = std::pair{from, 2.0};
        OfflineRenderer range(s, sequence, options);
        const std::vector<float> expected = range.renderRest();
        Player player(kRate, 1024);
        player.setSoundBank(bank);
        player.load(s, sequence);
        player.seek(from);
        player.play();
        const std::vector<float> got =
            played(player, static_cast<std::size_t>((2.0 - from) * kRate), 512);
        REQUIRE(got.size() <= expected.size());
        CHECK(std::equal(got.begin(), got.end(), expected.begin()));
    }
}

// ---- The whammy's position moved by a macro, a lane or a snapshot (ADR-0434) ----

namespace {

// A whole note A3 through a whammy pedal from two octaves down to two up,
// standing at `position` by hand, in the rig `edit` makes of the pedal's.
template <typename Edit>
Song wholeNote(double position, Edit edit) {
    Song s = songOf({beat(NoteValue::Whole, {57})}, {whammy(-24.0, 24.0, position)});
    Rig rig = s.track(0).rigs().front();
    edit(rig);
    checkRig(rig);
    s.setRigs(0, {std::move(rig)});
    return s;
}

// The pedal's block in `wholeNote()`.
constexpr RigBlockId kPedal = 2;

MacroTarget pedalPosition(double from, double to) {
    return {.block = kPedal, .parameter = Wha::kPosition, .from = from, .to = to};
}

} // namespace

TEST_CASE("whammy automation: a lane of its own moves the pedal, the note struck once",
          "[audio][rig][pitch]") {
    // 50 % leaves the note where it is; 75 % is an octave up, from a second on.
    const Song s = wholeNote(50.0, [](Rig& rig) {
        rig.blocks[0].effect.changes = {
            {.measure = 0, .offset = Fraction(1, 2), .parameter = Wha::kPosition, .value = 75.0}};
    });
    const std::vector<float> file = renderedMono(s);
    const auto before = between(file, 0.2, 0.8);
    CHECK(amplitudeAt(before, 220.0) > 30.0 * amplitudeAt(before, 440.0));
    const auto after = between(file, 1.3, 1.9);
    CHECK(amplitudeAt(after, 440.0) > 30.0 * amplitudeAt(after, 220.0));

    // The sequence works the lane out, in the position's 0 to 1.
    const Sequence sequence(s);
    const Rig& rig = s.track(0).rigs().front();
    const auto lane = sourceLane(sequence, 0, &rig);
    REQUIRE(lane.has_value());
    REQUIRE(lane->size() == 2);
    CHECK(lane->front().value == Catch::Approx(0.5));
    CHECK(lane->back().value == Catch::Approx(0.75));
    CHECK(lane->back().time == Catch::Approx(1.0));
    // The chain runs nothing of it.
    CHECK(sequence.rigMotion(0, rig.id).empty());

    // Struck once, then glided up smoothly a grid's step at a time.
    const SourceLayers layers = sourceLayersOf(&rig, std::span<const MixPoint>(*lane));
    CHECK(layers.follows);
    std::vector<std::vector<Call>> calls(1);
    LayeredSound sound(recordings(calls), layers, kRate);
    sound.position(0);
    std::vector<float> out(300);
    sound.render(std::span(out).first(10));
    sound.noteOn({57, 100});
    run(sound, 72000);
    CHECK(count(calls[0], 'n') == 1);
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
    CHECK(glides > 0);
    CHECK(std::abs(last - 1200.0) < 1e-6);
}

TEST_CASE("whammy automation: a macro drives the position, inverted if its range is",
          "[audio][rig][pitch]") {
    const std::vector<float> byHand = renderedMono(wholeNote(75.0, [](Rig&) {}));
    REQUIRE(std::ranges::any_of(byHand, [](float x) { return x != 0.0F; }));
    // 0.25 through 100 to 0 is 75 %; the pedal's own value is not heard.
    const Song inverted = wholeNote(10.0, [](Rig& rig) {
        rig.macros = {
            {.slot = 0, .name = "Dive", .value = 0.25, .targets = {pedalPosition(100.0, 0.0)}}};
    });
    CHECK(renderedMono(inverted) == byHand);
    const Song straight = wholeNote(10.0, [](Rig& rig) {
        rig.macros = {
            {.slot = 0, .name = "Dive", .value = 0.75, .targets = {pedalPosition(0.0, 100.0)}}};
    });
    CHECK(renderedMono(straight) == byHand);
    // No lane: the sequence made none, the pedal stands by hand.
    CHECK_FALSE(sourceLane(Sequence(straight), 0, &straight.track(0).rigs().front()).has_value());
    CHECK_FALSE(sourceLayersOf(&straight.track(0).rigs().front(), std::nullopt).follows);
    CHECK(sourceLayersOf(&straight.track(0).rigs().front(), std::nullopt).position ==
          Catch::Approx(0.75));
}

TEST_CASE("whammy automation: a macro moved by a lane plays as the position moved by its own",
          "[audio][rig][pitch]") {
    const Song own = wholeNote(50.0, [](Rig& rig) {
        rig.blocks[0].effect.changes = {{.measure = 0,
                                         .offset = Fraction(1, 2),
                                         .parameter = Wha::kPosition,
                                         .value = 75.0,
                                         .gradual = true}};
    });
    const Song byMacro = wholeNote(10.0, [](Rig& rig) {
        rig.macros = {{.slot = 0,
                       .name = "Dive",
                       .value = 0.5,
                       .targets = {pedalPosition(0.0, 100.0)},
                       .changes = {{.measure = 0,
                                    .offset = Fraction(1, 2),
                                    .parameter = 0,
                                    .value = 0.75,
                                    .gradual = true}}}};
    });
    const std::vector<float> a = renderedMono(own);
    REQUIRE(std::ranges::any_of(a, [](float x) { return x != 0.0F; }));
    CHECK(renderedMono(byMacro) == a);

    // And by a snapshot a change of rig plays from half way through.
    Song bySnapshot = wholeNote(50.0, [](Rig& rig) {
        rig.snapshots = {
            {.slot = 0,
             .name = "Up",
             .values = {{.block = kPedal, .parameter = Wha::kPosition, .value = 75.0}}}};
    });
    bySnapshot.setRigChanges(
        0, {RigChange{.measure = 0, .offset = Fraction(1, 2), .rig = 1, .snapshot = 0}});
    const Song stepped = wholeNote(50.0, [](Rig& rig) {
        rig.blocks[0].effect.changes = {
            {.measure = 0, .offset = Fraction(1, 2), .parameter = Wha::kPosition, .value = 75.0}};
    });
    CHECK(renderedMono(bySnapshot) == renderedMono(stepped));
}

TEST_CASE(
    "whammy automation: playback is the render in any blocks, and a seek lands in the position",
    "[audio][rig][pitch][player]") {
    const Song s = wholeNote(50.0, [](Rig& rig) {
        rig.macros = {
            {.slot = 0,
             .name = "Dive",
             .value = 0.5,
             .targets = {pedalPosition(0.0, 100.0)},
             .changes = {{.measure = 0,
                          .offset = Fraction(1, 4),
                          .parameter = 0,
                          .value = 1.0,
                          .gradual = true},
                         {.measure = 0, .offset = Fraction(3, 4), .parameter = 0, .value = 0.25}}}};
    });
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
    // From a seek into the lane, as a render of the range from there.
    RenderOptions options{.sampleRate = kRate, .tail = 0.25, .bank = bank};
    options.range = std::pair{1.2, 2.0};
    OfflineRenderer from(s, sequence, options);
    const std::vector<float> rest = from.renderRest();
    Player player(kRate, 1024);
    player.setSoundBank(bank);
    player.load(s, sequence);
    player.seek(1.2);
    player.play();
    const std::vector<float> got = played(player, static_cast<std::size_t>(0.5 * kRate), 512);
    REQUIRE(got.size() <= rest.size());
    CHECK(std::equal(got.begin(), got.end(), rest.begin()));
}

TEST_CASE("whammy automation: a macro's value by hand moves the pedal live, a lane needs a load",
          "[audio][rig][pitch][player]") {
    const Song s = wholeNote(50.0, [](Rig& rig) {
        rig.macros = {
            {.slot = 0, .name = "Dive", .value = 0.5, .targets = {pedalPosition(0.0, 100.0)}}};
    });
    Player player(kRate, 1024);
    player.setSoundBank(sineBank());
    player.load(s, Sequence(s));
    Song moved = s;
    Rig rig = moved.track(0).rigs().front();
    rig.macros[0].value = 0.75;
    moved.setRigs(0, {rig});
    CHECK(player.updateEffects(moved));
    // A lane of the macro changes the pedal's shape.
    rig.macros[0].changes = {
        {.measure = 0, .offset = Fraction(1, 2), .parameter = 0, .value = 1.0}};
    Song laned = s;
    laned.setRigs(0, {rig});
    CHECK_FALSE(player.updateEffects(laned));
}

TEST_CASE(
    "Rig preview: the whammy's pedal is held over its lane, an octaver's level over the rig's",
    "[audio][rig][pitch][preview][player]") {
    using ghostnote::audio::RigKnob;
    // Its lane leaves the note where it is, then puts it up an octave at one
    // second; a hand holds it an octave up from the start.
    const Song s = wholeNote(50.0, [](Rig& rig) {
        rig.macros = {
            {.slot = 0,
             .name = "Dive",
             .value = 0.5,
             .targets = {pedalPosition(0.0, 100.0)},
             .changes = {{.measure = 0, .offset = Fraction(1, 2), .parameter = 0, .value = 0.5}}}};
    });
    const auto mono = [](const std::vector<float>& both) {
        std::vector<float> one(both.size() / 2);
        for (std::size_t i = 0; i < one.size(); ++i) {
            one[i] = both[2 * i] + both[(2 * i) + 1];
        }
        return one;
    };
    const auto heardAt = [](const std::vector<float>& x, double frequency, double other) {
        return amplitudeAt(x, frequency) > 30.0 * amplitudeAt(x, other);
    };
    const auto tenth = static_cast<std::size_t>(0.1 * kRate);
    Player player(kRate, 1024);
    player.setSoundBank(sineBank());
    player.load(s, Sequence(s));
    player.play();
    static_cast<void>(played(player, tenth, 512));
    CHECK(heardAt(mono(played(player, 3 * tenth, 512)), 220.0, 440.0));
    // By its macro, then the parameter itself.
    const RigKnob macro = RigKnob::ofMacro(0, 1, 0);
    REQUIRE(player.previewRig(s, macro, 0.75));
    static_cast<void>(played(player, tenth, 512));
    CHECK(heardAt(mono(played(player, 3 * tenth, 512)), 440.0, 220.0));
    // Past the lane's change at one second, and a load.
    static_cast<void>(played(player, 3 * tenth, 512));
    CHECK(heardAt(mono(played(player, 2 * tenth, 512)), 440.0, 220.0));
    player.endRigPreview(macro);
    static_cast<void>(played(player, tenth, 512));
    CHECK(heardAt(mono(played(player, 2 * tenth, 512)), 220.0, 440.0));
    player.seek(0.0);
    const RigKnob pedal = RigKnob::ofBlock(0, 1, kPedal, Wha::kPosition);
    REQUIRE(player.previewRig(s, pedal, 75.0));
    player.load(s, Sequence(s));
    player.seek(0.0);
    static_cast<void>(played(player, tenth, 512));
    CHECK(heardAt(mono(played(player, 3 * tenth, 512)), 440.0, 220.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(0, 1, kPedal, Wha::kToe), 7.0));

    // The octaver's layer turned down under the hand, and back.
    const Song layered = songOf({beat(NoteValue::Whole, {57})}, {octaver(100.0, -12.0, 100.0)});
    const RigKnob level = RigKnob::ofBlock(0, 1, 1, Oct::kFirstLevel);
    Player other(kRate, 1024);
    other.setSoundBank(sineBank());
    other.load(layered, Sequence(layered));
    other.play();
    static_cast<void>(played(other, tenth, 512));
    const double full = amplitudeAt(mono(played(other, 3 * tenth, 512)), 110.0);
    REQUIRE(other.previewRig(layered, level, 25.0));
    REQUIRE(other.updateEffects(layered)); // under the hand: nothing heard
    static_cast<void>(played(other, tenth, 512));
    const double quarter = amplitudeAt(mono(played(other, 3 * tenth, 512)), 110.0);
    CHECK(quarter == Catch::Approx(0.25 * full).epsilon(0.02));
    CHECK_FALSE(other.previewRig(layered, level, 0.0)); // a layer less: a load's
    CHECK_FALSE(other.previewRig(layered, RigKnob::ofBlock(0, 1, 1, Oct::kFirst), -7.0));
    other.endRigPreview(level);
    static_cast<void>(played(other, tenth, 512));
    CHECK(amplitudeAt(mono(played(other, 3 * tenth, 512)), 110.0) ==
          Catch::Approx(full).epsilon(0.02));
}
