// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline rendering with the built-in synthesizer (ADR-0018).
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/core/song.hpp>

#include "counting_bank.hpp"
#include "pitch_detection.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using ghostnote::audio::EventKind;
using ghostnote::audio::LoggedEvent;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::peakLevel;
using ghostnote::audio::renderedLength;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::Timbre;
using ghostnote::audio::Touch;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

constexpr double kRate = 48000.0;

Track track(const char* name, InstrumentKind kind, int program) {
    return Track(name, Instrument{.name = name, .kind = kind, .midiProgram = program}, {Staff{}});
}

// 4/4 at quarter = 120: two seconds per measure.
Song song(std::vector<Track> tracks, std::size_t measures) {
    Song result;
    for (Track& t : tracks) {
        result.addTrack(std::move(t));
    }
    result.appendMeasures(measures);
    return result;
}

Beat beat(NoteValue value, std::vector<int> keys = {}, Dynamic dynamic = Dynamic::MF) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        Note note{.pitch = Pitch::fromMidi(key)};
        note.effects.dynamic = dynamic;
        result.notes.push_back(note);
    }
    return result;
}

std::vector<Beat>& beats(Song& s, std::size_t t, std::size_t measure) {
    return s.track(t).staff(0).measure(measure).voices.at(0).beats;
}

std::int64_t frame(double seconds) {
    return std::llround(seconds * kRate);
}

std::span<const float> frames(const std::vector<float>& stereo, double from, double to) {
    const auto first = static_cast<std::size_t>(2 * frame(from));
    const auto last = static_cast<std::size_t>(2 * frame(to));
    return std::span<const float>(stereo).subspan(first, last - first);
}

// Guitar, bass and drums over four measures.
Song band() {
    Song s = song({track("Guitar", InstrumentKind::Fretted, 25),
                   track("Bass", InstrumentKind::Fretted, 33),
                   track("Drums", InstrumentKind::Percussion, 0)},
                  4);
    for (std::size_t m = 0; m < 4; ++m) {
        beats(s, 0, m) = {beat(NoteValue::Quarter, {52, 59, 64}), beat(NoteValue::Quarter, {57}),
                          beat(NoteValue::Half, {55, 59, 62})};
        beats(s, 1, m) = {beat(NoteValue::Half, {28}), beat(NoteValue::Half, {33})};
        beats(s, 2, m) = {beat(NoteValue::Eighth, {36, 42}), beat(NoteValue::Eighth, {42}),
                          beat(NoteValue::Eighth, {38, 42}), beat(NoteValue::Eighth, {42}),
                          beat(NoteValue::Eighth, {36, 42}), beat(NoteValue::Eighth, {36, 46}),
                          beat(NoteValue::Eighth, {38, 42}), beat(NoteValue::Eighth, {49})};
    }
    return s;
}

std::vector<float> render(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.5});
    return renderer.renderRest();
}

// The left and right channels of interleaved stereo.
std::pair<std::vector<float>, std::vector<float>> channels(const std::vector<float>& stereo) {
    std::pair<std::vector<float>, std::vector<float>> result;
    for (std::size_t i = 0; i + 1 < stereo.size(); i += 2) {
        result.first.push_back(stereo[i]);
        result.second.push_back(stereo[i + 1]);
    }
    return result;
}

} // namespace

