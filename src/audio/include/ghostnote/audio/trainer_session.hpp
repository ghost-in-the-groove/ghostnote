// SPDX-License-Identifier: AGPL-3.0-or-later
// The speed trainer's passes handed over to a player (ADR-0195, ADR-0404).
#pragma once

#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/speed_trainer.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::audio {

/// A speed trainer (SpeedTrainer) playing a loop on one player: which pass
/// comes next, at what speed, when its song is asked for and when it is handed
/// to the player. Whoever drives the player (the app's transport, the CLI's
/// block-by-block loop) tells the session what plays now and supplies how a
/// pass's song is made, and on which thread: the schedule and the handover are
/// the session's, so that every driver hands passes over the same way.
///
/// Control thread only. The handover itself is Player::publishAtLoop(): the
/// audio thread takes the song at the loop's start with no lock and no
/// allocation, as it always did; the session adds no work to it.
///
/// The song of the next pass is made while the pass under way plays. A song
/// that is late is taken at the next pass (a pass behind, never ahead).
class TrainerSession {
public:
    /// What plays now, as the driver knows it.
    struct Source {
        /// The sequence the player plays.
        std::shared_ptr<const Sequence> loaded;
        /// The song the next pass is sequenced from, null while another
        /// sequence is on its way to the player (nothing is made then).
        std::shared_ptr<const core::Song> song;
        /// The loop, in seconds of `loaded`.
        double from = 0.0;
        double to = 0.0;
    };

    /// A pass's song, sequenced and prepared for the player.
    struct MadePass {
        std::shared_ptr<const Sequence> sequence;
        PreparedSong song;
    };

    /// A pass the player took: from now on the sequence playing, with its
    /// loop. `song` is the song it was made from.
    struct Pass {
        std::shared_ptr<const Sequence> sequence;
        std::shared_ptr<const core::Song> song;
        int speed = 0; ///< percent
        double from = 0.0;
        double to = 0.0;
    };

    /// What the session asks its driver to make.
    struct Request {
        int speed = 0; ///< percent
        Source source; ///< what it is made for
        SequenceOptions options;
        std::function<PreparedSong(const core::Song&, const Sequence&)> prepare;

        /// Sequences the song and prepares it for the player. The slow half
        /// of a handover: it may run on any thread, as the driver chooses.
        [[nodiscard]] MadePass make() const;
    };

    /// Called once per request. The driver makes the pass (Request::make) now
    /// or on a worker and answers with prepared() or failed().
    using Prepare = std::function<void(Request)>;
    /// Called when a request not answered yet is no longer wanted: its answer
    /// must not arrive.
    using Cancel = std::function<void()>;

    /// The pass under way, as the player's loop count is now, is the first.
    TrainerSession(Player& player, SpeedTrainer trainer, Prepare prepare, Cancel cancel);

    [[nodiscard]] const SpeedTrainer& trainer() const noexcept { return trainer_; }

    /// The pass under way, from 1.
    [[nodiscard]] int pass() const noexcept;

    /// Whether a song waits in the player for the loop's next start.
    [[nodiscard]] bool waiting() const noexcept { return next_.has_value(); }
    /// Whether a song is being made.
    [[nodiscard]] bool preparing() const noexcept { return preparing_ != 0; }

    /// The pass the player took since the last call, if any: the driver
    /// follows it (its sequence, its loop) before it calls prepareNext().
    [[nodiscard]] std::optional<Pass> takeHandedOver();

    /// Asks for the song of the pass after the one under way when it plays at
    /// another speed than `source.loaded`, unless it is asked for or waiting
    /// already; drops what no longer fits.
    void prepareNext(const Source& source);

    /// The answer to a request. Handed to the player unless `now` is not what
    /// the request was made for (another sequence, song or speed meanwhile):
    /// the next prepareNext() asks again.
    void prepared(MadePass made, const Source& now);

    /// The answer to a request that could not be made.
    void failed() noexcept { preparing_ = 0; }

    /// The next pass's song no longer fits: one asked for is cancelled, one
    /// waiting is dropped from the player. Returns the pass when the player
    /// took it first; the driver follows it.
    std::optional<Pass> drop();

    /// The loop's passes go on counting in `next`, which took over from the
    /// player this session drives (a device at another sample rate).
    void moveTo(Player& next) noexcept;

private:
    Player* player_;
    SpeedTrainer trainer_;
    Prepare prepare_;
    Cancel cancel_;
    std::uint64_t base_;        ///< the player's loopPasses() as the first pass started
    std::optional<Pass> next_;  ///< handed to the player, not taken yet
    std::optional<Pass> taken_; ///< taken while dropping, not yet told
    int preparing_ = 0;         ///< speed being made, 0 for none
    Request request_;           ///< the one being made
};

} // namespace ghostnote::audio
