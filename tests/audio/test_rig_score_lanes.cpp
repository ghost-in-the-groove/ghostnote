// SPDX-License-Identifier: AGPL-3.0-or-later
// What a rig reads from the score (ADR-0427, task 5): the track's notes lane
// from the sequencer, a gate keyed by the notes (open just before each note,
// shut after its release, with no detector and no lookahead) or by a
// threshold on the level, and a parameter that follows the notes; read at
// the right sample where the rig is late, the same samples however the
// frames are cut, after a seek and across a loop, in playback and in the
// render.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::RigLanes;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::LaneSource;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::RigBlock;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using AudioRig = ghostnote::audio::Rig;
using CoreRig = ghostnote::core::Rig;
using GateP = ghostnote::core::GateParameter;
using C = ghostnote::core::CompressorParameter;
using RevP = ghostnote::core::ReverbParameter;

namespace {

constexpr double kRate = 48000.0;

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ over two measures of 4/4 at the default tempo: a rest, a note, a
// rest, a chord; so each measure has two gaps of half a second, and nothing
// is struck at the very start.
Song phrases() {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Quarter), beat(NoteValue::Quarter, {60}), beat(NoteValue::Quarter),
            beat(NoteValue::Quarter, {64, 67})};
    }
    return s;
}

// A gate keyed by the notes: 5 ms to open, 20 ms hold, 30 ms to shut, 90 dB
// down; with `range` 0 it leaves the sound as it is.
Effect keyedGate(double range = -90.0) {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kMode] = 0.0;
    gate.values[GateP::kAttack] = 5.0;
    gate.values[GateP::kHold] = 20.0;
    gate.values[GateP::kRelease] = 30.0;
    gate.values[GateP::kRange] = range;
    return gate;
}

// Its tails reach into the gaps, for a gate to shut.
Effect reverb() {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[RevP::kDecay] = 3.0;
    effect.values[RevP::kMix] = 60.0;
    return effect;
}

// A compressor that compresses nothing here, looking `lookahead` ms ahead:
// the sound as it came, that much late.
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