// The fader is a gain of (volume / 0.8)^2 and the pan keeps the power
// constant, unity in the centre (ADR-0020). A soft note keeps every level
// below the limiter's knee, where the mix is linear.
TEST_CASE("OfflineRenderer: the track mix sets each track's level and place",
          "[audio][render][mix]") {
    Song s = song({track("Organ", InstrumentKind::Keyboard, 16)}, 1);
    beats(s, 0, 0) = {beat(NoteValue::Whole, {60}, Dynamic::P)};
    const auto [left, right] = channels(render(s));
    REQUIRE(left == right);
    const float peak = peakLevel(left);
    REQUIRE(peak > 0.01f);
    REQUIRE(peak * 1.6f < 0.75f);

    s.track(0).setMix(TrackMix{.pan = -1.0});
    const auto [hardLeft, silentRight] = channels(render(s));
    CHECK(peakLevel(silentRight) == 0.0f);
    CHECK_THAT(peakLevel(hardLeft), WithinRel(peak * std::sqrt(2.0f), 1e-5f));

    s.track(0).setMix(TrackMix{.pan = 0.5});
    const auto [softLeft, loudRight] = channels(render(s));
    CHECK_THAT(peakLevel(softLeft),
               WithinRel(peak * std::sqrt(2.0f) * std::cos(0.375f * 3.14159265f), 1e-4f));
    CHECK_THAT(peakLevel(loudRight),
               WithinRel(peak * std::sqrt(2.0f) * std::sin(0.375f * 3.14159265f), 1e-4f));

    s.track(0).setMix(TrackMix{.volume = 0.4});
    CHECK_THAT(peakLevel(render(s)), WithinRel(peak / 4.0f, 1e-5f));
    s.track(0).setMix(TrackMix{.volume = 1.0});
    CHECK_THAT(peakLevel(render(s)), WithinRel(peak * 1.5625f, 1e-5f));
    s.track(0).setMix(TrackMix{.volume = 0.0});
    CHECK(peakLevel(render(s)) == 0.0f);
    s.track(0).setMix(TrackMix{.mute = true});
    CHECK(peakLevel(render(s)) == 0.0f);
}

TEST_CASE("OfflineRenderer: soloed tracks play alone, as loud as with the others",
          "[audio][render][mix]") {
    Song soloed = band();
    soloed.track(1).setMix(TrackMix{.solo = true});
    Song othersMuted = band();
    othersMuted.track(0).setMix(TrackMix{.mute = true});
    othersMuted.track(2).setMix(TrackMix{.mute = true});
    const std::vector<float> bass = render(soloed);
    CHECK(bass == render(othersMuted));
    CHECK(bass != render(band()));
    CHECK(peakLevel(bass) > 0.0f);
    // A muted soloed track is silent too, and the others stay quiet.
    soloed.track(1).setMix(TrackMix{.mute = true, .solo = true});
    CHECK(peakLevel(render(soloed)) == 0.0f);
}

TEST_CASE("OfflineRenderer: every event is dispatched at its time in frames", "[audio][render]") {
    Song s = song({track("Piano", InstrumentKind::Keyboard, 0)}, 2);
    beats(s, 0, 0) = {beat(NoteValue::Quarter, {60}), beat(NoteValue::Quarter, {62}),
                      beat(NoteValue::Quarter, {64}), beat(NoteValue::Quarter, {65})};
    beats(s, 0, 1) = {beat(NoteValue::Whole)};
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .logEvents = true});
    CHECK(renderer.frames() == frame(4.0 + 2.0)); // two measures and the tail
    static_cast<void>(renderer.renderRest());
    CHECK(renderer.position() == renderer.frames());

    const int velocity = sequence.events().front().note.velocity;
    const auto on = [&](double seconds, int key) {
        return LoggedEvent{
            .frame = frame(seconds), .note = {key, velocity}, .kind = EventKind::NoteOn};
    };
    const auto off = [&](double seconds, int key) {
        return LoggedEvent{.frame = frame(seconds), .note = {key, 0}, .kind = EventKind::NoteOff};
    };
    const std::vector<LoggedEvent> expected{on(0.0, 60), off(0.5, 60), on(0.5, 62), off(1.0, 62),
                                            on(1.0, 64), off(1.5, 64), on(1.5, 65), off(2.0, 65)};
    REQUIRE(renderer.log().size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        CHECK(renderer.log()[i].frame == expected[i].frame);
        CHECK(renderer.log()[i].kind == expected[i].kind);
        CHECK(renderer.log()[i].note.key == expected[i].note.key);
    }
}

