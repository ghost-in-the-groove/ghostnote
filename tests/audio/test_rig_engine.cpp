// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig as the audio thread runs it (ADR-0410, section 4): blocks in a
// row in place, its width, its sleep, the player and the offline render
// hearing it alike, its values live, the drive left out, and a reload keeping
// the rigs and chains of the tracks it left alone.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::KindWidth;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::RigBlock;
using ghostnote::core::RigCable;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using AudioRig = ghostnote::audio::Rig;
using CoreRig = ghostnote::core::Rig;

namespace {

constexpr double kRate = 48000.0;

Effect utility(double gain) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[ghostnote::core::UtilityParameter::kGain] = gain;
    return effect;
}

Effect compressor() {
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.values[ghostnote::core::CompressorParameter::kThreshold] = -24.0;
    effect.values[ghostnote::core::CompressorParameter::kRatio] = 4.0;
    return effect;
}

Effect reverb(double decay = 1.5) {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[ghostnote::core::ReverbParameter::kDecay] = decay;
    effect.values[ghostnote::core::ReverbParameter::kMix] = 40.0;
    return effect;
}

Effect delay(double ms = 120.0) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[ghostnote::core::DelayParameter::kTime] = ms;
    effect.values[ghostnote::core::DelayParameter::kFeedback] = 70.0;
    effect.values[ghostnote::core::DelayParameter::kMix] = 50.0;
    return effect;
}

// A rig in a row of `effects`.
CoreRig rigOf(const std::vector<Effect>& effects) {
    CoreRig rig{.id = 1, .name = "Rig"};
    for (const Effect& effect : effects) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = effect});
    }
    return rig;
}

// Sets the trim of track `track`'s first rig to undo the gain the probe of its
// sound puts into it (ADR-0410, section 12), so that the rig plays the sound
// as it is, to compare with a chain.
void unlevel(Song& song, std::size_t track, const ghostnote::audio::SoundBank& bank) {
    const auto levels = ghostnote::audio::songInputLevels(song, Sequence(song), bank);
    REQUIRE(levels[track].has_value());
    CoreRig rig = song.track(track).rigs().front();
    rig.trim = -20.0 * std::log10(levels[track]->gain);
    song.setRigs(track, {rig});
}

// Whether `a` and `b` are the same samples to within float rounding.
bool near(const std::vector<float>& a, const std::vector<float>& b, float tolerance = 1.0e-4f) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::abs(a[i] - b[i]) > tolerance) {
            return false;
        }
    }
    return true;
}

// Frames that sound, with stretches of silence.
std::vector<float> frames(std::size_t n, float phase = 0.0f) {
    std::vector<float> out(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        if ((i / 700) % 3 != 2) {
            out[i] = 0.4f * std::sin((static_cast<float>(i) * 0.02f) + phase);
        }
    }
    return out;
}

// Runs `run(left, right)` over the frames in blocks of `block`.
template <typename Run>
void inBlocks(std::span<float> left, std::span<float> right, std::size_t block, Run&& run) {
    for (std::size_t at = 0; at < left.size(); at += block) {
        const std::size_t n = std::min(block, left.size() - at);
        run(left.subspan(at, n), right.empty() ? right : right.subspan(at, n));
    }
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ and a guitar over two measures of 4/4, quiet enough that the
// master's limiter leaves them as they are.
Song duo(int guitarProgram = 25) {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.addTrack(Track("Guitar",
                     Instrument{.kind = InstrumentKind::Fretted, .midiProgram = guitarProgram},
                     {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Quarter, {60}), beat(NoteValue::Quarter, {64}),
            beat(NoteValue::Quarter, {67}), beat(NoteValue::Quarter)};
        s.track(1).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Half, {40, 47}),
                                                          beat(NoteValue::Half)};
    }
    s.track(0).setMix(TrackMix{.volume = 0.5, .pan = -0.5});
    s.track(1).setMix(TrackMix{.volume = 0.5, .pan = 0.3});
    return s;
}

std::vector<float> rendered(const Song& s,
                            std::shared_ptr<const ghostnote::audio::SoundBank> bank = {}) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.5, .bank = bank});
    return renderer.renderRest();
}

// `frames` from the player in blocks of `block`, interleaved.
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

bool sounds(std::span<const float> samples) {
    return std::ranges::any_of(samples, [](float x) { return x != 0.0f; });
}

// Equalizers run in mono, for the rule's test: no kind does yet.
KindWidth eqInMono(EffectKind kind) noexcept {
    return kind == EffectKind::Equalizer ? KindWidth::Mono : ghostnote::audio::kindWidth(kind);
}

Effect equalizer() {
    Effect effect = Effect::of(EffectKind::Equalizer);
    effect.values[ghostnote::core::EqParameter::kOutput] = -3.0;
    return effect;
}

} // namespace

TEST_CASE("Rig: a rig in a row runs as the same effects in a chain, in place", "[audio][rig]") {
    const std::vector<Effect> effects{utility(-3.0), compressor(), utility(2.0)};
    const CoreRig rig = rigOf(effects);
    for (const bool stereo : {false, true}) {
        INFO("stereo " << stereo);
        AudioRig engine(rig, kRate, stereo);
        CHECK(engine.sections() == 1);
        CHECK(engine.stereo() == stereo);
        EffectChain chain(effects, kRate);
        std::vector<float> left = frames(9000);
        std::vector<float> right = stereo ? frames(9000, 1.0f) : std::vector<float>{};
        std::vector<float> chainLeft = left;
        std::vector<float> chainRight = right;
        inBlocks(left, right, 333,
                 [&](std::span<float> l, std::span<float> r) { engine.process(l, r); });
        inBlocks(chainLeft, chainRight, 512,
                 [&](std::span<float> l, std::span<float> r) { chain.process(l, r); });
        CHECK(left == chainLeft);
        CHECK(right == chainRight);
    }
}

