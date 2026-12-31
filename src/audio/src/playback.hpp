// SPDX-License-Identifier: AGPL-3.0-or-later
// What offline rendering and real-time playback share (ADR-0018, ADR-0019,
// ADR-0020): note events in sample frames, dispatching them into a track's
// sound (ADR-0043), the notes a track holds (ADR-0222), and the mix.
#pragma once

#include <ghostnote/audio/note_table.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/fader_law.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// A note event of one track at a sample frame.
struct FrameEvent {
    std::int64_t frame = 0;
    float glide = 0.0f;
    std::int16_t cents = 0; ///< of a NoteOn or a NoteOff: how many frames early it comes
    /// As NoteEvent's; a Program event's key is the program. With slideJoin, a
    /// Pitch event is the finger dragging the note to that fret, or with
    /// slideOut too, sliding off it that way.
    NoteStrike note{};
    EventKind kind = EventKind::NoteOn;
};

/// The sequence's events split by track, at frame round(t x rate). With
/// one more list than the song has tracks, the last holds the metronome's
/// events (Sequence::metronomeTrack()). With `only`, that track's alone, the
/// other lists left empty (a stem, ADR-0253).
[[nodiscard]] inline std::vector<std::vector<FrameEvent>>
eventsByTrack(const Sequence& sequence, std::size_t tracks, double rate,
              std::optional<std::size_t> only = std::nullopt) {
    std::vector<std::vector<FrameEvent>> result(tracks);
    for (std::size_t t = 0; t < tracks; ++t) {
        if (only && *only != t) {
            continue;
        }
        const std::span<const NoteEvent> events = sequence.trackEvents(t);
        // Its program changes (ADR-0208) go after the releases at their
        // frame and before the attacks.
        const std::span<const MixPoint> programs =
            sequence.mixPoints(t, core::MixParameter::Program);
        std::size_t change = 0;
        const auto changesUpTo = [&](std::int64_t frame, bool atFrame) {
            for (; change < programs.size(); ++change) {
                const std::int64_t at = std::llround(programs[change].time * rate);
                if (at > frame || (at == frame && !atFrame)) {
                    return;
                }
                result[t].push_back({.frame = at,
                                     .note = {static_cast<int>(programs[change].value), 0},
                                     .kind = EventKind::Program});
            }
        };
        result[t].reserve(events.size() + programs.size());
        for (const NoteEvent& event : events) {
            const std::int64_t frame = std::llround(event.time * rate);
            if (change < programs.size()) {
                changesUpTo(frame, event.kind != EventKind::NoteOff);
            }
            // Written where it stays: a song has hundreds of thousands.
            FrameEvent& put = result[t].emplace_back();
            put.frame = frame;
            put.glide = event.glide;
            put.cents = event.cents;
            put.note = event.note;
            put.kind = event.kind;
        }
        changesUpTo(std::numeric_limits<std::int64_t>::max(), true);
    }
    return result;
}

/// Room for every track to play at once: 1/sqrt(n) for n of the song's
/// `tracks` with events (notes or program changes). It does not depend on
/// the mix, so muting a track leaves the others as loud.
[[nodiscard]] inline float headroom(const Sequence& sequence, std::size_t tracks) {
    std::ptrdiff_t sounding = 0;
    for (std::size_t t = 0; t < tracks; ++t) {
        if (!sequence.trackEvents(t).empty() ||
            !sequence.mixPoints(t, core::MixParameter::Program).empty()) {
            ++sounding;
        }
    }
    return 1.0f / std::sqrt(static_cast<float>(std::max<std::ptrdiff_t>(sounding, 1)));
}

/// How loud a track goes into each channel.
struct TrackLevel {
    float left = 1.0f;
    float right = 1.0f;

    friend bool operator==(const TrackLevel&, const TrackLevel&) = default;
};

/// `level` times `gain`: what a track sends to a bus (ADR-0340).
[[nodiscard]] constexpr TrackLevel scaled(TrackLevel level, float gain) noexcept {
    return {.left = level.left * gain, .right = level.right * gain};
}