TEST_CASE("OfflineRenderer: silence before the first note and after the last release",
          "[audio][render]") {
    Song s = song({track("Organ", InstrumentKind::Keyboard, 16)}, 2);
    beats(s, 0, 0) = {beat(NoteValue::Whole)};
    beats(s, 0, 1) = {beat(NoteValue::Whole, {69})};
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate});
    const std::vector<float> stereo = renderer.renderRest();
    REQUIRE(stereo.size() == static_cast<std::size_t>(2 * frame(6.0)));
    CHECK(peakLevel(frames(stereo, 0.0, 2.0)) == 0.0f);
    CHECK(peakLevel(frames(stereo, 2.0, 2.1)) > 0.05f);
    CHECK(peakLevel(frames(stereo, 3.9, 4.0)) > 0.05f);
    CHECK(peakLevel(frames(stereo, 5.0, 6.0)) == 0.0f);
    for (std::size_t i = 0; i < stereo.size(); i += 2) {
        REQUIRE(stereo[i] == stereo[i + 1]); // centred until the mixer has pan
    }
}

TEST_CASE("OfflineRenderer: each track plays in the timbre of its instrument", "[audio][render]") {
    const Song s = band();
    const Sequence sequence(s);
    const OfflineRenderer renderer(s, sequence);
    CHECK(renderer.timbres() == std::vector<Timbre>{Timbre::Guitar, Timbre::Bass, Timbre::Drums});
}

TEST_CASE("OfflineRenderer: the output is the same on any number of threads and call sizes",
          "[audio][render]") {
    const Song s = band();
    const Sequence sequence(s);
    OfflineRenderer one(s, sequence, {.sampleRate = kRate, .threads = 1, .logEvents = true});
    OfflineRenderer many(s, sequence, {.sampleRate = kRate, .threads = 4, .logEvents = true});
    const std::vector<float> whole = one.renderRest();
    CHECK(peakLevel(whole) > 0.1f);

    std::vector<float> pieces(whole.size());
    std::size_t done = 0;
    std::size_t size = 2;
    while (done < pieces.size()) {
        const std::size_t n = std::min(size, pieces.size() - done);
        CHECK(many.render(std::span<float>(pieces).subspan(done, n)) == n / 2);
        done += n;
        size = size * 5 % 9998 + 2;
    }
    CHECK(many.render(std::span<float>(pieces).subspan(0, 2)) == 0); // at the end
    CHECK(pieces == whole);
    CHECK(many.log() == one.log());
    CHECK(one.log().size() == sequence.events().size());
}

TEST_CASE("OfflineRenderer: a stem makes only its own track's sound", "[audio][render]") {
    // ADR-0253: the other tracks are never rendered in a stem, so their
    // sounds (a SoundFont's synthesizer each) and events are not made; the
    // stem sounds the same.
    const Song s = band();
    const Sequence sequence(s);
    const auto bank = std::make_shared<ghostnote::audio::test::CountingBank>();
    OfflineRenderer mix(s, sequence, {.bank = bank});
    CHECK(bank->made() == 3U);
    OfflineRenderer stem(s, sequence, {.bank = bank, .track = 1});
    CHECK(bank->made() == 4U);
    OfflineRenderer builtin(s, sequence, {.track = 1});
    const std::vector<float> made = stem.renderRest();
    CHECK(made == builtin.renderRest());
    CHECK(stem.eventCount() == builtin.eventCount());
    CHECK(stem.sounds() == mix.sounds());
}

TEST_CASE("OfflineRenderer: its length is known before it is made", "[audio][render]") {
    const Song s = band();
    const Sequence sequence(s);
    for (const RenderOptions& options :
         {RenderOptions{}, RenderOptions{.sampleRate = 44100.0, .tail = 0.5},
          RenderOptions{.range = std::pair{0.25, 1.0}},
          RenderOptions{.sampleRate = 96000.0, .range = std::pair{1.0, 99.0}}}) {
        const OfflineRenderer renderer(s, sequence, options);
        CHECK(renderedLength(sequence, options) == renderer.length());
    }
}

