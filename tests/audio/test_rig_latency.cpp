// SPDX-License-Identifier: AGPL-3.0-or-later
// Latency made up at the source (ADR-0410, section 8): a track whose rig and
// chain are late plays its notes that much early, so it stays in time with
// the others; after a start or a seek the first notes are struck at once;
// playback and the render agree; a value that changes the latency reloads.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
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
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using C = ghostnote::core::CompressorParameter;
using S = ghostnote::core::SaturationParameter;

namespace {

constexpr double kRate = 48000.0;

// A compressor that never compresses the quiet tracks below, looking
// `lookahead` ms ahead: the sound comes out as it went in, that much late.
Effect lookingAhead(double lookahead) {
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.values[C::kThreshold] = 0.0;
    effect.values[C::kRatio] = 2.0;
    effect.values[C::kKnee] = 0.0;
    effect.values[C::kAutoMakeup] = 0.0;
    effect.values[C::kMakeup] = 0.0;
    effect.values[C::kLookahead] = lookahead;
    return effect;
}

// A saturation driven gently at 4x, in playback as in an export.
Effect saturation() {
    Effect effect = Effect::of(EffectKind::Saturation);
    effect.values[S::kDrive] = 0.0;
    effect.values[S::kOversampling] = 1.0; // Oversampling::FourTimes
    return effect;
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// Two organs playing the same notes over two measures of 4/4, quietly, each
// measure from its second beat: a note at the song's very start cannot be
// played early.
Song twins() {
    Song s;
    for (const char* name : {"Dry", "Late"}) {
        s.addTrack(Track(name, Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16},
                         {Staff{}}));
    }
    s.appendMeasures(2);
    for (std::size_t t = 0; t < 2; ++t) {
        for (std::size_t m = 0; m < 2; ++m) {
            s.track(t).staff(0).measure(m).voices[0].beats = {
                beat(NoteValue::Quarter), beat(NoteValue::Quarter, {60, 64}),
                beat(NoteValue::Quarter, {67}), beat(NoteValue::Quarter)};
        }
        s.track(t).setMix(TrackMix{.volume = 0.5});
    }
    return s;
}

RenderOptions options(std::optional<std::size_t> track = std::nullopt) {
    return RenderOptions{.sampleRate = kRate, .tail = 0.5, .track = track};
}

std::vector<float> rendered(const Song& s, const RenderOptions& with = options()) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, with);
    return renderer.renderRest();
}

// `count` frames from the player in blocks of `block`, interleaved.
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

// The left side of interleaved frames.
std::vector<float> leftOf(const std::vector<float>& frames) {
    std::vector<float> out;
    for (std::size_t i = 0; i < frames.size(); i += 2) {
        out.push_back(frames[i]);
    }
    return out;
}

// The lag in frames, from -most to most, at which `b` best matches `a`.
std::int64_t lag(const std::vector<float>& a, const std::vector<float>& b, std::int64_t most) {
    std::int64_t best = 0;
    double bestSum = -1.0;
    for (std::int64_t l = -most; l <= most; ++l) {
        double sum = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const std::int64_t j = static_cast<std::int64_t>(i) + l;
            if (j >= 0 && j < static_cast<std::int64_t>(b.size())) {
                sum +=
                    static_cast<double>(a[i]) * static_cast<double>(b[static_cast<std::size_t>(j)]);
            }
        }
        if (sum > bestSum) {
            bestSum = sum;
            best = l;
        }
    }
    return best;
}

} // namespace

TEST_CASE("Latency: what a chain of effects is late by, worked out from their values",
          "[audio][latency]") {
    Effect bypassed = lookingAhead(5.0);
    bypassed.bypassed = true;
    const std::vector<std::vector<Effect>> chains{
        {},
        {lookingAhead(5.0)},
        {saturation()},
        {lookingAhead(2.0), saturation(), lookingAhead(1.0)},
        {bypassed, Effect::of(EffectKind::Reverb), Effect::of(EffectKind::Delay)},
    };
    for (std::size_t c = 0; c < chains.size(); ++c) {
        INFO("chain " << c);
        EffectChain chain(chains[c], kRate);
        CHECK(EffectChain::latencyOf(chains[c], kRate) == chain.latency());
        chain.forExport();
        CHECK(EffectChain::latencyOf(chains[c], kRate, true) == chain.latency());
    }
    CHECK(EffectChain::latencyOf(chains[1], kRate) == 240); // 5 ms
    CHECK(EffectChain::latencyOf(chains[2], kRate) > 0);
    CHECK(EffectChain::latencyOf(chains[4], kRate) == 0);
    // A rig is late by its blocks.
    ghostnote::core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks.push_back({.id = rig.nextBlock++, .effect = lookingAhead(5.0)});
    rig.blocks.push_back({.id = rig.nextBlock++, .effect = saturation()});
    CHECK(ghostnote::audio::Rig::latencyOf(rig, kRate) ==
          EffectChain::latencyOf(std::vector<Effect>{lookingAhead(5.0), saturation()}, kRate));
}