/// The gain of a send at `level` (core::TrackSends, 0 to 1): its square, so
/// that the send's travel is spread like a fader's (ADR-0340).
[[nodiscard]] constexpr float sendGain(double level) noexcept {
    return static_cast<float>(level * level);
}

/// The metronome's level (ADR-0024): in the centre and left out of the
/// headroom, so turning it on leaves the song as loud. Playback scales it by
/// the gain of the clicks (Player::setClickGain()), a render never.
inline constexpr TrackLevel kMetronomeLevel{.left = 1.25f, .right = 1.25f};

/// The level of a track with `mix` (ADR-0020), times `headroom`: the fader
/// as a gain of (volume / 0.8)^2, unity at the default position; a
/// constant-power pan, unity in the centre and sqrt(2) on the side it goes to;
/// silence when mute or solo keeps the track quiet (not `audible`).
[[nodiscard]] inline TrackLevel levelOf(const core::TrackMix& mix, bool audible,
                                        float headroom) noexcept {
    if (!audible) {
        return {.left = 0.0f, .right = 0.0f};
    }
    const double gain =
        core::faderGain(mix.volume) * static_cast<double>(headroom) * std::numbers::sqrt2;
    // The same expression for both sides, so the centre is exactly even; a
    // quarter turn's cosine is not exactly 0 in floating point.
    const auto side = [](double angle) {
        const double share = std::cos(angle);
        return share < 1e-9 ? 0.0 : share;
    };
    const double angle = (mix.pan + 1.0) * std::numbers::pi / 4.0;
    return {.left = static_cast<float>(gain * side(angle)),
            .right = static_cast<float>(gain * side((std::numbers::pi / 2.0) - angle))};
}

/// The level of track `t` of `song`, as above.
[[nodiscard]] inline TrackLevel levelOf(const core::Song& song, std::size_t t,
                                        float headroom) noexcept {
    return levelOf(song.track(t).mix(), song.audible(t), headroom);
}

/// Where a track's volume, pan and sends change as it is played (ADR-0191,
/// ADR-0456), copied from the sequence so the audio thread reads them without
/// it.
struct MixCurve {
    std::vector<MixPoint> volume{};
    std::vector<MixPoint> pan{};
    /// The reverb's and the delay's sends (core::TrackSends' range).
    std::array<std::vector<MixPoint>, 2> sends{};
    /// The volume within the beats that fade (Sequence::swell()), 0 to 1 of the
    /// fader's.
    std::vector<MixPoint> swell{};

    /// The curve of track `t` of `sequence`.
    [[nodiscard]] static MixCurve of(const Sequence& sequence, std::size_t t) {
        const auto copy = [&](core::MixParameter parameter) {
            const std::span<const MixPoint> points = sequence.mixPoints(t, parameter);
            return std::vector<MixPoint>(points.begin(), points.end());
        };
        const std::span<const MixPoint> swell = sequence.swell(t);
        return {
            .volume = copy(core::MixParameter::Volume),
            .pan = copy(core::MixParameter::Pan),
            .sends = {copy(core::MixParameter::ReverbSend), copy(core::MixParameter::DelaySend)},
            .swell = {swell.begin(), swell.end()}};
    }

    [[nodiscard]] bool empty() const noexcept {
        return volume.empty() && pan.empty() && sends[0].empty() && sends[1].empty() &&
               swell.empty();
    }

    /// Whether the track's send to bus `bus` (0 the reverb, 1 the delay)
    /// changes during the song.
    [[nodiscard]] bool movesSend(std::size_t bus) const noexcept { return !sends[bus].empty(); }

    /// The level at `seconds` of a track whose fader stands at `mix`: the
    /// fader's volume and pan until the curve's first change of each.
    [[nodiscard]] TrackLevel levelAt(double seconds, const core::TrackMix& mix, bool audible,
                                     float headroom) const noexcept {
        core::TrackMix now = mix;
        now.volume = mixValueAt(volume, seconds, mix.volume) * mixValueAt(swell, seconds, 1.0);
        now.pan = mixValueAt(pan, seconds, mix.pan);
        return levelOf(now, audible, headroom);
    }