TEST_CASE("OfflineRenderer: a loud mix stays within full scale", "[audio][render]") {
    std::vector<Track> organs;
    for (int t = 0; t < 8; ++t) {
        organs.push_back(track("Organ", InstrumentKind::Keyboard, 16));
    }
    Song s = song(std::move(organs), 1);
    for (std::size_t t = 0; t < 8; ++t) {
        beats(s, t, 0) = {beat(NoteValue::Whole, {48, 52, 55, 60, 64, 67}, Dynamic::FFF)};
    }
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence);
    const std::vector<float> stereo = renderer.renderRest();
    CHECK(peakLevel(stereo) > 0.75f);
    CHECK(peakLevel(stereo) <= 1.0f);
}

TEST_CASE("OfflineRenderer: an empty song renders only the tail, silent", "[audio][render]") {
    const Song s = song({track("Piano", InstrumentKind::Keyboard, 0)}, 0);
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.5, .logEvents = true});
    const std::vector<float> stereo = renderer.renderRest();
    CHECK(stereo.size() == static_cast<std::size_t>(2 * frame(0.5)));
    CHECK(peakLevel(stereo) == 0.0f);
    CHECK(renderer.log().empty());
}

// Touches reach the synth (ADR-0022): a palm-muted note is logged as one and
// is over long before an open note.
TEST_CASE("OfflineRenderer: notes are struck with their touch", "[audio][render][articulation]") {
    Song open = song({track("Guitar", InstrumentKind::Fretted, 25)}, 1);
    beats(open, 0, 0) = {beat(NoteValue::Whole, {52})};
    Song muted = open;
    beats(muted, 0, 0)[0].notes[0].effects.palmMute = true;

    const Sequence sequence(muted);
    OfflineRenderer renderer(muted, sequence,
                             {.sampleRate = kRate, .tail = 0.0, .logEvents = true});
    const std::vector<float> quiet = renderer.renderRest();
    REQUIRE_FALSE(renderer.log().empty());
    CHECK(renderer.log().front().note.touch == Touch::PalmMute);
    CHECK(peakLevel(frames(quiet, 1.0, 1.5)) < 0.01f * peakLevel(frames(render(open), 1.0, 1.5)));
}

// Pitch events reach the synth (ADR-0023): a bent note sounds at the pitch it
// bends to.
TEST_CASE("OfflineRenderer: a bent note sounds at the pitch it bends to",
          "[audio][render][pitch]") {
    Song s = song({track("Guitar", InstrumentKind::Fretted, 25)}, 1);
    beats(s, 0, 0) = {beat(NoteValue::Whole, {57})};
    beats(s, 0, 0)[0].notes[0].effects.bend =
        ghostnote::core::BendCurve({{.position = 0, .cents = 0}, {.position = 5, .cents = 200}});
    const std::vector<float> stereo = render(s);
    std::vector<float> left;
    for (std::size_t i = 0; i < stereo.size(); i += 2) {
        left.push_back(stereo[i]);
    }
    const auto from = static_cast<std::size_t>(frame(0.5));
    const double pitch = ghostnote::audio::test::pitchOf(
        std::span<const float>(left).subspan(from, static_cast<std::size_t>(frame(0.3))), kRate);
    const double expected = ghostnote::audio::test::keyFrequency(59);
    CHECK(std::abs(pitch - expected) < 0.01 * expected);
}