CoreRig rigOf(std::vector<Effect> effects) {
    CoreRig rig{.id = 1, .name = "Rig"};
    for (Effect& effect : effects) {
        rig.blocks.push_back(RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    ghostnote::core::checkRig(rig);
    return rig;
}

Song withRig(std::vector<Effect> effects) {
    Song s = phrases();
    s.setRigs(0, {rigOf(std::move(effects))});
    return s;
}

std::vector<float> rendered(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    return renderer.renderRest();
}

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

// The frames each note of track 0 sounds for, as the sequencer's lane says.
struct Stretch {
    std::int64_t on = 0;
    std::int64_t off = 0;
};
std::vector<Stretch> stretches(const Sequence& sequence) {
    const auto lane = sequence.scoreLane(0, LaneSource::Notes);
    REQUIRE(lane.has_value());
    std::vector<Stretch> out;
    for (const ghostnote::audio::MixPoint& point : *lane) {
        const std::int64_t frame = std::llround(point.time * kRate);
        if (point.value > 0.0 && (out.empty() || out.back().off >= 0)) {
            out.push_back({.on = frame, .off = -1});
        } else if (point.value <= 0.0 && !out.empty() && out.back().off < 0) {
            out.back().off = frame;
        }
    }
    return out;
}

double peak(const std::vector<float>& interleaved, std::int64_t from, std::int64_t to) {
    double most = 0.0;
    for (std::int64_t f = from; f < to && 2 * f + 1 < static_cast<std::int64_t>(interleaved.size());
         ++f) {
        most = std::max(
            {most, std::abs(static_cast<double>(interleaved[static_cast<std::size_t>(2 * f)])),
             std::abs(static_cast<double>(interleaved[static_cast<std::size_t>((2 * f) + 1)]))});
    }
    return most;
}

// Uniform noise from -level to level, the same every time.
std::vector<float> noise(std::size_t n, float level, std::uint32_t seed = 12345) {
    std::vector<float> out(n);
    for (float& x : out) {
        seed = (seed * 1664525U) + 1013904223U;
        x = level * ((static_cast<float>(seed >> 8U) / 8388608.0f) - 1.0f);
    }
    return out;
}

} // namespace

TEST_CASE("score lanes: the notes lane holds when a note sounds, at its velocity",
          "[audio][rig][gate]") {
    const Song s = withRig({keyedGate()});
    const Sequence sequence(s);
    const auto lane = sequence.scoreLane(0, LaneSource::Notes);
    REQUIRE(lane.has_value());
    // Four notes: a point where each starts and where each ends, in time,
    // 0 between and the velocity over 127 while one sounds.
    REQUIRE(lane->size() == 8);
    for (std::size_t i = 0; i < lane->size(); ++i) {
        INFO("point " << i);
        CHECK(((*lane)[i].value > 0.0) == (i % 2 == 0));
        CHECK_FALSE((*lane)[i].gradual);
        if (i > 0) {
            CHECK((*lane)[i].time > (*lane)[i - 1].time);
        }
    }
    CHECK(std::abs((*lane)[0].time - 0.5) < 1e-6); // the second beat, at 120 a minute
    CHECK((*lane)[1].time > 0.9);
    CHECK((*lane)[1].time <= 1.0 + 1e-6);
    CHECK(std::abs((*lane)[2].time - 1.5) < 1e-6);
    CHECK((*lane)[0].value > 0.0);
    CHECK((*lane)[0].value <= 1.0);
    const double velocity = (*lane)[0].value * 127.0;
    CHECK(std::abs(velocity - std::round(velocity)) < 1e-9);
    // A track with no gate and no block that follows has none.
    Song plain = phrases();
    plain.setRigs(0, {rigOf({Effect::of(EffectKind::Utility)})});
    CHECK_FALSE(Sequence(plain).scoreLane(0, LaneSource::Notes).has_value());
    CHECK_FALSE(Sequence(phrases()).scoreLane(0, LaneSource::Notes).has_value());
}

TEST_CASE("score lanes: a gate keyed by the notes is silent between them and lets each through",
          "[audio][rig][gate]") {
    // A reverb ahead of the gate puts tails in the gaps; the gate with its
    // range at 0 dB passes them, the other shuts them. Inside a note the
    // two are the same samples: nothing of the attack is lost.
    const Song shut = withRig({reverb(), keyedGate()});
    const Song open = withRig({reverb(), keyedGate(0.0)});
    const std::vector<float> gated = rendered(shut);
    const std::vector<float> plain = rendered(open);
    REQUIRE(gated.size() == plain.size());
    const std::vector<Stretch> notes = stretches(Sequence(shut));
    REQUIRE(notes.size() == 4);
    const std::int64_t attack = 240;        // 5 ms
    const std::int64_t shutBy = 960 + 1440; // the hold and the release
    for (std::size_t n = 0; n < notes.size(); ++n) {
        INFO("note " << n);
        // From the frame it starts to the frame it is let go, bit for bit.
        for (std::int64_t f = notes[n].on; f < notes[n].off; ++f) {
            const auto i = static_cast<std::size_t>(2 * f);
            REQUIRE(gated[i] == plain[i]);
            REQUIRE(gated[i + 1] == plain[i + 1]);
        }
        CHECK(peak(plain, notes[n].on, notes[n].on + 2000) > 1e-3);
        // Then the gap: the reverb rings in the plain one, and the gated
        // one is shut once the hold and the release have run.
        const std::int64_t next = n + 1 < notes.size() ? notes[n + 1].on : notes[n].off + 24000;
        const std::int64_t from = notes[n].off + shutBy + 1;
        const std::int64_t to = next - attack - 1;
        if (to > from) {
            CHECK(peak(plain, from, to) > 1e-4);
            CHECK(peak(gated, from, to) < 1e-4 * peak(plain, from, to));
        }
    }
}

TEST_CASE("score lanes: the gate reads the notes where the rig is late", "[audio][rig][gate]") {
    // The sound is made 240 frames early to meet the compressor's lookahead;
    // the gate ahead of it must open when the note's own sound reaches it,
    // and the one after it when that sound has gone through, as the output
    // is the song's frame by frame either way.
    const bool before = GENERATE(true, false);
    INFO((before ? "gate, then the compressor" : "compressor, then the gate"));
    const std::vector<Effect> shut =
        before ? std::vector<Effect>{reverb(), keyedGate(), lookingAhead(5.0)}
               : std::vector<Effect>{reverb(), lookingAhead(5.0), keyedGate()};
    const std::vector<Effect> open =
        before ? std::vector<Effect>{reverb(), keyedGate(0.0), lookingAhead(5.0)}
               : std::vector<Effect>{reverb(), lookingAhead(5.0), keyedGate(0.0)};
    REQUIRE(AudioRig::latencyOf(rigOf(shut), kRate) == 240);
    const Song a = withRig(shut);
    const Song b = withRig(open);
    const std::vector<float> gated = rendered(a);
    const std::vector<float> plain = rendered(b);
    REQUIRE(gated.size() == plain.size());
    const std::vector<Stretch> notes = stretches(Sequence(a));
    REQUIRE(notes.size() == 4);
    for (const Stretch& note : notes) {
        // The note whole, from its very first sample.
        for (std::int64_t f = note.on; f < note.off; ++f) {
            const auto i = static_cast<std::size_t>(2 * f);
            REQUIRE(gated[i] == plain[i]);
            REQUIRE(gated[i + 1] == plain[i + 1]);
        }
        CHECK(peak(plain, note.on, note.on + 2000) > 1e-3);
        // And shut again in the gap after it.
        const std::int64_t from = note.off + 960 + 1440 + 1;
        CHECK(peak(gated, from, from + 4000) < 1e-4 * peak(plain, from, from + 4000));
    }
}

TEST_CASE("score lanes: playback plays what the render does", "[audio][rig][gate][player]") {
    const Song s = withRig({reverb(), lookingAhead(3.0), keyedGate()});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0f; }));
    const std::size_t block = GENERATE(std::size_t{128}, std::size_t{441}, std::size_t{1024});
    INFO("blocks of " << block);
    Player player(kRate, 1024);
    player.load(s, sequence);
    player.play();
    const std::vector<float> got = played(player, file.size() / 2, block);
    REQUIRE(got.size() == file.size());
    const auto [wrong, expected] = std::ranges::mismatch(got, file);
    INFO("first difference at frame " << (wrong - got.begin()) / 2 << " of " << file.size() / 2);
    if (wrong != got.end()) {
        const auto d = static_cast<std::size_t>(wrong - got.begin());
        UNSCOPED_INFO("played " << got[d] << " " << got[d + 2] << " " << got[d + 20]
                                << ", rendered " << file[d] << " " << file[d + 2] << " "
                                << file[d + 20]);
        UNSCOPED_INFO("played peak late " << peak(got, 200000, 216000) << ", rendered "
                                          << peak(file, 200000, 216000));
    }
    CHECK(wrong == got.end());
}

