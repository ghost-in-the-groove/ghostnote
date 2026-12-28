// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time playback with the built-in synthesizer (ADR-0019).
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include "counting_bank.hpp"
#include "pitch_detection.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::peakLevel;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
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
using ghostnote::core::Tempo;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

constexpr double kRate = 48000.0;
constexpr double kFrame = 1.0 / kRate;

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ and a guitar over `measures` measures of 4/4 at quarter = 120 (two
// seconds each); every measure plays `first` on its first beat and rests
// otherwise, unless `everyBeat`.
Song song(std::size_t measures, int first, bool everyBeat = true) {
    Song result;
    result.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    result.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    result.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        auto& organ = result.track(0).staff(0).measure(m).voices[0].beats;
        auto& guitar = result.track(1).staff(0).measure(m).voices[0].beats;
        if (everyBeat) {
            organ = {beat(NoteValue::Quarter, {first}), beat(NoteValue::Quarter, {first + 4}),
                     beat(NoteValue::Quarter, {first + 7}), beat(NoteValue::Quarter, {first})};
        } else {
            organ = {beat(NoteValue::Quarter, {first}), beat(NoteValue::Quarter),
                     beat(NoteValue::Half)};
        }
        guitar = {beat(NoteValue::Half, {first - 12, first - 5}), beat(NoteValue::Half)};
    }
    return result;
}

// Renders `seconds` in blocks of `block` frames, as an audio callback would.
std::vector<float> play(Player& player, double seconds, std::size_t block = 480) {
    const auto frames = static_cast<std::size_t>(std::lround(seconds * kRate));
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    for (std::size_t done = 0; done < frames; done += block) {
        const std::size_t n = std::min(block, frames - done);
        player.render(std::span<float>(left).subspan(done, n),
                      std::span<float>(right).subspan(done, n));
    }
    REQUIRE(left == right);
    return left;
}

// Renders `seconds` of both channels in blocks of `block` frames.
std::pair<std::vector<float>, std::vector<float>> playStereo(Player& player, double seconds,
                                                             std::size_t block = 480) {
    const auto frames = static_cast<std::size_t>(std::lround(seconds * kRate));
    std::pair<std::vector<float>, std::vector<float>> out{std::vector<float>(frames),
                                                          std::vector<float>(frames)};
    for (std::size_t done = 0; done < frames; done += block) {
        const std::size_t n = std::min(block, frames - done);
        player.render(std::span<float>(out.first).subspan(done, n),
                      std::span<float>(out.second).subspan(done, n));
    }
    return out;
}

std::span<const float> between(const std::vector<float>& samples, double from, double to) {
    const auto first = static_cast<std::size_t>(std::lround(from * kRate));
    const auto last = static_cast<std::size_t>(std::lround(to * kRate));
    return std::span<const float>(samples).subspan(first, last - first);
}

constexpr int kOrgan = 16;
constexpr int kGuitar = 25;

// An organ holding `key` through its first measure (two seconds) and resting
// in the second, and a guitar resting in both.
Song heldNote(int key = 60) {
    Song result;
    result.addTrack(Track(
        "Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = kOrgan}, {Staff{}}));
    result.addTrack(Track(
        "Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = kGuitar}, {Staff{}}));
    result.appendMeasures(2);
    for (std::size_t t = 0; t < 2; ++t) {
        for (std::size_t m = 0; m < 2; ++m) {
            result.track(t).staff(0).measure(m).voices[0].beats = {
                t == 0 && m == 0 ? beat(NoteValue::Whole, {key}) : beat(NoteValue::Whole)};
        }
    }
    return result;
}

} // namespace

TEST_CASE("Player: silent, and holding still, until it plays", "[audio][player]") {
    Player player(kRate);
    CHECK(peakLevel(play(player, 0.1)) == 0.0f); // nothing loaded
    const Song s = song(2, 60);
    player.load(s, Sequence(s));
    CHECK(peakLevel(play(player, 0.5)) == 0.0f);
    CHECK_FALSE(player.isPlaying());
    CHECK(player.position() == 0.0);
    CHECK_THAT(player.duration(), WithinAbs(4.0, 1e-9));
}

TEST_CASE("Player: plays what the offline renderer renders", "[audio][player]") {
    const Song s = song(2, 60);
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.0});
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> offline;
    for (std::size_t i = 0; i < stereo.size(); i += 2) {
        offline.push_back(stereo[i]);
    }

    Player player(kRate, 256); // blocks longer than the mixing buffers are split
    player.load(s, sequence);
    player.play();
    const std::vector<float> live = play(player, 4.0, 1000);
    CHECK(live == offline);
    CHECK_FALSE(player.isPlaying()); // the end of the song
    CHECK_THAT(player.position(), WithinAbs(4.0, kFrame));
}

TEST_CASE("Player: plays the track mix as the offline renderer does", "[audio][player][mix]") {
    Song s = song(2, 60);
    s.track(0).setMix(TrackMix{.volume = 0.6, .pan = -0.5});
    s.track(1).setMix(TrackMix{.volume = 1.0, .pan = 0.75});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.0});
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> offlineLeft;
    std::vector<float> offlineRight;
    for (std::size_t i = 0; i + 1 < stereo.size(); i += 2) {
        offlineLeft.push_back(stereo[i]);
        offlineRight.push_back(stereo[i + 1]);
    }

    Player player(kRate, 256);
    player.load(s, sequence);
    player.play();
    const auto [left, right] = playStereo(player, 4.0, 1000);
    CHECK(left == offlineLeft);
    CHECK(right == offlineRight);
    CHECK(left != right);
}

