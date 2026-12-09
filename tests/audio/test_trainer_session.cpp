// SPDX-License-Identifier: AGPL-3.0-or-later
// The speed trainer's schedule and handover (ADR-0195, ADR-0404), through the
// session's interface with a driver that makes the passes when it likes.
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/speed_trainer.hpp>
#include <ghostnote/audio/trainer_session.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using Catch::Approx;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SpeedTrainer;
using ghostnote::audio::TrainerSession;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 480;

// Two measures of 4/4 at quarter = 120: 4 s at full speed.
Song twoMeasures() {
    Song result;
    result.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    result.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        auto& beats = result.track(0).staff(0).measure(m).voices[0].beats;
        for (int i = 0; i < 4; ++i) {
            Beat beat{.duration = Duration(NoteValue::Quarter)};
            beat.notes.push_back(Note{.pitch = Pitch::fromMidi(60 + i)});
            beats.push_back(beat);
        }
    }
    return result;
}

// What drives a player the way the app's transport and the CLI do: renders
// block by block, follows what the session says the player took, and asks the
// session for the next pass after each block. The passes are made when the
// test says so (answer()), or at once.
struct Driver {
    std::shared_ptr<const Song> song = std::make_shared<const Song>(twoMeasures());
    Player player{kRate, kBlock};
    std::shared_ptr<const Sequence> loaded;
    double from = 0.0;
    double to = 0.0;
    bool metronome = false;
    std::vector<TrainerSession::Request> asked; // asked for, not answered
    std::size_t requests = 0;
    int cancelled = 0;
    std::vector<int> taken; // the speeds of the passes the player took, in order
    bool answerAtOnce = false;
    std::optional<TrainerSession> session;

    // The loop 1 to 1.995 s of the song at full speed, played from its start.
    explicit Driver(SpeedTrainer trainer, bool withMetronome = false) : metronome(withMetronome) {
        const double first = ghostnote::audio::trainerSpeed(trainer, 0) / 100.0;
        loaded = std::make_shared<const Sequence>(
            *song, ghostnote::audio::SequenceOptions{.speed = first, .metronome = metronome});
        from = 1.0 / first;
        to = 1.995 / first;
        player.load(*song, *loaded);
        player.setLoop(from, to);
        player.seek(from);
        player.play();
        block(); // the first block takes the song
        startSession(trainer);
    }

    void startSession(SpeedTrainer trainer) {
        session.emplace(
            player, trainer,
            [this](TrainerSession::Request request) {
                // A new request replaces the one not answered yet, as a job lane does.
                ++requests;
                asked.clear();
                asked.push_back(std::move(request));
            },
            [this] {
                ++cancelled;
                asked.clear();
            });
    }

    [[nodiscard]] TrainerSession::Source source() const {
        return {.loaded = loaded, .song = song, .from = from, .to = to};
    }

    void answer() {
        REQUIRE_FALSE(asked.empty());
        const TrainerSession::Request request = std::move(asked.back());
        asked.pop_back();
        session->prepared(request.make(), source());
    }

    void follow() {
        player.tidy();
        if (auto pass = session->takeHandedOver()) {
            taken.push_back(pass->speed);
            loaded = pass->sequence;
            from = pass->from;
            to = pass->to;
        }
        session->prepareNext(source());
        while (answerAtOnce && !asked.empty()) {
            answer();
        }
    }

    void block() {
        std::vector<float> left(kBlock);
        std::vector<float> right(kBlock);
        player.render(left, right);
    }

    // Renders `seconds`, following after each block.
    void play(double seconds) {
        const auto blocks = static_cast<std::size_t>(seconds * kRate / kBlock);
        for (std::size_t i = 0; i < blocks; ++i) {
            block();
            follow();
        }
    }
};

} // namespace

TEST_CASE("TrainerSession: hands each pass over at the speed the trainer gives it",
          "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 25, .every = 1});
    driver.answerAtOnce = true;
    CHECK(driver.session->pass() == 1);
    driver.follow(); // asks for the second pass while the first plays
    CHECK(driver.requests == 1);
    CHECK(driver.session->waiting());
    CHECK(driver.asked.empty());

    driver.play(2.1); // the first pass at half speed is 2 s
    REQUIRE(driver.taken == std::vector{75});
    CHECK(driver.session->pass() == 2);
    // The loop is the same place in the music, 1 to 1.995 s of it.
    CHECK(driver.from == Approx(1.0 / 0.75).margin(0.01));
    CHECK(driver.to == Approx(1.995 / 0.75).margin(0.01));

    driver.play(1.4);
    REQUIRE(driver.taken == std::vector{75, 100});
    CHECK(driver.session->pass() == 3);
    CHECK(driver.from == Approx(1.0).margin(0.01));

    // At the last speed it asks for nothing more and hands nothing over.
    const std::size_t asked = driver.requests;
    driver.play(3.0);
    CHECK(driver.requests == asked);
    CHECK(driver.taken == std::vector{75, 100});
    CHECK(driver.session->pass() >= 5);
    CHECK_FALSE(driver.session->waiting());
}

