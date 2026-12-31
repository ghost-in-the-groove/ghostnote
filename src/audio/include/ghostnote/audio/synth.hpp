// SPDX-License-Identifier: AGPL-3.0-or-later
// The built-in synthesizer (ADR-0018).
#pragma once

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/performance.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::core {
struct Instrument;
}

namespace ghostnote::audio {

/// The requested recorded attack, independent of muting and note duration. The last three
/// are where a drummer who chooses strikes a drum (ADR-0514), on a kit that has the place.
enum class Attack : std::uint8_t {
    Auto,
    Down,
    Up,
    Finger,
    Middle,
    Slap,
    Pop,
    Tap,
    Harmonic,
    HatEdge,
    Rimshot,
    OffCentre,
};

/// Index 0 is the program's default. A named preset may override it even
/// when two successive sounds use the same MIDI program.
struct Stroke {
    // Share the last byte of a note event between the attack and the preset.
    constexpr Stroke(Attack requested = Attack::Auto) noexcept
        : value_(static_cast<std::uint8_t>(requested)) {}
    [[nodiscard]] constexpr Attack type() const noexcept {
        return static_cast<Attack>(value_ & 15U);
    }
    [[nodiscard]] constexpr std::uint8_t preset() const noexcept { return value_ >> 4U; }
    constexpr void setPreset(std::uint8_t index) noexcept {
        value_ = static_cast<std::uint8_t>((value_ & 15U) | (static_cast<unsigned>(index) << 4U));
    }
    friend bool operator==(const Stroke&, const Stroke&) = default;

private:
    std::uint8_t value_;
};
static_assert(sizeof(Stroke) == 1 && static_cast<unsigned>(Attack::OffCentre) < 16);

/// The sounds of the built-in synthesizer, one for each family of instruments.
enum class Timbre : std::uint8_t {
    Piano,     ///< pianos and electric pianos: struck, decaying partials
    Mallet,    ///< chromatic percussion and timpani: bright, bell-like, decaying
    Organ,     ///< organs, accordions and harmonicas: steady partials
    Guitar,    ///< guitars and other plucked strings
    Overdrive, ///< overdriven and distortion guitars: a plucked string through a clipper
    Bass,      ///< basses: a darker plucked string
    Bowed,     ///< strings, ensembles, pads: a filtered sawtooth with a slow attack
    Wind,      ///< brass, reeds, pipes and synth leads: a filtered sawtooth
    Drums,     ///< percussion: one sound per General MIDI percussion key
};

/// How a note is struck (ADR-0022). Plucked timbres (guitar, overdrive,
/// bass) play each touch differently; the others play every touch as Normal.
enum class Touch : std::uint8_t {
    Normal,
    PalmMute, ///< damped by the picking hand: dark, short
    Dead,     ///< fretting hand muting the string: a short, pitchless click
    Harmonic, ///< only the note's partial sounds: pure and bell-like
};

/// How a note is struck, as one value from the sequence to the sound that
/// plays it: what a note says of its attack is a field here, and every event,
/// held note and sound passes it on whole.
struct NoteStrike {
    constexpr NoteStrike() noexcept = default;
    constexpr NoteStrike(int struckKey, int struckVelocity, Touch how = Touch::Normal,
                         int onString = 0, Stroke stroke = Attack::Auto, int onStaff = 0,
                         std::uint16_t strikeId = 0) noexcept
        : key(static_cast<std::int8_t>(core::isMidi(struckKey) ? struckKey : -1)),
          velocity(static_cast<std::uint8_t>(std::clamp(struckVelocity, 0, 255))), touch(how),
          string(static_cast<std::int8_t>(onString)), attack(stroke),
          staff(static_cast<unsigned>(onStaff) & 127U), id(strikeId) {}