    /// The gain at `seconds` of the track's send to bus `bus`, which stands
    /// at gain `standing` until the curve's first change of it.
    [[nodiscard]] float sendGainAt(std::size_t bus, double seconds, float standing) const noexcept {
        const std::vector<MixPoint>& points = sends[bus];
        if (points.empty() || seconds < points.front().time) {
            return standing;
        }
        return sendGain(mixValueAt(points, seconds, 0.0));
    }
};

/// The level a track's frames go in at: its own for mono frames; twice its
/// own for the two channels of a stereo sound (ADR-0207), which add up to its
/// mono frames, so that what sounds in the middle is as loud either way and
/// the track's pan balances the two sides.
[[nodiscard]] constexpr TrackLevel framesLevel(TrackLevel level, bool stereo) noexcept {
    return stereo ? TrackLevel{.left = 2.0f * level.left, .right = 2.0f * level.right} : level;
}

/// Adds a track at its level to `left` and `right`: mono frames (`track`,
/// with `trackRight` empty) on both sides, or a stereo sound's channels each
/// on its own side (framesLevel()). The level moves in a straight line from
/// `from` to `to` over the block, so a change never clicks.
inline void mixInto(std::span<const float> track, std::span<const float> trackRight,
                    TrackLevel from, TrackLevel to, std::span<float> left,
                    std::span<float> right) noexcept {
    const std::size_t n = track.size();
    const bool stereo = !trackRight.empty();
    const std::span<const float> onRight = stereo ? trackRight : track;
    from = framesLevel(from, stereo);
    to = framesLevel(to, stereo);
    if (from == to) {
        if (to.left == 0.0f && to.right == 0.0f) {
            return;
        }
        for (std::size_t i = 0; i < n; ++i) {
            left[i] += track[i] * to.left;
            right[i] += onRight[i] * to.right;
        }
        return;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i + 1) / static_cast<float>(n);
        left[i] += track[i] * (from.left + ((to.left - from.left) * t));
        right[i] += onRight[i] * (from.right + ((to.right - from.right) * t));
    }
}

/// Adds mono `track` at its level to `left` and `right`, as above.
inline void mixInto(std::span<const float> track, TrackLevel from, TrackLevel to,
                    std::span<float> left, std::span<float> right) noexcept {
    mixInto(track, {}, from, to, left, right);
}

/// Frames over which a changing level moves in a straight line (ADR-0191),
/// counted from the start of the song.
inline constexpr std::int64_t kMixFrames = 256;

/// Adds `track` (and `trackRight`, as mixInto()) to `left` and `right` at a
/// level moving from `from` to `to` over the block of kMixFrames that starts
/// `into` frames before `track`: each frame's level depends on its place in
/// the block alone.
inline void rampInto(std::span<const float> track, std::span<const float> trackRight,
                     TrackLevel from, TrackLevel to, std::int64_t into, std::span<float> left,
                     std::span<float> right) noexcept {
    const bool stereo = !trackRight.empty();
    const std::span<const float> onRight = stereo ? trackRight : track;
    from = framesLevel(from, stereo);
    to = framesLevel(to, stereo);
    for (std::size_t i = 0; i < track.size(); ++i) {
        const float t = static_cast<float>(into + static_cast<std::int64_t>(i) + 1) /
                        static_cast<float>(kMixFrames);
        left[i] += track[i] * (from.left + ((to.left - from.left) * t));
        right[i] += onRight[i] * (from.right + ((to.right - from.right) * t));
    }
}