TEST_CASE("Rig: mono until a block that makes two sides, widened half on each", "[audio][rig]") {
    CHECK(ghostnote::audio::kindWidth(EffectKind::Reverb) == KindWidth::TwoSides);
    CHECK(ghostnote::audio::kindWidth(EffectKind::Delay) == KindWidth::TwoSides);
    CHECK(ghostnote::audio::kindWidth(EffectKind::Compressor) == KindWidth::Either);
    CHECK(ghostnote::audio::kindWidth(EffectKind::Overdrive) == KindWidth::Mono);
    CHECK(ghostnote::audio::kindWidth(EffectKind::Fuzz) == KindWidth::Mono);
    const CoreRig rig = rigOf({compressor(), reverb(), utility(-2.0)});

    AudioRig mono(rig, kRate, false);
    CHECK(mono.sections() == 2);
    CHECK(mono.stereo());
    // As a mono chain, then the frames halved on each side and a stereo one.
    EffectChain before(std::vector<Effect>{compressor()}, kRate);
    EffectChain after(std::vector<Effect>{reverb(), utility(-2.0)}, kRate);
    std::vector<float> left = frames(12000);
    std::vector<float> right(left.size(), 7.0f); // what the rig writes over
    std::vector<float> wantLeft = left;
    std::vector<float> wantRight(left.size(), 0.0f);
    inBlocks(left, right, 480, [&](std::span<float> l, std::span<float> r) { mono.process(l, r); });
    before.process(wantLeft, {});
    for (std::size_t i = 0; i < wantLeft.size(); ++i) {
        wantLeft[i] *= 0.5f;
        wantRight[i] = wantLeft[i];
    }
    after.process(wantLeft, wantRight);
    CHECK(left == wantLeft);
    CHECK(right == wantRight);

    // A stereo sound is stereo already: one section.
    AudioRig wide(rig, kRate, true);
    CHECK(wide.sections() == 1);
    CHECK(wide.stereo());
    // A rig with nothing that makes two sides stays mono.
    CHECK_FALSE(AudioRig(rigOf({compressor(), utility(1.0)}), kRate, false).stereo());
}

TEST_CASE("Rig: two sides reaching a block that runs in mono are summed first", "[audio][rig]") {
    const CoreRig rig = rigOf({utility(-2.0), equalizer(), utility(1.0)});
    AudioRig engine(rig, kRate, true, {}, eqInMono);
    CHECK(engine.sections() == 2);
    CHECK(engine.stereo()); // ending mono over a stereo sound, widened
    EffectChain before(std::vector<Effect>{utility(-2.0)}, kRate);
    EffectChain after(std::vector<Effect>{equalizer(), utility(1.0)}, kRate);
    std::vector<float> left = frames(6000);
    std::vector<float> right = frames(6000, 0.5f);
    std::vector<float> wantLeft = left;
    std::vector<float> wantRight = right;
    inBlocks(left, right, 256,
             [&](std::span<float> l, std::span<float> r) { engine.process(l, r); });
    before.process(wantLeft, wantRight);
    for (std::size_t i = 0; i < wantLeft.size(); ++i) {
        wantLeft[i] += wantRight[i];
    }
    after.process(wantLeft, {});
    for (std::size_t i = 0; i < wantLeft.size(); ++i) {
        wantLeft[i] *= 0.5f;
        wantRight[i] = wantLeft[i];
    }
    CHECK(left == wantLeft);
    CHECK(right == wantRight);

    // A mono sound reaching it runs mono throughout.
    AudioRig mono(rig, kRate, false, {}, eqInMono);
    CHECK(mono.sections() == 1);
    CHECK_FALSE(mono.stereo());
}

TEST_CASE("Rig: asleep in silence, as a chain", "[audio][rig]") {
    AudioRig engine(rigOf({compressor(), reverb(0.2)}), kRate, false);
    CHECK_FALSE(engine.awake());
    std::vector<float> left(4800, 0.0f);
    std::vector<float> right(4800, 0.0f);
    engine.process(left, right);
    CHECK_FALSE(engine.awake()); // silence in, silence out
    CHECK_FALSE(sounds(left));
    CHECK_FALSE(sounds(right));
    left = frames(4800);
    engine.process(left, right);
    CHECK(engine.awake());
    // A tail later, it sleeps on silence alone.
    for (int i = 0; i < 40 && engine.awake(); ++i) {
        std::ranges::fill(left, 0.0f);
        engine.process(left, right);
    }
    CHECK_FALSE(engine.awake());
    engine.process(left, right);
    CHECK_FALSE(sounds(left));
}

TEST_CASE("Rig: values of the same kinds move live; it is kept for the same blocks",
          "[audio][rig]") {
    const CoreRig rig = rigOf({compressor(), reverb()});
    AudioRig engine(rig, kRate, false);
    CoreRig louder = rig;
    louder.blocks[1].effect.values[ghostnote::core::ReverbParameter::kMix] = 80.0;
    louder.blocks[0].effect.bypassed = true;
    CHECK(engine.fits(louder));
    CHECK(engine.update(louder));
    CHECK(engine.carries(louder, false, {}));
    CHECK_FALSE(engine.carries(louder, true, {})); // a stereo sound now
    CoreRig more = rig;
    more.blocks.push_back({.id = more.nextBlock++, .effect = utility(0.0)});
    CHECK_FALSE(engine.fits(more));
    CHECK_FALSE(engine.update(more));
    CHECK_FALSE(engine.carries(more, false, {}));
    // A reverb follows the tempo: it is kept only for the same one.
    const ghostnote::audio::TempoPoint slow{.time = 0.0, .perWhole = 4.0};
    CHECK_FALSE(engine.carries(rig, false, std::span(&slow, 1)));
}

