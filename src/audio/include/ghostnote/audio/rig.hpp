// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig as the audio thread runs it (ADR-0410, section 4): its blocks
// in a row, in place in the track's frames, mono until a block that makes two
// sides.
#pragma once

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::audio {

/// What a block of a kind does to the width of the frames it gets
/// (ADR-0410, section 4): fixed by kind, never by a value, so that a knob
/// never changes the rig's structure.
enum class KindWidth : std::uint8_t {
    Either,   ///< runs at the width it gets
    TwoSides, ///< makes two sides of one: from it on, the rig is stereo
    Mono,     ///< runs in mono: two sides reaching it are summed first
};

/// The width of `kind`'s blocks: a delay and a reverb make two sides; the
/// drives run in mono (and gates, the amp, captures and cabinets will).
[[nodiscard]] KindWidth kindWidth(core::EffectKind kind) noexcept;

/// Whether a track plays `rig`: one in a row (core::inARow()). Rigs whose
/// paths run side by side wait for their engine (ADR-0410, task 4): a track
/// whose rig is one plays as a track without a rig.
[[nodiscard]] bool playsRig(const core::Rig& rig) noexcept;

/// A rig in a row (playsRig()) made into processors that run over blocks of
/// a track's frames in place, after its sound and before its chain
/// (ADR-0410). The blocks run as EffectChains do (ADR-0340): their values
/// through atomics, a bypass crossfaded, asleep once input and tail are
/// silent, the same samples however the frames are cut into blocks.
///
/// Width: a mono sound stays mono until a block that makes two sides; there
/// its frames are widened, half on each side, as a stereo sound's are
/// (ADR-0207). Two sides reaching a block that runs in mono are summed. Where
/// the width turns, the rig runs its blocks as a new section, each section
/// one chain. A rig that ends mono over a stereo sound gives its frames
/// widened, so that the track stays stereo.
///
/// Threads as for EffectChain: made on the control thread or a worker,
/// update() from the control thread, process() and sleep() on the audio
/// thread.
class Rig {
public:
    /// The width of a kind's blocks (kindWidth(), or another for tests).
    using WidthOf = KindWidth (*)(core::EffectKind) noexcept;

    /// A rig with no block: process() leaves the frames as they are.
    Rig() noexcept;
    /// The blocks of `rig`, which must play (playsRig()) and pass
    /// core::checkRig(), at `sampleRate`, over a sound in stereo or not
    /// (`stereoIn`), what they time in note values following `tempi`
    /// (Sequence::tempi()). Not real-time safe.
    Rig(const core::Rig& rig, double sampleRate, bool stereoIn,
        std::span<const TempoPoint> tempi = {}, WidthOf widthOf = kindWidth);
    ~Rig();
    Rig(Rig&&) noexcept;
    Rig& operator=(Rig&&) noexcept;
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    /// Whether its output has two sides: its sound's, or a block's that
    /// makes them. Its track is then a stereo track (ADR-0207).
    [[nodiscard]] bool stereo() const noexcept { return stereoOut_; }

    /// Whether its sound comes in with two sides.
    [[nodiscard]] bool stereoIn() const noexcept { return stereoIn_; }

    /// Whether a block follows the tempo, so that it runs on the song's
    /// frames (process() with a frame).
    [[nodiscard]] bool moves() const noexcept { return moves_; }

    /// Whether it holds `rig`'s blocks' kinds in the same order, and its
    /// cabinets the responses `rig`'s files and blends make, so that
    /// update() takes their values.
    [[nodiscard]] bool fits(const core::Rig& rig) const noexcept;

    /// Control thread: hands every block's values and bypass flag of `rig`
    /// to the audio thread, which takes them at its next block. Returns
    /// false, handing nothing over, when it does not fit `rig`.
    bool update(const core::Rig& rig) noexcept;

    /// Any thread: whether a rig made of `rig` over the same width of sound
    /// and `tempi` would be this one at other values, so that this one may
    /// be kept in its place (EffectChain::carries()): its cabinets then take
    /// their responses from offerResponses().
    [[nodiscard]] bool carries(const core::Rig& rig, bool stereoIn,
                               std::span<const TempoPoint> tempi) const;

    /// The thread that prepares the song (a worker), one at a time: hands
    /// each cabinet of `rig` (which it carries()) the response its files and
    /// blend make, where they changed: prepared there and kept once for every
    /// track (detail::cabinetResponse()), crossfaded in by the audio thread
    /// (ADR-0410, section 10). A cabinet with no file, or one whose files
    /// make no response, passes the sound through. Not real-time safe.
    void offerResponses(const core::Rig& rig);

    /// Audio thread: runs the rig over a track's frames in place: `left`,
    /// and `right` when the sound or the rig is stereo (empty otherwise, of
    /// the same size as `left` then).
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: as above, the frames being the song's from `frame` on,
    /// or, `held`, all at `frame` (EffectChain::process()).
    void process(std::span<float> left, std::span<float> right, std::int64_t frame,
                 bool held) noexcept;

    /// Audio thread: forgets what it was running, as after a seek.
    void sleep() noexcept;

    /// Whether a block has a tail still to run.
    [[nodiscard]] bool awake() const noexcept;

    /// Audio thread, or any thread while it does not run: the frames by
    /// which its output lags its input (EffectChain::latency()).
    [[nodiscard]] std::int64_t latency() const noexcept;

    /// Any thread: the frames a rig of `rig`'s blocks would be late by once
    /// its values have settled (EffectChain::latencyOf()). Not real-time
    /// safe.
    [[nodiscard]] static std::int64_t latencyOf(const core::Rig& rig, double sampleRate,
                                                bool exporting = false);

    /// Control thread, before it runs: its blocks are to be exported
    /// (EffectChain::forExport()).
    void forExport() noexcept;

    /// How many sections its blocks run in, the width turning between two.
    [[nodiscard]] std::size_t sections() const noexcept { return sections_.size(); }

private:
    // What happens to the frames before a section's blocks.
    enum class Turn : std::uint8_t { None, Widen, Sum };

    struct Section {
        Turn turn = Turn::None;
        std::size_t first = 0; // its first block's place in the rig
        EffectChain chain{};
    };

    // Runs every section over the frames, with `run(chain, left, right)`.
    template <typename Run>
    void runSections(std::span<float> left, std::span<float> right, Run&& run) noexcept;

    // The files and blend a cabinet's response was made of.
    struct CabinetKey {
        std::vector<core::Sha256> files;
        double blend = 0.0;
        bool operator==(const CabinetKey&) const = default;
    };
    [[nodiscard]] static CabinetKey cabinetKey(const core::RigBlock& block);
    // Whether it holds `rig`'s blocks' kinds in the same order.
    [[nodiscard]] bool holdsKinds(const core::Rig& rig) const noexcept;
    // The section and place in it of block `block`.
    [[nodiscard]] std::pair<std::size_t, std::size_t> placeOf(std::size_t block) const noexcept;

    std::vector<Section> sections_;
    std::size_t blocks_ = 0;
    bool stereoIn_ = false;
    bool stereoOut_ = false;
    bool ends_ = false; // its last section runs in stereo
    bool moves_ = false;
    // Each block's: its cabinet's key, empty for any other kind.
    std::vector<CabinetKey> offered_;
    double sampleRate_ = 0.0;
};

} // namespace ghostnote::audio