/// Adds `track` (and `trackRight`, as mixInto()), whose first frame is the
/// song's `frame`, to `left` and `right` at the levels `levelAt(frame)` gives
/// along the song: in straight lines between the levels at the edges of
/// blocks of kMixFrames counted from the start, so the same however the
/// frames are split into calls; from `hold` on, at the level there, as
/// playback holds it where it pauses or ends. Playback and the offline render
/// both mix through it, so they mix the same (ADR-0191).
template <typename LevelAt>
void mixAlong(const LevelAt& levelAt, std::span<const float> track,
              std::span<const float> trackRight, std::int64_t frame, std::int64_t hold,
              std::span<float> left, std::span<float> right) noexcept {
    const auto part = [&](std::size_t at, std::size_t count) {
        return trackRight.empty() ? std::span<const float>() : trackRight.subspan(at, count);
    };
    for (std::size_t done = 0; done < track.size();) {
        const std::int64_t at = frame + static_cast<std::int64_t>(done);
        const std::size_t rest = track.size() - done;
        if (at >= hold) {
            const TrackLevel held = levelAt(hold);
            mixInto(track.subspan(done), part(done, rest), held, held, left.subspan(done),
                    right.subspan(done));
            return;
        }
        const std::int64_t start = at - (at % kMixFrames);
        const auto piece = static_cast<std::size_t>(std::min<std::int64_t>(
            {static_cast<std::int64_t>(rest), start + kMixFrames - at, hold - at}));
        const TrackLevel from = levelAt(start);
        const TrackLevel to = levelAt(start + kMixFrames);
        if (from == to) {
            mixInto(track.subspan(done, piece), part(done, piece), from, to,
                    left.subspan(done, piece), right.subspan(done, piece));
        } else {
            rampInto(track.subspan(done, piece), part(done, piece), from, to, at - start,
                     left.subspan(done, piece), right.subspan(done, piece));
        }
        done += piece;
    }
}

/// The notes a track holds as its events are dispatched, and how it holds
/// them: what a track whose sound did not run while mute or solo kept it
/// quiet strikes again when it is heard again (ADR-0222). Fixed in size, so
/// the audio thread follows and strikes without allocating.
class HeldNotes {
public:
    /// Lets every note go: its sound was reset or released.
    void clear() noexcept { held_.clear(); }

    /// The program in force from here on (ADR-0208).
    void setProgram(int program) noexcept {
        program_ = static_cast<std::uint8_t>(program & core::kMidiMax);
    }

    /// Follows `event`, dispatched to the track's sound or skipped.
    void follow(const FrameEvent& event) noexcept {
        if (event.kind == EventKind::Program) {
            setProgram(event.note.key);
            return;
        }
        if (event.kind == EventKind::NoteOn) {
            held_.takeString(event.note, event.frame, [](const auto&) {});
            NoteStrike again = event.note;
            again.slideJoin = false; // struck again, it is not slid into again
            held_.add(again, event.frame, {.cents = 0, .program = program_});
            return;
        }
        if (event.kind == EventKind::NoteOff) {
            held_.drop(event.note);
            return;
        }
        if (auto* const held = held_.find(event.note)) {
            if (event.kind == EventKind::Pedal) {
                held->note.setHatPedal(event.note.hatPedal());
                return;
            }
            if (event.kind == EventKind::Legato) {
                held->note.velocity = event.note.velocity;
                held->note.written = event.note.written;
            }
            held->value.cents = event.cents; // where it glides to: reached at once when struck
        }
    }

    /// Strikes every note held on `sound`, at the pitch it holds and, for a
    /// track whose program changes, on the program that struck it; then
    /// chooses the program in force.
    template <typename Sound>
    void strike(Sound& sound, bool programs) const noexcept {
        for (const auto& held : held_) {
            if (programs) {
                sound.changeProgram(held.value.program);
            }
            sound.noteOn(held.note);
            if (held.value.cents != 0) {
                sound.glide(held.note, held.value.cents, 0.0);
            }
        }
        if (programs) {
            sound.changeProgram(program_);
        }
    }

private:
    struct Pitched {
        std::int16_t cents = 0;   ///< where its pitch was moved to, from its key
        std::uint8_t program = 0; ///< the program in force when it was struck
    };

    NoteTable<Pitched> held_;
    std::uint8_t program_ = 0;
};

/// The first event at or after `frame`.
[[nodiscard]] inline std::size_t firstAt(std::span<const FrameEvent> events,
                                         std::int64_t frame) noexcept {
    return static_cast<std::size_t>(
        std::ranges::lower_bound(events, frame, {}, &FrameEvent::frame) - events.begin());
}

/// Whether `event` is about the strike `note`.
[[nodiscard]] inline bool isOf(const FrameEvent& event, const NoteStrike& note) noexcept {
    return event.kind != EventKind::Program && event.note.id == note.id &&
           event.note.key == note.key;
}

