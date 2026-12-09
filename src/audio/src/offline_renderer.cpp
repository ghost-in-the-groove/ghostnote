// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline rendering (ADR-0018), through a sound bank (ADR-0043).
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/song.hpp>

#include "playback.hpp"
#include "program_set.hpp"
#include "track_engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr std::size_t kParallelFrames = 8192; // frames x tracks worth starting threads for
constexpr std::size_t kMixPiece = 2048;       // frames mixed by every track at a time
// The frames a render of `sequence` covers with `options`: from the range's
// start, the range's end (-1 without one), and the end of its tail.
struct RenderSpan {
    std::int64_t start = 0;
    std::int64_t stopAt = -1;
    std::int64_t frames = 0;
};

RenderSpan renderSpan(const Sequence& sequence, const RenderOptions& options) noexcept {
    const double rate = options.sampleRate;
    const double tail = std::max(0.0, options.tail);
    if (!options.range) {
        return {.frames = std::llround((sequence.duration() + tail) * rate)};
    }
    const double from = std::clamp(options.range->first, 0.0, sequence.duration());
    const double to = std::clamp(options.range->second, from, sequence.duration());
    return {.start = std::llround(from * rate),
            .stopAt = std::llround(to * rate),
            .frames = std::llround((to + tail) * rate)};
}

} // namespace

std::int64_t renderedLength(const Sequence& sequence, const RenderOptions& options) noexcept {
    const RenderSpan span = renderSpan(sequence, options);
    return span.frames - span.start;
}

struct OfflineRenderer::TrackPlayer {
    // Its events, its sound, its program in force and its mix changes, as
    // playback has them (ADR-0287); its index names it in the log and a stem.
    detail::EngineTrack engine;
    core::TrackMix mix{}; // its fader, as the song left it
    bool audible = true;  // not kept quiet by mute or solo
    float headroom = 1.0f;
    std::array<float, 2> sends{}; // its gains to the reverb and the delay (ADR-0340)
    std::int64_t releaseAt = -1;  // where every note is let go: the range's end, if any
    std::int64_t heldAt = 0;      // where its effects' changes hold: where playback stops
    std::vector<LoggedEvent> dispatched{};
    std::size_t played = 0; // events dispatched

    [[nodiscard]] detail::TrackLevel levelAt(std::int64_t frame, double rate) const noexcept {
        return engine.levelAt(frame, rate, mix, audible, headroom);
    }

    // Counts `event` as dispatched, and logs it when asked.
    void record(const detail::FrameEvent& event, bool log) {
        ++played;
        if (log) {
            dispatched.push_back({.frame = event.frame,
                                  .kind = event.kind,
                                  .touch = event.touch,
                                  .cents = event.cents,
                                  .glide = event.glide,
                                  .track = engine.index,
                                  .key = event.key,
                                  .velocity = event.velocity});
        }
    }

    void render(std::int64_t from, std::size_t count, bool log) {
        const auto recorded = [&](const detail::FrameEvent& event) {
            record(event, log);
        };
        if (!audible) {
            // Kept quiet by mute or solo for the whole render, so mixed at
            // silence: its sound need not run (ADR-0222). Its events are
            // still counted and logged, as dispatched.
            engine.skip(from + static_cast<std::int64_t>(count), recorded);
            return;
        }
        engine.fit(count);
        engine.clear(count);
        // Paused at the range's end: what still sounds rings out from there.
        engine.play(from, 0, count, recorded, releaseAt);
        // On its thread, with its sound; held where playback pauses (the
        // range's end) or stops (the song's), as its level is.
        std::array<detail::SongPiece, 2> pieces{};
        const std::size_t made = detail::piecesOf(from, count, heldAt, pieces);
        engine.runEffects(count, std::span(pieces).first(made));
    }
};