// A mixer moves faders while the song plays: the player takes the new levels
// without loading the song again, ramping over one block so nothing clicks.
TEST_CASE("Player: a mix change takes over within a block, without reloading",
          "[audio][player][mix]") {
    Song s = song(2, 60);
    Player player(kRate);
    player.load(s, Sequence(s));
    player.play();
    const auto [before, beforeRight] = playStereo(player, 0.5);
    REQUIRE(peakLevel(between(before, 0.4, 0.5)) > 0.0f);

    Song muted = s;
    muted.track(0).setMix(TrackMix{.mute = true});
    muted.track(1).setMix(TrackMix{.mute = true});
    player.updateMix(muted);
    const auto [ramp, rampRight] = playStereo(player, 480 * kFrame);
    CHECK(std::abs(ramp.front()) > 0.0f); // still almost at the old level
    CHECK(ramp.back() == 0.0f);
    const auto [silent, silentRight] = playStereo(player, 0.5);
    CHECK(peakLevel(silent) == 0.0f);
    CHECK(peakLevel(silentRight) == 0.0f);
    CHECK(player.isPlaying());
    CHECK_THAT(player.position(), WithinAbs(1.0 + (480 * kFrame), kFrame));

    // A song with other tracks is not the loaded one: ignored.
    Song other = muted;
    other.addTrack(Track("Organ", Instrument{.kind = InstrumentKind::Keyboard}, {Staff{}}));
    other.track(0).setMix(TrackMix{});
    player.updateMix(other);
    CHECK(peakLevel(playStereo(player, 0.2).first) == 0.0f);

    // Hard left: the right channel goes quiet, the left plays on.
    Song left = s;
    left.track(0).setMix(TrackMix{.pan = -1.0});
    left.track(1).setMix(TrackMix{.pan = -1.0});
    player.updateMix(left);
    (void)playStereo(player, 480 * kFrame);
    const auto [loud, quiet] = playStereo(player, 0.5);
    CHECK(peakLevel(loud) > 0.0f);
    CHECK(peakLevel(quiet) == 0.0f);
}

// While a fader moves, the mixer passes the mixes alone, so the song is not
// copied for every step of the drag.
TEST_CASE("Player: a mix change from the mixes alone sounds as one from the song",
          "[audio][player][mix]") {
    const Song s = song(2, 60);
    Song soloed = s;
    soloed.track(0).setMix(TrackMix{.volume = 0.5, .pan = 0.5});
    soloed.track(1).setMix(TrackMix{.solo = true});
    const std::vector<TrackMix> mixes{soloed.track(0).mix(), soloed.track(1).mix()};

    Player fromSong(kRate);
    fromSong.load(s, Sequence(s));
    fromSong.play();
    fromSong.updateMix(soloed);
    Player fromMixes(kRate);
    fromMixes.load(s, Sequence(s));
    fromMixes.play();
    fromMixes.updateMix(mixes);
    const auto [left, right] = playStereo(fromSong, 0.5);
    const auto [mixesLeft, mixesRight] = playStereo(fromMixes, 0.5);
    CHECK(peakLevel(left) > 0.0f);
    CHECK(left == mixesLeft);
    CHECK(right == mixesRight);

    // The solo on the second track keeps the first one quiet.
    const std::vector<TrackMix> onlyFirst{TrackMix{}, TrackMix{.mute = true}};
    fromMixes.updateMix(onlyFirst);
    const std::vector<TrackMix> soloFirst{TrackMix{.solo = true}, TrackMix{}};
    fromSong.updateMix(soloFirst);
    (void)playStereo(fromSong, 480 * kFrame);
    (void)playStereo(fromMixes, 480 * kFrame);
    CHECK(playStereo(fromSong, 0.3).first == playStereo(fromMixes, 0.3).first);

    // Mixes for another number of tracks are not the loaded song's: ignored.
    const std::vector<TrackMix> three(3, TrackMix{.mute = true});
    fromMixes.updateMix(three);
    CHECK(peakLevel(playStereo(fromMixes, 0.3).first) > 0.0f);
}

TEST_CASE("Player: a pause holds the position and lets the notes ring out", "[audio][player]") {
    const Song s = song(2, 60);
    Player player(kRate);
    player.load(s, Sequence(s));
    player.play();
    CHECK(peakLevel(play(player, 0.3)) > 0.02f);
    player.pause();
    const std::vector<float> paused = play(player, 2.0);
    CHECK_THAT(player.position(), WithinAbs(0.3, kFrame));
    CHECK(peakLevel(between(paused, 0.0, 0.02)) > 0.0f); // still ringing
    CHECK(peakLevel(between(paused, 1.9, 2.0)) == 0.0f); // rung out

    player.play();
    CHECK(peakLevel(play(player, 0.3)) > 0.02f); // the organ's next note at 0.5 s
    CHECK_THAT(player.position(), WithinAbs(0.6, kFrame));
}

TEST_CASE("Player: a seek goes on from there without striking earlier notes", "[audio][player]") {
    const Song s = song(2, 60, false); // notes at 0 s and 2 s only
    Player player(kRate);
    player.load(s, Sequence(s));
    player.play();
    static_cast<void>(play(player, 0.2));
    player.seek(1.0);
    CHECK_THAT(player.position(), WithinAbs(1.0, kFrame)); // before the audio thread takes it
    const std::vector<float> after = play(player, 1.5);
    CHECK(peakLevel(between(after, 0.0, 0.95)) == 0.0f); // the notes at 0 s are cut
    CHECK(peakLevel(between(after, 1.0, 1.5)) > 0.02f);  // the notes at 2 s
    CHECK_THAT(player.position(), WithinAbs(2.5, kFrame));

    player.seek(-3.0); // clamped to the song
    CHECK(player.position() == 0.0);
    player.seek(99.0);
    CHECK_THAT(player.position(), WithinAbs(4.0, kFrame));
}

TEST_CASE("Player: a note played before its bar line is heard when its measure starts playback",
          "[audio][player][timing]") {
    Song s = heldNote(); // two seconds each measure
    std::swap(s.track(0).staff(0).measure(0).voices[0].beats,
              s.track(0).staff(0).measure(1).voices[0].beats);
    s.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.timing.startOffset = -20;
    const Sequence sequence(s);
    REQUIRE(sequence.notes().size() == 1);
    REQUIRE(sequence.notes()[0].start < 2.0);
    Player player(kRate);
    player.load(s, sequence);

    SECTION("a seek there") {
        player.seek(2.0);
        player.play();
        CHECK(peakLevel(play(player, 0.2)) > 0.02f);
    }
    SECTION("every pass of a loop there") {
        player.setLoop(2.0, 2.5);
        player.seek(2.0);
        player.play();
        const std::vector<float> passes = play(player, 1.5);
        for (const double pass : {0.0, 0.5, 1.0}) {
            CHECK(peakLevel(between(passes, pass + 0.1, pass + 0.4)) > 0.02f);
        }
    }
    SECTION("not at the end of a loop of the measure before") {
        player.setLoop(0.0, 2.0);
        player.play();
        CHECK(peakLevel(play(player, 4.5)) == 0.0f);
    }
    SECTION("not one within the measure") {
        player.seek(2.5);
        player.play();
        CHECK(peakLevel(play(player, 0.5)) == 0.0f);
    }
    SECTION("a muted track holds it, and strikes it when it is heard again") {
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        player.load(muted, sequence);
        player.seek(2.0);
        player.play();
        CHECK(peakLevel(play(player, 0.2)) == 0.0f);
        player.updateMix(s);
        CHECK(peakLevel(play(player, 0.2)) > 0.02f);
    }
    SECTION("an exported range has it, and the one before it has not") {
        const auto rendered = [&](double from, double to) {
            OfflineRenderer renderer(s, sequence, {.tail = 0.5, .range = std::pair{from, to}});
            return peakLevel(renderer.renderRest());
        };
        CHECK(rendered(2.0, 3.0) > 0.02f);
        CHECK(rendered(0.0, 2.0) == 0.0f);
    }
}