/// How many frames before its time `event` comes, a strike or a release moved
/// for a sound that starts notes early (TrackSound::leadOf()).
[[nodiscard]] inline std::int64_t aheadOf(const FrameEvent& event) noexcept {
    return event.kind == EventKind::NoteOn || event.kind == EventKind::NoteOff ? event.cents : 0;
}

/// Tells `synth`, which has the calls of a TrackSound, what `event` is about:
/// at its frame, or at `now` when that is later, as after a seek.
template <typename Sound>
void tell(Sound& synth, const FrameEvent& event,
          std::int64_t now = std::numeric_limits<std::int64_t>::min()) {
    switch (event.kind) {
    case EventKind::NoteOn:
        if (const auto ahead = event.frame + aheadOf(event) - std::max(event.frame, now);
            ahead > 0) {
            synth.noteOnAhead(event.note, ahead);
        } else {
            synth.noteOn(event.note);
        }
        break;
    case EventKind::NoteOff:
        if (aheadOf(event) > 0) {
            synth.noteOffAhead(event.note);
        } else {
            synth.noteOff(event.note);
        }
        break;
    case EventKind::Legato:
        synth.legato(event.note, event.cents);
        break;
    case EventKind::Pitch:
        if (event.note.slideJoin && event.frame >= now) {
            synth.drag(event.note, event.cents);
        } else {
            synth.glide(event.note, event.cents, static_cast<double>(event.glide));
        }
        break;
    case EventKind::Program:
        synth.changeProgram(event.note.key);
        break;
    case EventKind::Pedal:
        synth.pedal(event.note, event.note.hatPedal());
        break;
    }
}

/// Renders frames [from, from + out.size()) of one track, adding them to
/// `out` and calling `dispatch(event)` at the frame of each event from `next`
/// on, which tells the sound (tell()). A stereo
/// sound renders its right channel into `outRight`, as long as `out`; a mono
/// one is given none (ADR-0207). `Sound` has the calls of a TrackSound.
template <typename Sound, typename Dispatch>
void playTrack(Sound& synth, std::span<const FrameEvent> events, std::size_t& next,
               std::int64_t from, std::span<float> out, std::span<float> outRight,
               Dispatch&& dispatch) {
    const auto render = [&](std::size_t at, std::size_t count) {
        if (outRight.empty()) {
            synth.render(out.subspan(at, count));
        } else {
            synth.renderStereo(out.subspan(at, count), outRight.subspan(at, count));
        }
    };
    const std::int64_t end = from + static_cast<std::int64_t>(out.size());
    std::size_t done = 0;
    for (; next < events.size() && events[next].frame < end; ++next) {
        const FrameEvent& event = events[next];
        const auto at = static_cast<std::size_t>(std::max<std::int64_t>(event.frame - from, 0));
        if (at > done) {
            render(done, at - done);
            done = at;
        }
        dispatch(event);
    }
    render(done, out.size() - done);
}

/// Soft knee: linear up to 0.75, then bending smoothly toward full scale.
[[nodiscard]] inline float limit(float sample) noexcept {
    constexpr float kKnee = 0.75f;
    constexpr float kRoom = 1.0f - kKnee;
    const float magnitude = std::abs(sample);
    if (magnitude <= kKnee) {
        return sample;
    }
    return std::copysign(kKnee + kRoom * std::tanh((magnitude - kKnee) / kRoom), sample);
}

/// Tells `sound`, made for this, all the `events` a track plays, so that its bank
/// has every sample that may take, wherever playback starts and whatever its
/// turns and chance pick (SoundChoice::asPlayed, ADR-0512).
inline void rehearse(TrackSound& sound, std::span<const FrameEvent> events) {
    sound.rehearse();
    for (const FrameEvent& event : events) {
        if (event.kind == EventKind::NoteOn && event.note.slideJoin) {
            NoteStrike again = event.note; // as HeldNotes strikes it, once it is slid into
            again.slideJoin = false;
            sound.noteOn(again);
        }
        tell(sound, event);
    }
    sound.goLive();
}

} // namespace ghostnote::audio::detail