// The metronome (ADR-0024) plays on a track of its own, after the song's, and
// leaves the song as loud as without it.
TEST_CASE("OfflineRenderer: the metronome clicks on a track of its own, the song as loud",
          "[audio][render][practice]") {
    Song s = song({track("Organ", InstrumentKind::Keyboard, 16)}, 1);
    beats(s, 0, 0) = {beat(NoteValue::Whole, {60}, Dynamic::P)};
    OfflineRenderer plain(s, Sequence(s), {.sampleRate = kRate, .tail = 0.0});
    OfflineRenderer clicking(s, Sequence(s, {.metronome = true}),
                             {.sampleRate = kRate, .tail = 0.0, .logEvents = true});
    const std::vector<float> without = plain.renderRest();
    const std::vector<float> with = clicking.renderRest();

    CHECK(clicking.timbres().size() == 1);
    std::vector<int> clicks;
    for (const LoggedEvent& event : clicking.log()) {
        if (event.track == 1 && event.kind == EventKind::NoteOn) {
            clicks.push_back(event.note.key);
        }
    }
    CHECK(clicks ==
          std::vector<int>{ghostnote::audio::kMetronomeAccentKey, ghostnote::audio::kMetronomeKey,
                           ghostnote::audio::kMetronomeKey, ghostnote::audio::kMetronomeKey});
    // A click is heard, and over before the next beat: between clicks the
    // song is exactly as it is without them.
    std::vector<float> click;
    const auto struck = frames(with, 0.5, 0.55);
    const auto under = frames(without, 0.5, 0.55);
    for (std::size_t i = 0; i < struck.size(); ++i) {
        click.push_back(struck[i] - under[i]);
    }
    CHECK(peakLevel(click) > 0.15f);
    const auto between = frames(with, 0.4, 0.49);
    const auto alone = frames(without, 0.4, 0.49);
    CHECK(std::vector<float>(between.begin(), between.end()) ==
          std::vector<float>(alone.begin(), alone.end()));
}

// ADR-0191: from a mix change on, the track plays at its level; before it,
// at its fader's.
TEST_CASE("OfflineRenderer: a track's mix changes move its level as it plays",
          "[audio][render][mix]") {
    using ghostnote::core::Fraction;
    using ghostnote::core::MixParameter;
    Song s = song({track("Organ", InstrumentKind::Keyboard, 16)}, 3);
    for (std::size_t m = 0; m < 3; ++m) {
        beats(s, 0, m) = {beat(NoteValue::Whole, {60}, Dynamic::P)};
    }
    const std::vector<float> flat = render(s);
    const auto seconds = [](const std::vector<float>& stereo, double from, double to) {
        const auto first = static_cast<std::size_t>(std::lround(from * kRate)) * 2;
        const auto last = static_cast<std::size_t>(std::lround(to * kRate)) * 2;
        return std::vector<float>(stereo.begin() + static_cast<std::ptrdiff_t>(first),
                                  stereo.begin() + static_cast<std::ptrdiff_t>(last));
    };

    // Silent from measure 2 (at 2 s), hard left from measure 3 (at 4 s).
    s.setMixChanges(0, {{.measure = 1, .parameter = MixParameter::Volume, .value = 0.0},
                        {.measure = 2, .parameter = MixParameter::Volume, .value = 0.8},
                        {.measure = 2, .parameter = MixParameter::Pan, .value = -1.0}});
    const std::vector<float> changed = render(s);
    REQUIRE(changed.size() == flat.size());
    CHECK(seconds(changed, 0.0, 1.99) == seconds(flat, 0.0, 1.99)); // the fader's level until then
    // A level moves over the block of 256 frames (5 ms) before its change.
    CHECK(peakLevel(seconds(changed, 2.0, 3.99)) == 0.0f);
    const auto [left, right] = channels(seconds(changed, 4.01, 6.0));
    CHECK(peakLevel(left) > 0.0f);
    CHECK(peakLevel(right) == 0.0f);

    // A gradual change grows from silence to the fader over the first measure.
    s.setMixChanges(
        0, {{.measure = 0, .parameter = MixParameter::Volume, .value = 0.0, .gradual = true},
            {.measure = 1, .parameter = MixParameter::Volume, .value = 0.8}});
    const std::vector<float> swell = render(s);
    const float early = peakLevel(seconds(swell, 0.2, 0.5));
    const float late = peakLevel(seconds(swell, 1.5, 1.8));
    CHECK(early < late * 0.5f);
    CHECK(seconds(swell, 2.01, 6.0) == seconds(flat, 2.01, 6.0));

    // However the frames are split into calls, the output is the same.
    const Sequence sequence(s);
    OfflineRenderer whole(s, sequence, {.sampleRate = kRate, .tail = 0.5});
    OfflineRenderer pieces(s, sequence, {.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> all = whole.renderRest();
    std::vector<float> split;
    std::vector<float> buffer(2 * 1000);
    while (const std::size_t n = pieces.render(buffer)) {
        split.insert(split.end(), buffer.begin(),
                     buffer.begin() + static_cast<std::ptrdiff_t>(2 * n));
    }
    CHECK(split == all);
}

// ADR-0222: a track that mute or solo keeps quiet is not synthesised; only
// its events are walked, so the log and the count stay whole.
TEST_CASE("OfflineRenderer: a muted or soloed-out track's sound does not run",
          "[audio][render][mix]") {
    constexpr int kGuitar = 25;
    constexpr int kBass = 33;
    constexpr int kDrums = 0;
    const auto rendered = [](const Song& s) {
        const auto bank = std::make_shared<ghostnote::audio::test::CountingBank>();
        const Sequence sequence(s);
        OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.5, .bank = bank});
        static_cast<void>(renderer.renderRest());
        CHECK(renderer.eventCount() == sequence.events().size());
        return bank;
    };
    const auto frames = static_cast<std::size_t>(frame(8.5));
    Song muted = band();
    muted.track(0).setMix(TrackMix{.mute = true});
    const auto mutedBank = rendered(muted);
    CHECK(mutedBank->frames(kGuitar) == 0);
    CHECK(mutedBank->frames(kBass) == frames);
    CHECK(mutedBank->frames(kDrums) == frames);

    Song soloed = band();
    soloed.track(2).setMix(TrackMix{.solo = true});
    const auto soloedBank = rendered(soloed);
    CHECK(soloedBank->frames(kGuitar) == 0);
    CHECK(soloedBank->frames(kBass) == 0);
    CHECK(soloedBank->frames(kDrums) == frames);
}