TEST_CASE("Player: after the end, play starts again from the start", "[audio][player]") {
    const Song s = song(1, 60);
    Player player(kRate);
    player.load(s, Sequence(s));
    player.play();
    static_cast<void>(play(player, 2.5));
    CHECK_FALSE(player.isPlaying());
    CHECK_THAT(player.position(), WithinAbs(2.0, kFrame));
    player.play();
    CHECK(player.isPlaying());
    static_cast<void>(play(player, 0.5));
    CHECK_THAT(player.position(), WithinAbs(0.5, kFrame));
}

TEST_CASE("Player: a song loaded while playing takes over at the same position",
          "[audio][player]") {
    const Song first = song(4, 60);
    Song second = song(4, 60);
    for (std::size_t t = 0; t < 2; ++t) {
        for (std::size_t m = 0; m < 4; ++m) {
            second.track(t).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Whole)};
        }
    }
    Player player(kRate);
    player.load(first, Sequence(first));
    player.play();
    CHECK(peakLevel(play(player, 1.0)) > 0.02f);
    player.load(second, Sequence(second)); // the same length, all rests
    const std::vector<float> after = play(player, 1.0);
    CHECK(player.isPlaying());
    CHECK_THAT(player.position(), WithinAbs(2.0, kFrame));
    CHECK(peakLevel(after) == 0.0f);
    player.tidy();
}

TEST_CASE("Player: control calls from another thread while the audio thread renders",
          "[audio][player]") {
    const Song a = song(8, 60);
    const Song b = song(8, 64);
    const Sequence sa(a);
    const Sequence sb(b);
    Player player(kRate, 512);
    player.load(a, sa);
    std::atomic<bool> done{false};
    std::thread audio([&] {
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (!done.load()) {
            player.render(left, right);
        }
    });
    for (int i = 0; i < 200; ++i) {
        player.load(i % 2 == 0 ? b : a, i % 2 == 0 ? sb : sa);
        player.play();
        player.seek(static_cast<double>(i % 16));
        if (i % 3 == 0) {
            player.pause();
        }
        static_cast<void>(player.position());
        player.tidy();
    }
    done.store(true);
    audio.join();
    player.tidy();
    CHECK(player.position() <= player.duration());
}

// position() is read by the control thread while the audio thread takes a
// seek: once asked for, the seek is the position, never the one before it.
TEST_CASE("Player: after a seek, the position never reads from before it", "[audio][player]") {
    const Song a = song(8, 60); // 16 seconds
    const Sequence sa(a);
    Player player(kRate, 64);
    player.load(a, sa);
    player.play();
    std::atomic<bool> done{false};
    // Blocks left to render until the next seek, over a second of song: with the
    // control thread held up by the system, more would really play past 12 s.
    std::atomic<int> blocks{0};
    std::thread audio([&] {
        std::vector<float> left(64);
        std::vector<float> right(64);
        while (!done.load()) {
            if (blocks.load() > 0) {
                blocks.fetch_sub(1);
                player.render(left, right);
            }
        }
    });
    int stale = 0;
    for (int i = 0; i < 4000 && stale == 0; ++i) {
        // Forward to 12 s, the position must not be below it; back to 2 s, it
        // must not be the 12 s and more from before.
        const bool forward = i % 2 == 0;
        blocks.store(1000);
        player.seek(forward ? 12.0 : 2.0);
        for (int read = 0; read < 200; ++read) {
            const double position = player.position();
            if (forward ? position < 12.0 : position >= 12.0) {
                ++stale;
                break;
            }
        }
    }
    done.store(true);
    audio.join();
    CHECK(stale == 0);
}

TEST_CASE("Player: prepared handovers, mix updates and trainer loops with a live audio thread",
          "[audio][player][handover]") {
    const Song a = song(8, 60);
    const Song b = song(8, 64);
    const Sequence sa(a);
    const Sequence sb(b);
    const Sequence half(a, {.speed = 0.5});
    Player player(kRate, 256);
    player.load(a, sa);
    player.setLoop(0.2, 0.5);
    player.play();

    std::atomic<bool> done{false};
    std::thread audio([&] {
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (!done.load(std::memory_order_acquire)) {
            player.render(left, right);
        }
    });

    const std::vector<TrackMix> muted{TrackMix{.mute = true}, TrackMix{}};
    const std::vector<TrackMix> normal{TrackMix{}, TrackMix{}};
    for (int i = 0; i < 60; ++i) {
        auto prepare = player.preparer();
        std::optional<ghostnote::audio::PreparedSong> prepared;
        std::thread worker([&] {
            prepared.emplace(
                prepare(i % 2 == 0 ? b : a, i % 3 == 0 ? half : (i % 2 == 0 ? sb : sa)));
        });
        worker.join();
        REQUIRE(prepared.has_value());
        if (i % 4 == 0) {
            CHECK(player.publishAtLoop(std::move(*prepared), 0.2, 0.5));
            static_cast<void>(player.atLoop());
            static_cast<void>(player.loopPasses());
        } else {
            CHECK(player.publish(std::move(*prepared)));
        }
        player.updateMix(i % 2 == 0 ? muted : normal);
        player.updateMix(i % 2 == 0 ? b : a);
        player.tidy();
    }
    static_cast<void>(player.dropAtLoop());
    done.store(true, std::memory_order_release);
    audio.join();
    player.tidy();
    CHECK(player.position() <= player.duration());
}