TEST_CASE("score lanes: the same samples however the frames are cut, after a seek, across a loop",
          "[audio][rig][gate]") {
    const Song s = withRig({keyedGate(), Effect::of(EffectKind::Utility)});
    const Sequence sequence(s);
    const CoreRig& rig = s.track(0).rigs().front();
    const RigLanes lanes{.notes = sequence.scoreLane(0, LaneSource::Notes), .early = 0};
    const std::size_t total = 144000;
    const std::vector<float> input = noise(total, 0.5f);
    const auto run = [&](AudioRig& engine, std::size_t block, std::int64_t from,
                         std::span<const float> in) {
        std::vector<float> out(in.begin(), in.end());
        for (std::size_t at = 0; at < out.size(); at += block) {
            const std::size_t n = std::min(block, out.size() - at);
            engine.process(std::span(out).subspan(at, n), {}, from + static_cast<std::int64_t>(at),
                           false);
        }
        return out;
    };
    AudioRig whole(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false, nullptr,
                   lanes);
    CHECK(whole.moves());
    const std::vector<float> expected = run(whole, total, 0, input);
    CHECK(expected != input);
    // Cut any way.
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{37}, std::size_t{256}, std::size_t{300}, std::size_t{4096}}) {
        INFO("blocks of " << block);
        AudioRig cut(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                     nullptr, lanes);
        CHECK(run(cut, block, 0, input) == expected);
    }
    // A seek into the middle of the first note, and into a gap: the same
    // frames as the whole run gave there.
    for (const std::int64_t from :
         {std::int64_t{30000}, std::int64_t{60000}, std::int64_t{47000}}) {
        INFO("from " << from);
        AudioRig seeked(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                        nullptr, lanes);
        const auto slice = std::span(input).subspan(static_cast<std::size_t>(from), 20000);
        const std::vector<float> got = run(seeked, 441, from, slice);
        CHECK(std::ranges::equal(
            got, std::span(expected).subspan(static_cast<std::size_t>(from), 20000)));
    }
    // A loop: the same stretch twice, the song's frame jumping back between.
    AudioRig looped(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                    nullptr, lanes);
    const auto slice = std::span(input).subspan(20000, 12000);
    const std::vector<float> first = run(looped, 512, 20000, slice);
    const std::vector<float> second = run(looped, 512, 20000, slice);
    CHECK(first == second);
    CHECK(std::ranges::equal(first, std::span(expected).subspan(20000, 12000)));
}

