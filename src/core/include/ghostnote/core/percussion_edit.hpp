// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/percussion.hpp>

#include <optional>
namespace ghostnote::core {
/// Index one open kit. Keep only the shared handles needed to recognise
/// unchanged measures. An ordinary edit revisits notes in one measure.
class DrumIndex {
public:
    const DrumUsage& update(const Track& track);

private:
    DrumUsage usage_{};
    std::vector<SharedValue<Measure>> previous_{};
    std::size_t staves_ = 0;
};

/// Change the interpretation of one source map slot, retaining the file's MIDI data.
[[nodiscard]] std::unique_ptr<Command> assignDrumSource(const Song& song, std::size_t track,
                                                        std::size_t source, int id);
[[nodiscard]] Entry enterDrum(const Song& song, const Caret& caret, Duration duration, int id,
                              bool toggle);
[[nodiscard]] std::unique_ptr<Command> extractDrums(const Song& song, std::size_t track,
                                                    DrumGroup group, std::string name);
[[nodiscard]] std::unique_ptr<Command> mixDrums(const Song& song, std::size_t track,
                                                DrumGroup group, DrumLevel level);
/// Plays the microphones that controller `controller` of the track's sampled kit turns up at
/// `level`, 0 to 127, or as the kit has them for none (ADR-0515). Null when they are so.
[[nodiscard]] std::unique_ptr<Command> mixMicrophone(const Song& song, std::size_t track,
                                                     int controller, std::optional<int> level);
[[nodiscard]] std::unique_ptr<Command> setBrushes(const Song& song, std::size_t track,
                                                  bool brushes);
} // namespace ghostnote::core
