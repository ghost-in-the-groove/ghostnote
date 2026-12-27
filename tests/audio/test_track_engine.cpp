// SPDX-License-Identifier: AGPL-3.0-or-later
// The tracks playback and the offline render play (ADR-0287), made once by
// one module: which tracks get a sound, the headroom, a stem, the program in
// force where a seek or a range lands, the level along the mix changes, a
// stereo sound's right channel, the release at a range's end and the master.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/song.hpp>

#include "track_engine.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

using ghostnote::audio::Sequence;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::audio::detail::Buses;
using ghostnote::audio::detail::EngineTrack;
using ghostnote::audio::detail::EngineTracks;
using ghostnote::audio::detail::FrameEvent;
using ghostnote::audio::detail::kMetronomeLevel;
using ghostnote::audio::detail::levelOf;
using ghostnote::audio::detail::makeTracks;
using ghostnote::audio::detail::master;
using ghostnote::audio::detail::mixTrackAlong;
using ghostnote::audio::detail::SongPiece;
using ghostnote::audio::detail::SoundOf;
using ghostnote::audio::detail::TrackLevel;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;

namespace {

constexpr double kRate = 48000.0;

std::int64_t frame(double seconds) {
    return std::llround(seconds * kRate);
}

// A test sound: each note held adds 0.5 to a mono frame, or 0.25 to the left
// and 0.75 to the right of a stereo one; it lists the programs it is asked
// for and counts its releases.
class FakeSound final : public ghostnote::audio::InstrumentSound {
public:
    explicit FakeSound(bool stereo) : stereo_(stereo) {}
    void noteOn(ghostnote::audio::NoteStrike /*note*/) noexcept override { ++held_; }
    void noteOff(ghostnote::audio::NoteRef /*note*/) noexcept override {
        held_ = std::max(held_ - 1, 0);
    }
    void glide(ghostnote::audio::NoteRef /*note*/, double /*cents*/,
               double /*seconds*/) noexcept override {}
    void changeProgram(int program) noexcept override { programs.push_back(program); }
    void releaseAll() noexcept override {
        held_ = 0;
        ++releases;
    }
    void reset() noexcept override { held_ = 0; }
    void setLevel(float /*gain*/) noexcept override {}
    void render(std::span<float> out) noexcept override {
        for (float& sample : out) {
            sample += 0.5f * static_cast<float>(held_);
        }
    }
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] += 0.25f * static_cast<float>(held_);
            right[i] += 0.75f * static_cast<float>(held_);
        }
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(held_);
    }

    std::vector<int> programs;
    int releases = 0;

private:
    bool stereo_;
    int held_ = 0;
};

// Sounds that list the tracks they are made for.
SoundOf fakeSounds(std::vector<std::size_t>& asked, bool stereo = false) {
    return [&asked, stereo](std::size_t t, const Instrument& /*instrument*/,
                            const std::vector<int>& /*programs*/) -> std::shared_ptr<TrackSound> {
        asked.push_back(t);
        return std::make_shared<FakeSound>(stereo);
    };
}

FakeSound& fake(const EngineTrack& track) {
    return static_cast<FakeSound&>(*track.sound);
}

// Two measures of 4/4 at quarter = 120, four seconds: a whole note C4 in each
// on a keyboard, nothing on a second track, a whole note C2 in each on a
// bass.
Song trio() {
    Song song;
    song.addTrack(Track("Keys", Instrument{.name = "Keys", .midiProgram = 0}, {Staff{}}));
    song.addTrack(Track("Rests", Instrument{.name = "Rests", .midiProgram = 40}, {Staff{}}));
    song.addTrack(Track("Bass", Instrument{.name = "Bass", .midiProgram = 33}, {Staff{}}));
    song.appendMeasures(2);
    for (const std::size_t t : {std::size_t{0}, std::size_t{2}}) {
        for (std::size_t m = 0; m < 2; ++m) {
            song.track(t).staff(0).measure(m).voices[0].beats = {
                Beat{.duration = Duration(NoteValue::Whole),
                     .notes = {Note{.pitch = Pitch::fromMidi(t == 0 ? 60 : 36)}}}};
        }
    }
    return song;
}