TEST_CASE("score lanes: a gate on a threshold works on any sound", "[audio][rig][gate]") {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kMode] = 1.0; // the level
    gate.values[GateP::kThreshold] = -40.0;
    gate.values[GateP::kHysteresis] = 12.0;
    gate.values[GateP::kAttack] = 1.0;
    gate.values[GateP::kHold] = 20.0;
    gate.values[GateP::kRelease] = 50.0;
    gate.values[GateP::kRange] = -80.0;
    const CoreRig rig = rigOf({gate});
    // Loud noise (-20 dB), then quiet (-70 dB), then in between (-44 dB:
    // above where it shuts, below where it opens), then loud again, then
    // in between once more.
    const auto db = [](double level) {
        return static_cast<float>(std::pow(10.0, level / 20.0));
    };
    std::vector<float> input;
    const auto add = [&](double level, std::size_t frames, std::uint32_t seed) {
        const std::vector<float> part = noise(frames, db(level), seed);
        input.insert(input.end(), part.begin(), part.end());
    };
    constexpr std::size_t kPart = 24000; // half a second
    add(-44.0, kPart, 1);                // never opened: stays shut
    add(-20.0, kPart, 2);                // opens
    add(-70.0, kPart, 3);                // quiet: shuts after the hold and the release
    add(-20.0, kPart, 4);                // opens again
    add(-44.0, kPart, 5);                // held open by the hysteresis
    AudioRig engine(rig, kRate, false);
    std::vector<float> out = input;
    for (std::size_t at = 0; at < out.size(); at += 480) {
        engine.process(std::span(out).subspan(at, 480), {});
    }
    const auto most = [&](const std::vector<float>& frames, std::size_t part, std::size_t from,
                          std::size_t to) {
        float m = 0.0f;
        for (std::size_t i = (part * kPart) + from; i < (part * kPart) + to; ++i) {
            m = std::max(m, std::abs(frames[i]));
        }
        return m;
    };
    // Below the threshold from a closed gate: shut, 80 dB down.
    CHECK(most(out, 0, 0, kPart) <= 1.01e-4f * most(input, 0, 0, kPart));
    // Loud: after its 1 ms attack the sound goes through as it is.
    for (std::size_t i = 200; i < kPart; ++i) {
        REQUIRE(out[kPart + i] == input[kPart + i]);
    }
    // The quiet part: shut once the follower has let go (36 ms), the 20 ms
    // hold and the 50 ms release have run.
    CHECK(most(out, 2, 7000, kPart) <= 1.01e-4f * most(input, 2, 7000, kPart));
    // Open again, and then held open at -44 dB, which a closed gate would
    // not open for: the hysteresis shuts it only below -52 dB.
    for (std::size_t i = 200; i < kPart; ++i) {
        REQUIRE(out[(3 * kPart) + i] == input[(3 * kPart) + i]);
    }
    for (std::size_t i = 0; i < kPart; ++i) {
        REQUIRE(out[(4 * kPart) + i] == input[(4 * kPart) + i]);
    }
    // The same samples however the frames are cut.
    for (const std::size_t block : {std::size_t{1}, std::size_t{64}, std::size_t{4801}}) {
        INFO("blocks of " << block);
        AudioRig cut(rig, kRate, false);
        std::vector<float> got = input;
        for (std::size_t at = 0; at < got.size(); at += block) {
            cut.process(std::span(got).subspan(at, std::min(block, got.size() - at)), {});
        }
        CHECK(got == out);
    }
}