// ADR-0222: leaving a quiet track's sound out changes nothing, byte for byte:
// the render, its log and its count are those of the track at no volume, whose
// sound runs; on one thread or several, over a range and for a stem.
TEST_CASE("OfflineRenderer: a muted or soloed-out track renders as one at no volume",
          "[audio][render][mix]") {
    using Render = std::pair<std::vector<float>, std::vector<LoggedEvent>>;
    const auto render = [](const Song& s, RenderOptions options) {
        const Sequence sequence(s);
        options.sampleRate = kRate;
        options.tail = 0.5;
        options.logEvents = true;
        OfflineRenderer renderer(s, sequence, options);
        std::vector<float> out = renderer.renderRest();
        CHECK(renderer.eventCount() == renderer.log().size());
        return Render(std::move(out), renderer.log());
    };
    Song muted = band();
    muted.track(0).setMix(TrackMix{.mute = true});
    Song mutedQuiet = band();
    mutedQuiet.track(0).setMix(TrackMix{.volume = 0.0});
    Song soloed = band();
    soloed.track(2).setMix(TrackMix{.solo = true});
    Song soloedQuiet = band();
    soloedQuiet.track(0).setMix(TrackMix{.volume = 0.0});
    soloedQuiet.track(1).setMix(TrackMix{.volume = 0.0});
    const std::vector<RenderOptions> options{
        {.threads = 1},
        {.threads = 4},
        {.threads = 4, .range = std::pair(1.25, 5.5)},
        {.threads = 1, .track = 0},
        {.threads = 1, .track = 2},
    };
    for (const RenderOptions& option : options) {
        const Render mutedRender = render(muted, option);
        CHECK(mutedRender == render(mutedQuiet, option));
        CHECK(render(soloed, option) == render(soloedQuiet, option));
        if (!option.track) {
            CHECK(peakLevel(mutedRender.first) > 0.01f);
        }
    }
}
