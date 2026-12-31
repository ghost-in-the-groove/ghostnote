// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

struct Instrument;
struct Note;
struct HatPedal;
class Track;

enum class DrumGroup : std::uint8_t {
    Kick,
    Snare,
    Hats,
    Toms,
    Ride,
    Crashes,
    Splash,
    China,
    Bells,
    Congas,
    Bongos,
    Timbales,
    Shakers,
    Triangle,
    Auxiliary,
    Other,
    Count
};
inline constexpr auto kDrumGroups = static_cast<std::size_t>(DrumGroup::Count);
struct DrumLevel {
    int volume = 100;
    int pan = 0;
    bool mute = false;
    bool solo = false;
    friend bool operator==(const DrumLevel&, const DrumLevel&) = default;
};
/// One entry of the source instrument's map. References are one-based in notes.
struct DrumSource {
    std::string piece{};
    std::string technique{};
    int midi = 38;
    int line = 0;
    int id = 38;
    friend bool operator==(const DrumSource&, const DrumSource&) = default;
};
/// How loud a song plays one group of the microphones of a sampled kit (ADR-0515): the value, 0
/// to 127, of the controller the kit gives that group.
struct DrumMicrophone {
    int controller = 0;
    int level = 0;
    friend bool operator==(const DrumMicrophone&, const DrumMicrophone&) = default;
};
struct DrumKit {
    std::vector<DrumSource> sources{};
    std::array<DrumLevel, kDrumGroups> levels{};
    bool brushes = false;
    /// The groups of microphones the song moves, by controller, each once. The others are as
    /// loud as the kit has them.
    std::vector<DrumMicrophone> microphones{};
    friend bool operator==(const DrumKit&, const DrumKit&) = default;
};
/// The head a stroke is written with. Side stick is a circled x in a drum map;
/// a drawing without that glyph may use an x.
enum class DrumHead : std::uint8_t { Normal, X, Diamond, CircleX };
/// The sign over a stroke that shares its head and its place with another of its piece: "o"
/// over an open one, "+" over a closed or a muted one.
enum class DrumMark : std::uint8_t { None, Open, Closed };
/// What a stroke is, said once (ADR-0470): its name, the group its mix level
/// belongs to, the key it sounds (`output`), the kit piece it belongs to
/// (`piece`, the id of its own lane), where and how it is written, and what it
/// stops while it rings. Notation, MusicXML, the sound banks and the window
/// read this row; none keeps a table of strokes of its own.
struct DrumSound {
    std::string_view name;
    DrumGroup group;
    int output;
    int piece;
    int step; ///< half staff spaces below the top line of a five-line staff (4 is the middle line)
    DrumHead head;
    bool foot;   ///< played with a foot: stems down when hands and feet share a staff
    int cuts;    ///< the output key a hit stops while that key rings; 0 for none
    bool silent; ///< a choke: it stops a sound and plays none
    DrumMark mark = DrumMark::None; ///< written over the note
};
/// The row of `id`. A variant with no place of its own is written where its piece is;
/// an id with no row is on the middle line with a normal head, named "Unmapped".
/// Extended IDs are stable editing identities, not universal MIDI assignments.
[[nodiscard]] DrumSound drumSound(int id) noexcept;
/// Whether `id` has a row of its own (else it is "Unmapped").
[[nodiscard]] bool drumKnown(int id) noexcept;
/// The stroke `drumSound()` names `name`; 0 when there is none.
[[nodiscard]] int drumNamed(std::string_view name) noexcept;
/// Whether `key` is outside General MIDI's percussion (27 to 87), where each kit has what it
/// likes: a drum note of that pitch is that key of its kit (ADR-0507), and its articulation, if
/// any, how it is written and what plays it on a kit without the key.
[[nodiscard]] constexpr bool drumKitKey(int key) noexcept {
    return key < 27 || key > 87;
}
/// Whether the pedal opens and closes stroke `id`: a hi-hat struck with a stick, closed (42),
/// half-open (92) or open (46).
[[nodiscard]] constexpr bool drumOnPedal(int id) noexcept {
    return id == 42 || id == 92 || id == 46;
}
/// Where the pedal (HatPedal) is under a hi-hat that says no more than its stroke.
[[nodiscard]] constexpr int hatPedalOf(int stroke) noexcept {
    return stroke == 42 ? 96 : stroke == 92 ? 48 : 32;
}
/// From where on the pedal the score writes a hi-hat closed, and half-open. Some electronic
/// kits go no further than 90 with the pedal down.
inline constexpr int kHatClosed = 88;
inline constexpr int kHatHalfOpen = 44;
/// The stroke a hi-hat struck with its pedal at `pedal` is written as.
[[nodiscard]] constexpr int hatStrokeAt(int pedal) noexcept {
    return pedal >= kHatClosed ? 42 : pedal >= kHatHalfOpen ? 92 : 46;
}
/// Where the pedal is under `note`, as it says or as its stroke puts it; -1 when it is no
/// hi-hat struck with a stick.
[[nodiscard]] int hatPedalOf(const Note& note) noexcept;
/// Puts the pedal of the hi-hat `note` at `pedal` (ADR-0508). Its stroke follows, and its pitch
/// stays: the place of the hat it is struck on (42 the tip, 46 the edge, any key of the kit's
/// own). Without a value it is the plain note of its stroke again. Nothing for any other drum.
void setHatPedal(Note& note, HatPedal pedal);
/// Whether a hi-hat of `track`, a drum track, says where its pedal is.
[[nodiscard]] bool tellsHatPedal(const Track& track);
/// The stroke each key of a kit is written as; 0 for a key that is only itself, `kDrumByPedal`
/// for a place of the hi-hat, whose pedal says the stroke.
using DrumKeys = std::array<std::uint8_t, 128>;
inline constexpr std::uint8_t kDrumByPedal = 128;
/// Strikes `note` on another key of its kit, written as `stroke` there (DrumKeys). From one place
/// of the hi-hat to another it keeps how far open it is; elsewhere it forgets it.
void strikeDrumKey(Note& note, int key, int stroke);
/// The note of stroke `id`: the key it sounds as its pitch and, when that key alone does not say
/// the stroke (a rimshot sounds key 40, a shaker key 70), `id` as its articulation. Every
/// reader and every entry makes a drum note this way, so one stroke is one note whichever file
/// it came from.
[[nodiscard]] Note drumNote(int id);
/// The note for a General MIDI percussion key read from a file. Keys 27 to 87 that the table
/// names are strokes of their own (key 82 is the shaker); any other key, and the extended ids
/// (91 and up), which are no universal MIDI assignments, are only the key they sound.
[[nodiscard]] Note drumNoteOfKey(int key);
/// The key a stroke is written as in a format that has General MIDI keys only: its own id when
/// that is one of keys 27 to 87 the table names, else the key it sounds. The inverse of
/// `drumNoteOfKey()` for those strokes, so a file that is read and written keeps its keys.
[[nodiscard]] int drumExchangeKey(int id) noexcept;
/// The key a drum note is exchanged as: that of its stroke when it names one, else its own key
/// (a key read from a file stays itself, even one that is the id of an extended stroke).
[[nodiscard]] int drumExchangeKey(const Note& note) noexcept;
/// The one-based source of `kit` that `note`'s key alone names: the only entry whose key and
/// stroke are the key; 0 when there is none, several, a stroke of its own (the note names it)
/// or `kit` has none.
[[nodiscard]] std::uint8_t impliedDrumSource(const DrumKit* kit, const Note& note) noexcept;
/// The General MIDI key (35 to 81) written at `step` with `head`: the first one with that
/// step and head, else the first with that step, else -1. The inverse of the row for a
/// reader that has only a position on the staff.
[[nodiscard]] int drumIdAt(int step, DrumHead head) noexcept;
[[nodiscard]] std::string_view drumGroupName(DrumGroup group) noexcept;
[[nodiscard]] int drumId(const Note& note) noexcept;
[[nodiscard]] int drumLaneKey(const Note& note) noexcept;
/// The lane (1 is the top) of the kit piece whose key is `laneKey` (a `drumLaneKey()` or the
/// key of a `drumPieces()` entry); 0 when the kit has no such lane.
[[nodiscard]] int drumLaneOf(int laneKey) noexcept;
/// The key of lane `lane` (1 is the top); 0 outside the lanes.
[[nodiscard]] int drumLaneKeyAt(int lane) noexcept;
/// The lane of `note` on a drum staff, by its stroke (never by the key it sounds: a rimshot
/// sounds key 40 and lies with the snare); 0 when the kit has no lane for it (a conga, a
/// shaker). A caller that must put such a note somewhere puts it after the lanes
/// (`drumLaneOrder()`), never in lane 1.
[[nodiscard]] int drumLane(const Note& note) noexcept;
/// Where a note sorts among the lanes: its lane less one, and the number of lanes for a note
/// that has none.
[[nodiscard]] std::size_t drumLaneOrder(const Note& note) noexcept;
[[nodiscard]] int drumChoice(int laneKey, int digit) noexcept;
/// The microphones `instrument` moves; none for one without a kit.
[[nodiscard]] std::span<const DrumMicrophone>
drumMicrophones(const Instrument& instrument) noexcept;
/// Whether the kits of two drum tracks are the same but for their microphones, which a sound
/// takes as it plays. No kit is as one with nothing set.
[[nodiscard]] bool sameDrumsButMicrophones(const Instrument& a, const Instrument& b) noexcept;
[[nodiscard]] DrumLevel drumMix(const Instrument& instrument, int id) noexcept;
/// A choke stops the sound of its piece and plays none (`drumSound(id).silent`).
[[nodiscard]] bool drumChoke(int id) noexcept;
struct DrumUsage {
    std::array<std::size_t, 128> used{};
    std::array<std::size_t, kDrumGroups> hits{};
    std::array<std::size_t, kDrumGroups> measures{};
    std::array<std::array<std::size_t, 4>, kDrumGroups> voices{};
    bool kit = false;
    bool pads = false;
    [[nodiscard]] bool mixed() const noexcept { return kit && pads; }
};
[[nodiscard]] DrumUsage inspectDrums(const Track& track);
} // namespace ghostnote::core