// One measure of 4/4 at quarter = 120: quarter notes C4, D4, E4 and F4 on a
// keyboard of program 0, which becomes 30 an eighth in (0.25 s) and 50 on the
// third beat (1 s), where E4 starts.
Song changingSong() {
    Song song;
    song.addTrack(Track("Keys", Instrument{.name = "Keys", .midiProgram = 0}, {Staff{}}));
    song.appendMeasures(1);
    std::vector<Beat>& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    for (const int key : {60, 62, 64, 65}) {
        beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                             .notes = {Note{.pitch = Pitch::fromMidi(key)}}});
    }
    song.setMixChanges(
        0,
        {{.measure = 0, .offset = Fraction(1, 8), .parameter = MixParameter::Program, .value = 30},
         {.measure = 0,
          .offset = Fraction(1, 2),
          .parameter = MixParameter::Program,
          .value = 50}});
    return song;
}

} // namespace

TEST_CASE("Track engine: each track that plays gets its sound, the metronome comes last",
          "[audio][engine]") {
    const Song song = trio();
    const Sequence sequence(song, {.metronome = true});
    std::vector<std::size_t> asked;
    const EngineTracks made =
        makeTracks(song, sequence, {.sampleRate = kRate, .blockFrames = 64}, fakeSounds(asked));
    // The track with nothing to play gets no sound and is left out; the
    // metronome clicks on the built-in drums, after the song's tracks.
    CHECK(asked == std::vector<std::size_t>{0, 2});
    REQUIRE(made.tracks.size() == 3);
    CHECK(made.tracks[0].index == 0);
    CHECK(made.tracks[1].index == 2);
    CHECK(made.tracks[2].index == song.trackCount());
    CHECK_FALSE(made.tracks[1].metronome);
    CHECK(made.tracks[2].metronome);
    // Room for the two tracks that play, whatever their mix.
    CHECK(made.headroom == 1.0f / std::sqrt(2.0f));
    CHECK(made.endFrame == frame(sequence.duration()));
    for (const EngineTrack& track : made.tracks) {
        CHECK(track.buffer.size() == 64);
        CHECK(track.right.empty()); // mono sounds
        CHECK_FALSE(track.events.empty());
        CHECK(track.next == 0);
    }
    // The metronome's level is fixed, whatever it is given.
    CHECK(made.tracks[2].levelAt(frame(1.0), kRate, TrackMix{.volume = 0.1}, false, 0.5f) ==
          kMetronomeLevel);
}

TEST_CASE("Track engine: a stem makes its track alone, with the mix's headroom",
          "[audio][engine][stems]") {
    const Song song = trio();
    const Sequence sequence(song, {.metronome = true});
    std::vector<std::size_t> asked;
    const float mixed =
        makeTracks(song, sequence, {.sampleRate = kRate}, fakeSounds(asked)).headroom;
    asked.clear();

    const EngineTracks bass =
        makeTracks(song, sequence, {.sampleRate = kRate, .only = 2}, fakeSounds(asked));
    CHECK(asked == std::vector<std::size_t>{2});
    REQUIRE(bass.tracks.size() == 1);
    CHECK(bass.tracks[0].index == 2);
    CHECK(bass.headroom == mixed);

    asked.clear();
    const EngineTracks clicks =
        makeTracks(song, sequence, {.sampleRate = kRate, .only = sequence.metronomeTrack()},
                   fakeSounds(asked));
    CHECK(asked.empty());
    REQUIRE(clicks.tracks.size() == 1);
    CHECK(clicks.tracks[0].metronome);
}