// The metronome (ADR-0024) plays live as offline. The mix applies to the
// song's tracks only: muting them all leaves the clicks.
TEST_CASE("Player: plays the metronome, which the track mix leaves alone",
          "[audio][player][practice]") {
    const Song s = song(1, 60);
    const Sequence sequence(s, {.metronome = true});
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.0});
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> offline;
    for (std::size_t i = 0; i < stereo.size(); i += 2) {
        offline.push_back(stereo[i]);
    }

    Player player(kRate, 256);
    player.load(s, sequence);
    player.play();
    CHECK(play(player, 2.0, 1000) == offline);

    Song muted = s;
    muted.track(0).setMix(TrackMix{.mute = true});
    muted.track(1).setMix(TrackMix{.mute = true});
    player.load(s, sequence);
    player.updateMix(muted);
    player.seek(0.0);
    player.play();
    const std::vector<float> clicks = play(player, 1.5);
    CHECK(peakLevel(between(clicks, 0.4, 0.49)) == 0.0f);
    CHECK(peakLevel(between(clicks, 1.0, 1.05)) > 0.01f); // the third beat's click

    // The same from the mixes alone, as a moving fader gives them.
    const std::vector<TrackMix> mutedMixes(s.trackCount(), TrackMix{.mute = true});
    player.load(s, sequence);
    player.updateMix(mutedMixes);
    player.seek(0.0);
    player.play();
    const std::vector<float> previewed = play(player, 1.5);
    CHECK(peakLevel(between(previewed, 0.4, 0.49)) == 0.0f);
    CHECK(peakLevel(between(previewed, 1.0, 1.05)) > 0.01f);
}

// A count-in (ADR-0024): clicks first, holding the position, then the song as
// if it had started then.
TEST_CASE("Player: a count-in clicks before the song starts", "[audio][player][practice]") {
    const Song s = song(1, 60);
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, {.sampleRate = kRate, .tail = 0.0});
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> offline;
    for (std::size_t i = 0; i < stereo.size(); i += 2) {
        offline.push_back(stereo[i]);
    }

    Player player(kRate, 256);
    player.load(s, sequence);
    player.play({.clicks = 4, .interval = 0.25});
    CHECK(player.isCountingIn());
    const std::vector<float> clicks = play(player, 0.5);
    CHECK(player.isPlaying());
    CHECK(player.isCountingIn());
    CHECK(player.position() == 0.0);
    CHECK(peakLevel(between(clicks, 0.0, 0.05)) > 0.01f);  // the first click
    CHECK(peakLevel(between(clicks, 0.2, 0.25)) < 0.001f); // over before the next
    CHECK(peakLevel(between(clicks, 0.25, 0.3)) > 0.01f);  // the second

    const std::vector<float> rest = play(player, 1.5);
    CHECK_FALSE(player.isCountingIn());
    CHECK_THAT(player.position(), WithinAbs(1.0, kFrame));
    // Once the last click has died away, the song plays as without a count-in.
    const auto live = between(rest, 0.9, 1.5); // 0.4 to 1 s into the song
    const auto alone = between(offline, 0.4, 1.0);
    CHECK(std::vector<float>(live.begin(), live.end()) ==
          std::vector<float>(alone.begin(), alone.end()));

    SECTION("each measure of a longer one starts with the high click") {
        const auto counted = [&](int perMeasure) {
            Player other(kRate, 256);
            other.load(s, sequence);
            other.play({.clicks = 4, .interval = 0.25, .perMeasure = perMeasure});
            return play(other, 1.0);
        };
        const std::vector<float> once = counted(0);
        const std::vector<float> twice = counted(2);
        const auto same = [&](double from, double to) {
            const auto a = between(once, from, to);
            const auto b = between(twice, from, to);
            return std::equal(a.begin(), a.end(), b.begin(), b.end());
        };
        CHECK(same(0.0, 0.5));
        CHECK_FALSE(same(0.5, 0.75)); // the third click opens the second measure
    }
    SECTION("the clicks are as loud as asked, the song as it was") {
        Player quiet(kRate, 256);
        quiet.load(s, sequence);
        quiet.setClickGain(0.5);
        quiet.play({.clicks = 4, .interval = 0.25});
        const std::vector<float> softer = play(quiet, 2.0);
        // Past the first block, which comes down to it from where it was.
        CHECK_THAT(
            peakLevel(between(softer, 0.25, 0.3)),
            WithinAbs(0.5 * static_cast<double>(peakLevel(between(clicks, 0.25, 0.3))), 1e-3));
        const auto song = between(softer, 1.4, 2.0);
        const auto alike = between(offline, 0.4, 1.0);
        CHECK(std::vector<float>(song.begin(), song.end()) ==
              std::vector<float>(alike.begin(), alike.end()));
        quiet.setClickGain(0.0);
        quiet.pause();
        static_cast<void>(play(quiet, 0.5)); // what still rings
        quiet.seek(0.0);
        quiet.play({.clicks = 4, .interval = 0.25});
        static_cast<void>(play(quiet, 0.2));
        CHECK(peakLevel(play(quiet, 0.5)) == 0.0f);
    }
    SECTION("a pause ends the count-in; play starts a new one") {
        player.pause();
        static_cast<void>(play(player, 0.1));
        player.play({.clicks = 2, .interval = 0.5});
        static_cast<void>(play(player, 0.5));
        player.pause();
        static_cast<void>(play(player, 0.1));
        CHECK_FALSE(player.isCountingIn());
        CHECK_THAT(player.position(), WithinAbs(1.0, kFrame));
        player.play();
        static_cast<void>(play(player, 0.5));
        CHECK_THAT(player.position(), WithinAbs(1.5, kFrame)); // no count-in asked for
    }
}

TEST_CASE("Player: restarting between callbacks starts the count-in",
          "[audio][player][practice][handover]") {
    const Song s = song(2, 60);
    Player player(kRate);
    player.load(s, Sequence(s));
    player.play();
    static_cast<void>(play(player, 0.5));
    const double position = player.position();

    player.pause();
    player.play({.clicks = 2, .interval = 0.25});
    const auto clicks = play(player, 0.25);
    CHECK(player.isCountingIn());
    CHECK(player.position() == position);
    CHECK(peakLevel(clicks) > 0.01f);

    static_cast<void>(play(player, 0.5));
    CHECK_FALSE(player.isCountingIn());
    CHECK_THAT(player.position(), WithinAbs(position + 0.25, kFrame));
}