namespace {

// What `rig` gives of silence over `count` frames in blocks of `block`.
std::vector<float> tailOf(AudioRig& rig, std::size_t count, std::size_t block) {
    std::vector<float> left(count, 0.0f);
    std::vector<float> right(count, 0.0f);
    inBlocks(left, right, block,
             [&rig](std::span<float> l, std::span<float> r) { rig.process(l, r); });
    return left;
}

// Runs sound through `rig` in blocks of `block`.
void feed(AudioRig& rig, std::size_t count, std::size_t block) {
    std::vector<float> left = frames(count);
    std::vector<float> right(count, 0.0f);
    inBlocks(left, right, block,
             [&rig](std::span<float> l, std::span<float> r) { rig.process(l, r); });
}

} // namespace

TEST_CASE("Rig: a delay's echoes ring on across a block added before it", "[audio][rig]") {
    // ADR-0410, section 4: the blocks a change of structure leaves in place
    // keep the sound they hold; the rig made anew rings as the old one would.
    const CoreRig before = rigOf({delay()});
    // However the frames are split into blocks, the same samples.
    std::vector<float> first;
    for (const std::size_t block : {std::size_t{64}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
        AudioRig old(before, kRate, false);
        AudioRig reference(before, kRate, false);
        feed(old, 4800, block);
        feed(reference, 4800, block);
        CoreRig after = before;
        after.blocks.insert(after.blocks.begin(),
                            {.id = after.nextBlock++, .effect = utility(0.0)});
        AudioRig made(after, kRate, false);
        CHECK_FALSE(made.awake());
        CHECK(made.keep(old, after) == 1);
        CHECK(made.awake()); // the delay it kept rang
        const std::vector<float> tail = tailOf(made, 24000, block);
        CHECK(sounds(std::span(tail).subspan(12000)));
        CHECK(tail == tailOf(reference, 24000, block));
        if (first.empty()) {
            first = tail;
        }
        CHECK(tail == first);
    }
}

TEST_CASE("Rig: a reverb's tail rings on across another block taken out", "[audio][rig]") {
    CoreRig before = rigOf({reverb(2.0), utility(0.0)});
    AudioRig old(before, kRate, false);
    AudioRig reference(rigOf({reverb(2.0)}), kRate, false);
    feed(old, 9600, 480);
    feed(reference, 9600, 480);
    CoreRig after = before;
    after.blocks.pop_back();
    AudioRig made(after, kRate, false);
    CHECK(made.keep(old, after) == 1);
    const std::vector<float> tail = tailOf(made, 24000, 480);
    CHECK(sounds(tail));
    CHECK(tail == tailOf(reference, 24000, 480));
}

TEST_CASE("Rig: a block kept follows where it moved, a block made anew starts fresh",
          "[audio][rig]") {
    const CoreRig before = rigOf({delay(), reverb(2.0)});
    AudioRig old(before, kRate, false);
    feed(old, 4800, 480);
    // The two swapped: both kept, wherever they are.
    CoreRig swapped = before;
    std::swap(swapped.blocks[0], swapped.blocks[1]);
    AudioRig moved(swapped, kRate, false);
    CHECK(moved.keep(old, swapped) == 2);
    CHECK(sounds(tailOf(moved, 4800, 480)));

    // Other blocks of the same kinds: made anew, as a fresh rig, silent on
    // silence.
    AudioRig older(before, kRate, false);
    feed(older, 4800, 480);
    CoreRig others = rigOf({});
    for (const RigBlock& block : before.blocks) {
        others.blocks.push_back({.id = block.id + 10, .effect = block.effect});
    }
    AudioRig fresh(others, kRate, false);
    CHECK(fresh.keep(older, others) == 0);
    CHECK_FALSE(fresh.awake());
    CHECK_FALSE(sounds(tailOf(fresh, 4800, 480)));

    // A delay made for a slower tempo needs more room: made anew; a kind
    // that changed under the same identifier too.
    const ghostnote::audio::TempoPoint slow{.time = 0.0, .perWhole = 8.0};
    AudioRig slower(before, kRate, false, std::span(&slow, 1));
    CHECK(slower.keep(older, before) == 1); // the reverb alone
    CoreRig kinds = before;
    kinds.blocks[0].effect = compressor();
    AudioRig other(kinds, kRate, false);
    CHECK(other.keep(older, kinds) == 1);
}

TEST_CASE("Rig: a rig kept asleep wakes from a reset state", "[audio][rig]") {
    // A delay asleep in its old rig, its stale sound kept: the new rig
    // sleeps, and the next sound wakes it reset, as a fresh rig.
    Effect shortDelay = delay(20.0);
    shortDelay.values[ghostnote::core::DelayParameter::kFeedback] = 10.0;
    const CoreRig before = rigOf({shortDelay});
    AudioRig old(before, kRate, false);
    feed(old, 4800, 480);
    for (int i = 0; i < 2000 && old.awake(); ++i) {
        static_cast<void>(tailOf(old, 480, 480));
    }
    REQUIRE_FALSE(old.awake());
    CoreRig after = before;
    after.blocks.push_back({.id = after.nextBlock++, .effect = utility(0.0)});
    AudioRig made(after, kRate, false);
    AudioRig reference(after, kRate, false);
    CHECK(made.keep(old, after) == 1);
    CHECK_FALSE(made.awake());
    std::vector<float> left = frames(9600);
    std::vector<float> right(9600, 0.0f);
    std::vector<float> fresh = left;
    std::vector<float> freshRight = right;
    made.process(left, right);
    reference.process(fresh, freshRight);
    CHECK(left == fresh);
}

TEST_CASE("Rig engine: a track's rig plays in the player as in the offline render",
          "[audio][rig][player]") {
    Song s = duo();
    s.setRigs(1, {rigOf({compressor(), reverb(), utility(-1.0)})});
    s.setEffects(ChainPlace::ofTrack(1), {utility(-2.0)});
    s.setRigs(0, {rigOf({utility(-3.0)})});
    const std::vector<float> file = rendered(s);
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
        Player player(kRate, 1024);
        player.load(s, Sequence(s));
        player.play();
        CHECK(played(player, file.size() / 2, block) == file);
    }
    CHECK(file != rendered(duo()));
}