TEST_CASE("Track engine: a seek lands on the program in force there", "[audio][engine][program]") {
    const Song keys = changingSong();
    const Sequence sequence(keys);
    std::vector<int> played;
    EngineTracks made =
        makeTracks(keys, sequence, {.sampleRate = kRate},
                   [&played](std::size_t /*t*/, const Instrument& /*instrument*/,
                             const std::vector<int>& programs) -> std::shared_ptr<TrackSound> {
                       played = programs;
                       return std::make_shared<FakeSound>(false);
                   });
    CHECK(played == std::vector<int>{0, 30, 50}); // the instrument's first
    REQUIRE(made.tracks.size() == 1);
    EngineTrack& track = made.tracks[0];

    CHECK(track.seat(0) == 0);
    // A change at the very frame is dispatched there, with the events.
    CHECK(track.seat(frame(0.25)) == 0);
    CHECK(track.seat(frame(0.25) + 1) == 30);
    CHECK(track.seat(frame(1.0)) == 30);
    CHECK(track.seat(frame(1.5)) == 50);
    CHECK(fake(track).programs == std::vector<int>{0, 0, 30, 30, 50});

    // Each time at the first event at or after the frame: C4's release, then
    // D4's attack, the change to 30 before them.
    track.seat(frame(0.5));
    REQUIRE(track.next > 0);
    REQUIRE(track.next < track.events.size());
    CHECK(track.events[track.next].frame == frame(0.5));
    CHECK(track.events[track.next - 1].frame < frame(0.5));

    // A track whose program never changes keeps its sound as it is.
    const Song song = trio();
    std::vector<std::size_t> asked;
    EngineTracks plain = makeTracks(song, Sequence(song), {.sampleRate = kRate}, fakeSounds(asked));
    CHECK_FALSE(plain.tracks.at(0).seat(frame(2.0)).has_value());
    CHECK(fake(plain.tracks.at(0)).programs.empty());
}

TEST_CASE("Track engine: a track's level follows its mix changes, its fader's until the first",
          "[audio][engine][mix]") {
    Song song = trio();
    song.track(0).setMix(TrackMix{.volume = 0.8, .pan = -0.5});
    song.setMixChanges(0, {{.measure = 1, .parameter = MixParameter::Volume, .value = 0.4}});
    const Sequence sequence(song);
    std::vector<std::size_t> asked;
    const EngineTracks made = makeTracks(song, sequence, {.sampleRate = kRate}, fakeSounds(asked));
    const EngineTrack& keys = made.tracks.at(0);
    const TrackMix fader = song.track(0).mix();

    // The second measure starts at 2 seconds.
    CHECK(keys.levelAt(frame(1.0), kRate, fader, true, made.headroom) ==
          levelOf(fader, true, made.headroom));
    TrackMix quieter = fader;
    quieter.volume = 0.4;
    CHECK(keys.levelAt(frame(3.0), kRate, fader, true, made.headroom) ==
          levelOf(quieter, true, made.headroom));
    // Kept quiet by mute or solo, it is silent all along.
    CHECK(keys.levelAt(frame(3.0), kRate, fader, false, made.headroom) ==
          TrackLevel{.left = 0.0f, .right = 0.0f});
}

TEST_CASE("Track engine: a stereo sound plays into a right channel, a range's end lets go",
          "[audio][engine][range]") {
    const Song song = trio();
    const Sequence sequence(song);
    std::vector<std::size_t> asked;
    EngineTracks made = makeTracks(song, sequence, {.sampleRate = kRate, .blockFrames = 64},
                                   fakeSounds(asked, true));
    EngineTrack& keys = made.tracks.at(0);
    REQUIRE(keys.right.size() == 64);

    // C4 struck on the first frame and let go 40 frames in, where a range
    // ends: it rings no more from there.
    std::size_t dispatched = 0;
    keys.clear(64);
    keys.play(0, 0, 64, [&dispatched](const FrameEvent& /*event*/) { ++dispatched; }, 40);
    CHECK(dispatched == 1);
    CHECK(fake(keys).releases == 1);
    const std::span<const float> left = keys.frames(0, 64);
    const std::span<const float> right = keys.rightFrames(0, 64);
    CHECK(left[0] == 0.25f);
    CHECK(right[39] == 0.75f);
    CHECK(left[40] == 0.0f);
    CHECK(right[63] == 0.0f);

    // A mono sound has no right channel; buffers fitted to a longer block grow.
    EngineTracks mono = makeTracks(song, sequence, {.sampleRate = kRate}, fakeSounds(asked, false));
    EngineTrack& bass = mono.tracks.at(1);
    CHECK(bass.buffer.empty());
    bass.fit(100);
    CHECK(bass.buffer.size() >= 100);
    CHECK(bass.right.empty());
    CHECK(bass.rightFrames(0, 100).empty());
    keys.fit(100);
    CHECK(keys.right.size() >= 100);
}

