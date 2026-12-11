// SPDX-License-Identifier: AGPL-3.0-or-later
// The layers of a track's sound that a rig's octaver and whammy pedal make
// from its notes (ADR-0410, section 7).
#pragma once

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/rig.hpp>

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
/// following `lane` when it follows one (the lane of its follow's source,
/// Sequence::scoreLane()). A rig with neither, or none, makes the dry sound.
[[nodiscard]] SourceLayers sourceLayersOf(const core::Rig* rig,
                                          std::optional<std::span<const MixPoint>> lane);

/// The lane source the whammy pedal of `rig` follows with its position, if
/// it has one that does.
[[nodiscard]] std::optional<core::LaneSource> whammyFollows(const core::Rig* rig);

/// The lane the whammy pedal of `rig`, track `track`'s, follows in
/// `sequence`, if it follows one the sequence made.
[[nodiscard]] std::optional<std::span<const MixPoint>>
sourceLane(const Sequence& sequence, std::size_t track, const core::Rig* rig);

/// A track's sound of several layers (SourceLayers): the notes struck on
/// each layer's sound moved by its whole semitones, so that each plays the
/// sample made nearest its pitch, the rest of the interval glided; every
/// glide and legato moved with them. The whammy's interval follows its lane
/// on a grid of kGlideFrames frames of the song, each step glided over the
/// next grid's frames, so that it sounds the same however the frames are cut
/// into blocks (position()); its notes bend smoothly, never struck again.
class LayeredSound final : public TrackSound {
public:
    /// A sound of `layers` (not plain()), from one sound of `sounds` for
    /// each, in order, at `sampleRate`.
    LayeredSound(std::vector<std::unique_ptr<TrackSound>> sounds, const SourceLayers& layers,
                 double sampleRate);
    ~LayeredSound() override;
    LayeredSound(const LayeredSound&) = delete;
    LayeredSound& operator=(const LayeredSound&) = delete;
    LayeredSound(LayeredSound&&) = delete;
    LayeredSound& operator=(LayeredSound&&) = delete;

    /// Control thread: takes the levels and the pedal's position by hand of
    /// `layers`, which has sameShape(): each glides there from the next grid
    /// step on. Never allocates or waits.
    void take(const SourceLayers& layers) noexcept;

    /// Whether it plays `layers` but for their levels, the position by hand
    /// and the lane's points (SourceLayers::sameShape()), which take() and a
    /// load hand over.
    [[nodiscard]] bool fits(const SourceLayers& layers) const noexcept;

    void noteOn(int key, int velocity, Touch touch) noexcept override;
    void noteOff(int key) noexcept override;
    void glide(int key, double cents, double seconds) noexcept override;
    void legato(int key, double cents, int velocity) noexcept override;
    void changeProgram(int program) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void position(std::int64_t frame) noexcept override;
    void render(std::span<float> out) noexcept override;
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

    /// How many sounds it plays: one for each layer.
    [[nodiscard]] std::size_t layerCount() const noexcept { return members_.size(); }

private:
    struct Member {
        std::unique_ptr<TrackSound> sound;
        double interval = 0.0; // semitones, fixed
        bool whammy = false;   // whether the whammy's interval adds to it
        int shift = 0;         // the semitones its keys are struck away
        double gain = 1.0;     // as it stands
        double gainTo = 1.0;   // where it glides
        double gainStep = 0.0; // by frame
        std::int64_t gainLeft = 0;
    };
    // The sequencer's glide of a key: from `from` to `to` cents over
    // `length` frames from `start`.
    struct Bend {
        double from = 0.0;
        double to = 0.0;
        std::int64_t start = 0;
        std::int64_t length = 0;
    };

    // The whammy's interval at the song's frame `frame`, in semitones.
    [[nodiscard]] double wetAt(std::int64_t frame) const noexcept;
    // The whammy's interval as it glides at the current frame.
    [[nodiscard]] double wetNow() const noexcept;
    // Where the sequencer's glide of `key` has the pitch at `frame`.
    [[nodiscard]] double bendAt(int key, std::int64_t frame) const noexcept;
    // At a step of the grid, or after a jump: the whammy's next value and
    // the levels taken, glided to over the rest of the grid's block.
    void step() noexcept;
    // The frames of `left` (and `right`, when stereo), from the current one
    // to at most the next step of the grid.
    void play(std::span<float> left, std::span<float> right) noexcept;
    void playPiece(std::span<float> left, std::span<float> right) noexcept;

    std::vector<Member> members_;
    std::vector<std::atomic<double>> levels_; // by member, by hand
    std::vector<Bend> bends_;                 // by key
    std::vector<std::uint8_t> held_;          // by key: whether its note is held
    std::vector<MixPoint> lane_;              // the whammy's position, 0 to 1
    std::vector<float> scratchLeft_;          // a grid's frames
    std::vector<float> scratchRight_;         // a grid's frames, when stereo
    double rate_;
    double heel_;
    double toe_;
    std::atomic<double> position_; // by hand, when no lane moves it
    bool stereo_ = false;
    bool whammy_ = false;        // whether a member follows the whammy
    bool follows_ = false;       // whether the whammy follows a lane
    std::int64_t frame_ = 0;     // the song's frame of the next render
    bool jumped_ = true;         // the next render starts after a jump
    std::int64_t stepStart_ = 0; // where the current glide started...
    std::int64_t stepEnd_ = 0;   // ...and the grid's block ends
    double wetFrom_ = 0.0;       // the whammy's interval at stepStart_...
    double wetTo_ = 0.0;         // ...and at stepEnd_
    bool wasMoving_ = false;     // whether it moved in the block before
};

/// The sound of a track of `instrument` that plays `programs` with the
/// layers `layers` make, from `bank` at `sampleRate`: soundFor()'s as it is
/// when they are plain(), otherwise a LayeredSound of one of soundFor()'s
/// for each layer. Not real-time safe.
[[nodiscard]] std::unique_ptr<TrackSound> layeredSoundFor(const SoundBank& bank,
                                                          const core::Instrument& instrument,
                                                          std::span<const int> programs,
                                                          double sampleRate, bool undriven,
                                                          const SourceLayers& layers);

} // namespace ghostnote::audio::detail