TEST_CASE("Rig engine: a rig in a row sounds as the same effects in its chain", "[audio][rig]") {
    const std::vector<Effect> effects{utility(-3.0), compressor()};
    Song rigged = duo();
    rigged.setRigs(0, {rigOf(effects)});
    Song chained = duo();
    chained.setEffects(ChainPlace::ofTrack(0), effects);
    unlevel(rigged, 0, *ghostnote::audio::builtinBank());
    CHECK(near(rendered(rigged), rendered(chained)));
}

TEST_CASE("Rig engine: a rig whose paths run side by side plays", "[audio][rig]") {
    // Two blocks on the input, summed into a third (ADR-0410, task 4): as
    // the same gains summed in one block.
    CoreRig paths = rigOf({utility(-3.0), utility(-6.0), compressor()});
    paths.blocks[1].from = {RigCable::ofInput()};
    paths.blocks[2].from = {RigCable::ofBlock(1), RigCable::ofBlock(2)};
    ghostnote::core::checkRig(paths);
    CHECK_FALSE(ghostnote::core::inARow(paths));
    Song s = duo();
    s.setRigs(0, {paths});
    CHECK(rendered(s) != rendered(duo()));
}

TEST_CASE("Rig engine: a rig's values move live, a change of its structure needs a load",
          "[audio][rig][player]") {
    Song s = duo();
    s.setRigs(1, {rigOf({compressor(), utility(0.0)})});
    Player player(kRate, 512);
    player.load(s, Sequence(s));
    player.play();
    static_cast<void>(played(player, 4800, 480));

    Song louder = s;
    std::vector<CoreRig> rigs = louder.track(1).rigs();
    rigs[0].blocks[1].effect = utility(-6.0);
    louder.setRigs(1, rigs);
    REQUIRE(player.updateEffects(louder));
    // After the block that glides, the player plays what a render does.
    const std::vector<float> after = played(player, 30 * 480, 480);
    const std::vector<float> file = rendered(louder);
    const std::span<const float> settled = std::span(after).subspan(2 * 480);
    CHECK(std::ranges::equal(settled, std::span(file).subspan(2 * 11 * 480, settled.size())));

    Song more = louder;
    rigs[0].blocks.push_back({.id = rigs[0].nextBlock++, .effect = utility(0.0)});
    more.setRigs(1, rigs);
    CHECK_FALSE(player.updateEffects(more));
    Song none = louder;
    none.setRigs(1, {});
    CHECK_FALSE(player.updateEffects(none));
    Song added = louder;
    added.setRigs(0, {rigOf({utility(0.0)})});
    CHECK_FALSE(player.updateEffects(added));
}

TEST_CASE("Rig engine: a reload keeps the rigs and chains of the tracks it left alone",
          "[audio][rig][player]") {
    // A note on the organ at the start; the guitar plays only at the end,
    // so that after the note only tails sound.
    Song s = duo();
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Whole)};
        s.track(1).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Whole)};
    }
    s.track(0).staff(0).measure(0).voices[0].beats = {
        beat(NoteValue::Eighth, {60}), beat(NoteValue::Eighth), beat(NoteValue::Half),
        beat(NoteValue::Quarter)};
    s.track(1).staff(0).measure(1).voices[0].beats = {beat(NoteValue::Half),
                                                      beat(NoteValue::Half, {40})};
    const auto tailAfterReload = [&](const Song& first, const Song& second) {
        Player player(kRate, 480);
        player.load(first, Sequence(first));
        player.play();
        static_cast<void>(played(player, 48000, 480)); // the note is over
        player.load(second, Sequence(second));
        return sounds(played(player, 480, 480));
    };
    Song chained = s;
    chained.setEffects(ChainPlace::ofTrack(0), {reverb(4.0)});
    Song rigged = s;
    rigged.setRigs(0, {rigOf({reverb(4.0)})});
    for (const Song& song : {chained, rigged}) {
        // An edit of the other track: the reverb rings on.
        Song other = song;
        other.setEffects(ChainPlace::ofTrack(1), {utility(-1.0)});
        CHECK(tailAfterReload(song, other));
        // An edit of its own structure: a new chain, asleep; a new rig, whose
        // reverb, left in place, rings on (ADR-0410, section 4).
        Song own = song;
        const bool rig = !song.track(0).rigs().empty();
        if (!rig) {
            own.setEffects(ChainPlace::ofTrack(0), {reverb(4.0), utility(0.0)});
        } else {
            own.setRigs(0, {rigOf({reverb(4.0), utility(0.0)})});
        }
        CHECK(tailAfterReload(song, own) == rig);
        // The reverb taken out of the rig, another in its place: silence.
        if (rig) {
            // The utility takes the reverb's identifier, the reverb a new one.
            const CoreRig swapped = rigOf({utility(0.0), reverb(4.0)});
            Song replaced = song;
            replaced.setRigs(0, {swapped});
            CHECK_FALSE(tailAfterReload(song, replaced));
        }
    }
}