// An A-B loop (ADR-0024): playback that reaches B goes on from A, until the
// loop is cleared.
TEST_CASE("Player: an A-B loop plays its passage again and again", "[audio][player][practice]") {
    const Song s = song(2, 60); // 4 s, the organ on every beat
    Player player(kRate);
    player.load(s, Sequence(s));
    player.setLoop(1.0, 2.0);
    player.play();
    double latest = 0.0;
    for (int i = 0; i < 35; ++i) { // 3.5 s: 0 to 2, 1 to 2, 1 to 1.5
        static_cast<void>(play(player, 0.1));
        latest = std::max(latest, player.position());
    }
    CHECK(player.isPlaying());
    CHECK(latest <= 2.0 + kFrame);
    CHECK_THAT(player.position(), WithinAbs(1.5, kFrame));

    SECTION("the passage starts again with its own notes") {
        player.seek(1.95);
        const std::vector<float> jump = play(player, 0.1);
        CHECK(peakLevel(between(jump, 0.05, 0.1)) > 0.02f); // the note at A, struck
        CHECK_THAT(player.position(), WithinAbs(1.05, kFrame));
    }
    SECTION("from after B, playback runs to the end") {
        player.seek(2.5);
        static_cast<void>(play(player, 2.0));
        CHECK_FALSE(player.isPlaying());
        CHECK_THAT(player.position(), WithinAbs(4.0, kFrame));
    }
    SECTION("a B past the end loops at the end") {
        player.setLoop(3.0, 99.0);
        player.seek(3.5);
        static_cast<void>(play(player, 1.0));
        CHECK(player.isPlaying());
        CHECK_THAT(player.position(), WithinAbs(3.5, kFrame));
    }
    SECTION("an empty loop is no loop") {
        player.setLoop(2.0, 2.0);
        static_cast<void>(play(player, 3.0));
        CHECK_FALSE(player.isPlaying());
        CHECK_THAT(player.position(), WithinAbs(4.0, kFrame));
    }
}

// The effects start from nothing where the loop goes back (ADR-0342), on that
// frame and not on the edge of the block around it.
TEST_CASE("Player: a loop plays the same whatever the blocks, through a delay, a send and a "
          "limiter",
          "[audio][player][practice][effects]") {
    Song s = song(1, 60);
    s.appendMeasures(1);
    s.setStartTempo(Tempo(111)); // B off the edges of the blocks
    s.track(0).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Half),
                                                      beat(NoteValue::Half, {48, 55, 60})};
    s.track(1).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Whole)};

    SECTION("dry") {}
    SECTION("a delay on the track") {
        s.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Delay)});
    }
    SECTION("a delay send") {
        s.track(0).setSends({.reverb = 0.0, .delay = 0.7});
        s.setEffects(ChainPlace::ofBus(Bus::Delay), {Effect::of(EffectKind::Delay)});
    }
    SECTION("a limiter on the master") {
        s.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
    }

    const Sequence sequence(s);
    const double pass = sequence.duration() / 2.0;
    const auto looped = [&](std::size_t block, double from, double to) {
        Player player(kRate);
        player.load(s, sequence);
        player.setLoop(from, to);
        player.seek(from);
        player.play();
        return playStereo(player, 3.0 * pass, block).first;
    };
    const std::vector<float> loop = looped(480, 0.0, pass);
    CHECK(std::ranges::equal(looped(1024, 0.0, pass), loop));
    CHECK(std::ranges::equal(looped(4096, 0.0, pass), loop));
    CHECK(peakLevel(between(loop, 0.6 * pass, 0.9 * pass)) > 0.02f);
    // Every pass starts with a rest: nothing of the one before is in it.
    CHECK(peakLevel(between(loop, pass + (2 * kFrame), 1.49 * pass)) == 0.0f);
    CHECK(peakLevel(between(loop, (2.0 * pass) + (2 * kFrame), 2.49 * pass)) == 0.0f);

    // Several passes in one block.
    const double from = 0.6 * pass;
    CHECK(std::ranges::equal(looped(4096, from, from + 0.01), looped(100, from, from + 0.01)));
}

TEST_CASE("Player: one made at a device's new sample rate takes over the place in the music",
          "[audio][player]") {
    // A device that restarts at another rate (headphones plugged in, Bluetooth
    // switching profiles) needs a player made at that rate: it goes on from
    // where the old one was, with its loop, playing or paused as it was.
    constexpr double kNewRate = 44100.0;
    const auto playAtNewRate = [](Player& player, double seconds) {
        const auto frames = static_cast<std::size_t>(std::lround(seconds * kNewRate));
        std::vector<float> left(frames);
        std::vector<float> right(frames);
        for (std::size_t done = 0; done < frames; done += 441) {
            const std::size_t n = std::min<std::size_t>(441, frames - done);
            player.render(std::span<float>(left).subspan(done, n),
                          std::span<float>(right).subspan(done, n));
        }
        return left;
    };
    const Song s = song(2, 60); // 4 s, the organ on every beat
    const Sequence sequence(s);
    Player before(kRate);
    before.load(s, sequence);
    before.setLoop(1.0, 2.0);
    before.play();
    static_cast<void>(play(before, 1.25));
    REQUIRE_THAT(before.position(), WithinAbs(1.25, kFrame));

    Player after(kNewRate);
    after.load(s, sequence);
    SECTION("playing") {
        after.takeOver(before);
        CHECK(after.isPlaying());
        CHECK_THAT(after.position(), WithinAbs(1.25, 1.0 / kNewRate));
        // 1 s more: on to B at 2 s, then from A at 1 s again.
        CHECK(peakLevel(playAtNewRate(after, 1.0)) > 0.02f);
        CHECK(after.isPlaying());
        CHECK_THAT(after.position(), WithinAbs(1.25, 1.0 / kNewRate));
    }
    SECTION("paused") {
        before.pause();
        after.takeOver(before);
        CHECK_FALSE(after.isPlaying());
        CHECK(peakLevel(playAtNewRate(after, 0.5)) == 0.0f);
        CHECK_THAT(after.position(), WithinAbs(1.25, 1.0 / kNewRate));
    }
    SECTION("without a loop") {
        before.setLoop(0.0, 0.0);
        after.setLoop(1.0, 2.0); // its own loop goes too
        after.takeOver(before);
        static_cast<void>(playAtNewRate(after, 1.0));
        CHECK_THAT(after.position(), WithinAbs(2.25, 1.0 / kNewRate));
    }
}

TEST_CASE("Player: without a song there is nothing to count in to", "[audio][player][practice]") {
    Player player(kRate);
    player.play({.clicks = 4, .interval = 0.25});
    CHECK(peakLevel(play(player, 0.1)) == 0.0f);
    CHECK_FALSE(player.isCountingIn());
}

TEST_CASE("Player: a song prepared on another thread plays as one loaded", "[audio][player]") {
    const Song played = song(2, 60);
    const Sequence sequence(played);
    Player loaded(kRate);
    loaded.load(played, sequence);
    Player published(kRate);
    // What preparing needs is taken on the control thread; the work runs on
    // another one, as the app's worker does (ADR-0112).
    const auto prepare = published.preparer();
    std::optional<ghostnote::audio::PreparedSong> prepared;
    std::thread worker([&] { prepared.emplace(prepare(played, sequence)); });
    worker.join();
    REQUIRE(prepared.has_value());
    CHECK(published.publish(std::move(*prepared)));
    CHECK(published.duration() == loaded.duration());
    loaded.play();
    published.play();
    CHECK(play(published, 1.0) == play(loaded, 1.0));
}