TEST_CASE("Track engine: a block opens the buses its tracks send to, silenced",
          "[audio][engine][mix]") {
    Song song = trio();
    song.track(0).setSends({.reverb = 0.5});
    const Sequence sequence(song);
    Buses buses(song, sequence, kRate, 64);
    std::array<SongPiece, 1> pieces{{{.at = 0, .count = 32, .frame = 0, .held = false}}};

    // A bus the song uses, sent to in the block: its frames, silenced.
    Buses::Sends sent = buses.open(32, {true, true});
    REQUIRE(sent[0].left.size() == 32);
    REQUIRE(sent[0].right.size() == 32);
    CHECK(std::ranges::all_of(sent[0].left, [](float sample) { return sample == 0.0f; }));
    // The delay's: no track sends to it and it holds no effect.
    CHECK(sent[1].left.empty());
    CHECK(sent[1].right.empty());
    // What is sent comes back at unity (the bus holds no effect).
    sent[0].left[5] = 0.25f;
    sent[0].right[6] = -0.25f;
    std::vector<float> left(32, 0.0f);
    std::vector<float> right(32, 0.0f);
    buses.end(left, right, pieces, false, [](Buses::Frames /*clicks*/) {});
    CHECK(left[5] == 0.25f);
    CHECK(right[6] == -0.25f);

    // Not sent to in the next block: no frames, and the last block's are not
    // sent again.
    sent = buses.open(32, {false, false});
    CHECK(sent[0].left.empty());
    std::ranges::fill(left, 0.0f);
    std::ranges::fill(right, 0.0f);
    buses.end(left, right, pieces, false, [](Buses::Frames /*clicks*/) {});
    CHECK(std::ranges::all_of(left, [](float sample) { return sample == 0.0f; }));
}

TEST_CASE("Track engine: a bus left unfed takes its values as out of silence",
          "[audio][engine][mix]") {
    // Its chain leaves the sound as it is, so it sleeps with the sound still
    // going through; the bus is then skipped, and has a mix raised.
    Song song = trio();
    song.track(0).setSends({.reverb = 0.5});
    Effect saturation = Effect::of(EffectKind::Saturation);
    saturation.values[ghostnote::core::SaturationParameter::kMix] = 0.0;
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {saturation});
    const Sequence sequence(song);
    Buses used(song, sequence, kRate, 256);
    const std::array<SongPiece, 1> pieces{{{.at = 0, .count = 256, .frame = 0, .held = false}}};
    const auto block = [&pieces](Buses& buses, bool fed) {
        const Buses::Sends sent = buses.open(256, {fed, false});
        std::ranges::fill(sent[0].left, 0.5f);
        std::ranges::fill(sent[0].right, 0.5f);
        std::vector<float> left(256, 0.0f);
        std::vector<float> right(256, 0.0f);
        buses.end(left, right, pieces, false, [](Buses::Frames /*clicks*/) {});
        return left;
    };
    static_cast<void>(block(used, true));
    static_cast<void>(block(used, false));
    saturation.values[ghostnote::core::SaturationParameter::kMix] = 100.0;
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {saturation});
    REQUIRE(used.fits(song));
    used.update(song);
    Buses fresh(song, sequence, kRate, 256);
    CHECK(block(used, true) == block(fresh, true));
}