TEST_CASE("Rig engine: a rig made anew for its structure rings on alike in blocks of any size",
          "[audio][rig][player]") {
    Song s = duo();
    const CoreRig rig = rigOf({delay(), reverb(2.0)});
    s.setRigs(1, {rig});
    CoreRig more = rig;
    more.blocks.insert(more.blocks.begin(), {.id = more.nextBlock++, .effect = utility(-1.0)});
    Song changed = s;
    changed.setRigs(1, {more});
    std::vector<float> first;
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
        Player player(kRate, 1024);
        player.load(s, Sequence(s));
        player.play();
        static_cast<void>(played(player, 30000, block));
        player.load(changed, Sequence(changed));
        const std::vector<float> after = played(player, 48000, block);
        CHECK(sounds(after));
        if (first.empty()) {
            first = after;
        }
        CHECK(after == first);
    }
}

TEST_CASE("Rig engine: a track with a rig plays its sound without the bank's drive",
          "[audio][rig][sfz]") {
    auto program =
        ghostnote::audio::parseSfz("<region> sample=*sine ampeg_release=0.01\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes here"));
                                   });
    REQUIRE(program.has_value());
    auto loaded = ghostnote::audio::SfzBank::load(*std::move(program), {}, "test");
    REQUIRE(loaded.has_value());
    const std::shared_ptr<const ghostnote::audio::SfzBank> bank = *std::move(loaded);
    const Instrument distortion{.kind = InstrumentKind::Fretted, .midiProgram = 30};
    CHECK(bank->soundName(distortion) == "test + distortion");
    CHECK(bank->undrivenSoundName(distortion) == "test");

    Song driven = duo(30);
    Song rigged = driven;
    rigged.setRigs(1, {rigOf({})}); // passes its sound on as it comes
    unlevel(rigged, 1, *bank);
    const std::vector<float> clean = rendered(duo(25), bank);
    CHECK(near(rendered(rigged, bank), clean));
    CHECK(rendered(driven, bank) != clean);
    const Sequence sequence(rigged);
    OfflineRenderer renderer(rigged, sequence, RenderOptions{.sampleRate = kRate, .bank = bank});
    CHECK(renderer.sounds()[1] == "test");

    // The player makes the sound again when the track gets its rig.
    Player player(kRate, 1024);
    player.setSoundBank(bank);
    player.load(driven, Sequence(driven));
    player.load(rigged, Sequence(rigged));
    player.play();
    CHECK(near(played(player, clean.size() / 2, 1024), clean));
}

// ---- A knob of the rig held by a hand (ADR-0441, section 10) ------------------

namespace {

using ghostnote::audio::MixPoint;
using ghostnote::audio::RigKnob;
using ghostnote::audio::RigLanes;
using ghostnote::audio::RigMotionLane;
using ghostnote::core::RigId;
using UtilityP = ghostnote::core::UtilityParameter;

constexpr RigId kRig = 1;
// A gain no lane of these tests goes to.
constexpr double kHand = -9.0;

double gainOf(double decibels) {
    return std::pow(10.0, decibels / 20.0);
}

// The duo, its guitar through a rig of one utility at `gain`.
Song throughUtility(double gain) {
    Song s = duo();
    s.setRigs(1, {rigOf({utility(gain)})});
    return s;
}

// The same with a snapshot the second measure plays, which makes a lane of the
// gain: 0 dB, then `second`.
Song throughSnapshot(double second) {
    Song s = duo();
    CoreRig rig = rigOf({utility(0.0)});
    rig.snapshots = {{.slot = 0,
                      .name = "Solo",
                      .values = {{.block = 1, .parameter = UtilityP::kGain, .value = second}}}};
    s.setRigs(1, {rig});
    s.setRigChanges(1, {{.measure = 1, .rig = kRig, .snapshot = std::uint8_t{0}}});
    return s;
}

void start(Player& player, const Song& s) {
    player.load(s, Sequence(s));
    player.play();
}

// Runs `rig` over frames that stand at one, from the song's frame `frame` on
// (or held there), and appends what it gives: its gain.
void gains(AudioRig& rig, std::vector<float>& into, std::size_t count, std::size_t block,
           std::int64_t& frame, bool held = false) {
    for (std::size_t done = 0; done < count;) {
        const std::size_t n = std::min(block, count - done);
        std::vector<float> left(n, 1.0f);
        rig.process(left, {}, frame, held);
        into.insert(into.end(), left.begin(), left.end());
        done += n;
        frame += held ? 0 : static_cast<std::int64_t>(n);
    }
}

// The largest step from one frame to the next.
float largestStep(std::span<const float> frames) {
    float step = 0.0f;
    for (std::size_t i = 1; i < frames.size(); ++i) {
        step = std::max(step, std::abs(frames[i] - frames[i - 1]));
    }
    return step;
}

} // namespace

