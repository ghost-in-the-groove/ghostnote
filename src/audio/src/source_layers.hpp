// SPDX-License-Identifier: AGPL-3.0-or-later
// The layers of a track's sound that a rig's octaver and whammy pedal make
// from its notes (ADR-0410, section 7).
#pragma once

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "track_rigs.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// What a rig's octaver and whammy pedal make of a track's notes: its sound
/// struck again once for each layer, each moved by its interval and at its
/// level. The octaver's dry sound and layers times the whammy's dry sound and
/// layer, one sound for each pair whose level is not 0: at most six. A rig
/// with neither makes one layer, the dry sound as it is.
struct SourceLayers {
    struct Layer {
        double interval = 0.0; ///< semitones, fixed
        bool whammy = false;   ///< whether the whammy's moving interval adds to it
        double level = 1.0;    ///< a gain

        friend bool operator==(const Layer&, const Layer&) = default;
    };

    std::vector<Layer> layers{Layer{}};
    /// The whammy's interval with the pedal back and forward, in semitones.
    double heel = 0.0;
    double toe = 0.0;
    /// Where the whammy pedal stands, 0 to 1, when no lane moves it.
    double position = 1.0;
    /// Whether the whammy's position follows a lane, and that lane (0 to 1,
    /// in seconds of the song), empty when the sequence made none.
    bool follows = false;
    std::vector<MixPoint> lane{};

    /// Whether it is the dry sound as it is: nothing to layer.
    [[nodiscard]] bool plain() const noexcept {
        return layers.size() == 1 && layers[0].interval == 0.0 && !layers[0].whammy &&
               layers[0].level == 1.0;
    }

    /// Whether `other` makes the same sounds, each the same interval apart
    /// and the whammy following the same lane: its levels and the pedal's
    /// position by hand may differ, and a sound of these takes them as they
    /// come (LayeredSound::take()).
    [[nodiscard]] bool sameShape(const SourceLayers& other) const noexcept;
};

/// The layers `rig` makes at its source (core::madeAtSource()): its octaver
/// and its whammy pedal, those bypassed left out, the whammy's position
/// following `lane` when it follows one or a macro, a lane or a snapshot
/// moves it (sourceLane()). The rig is taken as it stands: its macros'
/// values, no changes during the song. A rig with neither pedal, or none,
/// makes the dry sound.
[[nodiscard]] SourceLayers sourceLayersOf(const core::Rig* rig,
                                          std::optional<std::span<const MixPoint>> lane);

/// The lane source the whammy pedal of `rig` follows with its position, if
/// it has one that does.
[[nodiscard]] std::optional<core::LaneSource> whammyFollows(const core::Rig* rig);

/// The lane that moves the position of the whammy pedal of `rig`, track
/// `track`'s, in `sequence`, 0 to 1 in seconds of the song: the score lane it
/// follows, or else what a macro, a lane of its own or a snapshot makes of
/// it (Sequence::sourceMotion()); none when the sequence made none.
[[nodiscard]] std::optional<std::vector<MixPoint>>
sourceLane(const Sequence& sequence, std::size_t track, const core::Rig* rig);

/// What a track's rigs make at their source (ADR-0410, section 7; ADR-0432):
/// one sound for each layer any of them makes, shared by the rigs that make
/// it, each rig's levels of them taking its share of the sound as the rig
/// changes. A layer of the same interval is one sound however many rigs
/// make it; a whammy's layers are its own rig's, moved by its pedal.
struct TrackLayers {
    static constexpr std::size_t kNoPedal = static_cast<std::size_t>(-1);
    struct Member {
        double interval = 0.0;        ///< semitones, fixed
        std::size_t pedal = kNoPedal; ///< the whammy pedal whose interval adds to it
        friend bool operator==(const Member&, const Member&) = default;
    };
    /// A whammy pedal: its rig's (SourceLayers).
    struct Pedal {
        double heel = 0.0;
        double toe = 0.0;
        double position = 1.0;
        bool follows = false;
        std::vector<MixPoint> lane{};
        friend bool operator==(const Pedal&, const Pedal&) = default;
    };
    /// A rig the track plays (core::usedRigs()): its level of each member,
    /// 0 for those it does not make, and its share of the sound, a RigLane's
    /// points (none: the whole of it, for the first rig, or nothing).
    struct Played {
        core::RigId id = 0;
        std::vector<double> levels{1.0};
        std::vector<MixPoint> share{};
        friend bool operator==(const Played&, const Played&) = default;
    };

    std::vector<Member> members{Member{}};
    std::vector<Pedal> pedals{};
    std::vector<Played> rigs{Played{}};

    /// Whether every rig plays the dry sound as it is: nothing to layer.
    [[nodiscard]] bool plain() const noexcept;
    /// Whether `other` makes the same sounds for the same rigs, each rig
    /// making the same of them, with the same pedals but for where they
    /// stand by hand (fits()), and the same lanes and shares.
    [[nodiscard]] bool sameShape(const TrackLayers& other) const noexcept;
    /// sameShape() but for the lanes and the shares: what a song read
    /// without its sequence can say.
    [[nodiscard]] bool fits(const TrackLayers& other) const noexcept;
};

