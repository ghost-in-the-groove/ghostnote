// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/percussion.hpp>
namespace ghostnote::core {
[[nodiscard]] Entry enterDrum(const Song& song, const Caret& caret, Duration duration, int id,
                              bool toggle);
[[nodiscard]] std::unique_ptr<Command> extractDrums(const Song& song, std::size_t track,
                                                    DrumGroup group, std::string name);
[[nodiscard]] std::unique_ptr<Command> mixDrums(const Song& song, std::size_t track,
                                                DrumGroup group, DrumLevel level);
[[nodiscard]] std::unique_ptr<Command> setBrushes(const Song& song, std::size_t track,
                                                  bool brushes);
} // namespace ghostnote::core
