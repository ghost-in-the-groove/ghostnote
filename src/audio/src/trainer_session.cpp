// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/trainer_session.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::audio {

namespace {

int percentOf(const Sequence& sequence) {
    return static_cast<int>(std::lround(sequence.speed() * 100.0));
}

} // namespace

TrainerSession::MadePass TrainerSession::Request::make() const {
    auto sequence = std::make_shared<const Sequence>(*source.song, options);
    PreparedSong prepared = prepare(*source.song, *sequence);
    return MadePass{.sequence = std::move(sequence), .song = std::move(prepared)};
}

TrainerSession::TrainerSession(Player& player, SpeedTrainer trainer, Prepare prepare, Cancel cancel)
    : player_(&player), trainer_(trainer), prepare_(std::move(prepare)), cancel_(std::move(cancel)),
      base_(player.loopPasses()) {}

int TrainerSession::pass() const noexcept {
    const std::uint64_t ended = player_->loopPasses() - base_;
    return static_cast<int>(std::min<std::uint64_t>(ended, 1'000'000'000)) + 1;
}

std::optional<TrainerSession::Pass> TrainerSession::takeHandedOver() {
    if (taken_) {
        return std::exchange(taken_, std::nullopt);
    }
    if (next_ && player_->atLoop() == Player::AtLoop::Taken) {
        return std::exchange(next_, std::nullopt);
    }
    return std::nullopt;
}

void TrainerSession::prepareNext(const Source& source) {
    if (!source.loaded || !source.song) {
        return; // another sequence is on its way to the player
    }
    const std::uint64_t ended = player_->loopPasses() - base_;
    const int speed = trainerSpeed(trainer_, ended + 1);
    if (speed == percentOf(*source.loaded)) {
        // The next pass plays on in this song.
        if (auto taken = drop()) {
            taken_ = std::move(taken);
        }
        return;
    }
    if ((next_ && next_->speed == speed) || preparing_ == speed) {
        return;
    }
    preparing_ = speed;
    request_ = Request{.speed = speed,
                       .source = source,
                       .options = {.speed = speed / 100.0, .metronome = source.loaded->metronome()},
                       .prepare = player_->preparer()};
    prepare_(request_);
}

void TrainerSession::prepared(MadePass made, const Source& now) {
    if (preparing_ == 0) {
        return;
    }
    const Request done = std::move(request_);
    preparing_ = 0;
    // The loop, the song or the speed playing changed meanwhile: the next
    // prepareNext() asks again.
    if (!now.loaded || now.loaded != done.source.loaded || !now.song ||
        now.song != done.source.song) {
        return;
    }
    const double a = carriedPosition(*now.loaded, now.from, *made.sequence);
    const double b = carriedPosition(*now.loaded, now.to, *made.sequence);
    if (player_->publishAtLoop(std::move(made.song), a, b)) {
        next_ = Pass{
            .sequence = made.sequence, .song = now.song, .speed = done.speed, .from = a, .to = b};
    }
}

std::optional<TrainerSession::Pass> TrainerSession::drop() {
    if (preparing_ != 0) {
        cancel_();
        preparing_ = 0;
    }
    if (!next_) {
        return std::nullopt;
    }
    if (player_->dropAtLoop() == Player::AtLoop::Taken) {
        return std::exchange(next_, std::nullopt);
    }
    next_.reset();
    return std::nullopt;
}

void TrainerSession::moveTo(Player& next) noexcept {
    base_ = next.loopPasses() - (player_->loopPasses() - base_);
    player_ = &next;
}

} // namespace ghostnote::audio