TEST_CASE("score lanes: a level gate's trigger filter ignores rumble and hiss and opens on pick "
          "attack",
          "[audio][rig][gate]") {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kMode] = static_cast<double>(ghostnote::core::GateMode::Level);
    gate.values[GateP::kThreshold] = -30.0;
    gate.values[GateP::kHysteresis] = 6.0;
    gate.values[GateP::kAttack] = 1.0;
    gate.values[GateP::kHold] = 20.0;
    gate.values[GateP::kRelease] = 50.0;
    gate.values[GateP::kRange] = -80.0;
    const CoreRig rig = rigOf({gate});
    const auto db = [](double level) {
        return static_cast<float>(std::pow(10.0, level / 20.0));
    };
    const auto sine = [](std::size_t n, double hz, float amp) {
        std::vector<float> out(n);
        for (std::size_t i = 0; i < n; ++i) {
            out[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * hz *
                                                       static_cast<double>(i) / kRate));
        }
        return out;
    };
    const auto run = [&](std::vector<float> left, std::size_t block = 480) {
        AudioRig engine(rig, kRate, false);
        for (std::size_t at = 0; at < left.size(); at += block) {
            engine.process(std::span(left).subspan(at, std::min(block, left.size() - at)), {});
        }
        return left;
    };
    const auto peakIn = [](const std::vector<float>& frames, std::size_t from, std::size_t to) {
        float m = 0.0f;
        for (std::size_t i = from; i < to; ++i) {
            m = std::max(m, std::abs(frames[i]));
        }
        return m;
    };
    const float amp = db(-20.0); // 10 dB above the -30 dB threshold
    constexpr std::size_t kHalf = 24000;

    // Low-frequency hum and rumble stay far below the trigger band: shut by 80 dB.
    for (const double hz : {60.0, 120.0, 12000.0}) {
        INFO("sine at " << hz << " Hz");
        std::vector<float> input = sine(kHalf, hz, amp);
        // Gentle 10 ms fade-in so a high-frequency tone tests steady rejection,
        // not a step transient at frame 0.
        for (std::size_t i = 0; i < 480; ++i) {
            input[i] *= static_cast<float>(i) / 480.0f;
        }
        const std::vector<float> out = run(input);
        CHECK(peakIn(out, 0, kHalf) <= 1.01e-4f * peakIn(input, 0, kHalf));
    }

    // A pick-attack tone at the exact same level opens the gate and passes
    // unfiltered after the 1 ms attack.
    {
        const std::vector<float> input = sine(kHalf, 2000.0, amp);
        const std::vector<float> out = run(input);
        for (std::size_t i = 200; i < kHalf; ++i) {
            REQUIRE(out[i] == input[i]);
        }
    }

    // Continuous 60 Hz rumble with a 5 ms 2 kHz pick-attack burst: shut before,
    // open and bit-exact unfiltered (rumble included) during the burst, and
    // shut again after hold and release expire.
    {
        std::vector<float> input = sine(2 * kHalf, 60.0, amp);
        constexpr std::size_t kBurstStart = 12000;
        constexpr std::size_t kBurstFrames = 240;
        for (std::size_t i = 0; i < kBurstFrames; ++i) {
            input[kBurstStart + i] +=
                amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * 2000.0 *
                                                  static_cast<double>(i) / kRate));
        }
        const std::vector<float> out = run(input);
        CHECK(peakIn(out, 0, kBurstStart) <= 1.01e-4f * peakIn(input, 0, kBurstStart));
        for (std::size_t i = kBurstStart + 120; i < kBurstStart + kBurstFrames; ++i) {
            REQUIRE(out[i] == input[i]);
        }
        CHECK(peakIn(out, 20000, 2 * kHalf) <= 1.01e-4f * peakIn(input, 20000, 2 * kHalf));
    }

    // Stereo: rumble on both sides stays shut; a pick-attack tone on the right
    // side alone opens both channels without filtering either one.
    {
        std::vector<float> inLeft = sine(kHalf, 60.0, amp);
        std::vector<float> inRight = sine(kHalf, 60.0, amp);
        for (std::size_t i = 12000; i < kHalf; ++i) {
            inRight[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * 2000.0 *
                                                           static_cast<double>(i) / kRate));
        }
        std::vector<float> left = inLeft;
        std::vector<float> right = inRight;
        AudioRig engine(rig, kRate, true, {},
                        [](EffectKind) noexcept { return ghostnote::core::KindWidth::Either; });
        for (std::size_t at = 0; at < kHalf; at += 480) {
            engine.process(std::span(left).subspan(at, 480), std::span(right).subspan(at, 480));
        }
        CHECK(peakIn(left, 0, 12000) <= 1.01e-4f * amp);
        CHECK(peakIn(right, 0, 12000) <= 1.01e-4f * amp);
        for (std::size_t i = 12200; i < kHalf; ++i) {
            REQUIRE(left[i] == inLeft[i]);
            REQUIRE(right[i] == inRight[i]);
        }
    }
}