TEST_CASE("Latency: a track whose effects are late plays early, in time with a dry one",
          "[audio][latency]") {
    // A compressor that looks ahead and changes nothing else: the late
    // track's stem is the dry one's, sample for sample.
    Song s = twins();
    s.setEffects(ChainPlace::ofTrack(1), {lookingAhead(5.0)});
    const std::vector<float> dry = rendered(s, options(0));
    const std::vector<float> late = rendered(s, options(1));
    REQUIRE(dry.size() == late.size());
    CHECK(std::ranges::any_of(dry, [](float x) { return x != 0.0f; }));
    CHECK(dry == late);

    // A saturation at 4x, late by its filters to the nearest frame: the
    // onsets line up to the frame.
    Song saturated = twins();
    saturated.setEffects(ChainPlace::ofTrack(1), {saturation()});
    const std::int64_t frames = EffectChain::latencyOf(std::vector<Effect>{saturation()}, kRate);
    REQUIRE(frames > 0);
    std::vector<float> a = leftOf(rendered(saturated, options(0)));
    std::vector<float> b = leftOf(rendered(saturated, options(1)));
    // Around the first chord's onset, at 0.5 s.
    a = std::vector<float>(a.begin() + 23000, a.begin() + 33000);
    b = std::vector<float>(b.begin() + 23000, b.begin() + 33000);
    CHECK(lag(a, b, frames + 4) == 0);

    // In a rig too.
    Song rigged = twins();
    ghostnote::core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks.push_back({.id = rig.nextBlock++, .effect = lookingAhead(5.0)});
    rigged.setRigs(1, {rig});
    // Its trim undoes the gain the probe puts into the rig (ADR-0410, section
    // 12), so that it plays the dry track's sound.
    const auto levels = ghostnote::audio::songInputLevels(
        rigged, ghostnote::audio::Sequence(rigged), *ghostnote::audio::builtinBank());
    REQUIRE(levels[1].has_value());
    rig.trim = -20.0 * std::log10(levels[1]->gain);
    rigged.setRigs(1, {rig});
    const std::vector<float> through = rendered(rigged, options(1));
    REQUIRE(through.size() == dry.size());
    for (std::size_t i = 0; i < dry.size(); ++i) {
        REQUIRE(std::abs(through[i] - dry[i]) < 1.0e-4f);
    }
}

TEST_CASE("Latency: a song with no latency anywhere renders as it did", "[audio][latency]") {
    // Without its compressor, the late track renders as the dry one, the
    // two together as twice it: nothing moved.
    const Song s = twins();
    CHECK(rendered(s, options(0)) == rendered(s, options(1)));
}

TEST_CASE("Latency: playback plays a track early as the render does, stems and ranges included",
          "[audio][latency][player]") {
    Song s = twins();
    s.setEffects(ChainPlace::ofTrack(0), {saturation()});
    s.setEffects(ChainPlace::ofTrack(1), {lookingAhead(3.0), saturation()});
    const std::size_t block = GENERATE(std::size_t{128}, std::size_t{441}, std::size_t{1024});
    INFO("blocks of " << block);
    const std::vector<float> file = rendered(s);
    Player player(kRate, 1024);
    player.load(s, Sequence(s));
    player.play();
    CHECK(played(player, file.size() / 2, block) == file);

    // A stem is playback with its track soloed.
    Song alone = s;
    TrackMix solo = alone.track(1).mix();
    solo.solo = true;
    alone.track(1).setMix(solo);
    const std::vector<float> stem = rendered(s, options(1));
    Player soloPlayer(kRate, 1024);
    soloPlayer.load(alone, Sequence(alone));
    soloPlayer.play();
    CHECK(played(soloPlayer, stem.size() / 2, block) == stem);

    // A range is playback that seeks into the middle of a chord, its first
    // frames' notes struck at once, and pauses at its end.
    RenderOptions range = options();
    range.range = std::pair{0.7, 2.6};
    const std::vector<float> part = rendered(s, range);
    Player seeking(kRate, 1024);
    seeking.load(s, Sequence(s));
    seeking.seek(0.7);
    seeking.play();
    const auto start = static_cast<std::size_t>(std::llround(0.7 * kRate));
    const auto stop = static_cast<std::size_t>(std::llround(2.6 * kRate));
    std::vector<float> heard = played(seeking, stop - start, block);
    seeking.pause();
    const std::vector<float> rest = played(seeking, (part.size() / 2) - (stop - start), block);
    heard.insert(heard.end(), rest.begin(), rest.end());
    CHECK(heard == part);
}