    std::int8_t key = 60;       ///< the MIDI key, 0-127; -1 for one outside them
    std::uint8_t velocity = 80; ///< 1-127
    Touch touch : 2 = Touch::Normal;
    bool slideIn : 1 = false;
    bool slideOut : 1 = false;
    bool slideJoin : 1 = false; ///< of one struck: the whole slide into it, from below with slideIn
    bool artificial : 1 = false;
    bool pedalled : 1 = false;  ///< it says where the hi-hat's pedal is, as hatPedal()
    bool sustained : 1 = false; ///< struck with the sustain pedal down (ADR-0516)
    /// The string of the tablature, 1 the first; 0 leaves it to the instrument.
    /// A drum's is the key of its kit it is struck on, or 0 (ADR-0507).
    std::int8_t string = 0;
    Stroke attack = Attack::Auto;
    /// The staff of its track the string is on: each has strings of its own.
    /// Below 128: it shares its byte with `varied`. A drum is on no string, and
    /// a hi-hat's pedal takes this place.
    std::uint8_t staff : 7 = 0;
    /// False for the same take every time (core::Track::variedTakes()).
    bool varied : 1 = true;
    /// Which strike of its track this is (ADR-0486): never that of another
    /// note still held. 0 for a note known by its key alone.
    std::uint16_t id = 0;
    /// The velocity the score gives where its player strays from it (ADR-0513), 0 for the same:
    /// it says which of the forces a sound was recorded at this one is, and `velocity` how loud.
    std::uint8_t written = 0;
    bool strum : 1 = false; ///< one contact on the leading string of a brush
    bool strumUp : 1 = false;
    /// How the hand lets go of its string, of a release: from 1, lifted with care, to 15, cut
    /// dry; 8 is as the sound has it and 0 does not say.
    std::uint8_t leaves : 4 = 0;
    /// Of a release: a ghost note takes its string, and the finger is not heard leaving it.
    bool hushed : 1 = false;
    /// Of a pitch change: the whammy bar makes it, which slackens the string.
    bool barred : 1 = false;
    /// Of a palm mute, how much of the palm is on the string, in percent (core::PalmMute,
    /// ADR-0523); 0 where it does not say, which is all of it. Of a release, over 0 where that
    /// palm stops the string, and not the finger that leaves it.
    std::uint8_t palm = 0;
    bool eased : 1 = false; ///< its pick only brushes the string, inside a quick run (ADR-0513)
    /// Which player of its library its track is: 0, or for a doubled one (core::Track::doubled())
    /// 1 to 3, by the doubled ones before it. Each starts on takes of its own.
    std::uint8_t player : 2 = 0;

    /// Where the pedal of the hi-hat struck is (core::HatPedal), -1 when it does not say.
    [[nodiscard]] constexpr int hatPedal() const noexcept { return pedalled ? staff : -1; }
    constexpr void setHatPedal(int pedal) noexcept {
        pedalled = true;
        staff = static_cast<unsigned>(pedal) & 127U;
    }

    friend bool operator==(const NoteStrike&, const NoteStrike&) = default;
};
static_assert(sizeof(NoteStrike) == 12); // events and held notes hold one each

/// A note already struck, as what follows it (its release, its glides) names
/// it (ADR-0486): the key it was struck on and which strike it was. A key
/// alone names the note struck with no identity.
struct NoteRef {
    constexpr NoteRef(int struckKey, std::uint16_t strikeId = 0) noexcept
        : key(struckKey), id(strikeId) {}
    constexpr NoteRef(const NoteStrike& note) noexcept
        : key(note.key), id(note.id), leaves(note.leaves), hushed(note.hushed), barred(note.barred),
          palmed(note.palm > 0) {}

    int key;
    std::uint16_t id;
    std::uint8_t leaves = 0; ///< NoteStrike's, as `hushed`: no part of which note it is
    bool hushed = false;
    bool barred = false;
    bool palmed = false; ///< of a release: the palm of the picking hand stops it