TEST_CASE("Player: a shorter song published goes on from where it is told", "[audio][player]") {
    // At half the tempo 14 s is 7 s, and past the end.
    const Song fast = song(4, 60);
    Song slow = fast;
    slow.setStartTempo(Tempo(60));
    const Sequence before(slow);
    const Sequence after(fast);
    REQUIRE(before.duration() > 14.0);
    REQUIRE(after.duration() < 14.0);
    for (const bool told : {true, false}) {
        INFO("told " << told);
        Player player(kRate);
        player.load(slow, before);
        player.seek(14.0);
        player.play();
        play(player, 0.01);
        CHECK(player.publish(player.preparer()(fast, after),
                             told ? std::optional(7.0) : std::nullopt));
        if (told) {
            CHECK(player.position() == 7.0);
        }
        play(player, 0.5);
        CHECK(player.isPlaying() == told); // else it has ended
        if (told) {
            CHECK(std::abs(player.position() - 7.5) < 1e-3);
        }
    }
}

TEST_CASE("Player: a song prepared for another sample rate is not published", "[audio][player]") {
    const Song played = song(1, 60);
    const Sequence sequence(played);
    Player other(kRate * 2);
    Player player(kRate);
    CHECK_FALSE(player.publish(other.preparer()(played, sequence)));
    CHECK(player.duration() == 0.0);
}

// ADR-0191: the player follows a track's mix changes from its fader, and a
// fader moved while it plays still sets the level before the first change.
TEST_CASE("Player: a track's mix changes move its level as it plays", "[audio][player][mix]") {
    using ghostnote::core::MixParameter;
    Song s = song(3, 60);
    s.setMixChanges(0, {{.measure = 1, .parameter = MixParameter::Volume, .value = 0.0}});
    s.setMixChanges(1, {{.measure = 1, .parameter = MixParameter::Volume, .value = 0.0}});
    Player player(kRate, 256);
    player.load(s, Sequence(s));
    player.play();
    const std::vector<float> played = play(player, 4.0);
    CHECK(peakLevel(between(played, 0.0, 1.9)) > 0.0f);
    CHECK(peakLevel(between(played, 2.02, 4.0)) == 0.0f); // silent a block after the change

    // A seek back before the change plays at the fader again.
    player.seek(0.5);
    CHECK(peakLevel(play(player, 0.5)) > 0.0f);
    // Muting the tracks silences them before the change too.
    Song muted = s;
    muted.track(0).setMix(TrackMix{.mute = true});
    muted.track(1).setMix(TrackMix{.mute = true});
    player.updateMix(muted);
    (void)play(player, 480 * kFrame);
    CHECK(peakLevel(play(player, 0.3)) == 0.0f);
}

// ADR-0195: the speed trainer hands the song of the loop's next pass over
// while the pass under way plays; the audio thread takes it as it goes back.
TEST_CASE("Player: a song handed over for the loop's next pass plays from where that pass starts",
          "[audio][player][practice][trainer]") {
    const Song s = song(2, 60); // 4 s at full speed, the organ on every beat
    const Sequence full(s);
    const Sequence half(s, {.speed = 0.5}); // 8 s
    Player player(kRate);
    player.load(s, full);
    // B off the edges of the blocks of 480 frames, so that the pass starts
    // inside one.
    player.setLoop(1.0, 1.995);
    player.play();
    static_cast<void>(play(player, 1.2));
    const std::uint64_t passes = player.loopPasses();

    SECTION("the pass under way ends in its own song, the next one plays the new one") {
        REQUIRE(player.publishAtLoop(player.preparer()(s, half), 2.0, 3.99));
        CHECK(player.atLoop() == Player::AtLoop::Waiting);
        static_cast<void>(play(player, 0.79));
        CHECK(player.atLoop() == Player::AtLoop::Waiting);
        CHECK(player.loopPasses() == passes);
        CHECK_THAT(player.position(), WithinAbs(1.99, kFrame));
        CHECK_THAT(player.duration(), WithinAbs(4.0, kFrame));

        const std::vector<float> turn = play(player, 0.1);
        CHECK(peakLevel(between(turn, 0.0, 0.005)) > 0.02f);  // the pass's last note to its end
        CHECK(peakLevel(between(turn, 0.006, 0.05)) > 0.02f); // the note at the new A, struck
        CHECK(player.atLoop() == Player::AtLoop::Taken);
        CHECK(player.atLoop() == Player::AtLoop::None);
        CHECK(player.loopPasses() == passes + 1);
        CHECK_THAT(player.duration(), WithinAbs(8.0, kFrame));
        CHECK_THAT(player.position(), WithinAbs(2.095, kFrame));

        // The new pass sounds as the new song played from its A does.
        Player alone(kRate);
        alone.load(s, half);
        alone.seek(2.0);
        alone.play();
        const std::vector<float> fresh = play(alone, 0.095);
        CHECK(std::ranges::equal(between(turn, 0.005, 0.1), fresh));

        // It loops in the new song: half as fast, from 2 to 3.99 s.
        player.tidy();
        static_cast<void>(play(player, 2.0));
        CHECK(player.loopPasses() == passes + 2);
        CHECK_THAT(player.position(), WithinAbs(2.105, kFrame));
    }
    SECTION("one dropped never plays") {
        REQUIRE(player.publishAtLoop(player.preparer()(s, half), 2.0, 3.99));
        CHECK(player.dropAtLoop() == Player::AtLoop::None);
        static_cast<void>(play(player, 0.9));
        CHECK(player.loopPasses() == passes + 1);
        CHECK_THAT(player.position(), WithinAbs(1.105, kFrame));
        CHECK_THAT(player.duration(), WithinAbs(4.0, kFrame));
    }
    SECTION("one taken before it is dropped is told") {
        REQUIRE(player.publishAtLoop(player.preparer()(s, half), 2.0, 3.99));
        static_cast<void>(play(player, 0.9));
        CHECK(player.dropAtLoop() == Player::AtLoop::Taken);
        CHECK(player.atLoop() == Player::AtLoop::None);
        CHECK_THAT(player.duration(), WithinAbs(8.0, kFrame));
    }
    SECTION("a song published drops it") {
        REQUIRE(player.publishAtLoop(player.preparer()(s, half), 2.0, 3.99));
        player.load(s, full);
        CHECK(player.atLoop() == Player::AtLoop::None);
        static_cast<void>(play(player, 0.9));
        CHECK_THAT(player.position(), WithinAbs(1.105, kFrame));
    }
    SECTION("a second one replaces the first") {
        const Sequence slower(s, {.speed = 0.8}); // 5 s
        REQUIRE(player.publishAtLoop(player.preparer()(s, half), 2.0, 3.99));
        REQUIRE(player.publishAtLoop(player.preparer()(s, slower), 1.25, 2.49));
        static_cast<void>(play(player, 0.9));
        CHECK(player.atLoop() == Player::AtLoop::Taken);
        CHECK_THAT(player.duration(), WithinAbs(5.0, kFrame));
        CHECK_THAT(player.position(), WithinAbs(1.355, kFrame));
    }
    SECTION("not one for another sample rate, nor an empty loop") {
        Player other(kRate * 2);
        CHECK_FALSE(player.publishAtLoop(other.preparer()(s, half), 2.0, 3.99));
        CHECK_FALSE(player.publishAtLoop(player.preparer()(s, half), 3.0, 3.0));
        CHECK_FALSE(player.publishAtLoop(player.preparer()(s, half), 9.0, 12.0));
        CHECK(player.atLoop() == Player::AtLoop::None);
    }
}