/// The layers of one rig, always in force.
[[nodiscard]] TrackLayers trackLayersOf(const SourceLayers& layers);

/// The layers the rigs `track` plays make (core::usedRigs()), with the
/// lanes and shares `sequence` makes for it as its track `t`, none when
/// `sequence` is null.
[[nodiscard]] TrackLayers trackLayersOf(const core::Track& track, const Sequence* sequence,
                                        std::size_t t);
/// The same of a track's `rigs` and the `changes` between them, without its
/// sequence.
[[nodiscard]] TrackLayers trackLayersOf(std::span<const core::Rig> rigs,
                                        std::span<const core::RigChange> changes);

/// A track's sound of several layers (TrackLayers): the notes struck on
/// each layer's sound moved by its whole semitones, so that each plays the
/// sample made nearest its pitch, the rest of the interval glided; every
/// glide and legato moved with them. A whammy's interval follows its lane
/// on a grid of kGlideFrames frames of the song, each step glided over the
/// next grid's frames, so that it sounds the same however the frames are cut
/// into blocks (position()); its notes bend smoothly, never struck again.
///
/// Each layer sounds at the sum of its rigs' levels times their shares of
/// the sound (RigShare), so that at a change of rig the layers move with the
/// rigs' inputs over the same frames. A layer no rig fed makes sounds
/// nothing and holds no voice: it is cut once its rigs' shares are down,
/// and when one comes up it strikes the notes held then on its keys, from
/// the frame the share starts to rise. These frames are worked out when it
/// is made: the audio thread learns nothing new.
class LayeredSound final : public TrackSound {
public:
    /// A sound of `layers` (not plain()), from one sound of `sounds` for
    /// each member, in order, at `sampleRate`.
    LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds, const TrackLayers& layers,
                 double sampleRate);
    LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds, const SourceLayers& layers,
                 double sampleRate);
    ~LayeredSound() override;
    LayeredSound(const LayeredSound&) = delete;
    LayeredSound& operator=(const LayeredSound&) = delete;
    LayeredSound(LayeredSound&&) = delete;
    LayeredSound& operator=(LayeredSound&&) = delete;

    /// Control thread: takes the levels and the pedals' positions by hand of
    /// `layers`, which fits(): each glides there from the next grid step on.
    /// Never allocates or waits.
    void take(const TrackLayers& layers) noexcept;
    void take(const SourceLayers& layers) noexcept;

    /// Control thread: the pedal of the whammy of rig `rig` is held at
    /// `position`, 0 to 1, over its lane and where take() stands it, from
    /// the next grid step on, or let go with none, gliding either way
    /// (Player::previewRig(), ADR-0441). Returns false for a rig whose whammy
    /// makes none of its layers. Never allocates or waits.
    bool holdPosition(core::RigId rig, std::optional<double> position) noexcept;
    /// Control thread: the levels of rig `rig` are held at `layers`', which
    /// it fits(), over those take() hands it; let go with letGoLevels().
    /// Returns false, holding nothing, when it does not fit. Never allocates
    /// or waits.
    bool holdLevels(core::RigId rig, const TrackLayers& layers) noexcept;
    void letGoLevels(core::RigId rig) noexcept;

    /// Whether it plays `layers` but for their levels, the positions by hand
    /// and the lanes' points (TrackLayers::fits()), which take() and a load
    /// hand over.
    [[nodiscard]] bool fits(const TrackLayers& layers) const noexcept;

    void noteOn(NoteStrike note) noexcept override;
    /// 0: its layers are struck together, when the note is.
    [[nodiscard]] std::int64_t leadOf(NoteStrike /*note*/) const noexcept override { return 0; }
    void noteOnAhead(NoteStrike note, std::int64_t /*frames*/) noexcept override { noteOn(note); }
    void noteOffAhead(NoteRef note) noexcept override { noteOff(note); }
    void noteOff(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void glide(NoteRef note, double cents, double seconds) noexcept override;
    void pedal(NoteRef note, int pedal) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool drags(NoteStrike /*note*/, int /*key*/,
                             bool /*up*/) const noexcept override {
        return false;
    }
    void drag(NoteStrike note, double cents) noexcept override { glide(note, cents, 0.0); }
    [[nodiscard]] bool joins(NoteStrike /*note*/, int /*key*/,
                             bool /*up*/) const noexcept override {
        return false;
    }
    [[nodiscard]] int scrapeKey() const noexcept override { return -1; }
    void changeProgram(int program) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void position(std::int64_t frame) noexcept override;
    void setLevel(float gain) noexcept override;
    void rehearse() override;
    void goLive() noexcept override;
    void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept override;
    void render(std::span<float> out) noexcept override;
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

    /// How many sounds it plays: one for each layer.
    [[nodiscard]] std::size_t layerCount() const noexcept { return members_.size(); }
    /// How many of them sound now: those a rig feeds.
    [[nodiscard]] std::size_t awakeLayers() const noexcept;

private:
    struct Member {
        std::unique_ptr<TrackSound> sound{};
        double interval = 0.0;
        std::size_t pedal = TrackLayers::kNoPedal;
        int shift = 0;                       // the semitones its keys are struck away
        std::vector<std::int64_t> toggles{}; // where it wakes or sleeps, in turn
        bool awakeFirst = false;             // whether it sounds before the first toggle
        bool awake = false;                  // as it is now
        std::vector<std::size_t> rigs{};     // the rigs that make it
    };
    struct Pedal {
        double heel = 0.0;
        double toe = 0.0;
        bool follows = false;
        std::vector<MixPoint> lane{};
        double wetFrom = 0.0; // its interval at stepStart_...
        double wetTo = 0.0;   // ...and at stepEnd_
        bool wasMoving = false;
    };
    // A rig's level of a member, glided to over a grid step when it changes.
    struct Gain {
        double gain = 0.0;
        double to = 0.0;
        double step = 0.0;
        std::int64_t left = 0;
    };
    // The sequencer's glide of a note: from `from` to `to` cents over
    // `length` frames from `start`.
    struct Bend {
        double from = 0.0;
        double to = 0.0;
        std::int64_t start = 0;
        std::int64_t length = 0;
    };

    // The interval of pedal `p` at the song's frame `frame`, in semitones.
    [[nodiscard]] double wetAt(std::size_t p, std::int64_t frame) const noexcept;
    // The interval of pedal `p` as it glides at the current frame.
    [[nodiscard]] double wetNow(std::size_t p) const noexcept;
    // Cents `m` sounds off the key it is struck on at the current frame, or
    // as the pedal stands at the end of the step (`atEnd`).
    [[nodiscard]] double rest(const Member& m, bool atEnd) const noexcept;
    [[nodiscard]] bool moving(const Member& m) const noexcept;
    // Where the sequencer's glide `bend` has the pitch at `frame`.
    [[nodiscard]] static double bendAt(const Bend& bend, std::int64_t frame) noexcept;
    // Whether member `m` sounds at `frame`, and the next frame after it
    // where that changes, if any before `limit`.
    [[nodiscard]] static bool awakeAt(const Member& m, std::int64_t frame) noexcept;
    [[nodiscard]] static std::int64_t nextToggle(const Member& m, std::int64_t frame,
                                                 std::int64_t limit) noexcept;
    // Strikes a note held on member `m` as it sounds now.
    void strike(Member& m, const NoteTable<Bend>::Entry& held) noexcept;
    // Wakes or puts to sleep the members as they are at the current frame.
    void wake() noexcept;
    // At a step of the grid, or after a jump: the pedals' next values and
    // the levels taken, glided to over the rest of the grid's block.
    void step() noexcept;
    // The frames of `left` (and `right`, when stereo), from the current one
    // to at most the next step of the grid or toggle.
    void play(std::span<float> left, std::span<float> right) noexcept;
    void playPiece(std::span<float> left, std::span<float> right) noexcept;

    std::vector<Member> members_;
    std::vector<Pedal> pedals_;
    std::vector<core::RigId> rigIds_;         // by rig
    std::vector<RigShare> shares_;            // by rig
    std::vector<std::atomic<double>> levels_; // by rig then member, by hand
    std::vector<std::atomic<double>> hands_;  // by pedal: where it stands by hand
    // The same held (holdLevels(), holdPosition()): not a number for none.
    std::vector<std::atomic<double>> heldLevels_;
    std::vector<std::atomic<double>> heldHands_;
    std::vector<Gain> gains_;         // by rig then member
    NoteTable<Bend> held_;            // for the pedals and the layers joining them
    std::vector<float> scratchLeft_;  // a grid's frames
    std::vector<float> scratchRight_; // a grid's frames, when stereo
    std::vector<float> gainFrames_;   // a grid's frames
    double rate_;
    bool stereo_ = false;
    std::int64_t frame_ = 0;     // the song's frame of the next render
    bool jumped_ = true;         // the next render starts after a jump
    std::int64_t stepStart_ = 0; // where the current glide started...
    std::int64_t stepEnd_ = 0;   // ...and the grid's block ends
};

/// The sound of a track of `instrument` that plays `programs` with the
/// layers `layers` make, from `bank` at `sampleRate`: soundFor()'s as it is
/// when they are plain(), otherwise a LayeredSound of one of soundFor()'s
/// for each layer. Not real-time safe.
[[nodiscard]] std::unique_ptr<TrackSound> layeredSoundFor(const SoundBank& bank,
                                                          const core::Instrument& instrument,
                                                          std::span<const int> programs,
                                                          double sampleRate, bool driven,
                                                          const TrackLayers& layers);
[[nodiscard]] std::unique_ptr<TrackSound> layeredSoundFor(const SoundBank& bank,
                                                          const core::Instrument& instrument,
                                                          std::span<const int> programs,
                                                          double sampleRate, bool driven,
                                                          const SourceLayers& layers);

} // namespace ghostnote::audio::detail