    friend bool operator==(const NoteRef& a, const NoteRef& b) noexcept {
        return a.key == b.key && a.id == b.id;
    }
};

/// The technique a library or a General MIDI program may have for a note struck
/// so (ADR-0445): its touch, or for a note without one its slap, pop or tap.
/// What the sampler plays and what the MIDI export writes.
[[nodiscard]] core::Technique techniqueOf(const NoteStrike& note) noexcept;

/// Lower-case name ("palm-mute"), as `ghostnote-cli` prints it.
[[nodiscard]] std::string_view touchName(Touch touch) noexcept;

/// The timbre for an instrument: drums for percussion, otherwise by the
/// family of its General MIDI program.
[[nodiscard]] Timbre timbreFor(const core::Instrument& instrument) noexcept;

/// Lower-case name ("guitar", "drums"), as `ghostnote-cli` prints it.
[[nodiscard]] std::string_view timbreName(Timbre timbre) noexcept;

/// A small polyphonic synthesizer that plays one track in one timbre.
///
/// Real-time safe after construction: noteOn(), noteOff(), releaseAll(),
/// reset() and render() never allocate, lock or throw. The output depends only
/// on the calls and the frames between them, not on how render() splits them.
class Synth {
public:
    static constexpr std::size_t kDefaultVoices = 32;

    Synth(Timbre timbre, double sampleRate, std::size_t voices = kDefaultVoices);
    ~Synth();
    Synth(Synth&&) noexcept;
    Synth& operator=(Synth&&) noexcept;
    Synth(const Synth&) = delete;
    Synth& operator=(const Synth&) = delete;

    [[nodiscard]] Timbre timbre() const noexcept { return timbre_; }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }

    /// Strikes a MIDI key (0-127) with a velocity (1-127) and a touch. When
    /// every voice sounds, the quietest released voice is taken, or else the
    /// oldest.
    void noteOn(int key, int velocity, Touch touch = Touch::Normal, std::uint16_t id = 0) noexcept;

    /// Releases every voice playing `note`. Drums ignore it and ring out.
    void noteOff(NoteRef note) noexcept;

    /// Moves the pitch of every voice still holding `note` to `cents` above
    /// the key (below when negative), in a straight line over `seconds`, or at
    /// once for 0: bends, slides, hammer-ons and vibrato (ADR-0023). A new
    /// note starts at its key. Drums ignore it.
    void glide(NoteRef note, double cents, double seconds) noexcept;

    /// Releases every voice.
    void releaseAll() noexcept;

    /// Silences every voice at once.
    void reset() noexcept;

    /// Plays everything at `gain` times its own level, 1 to start with.
    void setLevel(float gain) noexcept { level_ = gain; }

    /// Adds the next `out.size()` mono frames to `out`.
    void render(std::span<float> out) noexcept;
    void strikeDrum(int id, int velocity, float gain, float pan, bool brushes) noexcept;
    void renderDrums(std::span<float> left, std::span<float> right) noexcept;

    /// Voices still sounding, released ones included.
    [[nodiscard]] std::size_t activeVoices() const noexcept;

    struct Voice;

private:
    void renderBlock(std::span<float> out) noexcept;

    Timbre timbre_;
    double sampleRate_;
    std::vector<Voice> voices_;
    std::vector<float> strings_; ///< one delay line per voice for plucked strings
    std::size_t stringLength_ = 0;
    std::vector<float> scratch_;
    std::uint64_t struck_ = 0;      ///< notes struck so far, to find the oldest voice
    std::uint32_t minimumLife_ = 0; ///< frames a voice sounds before it may end
    float level_ = 1.0f;            ///< of all it plays, after its overdrive
    float followerFall_ = 0.0f;     ///< per-frame fall of a voice's level follower
    float toneCoefficient_ = 0.0f;  ///< the overdrive's tone filter
    float toneState_ = 0.0f;
};

} // namespace ghostnote::audio