OfflineRenderer::OfflineRenderer(const core::Song& song, const Sequence& sequence,
                                 RenderOptions options)
    : options_(options) {
    const double rate = options_.sampleRate;
    const RenderSpan span = renderSpan(sequence, options_);
    const std::int64_t stopAt = span.stopAt; // the range's end
    start_ = span.start;
    frames_ = span.frames;
    held_ = stopAt >= 0 ? stopAt : std::llround(sequence.duration() * rate);
    position_ = start_;
    engine_ = start_;
    const std::size_t tracks = song.trackCount();
    const std::shared_ptr<const SoundBank> bank = options_.bank ? options_.bank : builtinBank();
    timbres_.reserve(tracks);
    sounds_.reserve(tracks);
    for (std::size_t t = 0; t < tracks; ++t) {
        const core::Instrument& instrument = song.track(t).instrument();
        timbres_.push_back(timbreFor(instrument));
        sounds_.push_back(bank->soundName(instrument));
    }
    // A stem's events alone (ADR-0253): the other tracks have nothing to
    // play, so no sound is made for them (a SoundFont's synthesizer each),
    // which matters with stems rendered side by side.
    detail::EngineTracks made =
        detail::makeTracks(song, sequence, {.sampleRate = rate, .only = options_.track},
                           [&](std::size_t /*t*/, const core::Instrument& instrument,
                               const std::vector<int>& programs) -> std::shared_ptr<TrackSound> {
                               return detail::soundFor(*bank, instrument, programs, rate);
                           });
    buses_ = std::make_unique<detail::Buses>(song, sequence, rate, 0);
    // An export takes the time to sound its best (ADR-0344).
    buses_->forExport();
    // What the master's chain delays the mix by as it starts, made up for
    // (render()).
    latency_ = options_.master ? std::max<std::int64_t>(buses_->latency(), 0) : 0;
    players_.reserve(made.tracks.size());
    for (detail::EngineTrack& engine : made.tracks) {
        engine.chain.forExport();
        TrackPlayer& player = players_.emplace_back();
        if (!engine.metronome) {
            player.mix = song.track(engine.index).mix();
            player.audible = song.audible(engine.index);
            const core::TrackSends& sends = song.track(engine.index).sends();
            player.sends = {detail::sendGain(sends.reverb), detail::sendGain(sends.delay)};
        }
        player.headroom = made.headroom;
        player.releaseAt = stopAt;
        player.heldAt = held_;
        engine.stop = stopAt < 0 ? engine.events.size() : detail::firstAt(engine.events, stopAt);
        // Started at the range's start as a player seeking there is: on the
        // program in force, with the events from there on (ADR-0210).
        if (start_ > 0) {
            engine.seat(start_);
        }
        player.engine = std::move(engine);
    }
}

OfflineRenderer::~OfflineRenderer() = default;
OfflineRenderer::OfflineRenderer(OfflineRenderer&&) noexcept = default;
OfflineRenderer& OfflineRenderer::operator=(OfflineRenderer&&) noexcept = default;

std::size_t OfflineRenderer::render(std::span<float> out) {
    const auto count = static_cast<std::size_t>(
        std::min(static_cast<std::int64_t>(out.size() / 2), frames_ - position_));
    if (count == 0) {
        return 0;
    }
    // The master's chain delays the mix (a limiter's lookahead, ADR-0348):
    // the frames it takes to come out are rendered first and dropped, so that
    // a note is in the file where it is in the song, the clicks with it.
    if (engine_ < position_ + latency_) {
        for (std::int64_t left = position_ + latency_ - engine_; left > 0;) {
            const auto ahead = static_cast<std::size_t>(
                std::min<std::int64_t>(left, static_cast<std::int64_t>(kMixPiece)));
            mixBlock(ahead);
            left -= static_cast<std::int64_t>(ahead);
        }
    }
    mixBlock(count);
    for (std::size_t i = 0; i < count; ++i) {
        out[2 * i] = mix_[i];
        out[(2 * i) + 1] = mix_[count + i];
    }
    position_ += static_cast<std::int64_t>(count);
    return count;
}