TEST_CASE("score lanes: a level gate's trigger filter is deterministic across block sizes and "
          "resets",
          "[audio][rig][gate]") {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kMode] = static_cast<double>(ghostnote::core::GateMode::Level);
    gate.values[GateP::kThreshold] = -30.0;
    gate.values[GateP::kHysteresis] = 6.0;
    gate.values[GateP::kAttack] = 1.0;
    gate.values[GateP::kHold] = 20.0;
    gate.values[GateP::kRelease] = 50.0;
    gate.values[GateP::kRange] = -80.0;
    const CoreRig rig = rigOf({gate});
    constexpr std::size_t kFrames = 24000;
    std::vector<float> input(kFrames);
    for (std::size_t i = 0; i < kFrames; ++i) {
        const double t = static_cast<double>(i) / kRate;
        input[i] = 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 60.0 * t));
        if (i >= 6000 && i < 6480) {
            input[i] += 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 2000.0 * t));
        }
    }
    const auto runWith = [&](AudioRig& engine, std::size_t block) {
        std::vector<float> out = input;
        for (std::size_t at = 0; at < out.size(); at += block) {
            engine.process(std::span(out).subspan(at, std::min(block, out.size() - at)), {});
        }
        return out;
    };
    AudioRig fresh(rig, kRate, false);
    const std::vector<float> expected = runWith(fresh, 480);
    for (const std::size_t block : {std::size_t{1}, std::size_t{64}, std::size_t{4801}}) {
        INFO("blocks of " << block);
        AudioRig cut(rig, kRate, false);
        CHECK(runWith(cut, block) == expected);
    }

    // After warming up the trigger filter and follower, sleep() must clear all
    // state so the next pass matches a brand-new rig sample-for-sample.
    AudioRig reused(rig, kRate, false);
    std::vector<float> warmup(4800);
    for (std::size_t i = 0; i < warmup.size(); ++i) {
        warmup[i] = 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 2000.0 *
                                                       static_cast<double>(i) / kRate));
    }
    reused.process(warmup, {});
    reused.sleep();
    CHECK(runWith(reused, 480) == expected);
}