TEST_CASE("Rig preview: a held value wins over a lane, without a jump, and gives it back",
          "[audio][rig][preview]") {
    const std::vector<MixPoint> lane{{.time = 0.0, .value = 0.0}, {.time = 0.1, .value = -20.0}};
    const std::vector<RigMotionLane> motion{
        {.block = 1, .parameter = UtilityP::kGain, .points = lane}};
    // Each glide goes over 256 frames at least, from one gain to another.
    const float gentle = 1.01f / 256.0f;
    for (const std::size_t block : {std::size_t{64}, std::size_t{100}, std::size_t{512}}) {
        INFO("blocks of " << block);
        AudioRig rig(rigOf({utility(0.0)}), kRate, false, {}, ghostnote::audio::kindWidth, false,
                     nullptr, RigLanes{.motion = motion});
        std::vector<float> out;
        std::int64_t frame = 0;
        gains(rig, out, 2400, block, frame);
        CHECK(out.back() == 1.0f);

        REQUIRE(rig.hold(1, UtilityP::kGain, kHand));
        gains(rig, out, 800, block, frame); // heard at once
        CHECK(out.back() == static_cast<float>(gainOf(kHand)));
        gains(rig, out, 3200, block, frame); // the lane moves at frame 4800
        CHECK(out.back() == static_cast<float>(gainOf(kHand)));
        // What the song has changes under the hand.
        REQUIRE(rig.update(rigOf({utility(-3.0)})));
        gains(rig, out, 800, block, frame);
        CHECK(out.back() == static_cast<float>(gainOf(kHand)));

        REQUIRE(rig.hold(1, UtilityP::kGain, std::nullopt));
        gains(rig, out, 1024, block, frame);
        CHECK(out.back() == static_cast<float>(gainOf(-20.0)));
        CHECK(largestStep(out) <= gentle);
    }
}

TEST_CASE("Rig preview: a value held and let go while the song stands still glides too",
          "[audio][rig][preview]") {
    // Paused over a tail, or past the song's end, the frames are all at one.
    const std::vector<RigMotionLane> motion{
        {.block = 1, .parameter = UtilityP::kGain, .points = {{.time = 0.0, .value = -2.0}}}};
    AudioRig rig(rigOf({utility(0.0)}), kRate, false, {}, ghostnote::audio::kindWidth, false,
                 nullptr, RigLanes{.motion = motion});
    std::vector<float> out;
    std::int64_t frame = 9000;
    gains(rig, out, 640, 64, frame, true);
    CHECK(out.front() == static_cast<float>(gainOf(-2.0)));
    REQUIRE(rig.hold(1, UtilityP::kGain, kHand));
    gains(rig, out, 640, 64, frame, true);
    CHECK(out.back() == static_cast<float>(gainOf(kHand)));
    REQUIRE(rig.hold(1, UtilityP::kGain, std::nullopt));
    gains(rig, out, 640, 64, frame, true);
    CHECK(out.back() == static_cast<float>(gainOf(-2.0)));
    CHECK(largestStep(out) <= 1.01f / 256.0f);
}

TEST_CASE("Rig preview: the trim, a split and a mix are held as any block",
          "[audio][rig][preview]") {
    namespace core = ghostnote::core;
    CoreRig paths = rigOf(
        {Effect::of(EffectKind::Split), utility(0.0), utility(0.0), Effect::of(EffectKind::Mix)});
    paths.blocks[2].from = {{.from = 1, .fromPort = 1}};
    paths.blocks[3].from = {{.from = 2}, {.from = 3, .toPort = 1}};
    core::checkRig(paths);
    const auto settled = [](AudioRig& rig) {
        float last = 0.0f;
        for (int blocks = 0; blocks < 2; ++blocks) { // what moved glides over the first
            std::vector<float> left(1024, 0.5f);
            std::vector<float> right(1024, 0.0f);
            rig.process(left, right);
            last = left.back();
        }
        return last;
    };
    const auto made = [&](const CoreRig& rig) {
        AudioRig one(rig, kRate, false);
        return settled(one);
    };
    AudioRig rig(paths, kRate, false);
    const float open = settled(rig);

    CoreRig set = paths;
    set.blocks[0].effect.values[core::SplitParameter::kMode] =
        static_cast<double>(core::SplitMode::Balance);
    set.blocks[0].effect.values[core::SplitParameter::kBalance] = 40.0;
    set.blocks[3].effect.values[core::MixBlockParameter::level(1)] = -12.0;
    REQUIRE(
        rig.hold(1, core::SplitParameter::kMode, static_cast<double>(core::SplitMode::Balance)));
    REQUIRE(rig.hold(1, core::SplitParameter::kBalance, 40.0));
    REQUIRE(rig.hold(4, core::MixBlockParameter::level(1), -12.0));
    CHECK(settled(rig) == made(set));
    CHECK(made(set) != open);
    for (const std::size_t p : {core::SplitParameter::kMode, core::SplitParameter::kBalance}) {
        REQUIRE(rig.hold(1, p, std::nullopt));
    }
    REQUIRE(rig.hold(4, core::MixBlockParameter::level(1), std::nullopt));
    CHECK(settled(rig) == open);

    CoreRig trimmed = paths;
    trimmed.trim = -6.0;
    rig.holdTrim(-6.0);
    CHECK(settled(rig) == made(trimmed));
    rig.holdTrim(std::nullopt);
    CHECK(settled(rig) == open);
    // The trim of an edited rig is one of its values: heard without a load.
    REQUIRE(rig.update(trimmed));
    CHECK(settled(rig) == made(trimmed));

    // What it cannot hold.
    CHECK_FALSE(rig.hold(9, 0, 0.0));
    CHECK_FALSE(rig.hold(2, 99, 0.0));
    CHECK_FALSE(rig.hold(2, UtilityP::kGain, 100.0));
    CHECK_FALSE(rig.hold(2, UtilityP::kMono, 0.5));
    CHECK_FALSE(AudioRig::holdable(EffectKind::Cabinet, core::CabinetParameter::kBlend));
    CHECK_FALSE(AudioRig::holdable(EffectKind::Capture, core::CaptureParameter::kQuality));
    CHECK_FALSE(AudioRig::holdable(EffectKind::Whammy, core::WhammyParameter::kPosition));
}