void OfflineRenderer::mixBlock(std::size_t count) {
    const double rate = options_.sampleRate;
    // The work is the tracks whose sound runs; the others only walk events.
    const auto sounding = static_cast<std::size_t>(
        std::ranges::count_if(players_, [](const TrackPlayer& player) { return player.audible; }));
    const unsigned threads =
        core::threadsFor(options_.threads, count * sounding, kParallelFrames, sounding);
    core::forEachIndex(0, players_.size(), threads, [&](std::size_t t) {
        players_[t].render(engine_, count, options_.logEvents);
    });

    // Mix in track order, so the sums do not depend on the threads.
    mix_.assign(2 * count, 0.0f);
    const std::span<float> left(mix_.data(), count);
    const std::span<float> right(mix_.data() + count, count);
    buses_->fit(count);
    // The buses a track sends to in this block, silenced once (ADR-0340).
    std::array<detail::Buses::Frames, 2> sent{};
    for (const core::Bus bus : {core::Bus::Reverb, core::Bus::Delay}) {
        const auto index = static_cast<std::size_t>(bus);
        if (buses_->used(bus) && std::ranges::any_of(players_, [&](const TrackPlayer& player) {
                return player.audible && player.sends[index] > 0.0f;
            })) {
            sent[index] = buses_->feed(bus, count);
        }
    }
    // Adds frames `at` to `at + n` of a track to the mix and to the buses it
    // sends to.
    const auto mixTrack = [&](const TrackPlayer& player, std::size_t at, std::size_t n,
                              std::span<float> mixLeft, std::span<float> mixRight) {
        if (!player.audible) {
            return; // a quiet track mixes at silence, adding nothing
        }
        const std::span<const float> frames = player.engine.frames(at, n);
        const std::span<const float> rightFrames = player.engine.rightFrames(at, n);
        const std::int64_t from = engine_ + static_cast<std::int64_t>(at);
        // Into the mix (`gain` 1) or a bus, at the track's level times a
        // send's gain.
        const auto into = [&](float gain, std::span<float> toLeft, std::span<float> toRight) {
            if (player.engine.curve.empty()) {
                const detail::TrackLevel level =
                    detail::scaled(player.levelAt(engine_, rate), gain);
                detail::mixInto(frames, rightFrames, level, level, toLeft.subspan(at, n),
                                toRight.subspan(at, n));
                return;
            }
            // Along its mix changes as playback mixes them, held where
            // playback pauses (the range's end) or stops (the song's).
            detail::mixAlong(
                [&](std::int64_t frame) {
                    return detail::scaled(player.levelAt(frame, rate), gain);
                },
                frames, rightFrames, from, held_, toLeft.subspan(at, n), toRight.subspan(at, n));
        };
        into(1.0f, mixLeft, mixRight);
        for (std::size_t bus = 0; bus < sent.size(); ++bus) {
            if (player.sends[bus] > 0.0f && !sent[bus].left.empty()) {
                into(player.sends[bus], sent[bus].left, sent[bus].right);
            }
        }
    };
    // The song's tracks, in pieces short enough for the mix and the buses to
    // stay in the cache while every track adds to them, the pieces side by
    // side: a frame's sum is the same however the block is cut (mixAlong()).
    // Then what comes back from the buses and the master's chain; then the
    // clicks, which no effect changes (ADR-0340). Without the master, neither
    // its chain nor its limiter.
    const std::size_t pieces = (count + kMixPiece - 1) / kMixPiece;
    const unsigned mixThreads =
        core::threadsFor(options_.threads, count * sounding, kParallelFrames * 8, pieces);
    core::forEachIndex(0, pieces, mixThreads, [&](std::size_t piece) {
        const std::size_t at = piece * kMixPiece;
        const std::size_t n = std::min(kMixPiece, count - at);
        for (const TrackPlayer& player : players_) {
            if (!player.engine.metronome) {
                mixTrack(player, at, n, left, right);
            }
        }
    });
    std::array<detail::SongPiece, 2> songPieces{};
    const std::size_t songPieceCount = detail::piecesOf(engine_, count, held_, songPieces);
    buses_->finish(left, right, std::span(songPieces).first(songPieceCount), options_.master);
    // The clicks delayed as the master's chain delays the mix (ADR-0348).
    const bool delayed = options_.master && buses_->delaysClicks();
    const detail::Buses::Frames clicks =
        delayed ? buses_->clicks(count) : detail::Buses::Frames{left, right};
    if (!players_.empty() && players_.back().engine.metronome) {
        mixTrack(players_.back(), 0, count, clicks.left, clicks.right);
    }
    if (delayed) {
        buses_->addClicks(left, right);
    }
    if (options_.master) {
        // The soft limiter, or, after a limiter, a guard at full scale.
        if (buses_->limited()) {
            detail::clip(left, right);
        } else {
            detail::master(left, right);
        }
    }

    if (options_.logEvents) {
        const std::size_t first = log_.size();
        for (TrackPlayer& player : players_) {
            log_.insert(log_.end(), player.dispatched.begin(), player.dispatched.end());
            player.dispatched.clear();
        }
        std::stable_sort(
            log_.begin() + static_cast<std::ptrdiff_t>(first), log_.end(),
            [](const LoggedEvent& a, const LoggedEvent& b) { return a.frame < b.frame; });
    }
    engine_ += static_cast<std::int64_t>(count);
}

std::size_t OfflineRenderer::eventCount() const noexcept {
    std::size_t count = 0;
    for (const TrackPlayer& player : players_) {
        count += player.played;
    }
    return count;
}

std::vector<float> OfflineRenderer::renderRest() {
    std::vector<float> out(2 * static_cast<std::size_t>(frames_ - position_));
    static_cast<void>(render(out));
    return out;
}

} // namespace ghostnote::audio