TEST_CASE("TrainerSession: asks once for a pass and keeps the metronome", "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 50, .every = 1}, true);
    driver.follow();
    driver.follow();
    driver.play(0.5);
    REQUIRE(driver.requests == 1);
    CHECK(driver.session->preparing());
    CHECK(driver.asked.front().speed == 100);
    CHECK(driver.asked.front().options.speed == Approx(1.0));
    CHECK(driver.asked.front().options.metronome);
    driver.answer();
    CHECK_FALSE(driver.session->preparing());
    CHECK(driver.session->waiting());
    driver.play(0.5);
    CHECK(driver.requests == 1); // one waiting: nothing more to ask
}

TEST_CASE("TrainerSession: a late song is taken a pass behind, never ahead", "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 25, .every = 1});
    driver.follow();
    REQUIRE(driver.asked.size() == 1);
    CHECK(driver.asked.front().speed == 75);
    driver.play(2.3); // the first pass ended; the song was not made
    CHECK(driver.taken.empty());
    CHECK(driver.session->pass() == 2);
    // The pass under way is the second now: the one after is asked for, and
    // replaces the first request.
    REQUIRE(driver.asked.size() == 1);
    CHECK(driver.asked.front().speed == 100);
    driver.answer();
    CHECK(driver.session->waiting());
    driver.play(2.0); // the second pass still plays at half speed
    CHECK(driver.taken == std::vector{100});
    CHECK(driver.session->pass() == 3);
}

TEST_CASE("TrainerSession: a song made for what no longer plays is not handed over",
          "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 50, .every = 1});
    driver.follow();
    REQUIRE(driver.asked.size() == 1);
    // An edit changed the song meanwhile.
    driver.song = std::make_shared<const Song>(twoMeasures());
    driver.answer();
    CHECK_FALSE(driver.session->waiting());
    CHECK_FALSE(driver.session->preparing());
    // The next call asks again, for the song now playing.
    driver.follow();
    CHECK(driver.requests == 2);
    CHECK(driver.asked.size() == 1);
    CHECK(driver.asked.front().source.song == driver.song);
    // While another sequence is on its way to the player nothing is asked.
    driver.session->drop();
    const std::size_t requests = driver.requests;
    TrainerSession::Source waiting = driver.source();
    waiting.song = nullptr;
    driver.session->prepareNext(waiting);
    CHECK(driver.requests == requests);
}

TEST_CASE("TrainerSession: dropping cancels a request and takes back a song waiting",
          "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 50, .every = 1});
    driver.follow();
    REQUIRE(driver.session->preparing());
    CHECK_FALSE(driver.session->drop().has_value());
    CHECK(driver.cancelled == 1);
    CHECK_FALSE(driver.session->preparing());

    driver.follow();
    driver.answer();
    REQUIRE(driver.session->waiting());
    CHECK_FALSE(driver.session->drop().has_value());
    CHECK_FALSE(driver.session->waiting());
    CHECK(driver.player.atLoop() == Player::AtLoop::None);
    driver.play(2.5);                                            // the pass ends; nothing is taken
    CHECK(driver.player.duration() == Approx(8.0).margin(0.01)); // the song it had (half speed)
}

TEST_CASE("TrainerSession: a song the player took before it was dropped is told",
          "[audio][trainer]") {
    Driver driver({.from = 50, .to = 100, .step = 50, .every = 1});
    driver.follow();
    driver.answer();
    // The pass ends and the audio thread takes the song; nobody has asked.
    for (int i = 0; i < 250; ++i) {
        driver.block();
    }
    const auto taken = driver.session->drop();
    REQUIRE(taken.has_value());
    CHECK(taken->speed == 100);
    CHECK_FALSE(driver.session->waiting());
    CHECK_FALSE(driver.session->takeHandedOver().has_value());
}

TEST_CASE("TrainerSession: a new session counts its passes from the first", "[audio][trainer]") {
    Driver driver({.from = 100, .to = 100, .step = 5, .every = 1});
    driver.play(3.5); // three passes of 1 s
    CHECK(driver.session->pass() >= 3);
    CHECK(driver.requests == 0); // same speed in every pass: nothing to hand over
    driver.startSession({.from = 100, .to = 80, .step = 20, .every = 1});
    CHECK(driver.session->pass() == 1);
    driver.session->prepareNext(driver.source());
    CHECK(driver.asked.size() == 1);
    CHECK(driver.asked.front().speed == 80);
}

TEST_CASE("TrainerSession: goes on counting in the player that took over", "[audio][trainer]") {
    Driver driver({.from = 100, .to = 100, .step = 5, .every = 1});
    driver.play(2.5);
    const int pass = driver.session->pass();
    REQUIRE(pass >= 2);
    Player next(kRate, kBlock);
    next.load(*driver.song, *driver.loaded);
    next.takeOver(driver.player);
    driver.session->moveTo(next);
    CHECK(driver.session->pass() == pass);
}
