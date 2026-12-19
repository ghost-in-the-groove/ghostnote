// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

struct Instrument;
struct Note;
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
struct DrumKit {
    std::vector<DrumSource> sources{};
    std::array<DrumLevel, kDrumGroups> levels{};
    bool brushes = false;
    friend bool operator==(const DrumKit&, const DrumKit&) = default;
};
struct DrumSound {
    std::string_view name;
    DrumGroup group;
    int output;
    int piece;
};
/// Extended IDs are stable editing identities, not universal MIDI assignments.
[[nodiscard]] DrumSound drumSound(int id) noexcept;
[[nodiscard]] std::string_view drumGroupName(DrumGroup group) noexcept;
[[nodiscard]] int drumId(const Note& note) noexcept;
[[nodiscard]] int drumLaneKey(const Note& note) noexcept;
[[nodiscard]] int drumChoice(int laneKey, int digit) noexcept;
[[nodiscard]] DrumLevel drumMix(const Instrument& instrument, int id) noexcept;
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