TEST_CASE("Track engine: the end of the mix adds the clicks, then the soft limiter guards",
          "[audio][engine][mix]") {
    const Song song = trio();
    const Sequence sequence(song);
    Buses buses(song, sequence, kRate, 64);
    std::array<SongPiece, 1> pieces{{{.at = 0, .count = 64, .frame = 0, .held = false}}};
    std::vector<float> left(64, 0.0f);
    std::vector<float> right(64, 0.0f);
    left[3] = 2.0f; // a peak over full scale
    static_cast<void>(buses.open(64, {false, false}));
    buses.end(left, right, pieces, true, [](Buses::Frames clicks) {
        REQUIRE(clicks.left.size() == 64);
        clicks.left[10] += 0.5f;
        clicks.right[10] += 0.5f;
    });
    CHECK(left[3] > 0.75f); // bent by the soft limiter
    CHECK(left[3] < 1.0f);
    CHECK(left[10] == 0.5f); // on the beat: the master's chain is empty
    CHECK(right[10] == 0.5f);
}

TEST_CASE("Track engine: after a limiter on the master the clicks wait for its lookahead",
          "[audio][engine][mix]") {
    Song song = trio();
    song.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
    const Sequence sequence(song);
    constexpr std::size_t kFrames = 4096;
    Buses buses(song, sequence, kRate, kFrames);
    const std::int64_t delay = buses.latency();
    REQUIRE(delay > 0);
    REQUIRE(delay < static_cast<std::int64_t>(kFrames));
    const auto late = static_cast<std::size_t>(delay);
    std::array<SongPiece, 1> pieces{{{.at = 0, .count = kFrames, .frame = 0, .held = false}}};
    std::vector<float> left(kFrames, 0.0f);
    std::vector<float> right(kFrames, 0.0f);

    SECTION("with the master: delayed as the mix is, then held at full scale") {
        static_cast<void>(buses.open(kFrames, {false, false}));
        buses.end(left, right, pieces, true, [](Buses::Frames clicks) {
            clicks.left[0] += 2.0f; // a click over full scale
            clicks.right[0] += 0.5f;
        });
        CHECK(left[0] == 0.0f);
        CHECK(right[0] == 0.0f);
        CHECK(left[late] == 1.0f); // a guard at full scale, not the soft limiter
        CHECK(right[late] == 0.5f);
    }
    SECTION("without the master: on the beat, unguarded") {
        left[7] = 3.0f;
        static_cast<void>(buses.open(kFrames, {false, false}));
        buses.end(left, right, pieces, false, [](Buses::Frames clicks) { clicks.left[0] += 2.0f; });
        CHECK(left[0] == 2.0f);
        CHECK(left[7] == 3.0f);
    }
}

TEST_CASE("Track engine: a track mixes along its changes, held where a piece is held",
          "[audio][engine][mix]") {
    EngineTrack track;
    track.buffer.assign(8, 1.0f); // a mono sound's frames
    // Its level: the frame, until it is held.
    const auto levelAt = [](std::int64_t frame) {
        const auto level = static_cast<float>(frame) / 1000.0f;
        return TrackLevel{.left = level, .right = level};
    };
    std::array<SongPiece, 2> pieces{};
    const std::size_t made = ghostnote::audio::detail::piecesOf(1000, 8, 1004, pieces);
    REQUIRE(made == 2);
    std::vector<float> left(8, 0.0f);
    std::vector<float> right(8, 0.0f);
    mixTrackAlong(levelAt, track, std::span(pieces).first(made), {left, right});
    std::vector<float> alone(8, 0.0f);
    std::vector<float> aloneRight(8, 0.0f);
    ghostnote::audio::detail::mixAlong(levelAt, track.frames(0, 8), {}, 1000, 1004, alone,
                                       aloneRight);
    CHECK(left == alone);
    CHECK(right == aloneRight);
    CHECK(left[7] == left[4]); // held from frame 1004 on
}

TEST_CASE("Track engine: the master's chain bends the peaks and leaves the rest",
          "[audio][engine]") {
    std::vector<float> left{0.5f, -0.75f, 2.0f};
    std::vector<float> right{-1.5f, 0.1f, 0.0f};
    master(left, right);
    CHECK(left[0] == 0.5f);
    CHECK(left[1] == -0.75f);
    CHECK(left[2] > 0.75f);
    CHECK(left[2] < 1.0f);
    CHECK(right[0] < -0.75f);
    CHECK(right[0] > -1.0f);
    CHECK(right[1] == 0.1f);
    CHECK(right[2] == 0.0f);
}
