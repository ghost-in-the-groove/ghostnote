// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_rigs.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::audio::detail {

void runRig(Rig& rig, std::span<float> left, std::span<float> right,
            std::span<const SongPiece> pieces) noexcept {
    if (!rig.moves()) {
        rig.process(left, right);
        return;
    }
    for (const SongPiece& piece : pieces) {
        rig.process(left.subspan(piece.at, piece.count),
                    right.empty() ? right : right.subspan(piece.at, piece.count), piece.frame,
                    piece.held);
    }
}

TrackRigs::TrackRigs(std::vector<PlayedRig> rigs, std::span<const RigLane> lanes,
                     std::int64_t early, double rate, bool stereoIn, std::size_t frames)
    : played_(std::move(rigs)), stereoIn_(stereoIn) {
    stereo_ = stereoIn || std::ranges::any_of(played_, [](const PlayedRig& played) {
                  return played.rig->stereo();
              });
    single_ = played_.size() <= 1;
    if (single_) {
        return;
    }
    // Each in step with the latest (ADR-0410, section 8): the track's sound
    // is made ahead by that much, so a change of rig does not move in time.
    std::int64_t latest = 0;
    for (const PlayedRig& played : played_) {
        latest = std::max(latest, played.latency);
    }
    slots_.resize(played_.size());
    for (std::size_t r = 0; r < played_.size(); ++r) {
        Slot& slot = slots_[r];
        const auto lane = std::ranges::find(lanes, played_[r].id, &RigLane::rig);
        // The sound of the score at a change is made `early` frames before
        // the song gets there.
        slot.share = RigShare::of(lane != lanes.end() ? std::span<const MixPoint>(lane->points)
                                                      : std::span<const MixPoint>(),
                                  r == 0 ? 1.0f : 0.0f, rate, early);
        slot.delay = latest - played_[r].latency;
        if (slot.delay > 0) {
            const auto length = static_cast<std::size_t>(slot.delay);
            slot.lineLeft.assign(length, 0.0f);
            if (stereo_) {
                slot.lineRight.assign(length, 0.0f);
            }
        }
    }
    fit(frames);
}

void TrackRigs::fit(std::size_t frames) {
    if (single_ || inLeft_.size() >= frames) {
        return;
    }
    inLeft_.resize(frames);
    inRight_.resize(frames);
    sumLeft_.resize(frames);
    if (stereo_) {
        sumRight_.resize(frames);
    }
}

RigShare RigShare::of(std::span<const MixPoint> points, float start, double rate,
                      std::int64_t early) {
    RigShare made{.start = points.empty() ? start : 0.0f};
    for (const MixPoint& point : points) {
        if (point.time <= 0.0) {
            made.start = static_cast<float>(point.value);
            continue;
        }
        made.frames.push_back(std::llround(point.time * rate) - early);
        made.values.push_back(static_cast<float>(point.value));
    }
    return made;
}

float RigShare::at(std::int64_t frame) const noexcept {
    const auto after = std::ranges::upper_bound(frames, frame);
    if (after == frames.begin()) {
        return start;
    }
    const auto k = static_cast<std::size_t>(after - frames.begin() - 1);
    const float to = values[k];
    const std::int64_t into = frame - frames[k];
    if (into >= kRigFadeFrames) {
        return to;
    }
    // In a straight line over kRigFadeFrames from the share before: the two
    // rigs' shares add up to the whole sound all along.
    const float from = k > 0 ? values[k - 1] : start;
    return from + ((to - from) * (static_cast<float>(into) / static_cast<float>(kRigFadeFrames)));
}

bool RigShare::steady(std::int64_t frame, std::size_t count, float& share) const noexcept {
    share = at(frame);
    // A change moves the share from where it starts for kRigFadeFrames: the
    // first change whose move ends after `frame` must start at the last of
    // the frames or later.
    const auto first = std::ranges::upper_bound(frames, frame - kRigFadeFrames);
    return first == frames.end() || *first >= frame + static_cast<std::int64_t>(count) - 1;
}

bool TrackRigs::fed(const Slot& slot, std::span<const SongPiece> pieces) noexcept {
    return std::ranges::any_of(pieces, [&slot](const SongPiece& piece) {
        float share = 0.0f;
        return !slot.share.steady(piece.frame, piece.held ? 1 : piece.count, share) ||
               share != 0.0f;
    });
}

void TrackRigs::delay(Slot& slot, std::span<float> left, std::span<float> right) noexcept {
    if (slot.delay <= 0) {
        return;
    }
    const std::size_t length = slot.lineLeft.size();
    std::size_t at = slot.lineAt;
    for (std::size_t i = 0; i < left.size(); ++i) {
        std::swap(left[i], slot.lineLeft[at]);
        if (!right.empty()) {
            std::swap(right[i], slot.lineRight[at]);
        }
        at = at + 1 == length ? 0 : at + 1;
    }
    slot.lineAt = at;
}