TEST_CASE("Player: tidying a trainer handover leaves its mix targets live",
          "[audio][player][practice][handover]") {
    Song s = song(2, 60);
    const Sequence full(s);
    const Sequence half(s, {.speed = 0.5});
    Player player(kRate);
    player.load(s, full);
    player.setLoop(0.5, 1.0);
    player.seek(0.9);
    player.play();
    static_cast<void>(play(player, 0.05));
    REQUIRE(player.publishAtLoop(player.preparer()(s, half), 1.0, 2.0));
    static_cast<void>(play(player, 0.1));

    player.tidy();
    s.track(0).setMix(TrackMix{.mute = true});
    s.track(1).setMix(TrackMix{.mute = true});
    player.updateMix(s);
    CHECK_THAT(player.duration(), WithinAbs(8.0, kFrame));
    CHECK(player.atLoop() == Player::AtLoop::Taken);
    static_cast<void>(play(player, 0.01)); // faders ramp to silence
    CHECK(peakLevel(play(player, 0.1)) == 0.0f);
}

TEST_CASE("Player: clearing the loop during a trainer handover wins",
          "[audio][player][practice][handover]") {
    const Song s = song(2, 60);
    const Sequence full(s);
    const Sequence half(s, {.speed = 0.5});
    auto bank = std::make_shared<ghostnote::audio::test::CountingBank>();
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(s, full);
    player.setLoop(0.5, 1.0);
    player.seek(0.9);
    player.play();
    static_cast<void>(play(player, 0.05));
    REQUIRE(player.publishAtLoop(player.preparer()(s, half), 1.0, 2.0));

    // Interleave control calls when the old sounds are reset at the boundary.
    bool cleared = false;
    bank->onReset = [&] {
        if (!cleared && player.atLoop() == Player::AtLoop::Taken) {
            player.setLoop(0.0, 0.0);
            cleared = true;
        }
    };
    static_cast<void>(play(player, 1.2));

    REQUIRE(cleared);
    CHECK(player.loopPasses() == 1);
    CHECK_THAT(player.position(), WithinAbs(2.15, kFrame));
}

// ADR-0222: a track that mute or solo keeps quiet costs nothing while it stays
// quiet: from the block after its level reaches silence, its sound no longer
// runs, playing or paused.
TEST_CASE("Player: a muted or soloed-out track's sound does not run while it stays silent",
          "[audio][player][mix]") {
    const auto bank = std::make_shared<ghostnote::audio::test::CountingBank>();
    const Song s = song(2, 60); // the organ and the guitar, both playing
    Song muted = s;
    muted.track(0).setMix(TrackMix{.mute = true});
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(muted, Sequence(muted));
    player.play();
    static_cast<void>(play(player, 0.5));
    CHECK(bank->frames(kOrgan) == 0); // silent from the start
    CHECK(bank->frames(kGuitar) == 24000);

    // A solo on the organ: the guitar fades out over a block, then stops.
    Song soloed = s;
    soloed.track(0).setMix(TrackMix{.solo = true});
    player.updateMix(soloed);
    static_cast<void>(play(player, 480 * kFrame));
    const std::size_t guitar = bank->frames(kGuitar);
    CHECK(guitar == 24480);
    CHECK(peakLevel(play(player, 0.5)) > 0.02f);
    CHECK(bank->frames(kGuitar) == guitar);
    CHECK(bank->frames(kOrgan) == 24480);

    // Paused, the organ's notes ring out and the guitar's sound stays still.
    player.pause();
    static_cast<void>(play(player, 0.2));
    CHECK(bank->frames(kOrgan) > 24480);
    CHECK(bank->frames(kGuitar) == guitar);

    // Heard again, it runs again.
    player.updateMix(s);
    player.play();
    static_cast<void>(play(player, 0.1));
    CHECK(bank->frames(kGuitar) == guitar + 4800);
}

// ADR-0222: a track that sounds again strikes the notes it still holds, so a
// long note is heard to its end.
TEST_CASE("Player: a note held when its track sounds again is heard", "[audio][player][mix]") {
    const Song s = heldNote();
    Song quiet = s;
    SECTION("after a mute") {
        quiet.track(0).setMix(TrackMix{.mute = true});
    }
    SECTION("after a solo on another track") {
        quiet.track(1).setMix(TrackMix{.solo = true});
    }
    const auto bank = std::make_shared<ghostnote::audio::test::CountingBank>();
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(s, Sequence(s));
    player.play();
    const std::vector<float> before = play(player, 0.5);
    const float held = peakLevel(between(before, 0.3, 0.5));
    REQUIRE(held > 0.02f);

    player.updateMix(quiet);
    const std::size_t organ = bank->frames(kOrgan);
    const std::vector<float> silent = play(player, 0.5); // 0.5 to 1 s
    CHECK(peakLevel(between(silent, 0.01, 0.5)) == 0.0f);
    CHECK(bank->frames(kOrgan) == organ + 480); // the block it fades out in, then nothing
    player.updateMix(s);
    const std::vector<float> back = play(player, 0.5); // 1 to 1.5 s
    CHECK(peakLevel(between(back, 0.1, 0.5)) > 0.5f * held);
}