TEST_CASE("Rig preview: a knob held in the player sounds as a rig set so, over its snapshot",
          "[audio][rig][preview][player]") {
    const Song moving = throughSnapshot(-20.0);
    const RigKnob knob = RigKnob::ofBlock(1, kRig, 1, UtilityP::kGain);
    Player player(kRate, 512);
    start(player, moving);
    static_cast<void>(played(player, 10 * 480, 480));
    REQUIRE(player.previewRig(moving, knob, kHand));
    // Across the second measure, at frame 96000, where the snapshot moves it.
    const std::vector<float> held = played(player, 250 * 480, 480);
    const std::vector<float> file = rendered(throughUtility(kHand));
    const std::span<const float> settled = std::span(held).subspan(2 * 480);
    CHECK(std::ranges::equal(settled, std::span(file).subspan(2 * 11 * 480, settled.size())));

    // Let go with no edit: the snapshot's value again, within two steps of
    // its grid.
    player.endRigPreview(knob);
    const std::vector<float> after = played(player, 60 * 480, 480);
    const std::vector<float> original = rendered(moving);
    const std::span<const float> back = std::span(after).subspan(2 * 2 * 480);
    CHECK(std::ranges::equal(back, std::span(original).subspan(2 * 262 * 480, back.size())));
}

TEST_CASE("Rig preview: the edit a drag ends in takes over without a difference",
          "[audio][rig][preview][player]") {
    const RigKnob knob = RigKnob::ofBlock(1, kRig, 1, UtilityP::kGain);
    // A value of the rig, handed over live.
    const Song plain = throughUtility(0.0);
    const Song edited = throughUtility(kHand);
    Player player(kRate, 512);
    start(player, plain);
    static_cast<void>(played(player, 10 * 480, 480));
    REQUIRE(player.previewRig(plain, knob, kHand));
    static_cast<void>(played(player, 480, 480));
    REQUIRE(player.updateEffects(edited));
    player.endRigPreview(knob);
    const std::vector<float> after = played(player, 40 * 480, 480);
    const std::vector<float> file = rendered(edited);
    CHECK(std::ranges::equal(after, std::span(file).subspan(2 * 11 * 480, after.size())));

    // A value of a snapshot: another lane, so another song to load. The knob,
    // let go at once, is held until the audio thread has that song.
    const auto acrossLoad = [](Player& playing, const Song& next) {
        playing.load(next, Sequence(next));
    };
    const Song moving = throughSnapshot(-20.0);
    const Song saved = throughSnapshot(kHand);
    Player dragged(kRate, 512);
    start(dragged, moving);
    Player already(kRate, 512);
    start(already, saved);
    static_cast<void>(played(dragged, 210 * 480, 480)); // in the second measure
    static_cast<void>(played(already, 210 * 480, 480));
    REQUIRE(dragged.previewRig(moving, knob, kHand));
    static_cast<void>(played(dragged, 2 * 480, 480));
    static_cast<void>(played(already, 2 * 480, 480));
    acrossLoad(dragged, saved);
    acrossLoad(already, saved);
    dragged.endRigPreview(knob);
    for (int blocks = 0; blocks < 20; ++blocks) {
        const std::vector<float> one = played(dragged, 480, 480);
        dragged.tidy();
        if (one != played(already, 480, 480)) {
            FAIL("differs in block " << blocks);
        }
    }
    // Let go indeed: the song's next value is heard.
    const Song quieter = throughSnapshot(-30.0);
    acrossLoad(dragged, quieter);
    acrossLoad(already, quieter);
    static_cast<void>(played(dragged, 4 * 480, 480));
    static_cast<void>(played(already, 4 * 480, 480));
    CHECK(played(dragged, 20 * 480, 480) == played(already, 20 * 480, 480));
}