void TrackRigs::process(std::span<float> left, std::span<float> right,
                        std::span<const SongPiece> pieces) noexcept {
    if (single_) {
        if (!played_.empty()) {
            runRig(*played_.front().rig, left, right, pieces);
            running_ = 1;
        }
        return;
    }
    const std::size_t n = left.size();
    const std::span<float> sumLeft = std::span(sumLeft_).first(n);
    const std::span<float> sumRight = stereo_ ? std::span(sumRight_).first(n) : std::span<float>();
    std::ranges::fill(sumLeft, 0.0f);
    std::ranges::fill(sumRight, 0.0f);
    running_ = 0;
    for (std::size_t r = 0; r < slots_.size(); ++r) {
        Slot& slot = slots_[r];
        Rig& rig = *played_[r].rig;
        const bool feeds = fed(slot, pieces);
        const bool rang = rig.awake();
        if (!feeds && !rang && slot.held <= 0) {
            rig.sleep(); // told so: what went through it has ended
            continue;    // asleep: silence in, silence out
        }
        ++running_;
        const bool wide = rig.stereo() || rig.stereoIn();
        const std::span<float> inLeft = std::span(inLeft_).first(n);
        const std::span<float> inRight = wide ? std::span(inRight_).first(n) : std::span<float>();
        std::ranges::fill(inLeft, 0.0f);
        std::ranges::fill(inRight, 0.0f);
        if (feeds) {
            for (const SongPiece& piece : pieces) {
                float share = 0.0f;
                const bool even =
                    slot.share.steady(piece.frame, piece.held ? 1 : piece.count, share);
                for (std::size_t i = piece.at; i < piece.at + piece.count; ++i) {
                    const float gain =
                        even ? share
                             : slot.share.at(piece.frame + static_cast<std::int64_t>(i - piece.at));
                    inLeft[i] = left[i] * gain;
                    if (stereoIn_ && wide) {
                        inRight[i] = right[i] * gain;
                    }
                }
            }
        }
        runRig(rig, inLeft, inRight, pieces);
        const bool out = rig.stereo();
        delay(slot, inLeft, out ? inRight : std::span<float>());
        // Its delay holds sound while the rig gives any, the block it falls
        // asleep in included.
        slot.held = feeds || rang || rig.awake()
                        ? slot.delay
                        : std::max<std::int64_t>(0, slot.held - std::ssize(left));
        if (!stereo_) {
            for (std::size_t i = 0; i < n; ++i) {
                sumLeft[i] += inLeft[i];
            }
        } else if (out) {
            for (std::size_t i = 0; i < n; ++i) {
                sumLeft[i] += inLeft[i];
                sumRight[i] += inRight[i];
            }
        } else {
            // A mono rig on a stereo track: half on each side, which add up
            // to its frames as a stereo sound's do (ADR-0207).
            for (std::size_t i = 0; i < n; ++i) {
                sumLeft[i] += 0.5f * inLeft[i];
                sumRight[i] += 0.5f * inLeft[i];
            }
        }
    }
    std::ranges::copy(sumLeft, left.begin());
    if (!right.empty()) {
        std::ranges::copy(sumRight, right.begin());
    }
}

bool TrackRigs::awake() const noexcept {
    for (std::size_t r = 0; r < played_.size(); ++r) {
        if (played_[r].rig->awake() || (!single_ && slots_[r].held > 0)) {
            return true;
        }
    }
    return false;
}

void TrackRigs::sleep() noexcept {
    for (const PlayedRig& played : played_) {
        played.rig->sleep();
    }
    for (Slot& slot : slots_) {
        std::ranges::fill(slot.lineLeft, 0.0f);
        std::ranges::fill(slot.lineRight, 0.0f);
        slot.lineAt = 0;
        slot.held = 0;
    }
}

void TrackRigs::forExport() noexcept {
    for (const PlayedRig& played : played_) {
        played.rig->forExport();
    }
}

void TrackRigs::clips(std::span<const PlayedRig> rigs, std::size_t track,
                      std::vector<RigClips>& into) {
    for (const PlayedRig& played : rigs) {
        into.push_back(played.rig->clips(track, played.id));
    }
}

bool TrackRigs::sameRigs(const core::Track& track, std::span<const PlayedRig> played) noexcept {
    std::size_t next = 0;
    const std::vector<core::Rig>& rigs = track.rigs();
    for (std::size_t r = 0; r < rigs.size(); ++r) {
        const bool used =
            r == 0 || std::ranges::any_of(track.rigChanges(), [&](const core::RigChange& change) {
                return change.rig == rigs[r].id;
            });
        if (!used) {
            continue;
        }
        if (next == played.size() || played[next].id != rigs[r].id) {
            return false;
        }
        ++next;
    }
    return next == played.size();
}

bool TrackRigs::fits(const core::Track& track) const noexcept {
    if (!sameRigs(track, played_)) {
        return false;
    }
    return std::ranges::all_of(played_, [&track](const PlayedRig& played) {
        const core::Rig* rig = core::findRig(track.rigs(), played.id);
        return rig != nullptr && played.rig->fits(*rig);
    });
}

void TrackRigs::update(const core::Track& track) noexcept {
    for (const PlayedRig& played : played_) {
        if (const core::Rig* rig = core::findRig(track.rigs(), played.id)) {
            static_cast<void>(played.rig->update(*rig));
        }
    }
}

} // namespace ghostnote::audio::detail