TEST_CASE("score lanes: a parameter follows the notes", "[audio][rig][gate]") {
    // A utility whose gain follows the notes: its lowest, -48 dB, between
    // them; up toward its highest, +24 dB, by the velocity while one sounds.
    CoreRig rig = rigOf({Effect::of(EffectKind::Utility)});
    rig.blocks[0].follows = {
        {.parameter = ghostnote::core::UtilityParameter::kGain, .source = LaneSource::Notes}};
    ghostnote::core::checkRig(rig);
    Song s = phrases();
    s.setRigs(0, {rig});
    const Sequence sequence(s);
    const auto lane = sequence.scoreLane(0, LaneSource::Notes);
    REQUIRE(lane.has_value());
    const double velocity = (*lane)[0].value;
    AudioRig engine(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                    nullptr, {.notes = lane, .early = 0});
    CHECK(engine.moves());
    const std::size_t total = 71936; // 281 blocks of 256: a rest, a note, a rest
    std::vector<float> input(total);
    for (std::size_t i = 0; i < total; ++i) {
        input[i] = 0.25f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 441.0 *
                                                       static_cast<double>(i) / kRate));
    }
    std::vector<float> out = input;
    for (std::size_t at = 0; at < total; at += 256) {
        engine.process(std::span(out).subspan(at, 256), {}, static_cast<std::int64_t>(at), false);
    }
    const auto gainDb = [&](std::size_t from, std::size_t to) {
        float in = 0.0f;
        float got = 0.0f;
        for (std::size_t i = from; i < to; ++i) {
            in = std::max(in, std::abs(input[i]));
            got = std::max(got, std::abs(out[i]));
        }
        return 20.0 * std::log10(static_cast<double>(got) / static_cast<double>(in));
    };
    CHECK(std::abs(gainDb(2000, 20000) - -48.0) < 0.1);
    CHECK(std::abs(gainDb(26000, 46000) - (-48.0 + (72.0 * velocity))) < 0.1);
    CHECK(std::abs(gainDb(52000, 70000) - -48.0) < 0.1);
}

TEST_CASE("score lanes: a rig carries over only what it was made for", "[audio][rig][gate]") {
    const Song s = withRig({keyedGate(), lookingAhead(2.0)});
    const Sequence sequence(s);
    const CoreRig& rig = s.track(0).rigs().front();
    const std::int64_t early = AudioRig::latencyOf(rig, kRate);
    const RigLanes lanes{.notes = sequence.scoreLane(0, LaneSource::Notes), .early = early};
    const AudioRig engine(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                          nullptr, lanes);
    CHECK(engine.carries(rig, false, sequence.tempi(), lanes));
    // The sound made earlier or later: the gate reads the notes by it.
    CHECK_FALSE(
        engine.carries(rig, false, sequence.tempi(), {.notes = lanes.notes, .early = early + 1}));
    // Another note somewhere: another lane.
    Song moved = phrases();
    moved.track(0).staff(0).measure(1).voices[0].beats[1] = beat(NoteValue::Quarter, {60});
    moved.track(0).staff(0).measure(1).voices[0].beats[3] = beat(NoteValue::Quarter);
    moved.setRigs(0, {rig});
    const Sequence other(moved);
    CHECK_FALSE(engine.carries(rig, false, other.tempi(),
                               {.notes = other.scoreLane(0, LaneSource::Notes), .early = early}));
    // No lane at all: the gate would pass the sound, which this one does not.
    CHECK_FALSE(
        engine.carries(rig, false, sequence.tempi(), {.notes = std::nullopt, .early = early}));
    // A gate with no lane given leaves the sound as it is.
    AudioRig passing(rigOf({keyedGate()}), kRate, false);
    std::vector<float> in = noise(2000, 0.5f);
    std::vector<float> out = in;
    passing.process(out, {});
    CHECK(out == in);
}