TEST_CASE("Rig preview: a hold outlives a load, a block taken out and a stop",
          "[audio][rig][preview][player]") {
    const RigKnob knob = RigKnob::ofBlock(1, kRig, 1, UtilityP::kGain);
    const auto withSecond = [](double gain) {
        Song s = duo();
        CoreRig rig = rigOf({utility(gain)});
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = utility(-1.0)});
        s.setRigs(1, {rig});
        return s;
    };
    const auto without = [] {
        Song s = duo();
        CoreRig rig = rigOf({utility(0.0), utility(-1.0)});
        rig.blocks.erase(rig.blocks.begin());
        s.setRigs(1, {rig});
        return s;
    };
    Player player(kRate, 512);
    start(player, throughUtility(0.0));
    Player already(kRate, 512);
    start(already, throughUtility(kHand));
    static_cast<void>(played(player, 10 * 480, 480));
    static_cast<void>(played(already, 10 * 480, 480));
    REQUIRE(player.previewRig(throughUtility(0.0), knob, kHand));
    static_cast<void>(played(player, 480, 480));
    static_cast<void>(played(already, 480, 480));
    const auto both = [&](const Song& held, const Song& set) {
        player.load(held, Sequence(held));
        already.load(set, Sequence(set));
        return played(player, 20 * 480, 480) == played(already, 20 * 480, 480);
    };
    // Another block beside it, the block taken out, the block back: made
    // anew, it stands where the hand is from its first frame.
    CHECK(both(withSecond(0.0), withSecond(kHand)));
    CHECK(both(without(), without()));
    CHECK(both(withSecond(0.0), withSecond(kHand)));
    // Stopped and played again from the start.
    for (Player* one : {&player, &already}) {
        one->pause();
        static_cast<void>(played(*one, 100 * 480, 480));
        one->seek(0.0);
        one->play();
    }
    CHECK(played(player, 40 * 480, 480) == played(already, 40 * 480, 480));
    // Taken over by another player, at its place.
    Player next(kRate, 512);
    next.load(withSecond(0.0), Sequence(withSecond(0.0)));
    next.takeOver(player);
    Player nextAlready(kRate, 512);
    nextAlready.load(withSecond(kHand), Sequence(withSecond(kHand)));
    nextAlready.takeOver(already);
    CHECK(played(next, 20 * 480, 480) == played(nextAlready, 20 * 480, 480));

    // Let go while stopped: the same as the song's value set then.
    for (Player* one : {&player, &already}) {
        one->pause();
        static_cast<void>(played(*one, 100 * 480, 480));
    }
    player.endRigPreviews();
    REQUIRE(already.updateEffects(withSecond(0.0)));
    for (Player* one : {&player, &already}) {
        one->seek(0.0);
        one->play();
    }
    CHECK(played(player, 40 * 480, 480) == played(already, 40 * 480, 480));
}

TEST_CASE("Rig preview: a macro holds all it drives, a trim the level into the rig",
          "[audio][rig][preview][player]") {
    // The macro moved by a lane of its own, over two utilities.
    const auto withMacro = [](double value, bool lane) {
        Song s = duo();
        CoreRig rig = rigOf({utility(0.0), utility(0.0)});
        rig.macros = {
            {.slot = 2,
             .name = "Both",
             .value = value,
             .targets = {{.block = 1, .parameter = UtilityP::kGain, .from = 0.0, .to = -8.0},
                         {.block = 2, .parameter = UtilityP::kGain, .from = 2.0, .to = -4.0}}}};
        if (lane) {
            rig.macros[0].changes = {{.measure = 0, .parameter = 0, .value = 0.0},
                                     {.measure = 1, .parameter = 0, .value = 1.0}};
        }
        s.setRigs(1, {rig});
        return s;
    };
    const auto settledAs = [](const Song& playing, const RigKnob& knob, double value,
                              const Song& set) {
        Player player(kRate, 512);
        start(player, playing);
        static_cast<void>(played(player, 10 * 480, 480));
        REQUIRE(player.previewRig(playing, knob, value));
        const std::vector<float> held = played(player, 250 * 480, 480);
        const std::vector<float> file = rendered(set);
        const std::span<const float> settled = std::span(held).subspan(2 * 480);
        return std::ranges::equal(settled, std::span(file).subspan(2 * 11 * 480, settled.size()));
    };
    CHECK(settledAs(withMacro(0.0, true), RigKnob::ofMacro(1, kRig, 2), 0.375,
                    withMacro(0.375, false)));

    Song trimmed = throughUtility(0.0);
    CoreRig rig = trimmed.track(1).rigs().front();
    rig.trim = -5.0;
    trimmed.setRigs(1, {rig});
    CHECK(settledAs(throughUtility(0.0), RigKnob::ofTrim(1, kRig), -5.0, trimmed));
    // The trim as an edit, live.
    Player player(kRate, 512);
    start(player, throughUtility(0.0));
    static_cast<void>(played(player, 10 * 480, 480));
    REQUIRE(player.updateEffects(trimmed));
    const std::vector<float> after = played(player, 30 * 480, 480);
    const std::vector<float> file = rendered(trimmed);
    const std::span<const float> settled = std::span(after).subspan(2 * 480);
    CHECK(std::ranges::equal(settled, std::span(file).subspan(2 * 11 * 480, settled.size())));
}

TEST_CASE("Rig preview: knobs, values and songs it does not know are refused",
          "[audio][rig][preview][player]") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Song s = throughUtility(0.0);
    const RigKnob gain = RigKnob::ofBlock(1, kRig, 1, UtilityP::kGain);
    Player player(kRate, 512);
    CHECK_FALSE(player.previewRig(s, gain, -3.0)); // nothing loaded: held for what is
    start(player, s);
    const std::vector<float> file = rendered(throughUtility(-3.0));
    const std::vector<float> first = played(player, 10 * 480, 480);
    CHECK(std::ranges::equal(first, std::span(file).first(first.size())));
    CHECK(player.previewRig(s, gain, -4.0));
    CHECK_FALSE(player.previewRig(s, gain, nan));
    CHECK_FALSE(player.previewRig(s, gain, 100.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(1, kRig, 1, 99), 0.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(1, kRig, 7, 0), 0.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(1, 3, 1, 0), 0.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(0, kRig, 1, 0), 0.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofBlock(5, kRig, 1, 0), 0.0));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofMacro(1, kRig, 0), 0.5));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofTrim(1, kRig), nan));
    CHECK_FALSE(player.previewRig(s, RigKnob::ofTrim(1, kRig), 99.0));
    player.endRigPreview(RigKnob::ofTrim(1, kRig)); // not held: nothing
    player.endRigPreviews();
    static_cast<void>(played(player, 480, 480));
    const std::vector<float> after = played(player, 10 * 480, 480);
    const std::vector<float> original = rendered(s);
    CHECK(std::ranges::equal(after, std::span(original).subspan(2 * 11 * 480, after.size())));
}