TEST_CASE("Player: a track sounding again strikes only the notes it holds, as it holds them",
          "[audio][player][mix]") {
    SECTION("a note struck while the track was muted") {
        const Song s = heldNote();
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(muted, Sequence(muted));
        player.play();
        CHECK(peakLevel(play(player, 1.0)) == 0.0f);
        player.updateMix(s);
        const std::vector<float> back = play(player, 0.5); // 1 to 1.5 s
        CHECK(peakLevel(between(back, 0.1, 0.5)) > 0.02f);
    }
    SECTION("a note that ended while the track was muted") {
        const Song s = heldNote();
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(s, Sequence(s));
        player.play();
        CHECK(peakLevel(play(player, 1.0)) > 0.02f);
        player.updateMix(muted);
        static_cast<void>(play(player, 1.5)); // past its end at 2 s
        player.updateMix(s);
        CHECK(peakLevel(play(player, 0.5)) == 0.0f);
    }
    SECTION("a note let go by a pause") {
        const Song s = heldNote();
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(muted, Sequence(muted));
        player.play();
        static_cast<void>(play(player, 0.5));
        player.pause(); // lets every note go, as for the tracks heard
        static_cast<void>(play(player, 0.5));
        player.updateMix(s);
        player.play();
        CHECK(peakLevel(play(player, 0.5)) == 0.0f);
    }
    SECTION("a note struck again as a loop goes round") {
        const Song s = heldNote();
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(muted, Sequence(muted));
        player.setLoop(0.0, 1.0); // inside the held note
        player.play();
        CHECK(peakLevel(play(player, 1.5)) == 0.0f); // round at 1 s, then 0.5 s on
        player.updateMix(s);
        const std::vector<float> back = play(player, 0.4); // 0.5 to 0.9 s of the next pass
        CHECK(peakLevel(between(back, 0.1, 0.4)) > 0.02f);
    }
    SECTION("no drum hit: struck late, it would sound off the beat") {
        Song s;
        s.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion}, {Staff{}}));
        s.appendMeasures(1);
        s.track(0).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Whole, {49})};
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(muted, Sequence(muted));
        player.play();
        static_cast<void>(play(player, 0.5)); // the crash written to last two seconds
        player.updateMix(s);
        CHECK(peakLevel(play(player, 0.5)) == 0.0f);
    }
    SECTION("a bent note, at the pitch it was bent to") {
        Song s = heldNote(57);
        s.track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.bend =
            ghostnote::core::BendCurve(
                {{.position = 0, .cents = 0}, {.position = 5, .cents = 200}});
        Song muted = s;
        muted.track(0).setMix(TrackMix{.mute = true});
        Player player(kRate);
        player.load(s, Sequence(s));
        player.play();
        static_cast<void>(play(player, 1.0)); // bent up a whole step by 0.83 s
        player.updateMix(muted);
        static_cast<void>(play(player, 0.2));
        player.updateMix(s);
        const std::vector<float> back = play(player, 0.5); // 1.2 to 1.7 s
        const double pitch = ghostnote::audio::test::pitchOf(between(back, 0.1, 0.4), kRate);
        const double expected = ghostnote::audio::test::keyFrequency(59);
        CHECK(std::abs(pitch - expected) < 0.01 * expected);
    }
}

TEST_CASE("Player: master volume scales output smoothly and is preserved across takeOver",
          "[audio][player][master]") {
    const Song s = heldNote();
    const Sequence seq(s);
    Player player(kRate);
    CHECK(player.masterVolume() == 1.0);
    player.load(s, seq);
    player.play();

    // Full volume (1.0) vs attenuated (0.5 -> 0.25x gain) vs muted (0.0).
    const std::vector<float> full = play(player, 0.2);
    const float fullPeak = peakLevel(between(full, 0.05, 0.2));
    REQUIRE(fullPeak > 0.02f);

    player.setMasterVolume(0.5);
    CHECK(player.masterVolume() == 0.5);
    static_cast<void>(play(player, 0.02)); // finish the ramp block
    const std::vector<float> half = play(player, 0.2);
    const float halfPeak = peakLevel(between(half, 0.02, 0.2));
    CHECK(halfPeak > 0.0f);
    CHECK(halfPeak < fullPeak * 0.4f);

    player.setMasterVolume(0.0);
    CHECK(player.masterVolume() == 0.0);
    static_cast<void>(play(player, 0.02));
    const std::vector<float> silent = play(player, 0.2);
    CHECK(peakLevel(between(silent, 0.02, 0.2)) == 0.0f);

    // Clamps out-of-range values and survives takeOver().
    player.setMasterVolume(1.5);
    CHECK(player.masterVolume() == 1.0);
    player.setMasterVolume(-0.2);
    CHECK(player.masterVolume() == 0.0);
    player.setMasterVolume(0.75);

    Player replacement(kRate);
    replacement.load(s, seq);
    replacement.takeOver(player);
    CHECK(replacement.masterVolume() == 0.75);
}

TEST_CASE("Player: a song that ended plays again from its start at any tempo", "[audio][player]") {
    // Eight measures at 130 last 651323.08 frames at 44.1 kHz: the end falls
    // between two frames, and the last one played comes before it.
    constexpr double kDeviceRate = 44100.0;
    Song s = song(8, 60);
    s.setStartTempo(ghostnote::core::Tempo(130.0));
    Player player(kDeviceRate);
    player.load(s, Sequence(s));
    player.seek(player.duration() - 0.1);
    player.play();
    static_cast<void>(play(player, 0.5));
    REQUIRE_FALSE(player.isPlaying());
    CHECK(player.position() == player.duration());

    player.play();
    static_cast<void>(play(player, 0.1));
    CHECK(player.isPlaying());
    CHECK(player.position() > 0.0);
    CHECK(player.position() < 0.5);
}

TEST_CASE("Player: put at the start of a measure, it is in that measure", "[audio][player]") {
    // At 130 the measures start between frames, half of them just after the
    // frame playback stands on.
    Song s = song(12, 60);
    s.setStartTempo(ghostnote::core::Tempo(130.0));
    const Sequence sequence(s);
    Player player(44100.0);
    player.load(s, sequence);
    for (std::size_t m = 0; m < sequence.measures().size(); ++m) {
        CAPTURE(m);
        const double start = sequence.measures()[m].start;
        player.seek(start);
        CHECK(player.position() == start);
        static_cast<void>(play(player, 0.01)); // the audio thread takes it
        CHECK(player.position() == start);
        CHECK(sequence.playedMeasureAt(player.position()) == m);
    }
}