TEST_CASE("Latency: a range ends before the notes at its end, on a track that plays early too",
          "[audio][latency]") {
    Song s = twins(); // a chord at 1 s
    s.setEffects(ChainPlace::ofTrack(1), {lookingAhead(5.0)});
    const auto after = [&](std::size_t track, double from, double to) {
        RenderOptions range = options(track);
        range.range = std::pair{from, to};
        const std::vector<float> all = rendered(s, range);
        return std::vector<float>(
            all.begin() + 2 * static_cast<std::ptrdiff_t>(std::llround((to - from) * kRate)),
            all.end());
    };
    for (const std::size_t t : {std::size_t{0}, std::size_t{1}}) {
        INFO("track " << t);
        CHECK(std::ranges::all_of(after(t, 0.9, 1.0), [](float x) { return x == 0.0f; }));
        CHECK(std::ranges::any_of(after(t, 0.9, 1.1), [](float x) { return x != 0.0f; }));
    }
}

TEST_CASE("Latency: a seek into a note strikes the notes of the first frames at once",
          "[audio][latency][player]") {
    // A chord at 1 s, a seek to just before it: the late track strikes it
    // at once, its sound coming out where the dry track's does.
    Song s = twins();
    s.setEffects(ChainPlace::ofTrack(1), {lookingAhead(5.0)});
    const double before = 1.0 - (100.0 / kRate); // 100 frames before the chord
    for (const std::size_t t : {std::size_t{0}, std::size_t{1}}) {
        INFO("track " << t);
        RenderOptions from = options(t);
        from.range = std::pair{before, 1.5};
        const std::vector<float> stem = rendered(s, from);
        // The chord is struck 100 frames in, on both: the late track's
        // events reach back 240 frames, so it was struck at once and comes
        // out, 240 frames late, 140 frames after where it is.
        const auto first = std::ranges::find_if(stem, [](float x) { return x != 0.0f; });
        REQUIRE(first != stem.end());
        const auto at = static_cast<std::size_t>(first - stem.begin()) / 2;
        CHECK(at == (t == 0 ? 100U : 240U));
    }
}

TEST_CASE("Latency: a value that changes a track's latency needs a load",
          "[audio][latency][player]") {
    Song s = twins();
    s.setEffects(ChainPlace::ofTrack(1), {lookingAhead(5.0), saturation()});
    Player player(kRate, 512);
    player.load(s, Sequence(s));

    // The same latency: taken live.
    Song threshold = s;
    std::vector<Effect> chain = threshold.effects(ChainPlace::ofTrack(1));
    chain[0].values[C::kThreshold] = -6.0;
    threshold.setEffects(ChainPlace::ofTrack(1), chain);
    CHECK(player.updateEffects(threshold));

    // Another lookahead, the compressor or the saturation's oversampling
    // turned off, the compressor bypassed: each a change of structure.
    Song lookahead = s;
    chain = s.effects(ChainPlace::ofTrack(1));
    chain[0].values[C::kLookahead] = 2.0;
    lookahead.setEffects(ChainPlace::ofTrack(1), chain);
    CHECK_FALSE(player.updateEffects(lookahead));
    Song twice = s;
    chain = s.effects(ChainPlace::ofTrack(1));
    chain[1].values[S::kOversampling] = 0.0;
    twice.setEffects(ChainPlace::ofTrack(1), chain);
    CHECK_FALSE(player.updateEffects(twice));
    Song bypassed = s;
    chain = s.effects(ChainPlace::ofTrack(1));
    chain[0].bypassed = true;
    bypassed.setEffects(ChainPlace::ofTrack(1), chain);
    CHECK_FALSE(player.updateEffects(bypassed));
    // Back to a value of the latency loaded: taken live again.
    CHECK(player.updateEffects(threshold));
    CHECK(player.updateEffects(s));

    // Loaded, the new latency is made up for.
    player.load(lookahead, Sequence(lookahead));
    CHECK(player.updateEffects(lookahead));
}
