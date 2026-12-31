// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/percussion_edit.hpp>

#include "beat_parts.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>
namespace ghostnote::core {
namespace {
class ChangeKit final : public Command {
public:
    ChangeKit(std::size_t track, DrumKit kit, bool sound = true) : track_(track), sound_(sound) {
        if (kit != DrumKit{}) {
            held_ = SharedOptional<DrumKit>(std::move(kit));
        }
    }
    void apply(Song& song) override { song.track(track_).swapDrumKit(held_); }
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "Change percussion mix";
    }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = sound_};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override {
        if (!held_) {
            return 0;
        }
        std::size_t bytes = sizeof(DrumKit) + held_->sources.capacity() * sizeof(DrumSource);
        bytes += held_->microphones.capacity() * sizeof(DrumMicrophone);
        for (const auto& item : held_->sources) {
            bytes += item.piece.capacity() + item.technique.capacity();
        }
        return bytes;
    }

private:
    std::size_t track_;
    bool sound_;
    SharedOptional<DrumKit> held_{};
};

DrumKit kitOf(const Song& song, std::size_t track) {
    const auto& instrument = song.track(track).instrument();
    if (instrument.kind != InstrumentKind::Percussion) {
        throw std::invalid_argument("Expected a percussion track");
    }
    return instrument.kit ? *instrument.kit : DrumKit{};
}
} // namespace
std::unique_ptr<Command> mixDrums(const Song& song, std::size_t track, DrumGroup group,
                                  DrumLevel level) {
    if (group >= DrumGroup::Count || level.volume < 0 || level.volume > 100 || level.pan < -100 ||
        level.pan > 100) {
        throw std::invalid_argument("Invalid percussion mix");
    }
    auto kit = kitOf(song, track);
    auto& old = kit.levels[static_cast<std::size_t>(group)];
    if (old == level) {
        return nullptr;
    }
    old = level;
    return std::make_unique<ChangeKit>(track, std::move(kit));
}
std::unique_ptr<Command> mixMicrophone(const Song& song, std::size_t track, int controller,
                                       std::optional<int> level) {
    if (!isMidi(controller) || (level && !isMidi(*level))) {
        throw std::invalid_argument("Invalid microphone level");
    }
    auto kit = kitOf(song, track);
    auto& all = kit.microphones;
    const auto at = std::ranges::lower_bound(all, controller, {}, &DrumMicrophone::controller);
    const bool there = at != all.end() && at->controller == controller;
    if (there == level.has_value() && (!there || at->level == *level)) {
        return nullptr;
    }
    if (!level) {
        all.erase(at);
    } else if (there) {
        at->level = *level;
    } else {
        all.insert(at, {.controller = controller, .level = *level});
    }
    // As a track's volume, playback takes it with no new sequence: what rings goes on.
    return std::make_unique<ChangeKit>(track, std::move(kit), false);
}
std::unique_ptr<Command> setBrushes(const Song& song, std::size_t track, bool brushes) {
    auto kit = kitOf(song, track);
    if (kit.brushes == brushes) {
        return nullptr;
    }
    kit.brushes = brushes;
    return std::make_unique<ChangeKit>(track, std::move(kit));
}

std::unique_ptr<Command> assignDrumSource(const Song& song, std::size_t track, std::size_t source,
                                          int id) {
    auto kit = kitOf(song, track);
    if (source == 0 || source > kit.sources.size() || id < 1 || !isMidi(id)) {
        throw std::invalid_argument("Invalid percussion assignment");
    }
    auto& slot = kit.sources[source - 1];
    if (slot.id == id) {
        return nullptr;
    }
    slot.id = id;
    std::vector<std::unique_ptr<Command>> commands;
    commands.push_back(std::make_unique<ChangeKit>(track, std::move(kit)));
    const auto& original = song.track(track);
    for (std::size_t s = 0; s < original.staffCount(); ++s) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            const auto& before = original.staff(s).measure(m);
            const auto visit = [](auto& measure, auto inspect) {
                for (auto& voice : measure.voices) {
                    for (auto& beat : voice.beats) {
                        for (auto& n : beat.notes) {
                            inspect(n);
                        }
                        for (auto& grace : beat.graces) {
                            for (auto& n : grace.notes) {
                                inspect(n);
                            }
                        }
                    }
                }
            };
            bool used = false;
            visit(before, [&](const Note& n) { used |= n.drumSource == source; });
            if (!used) {
                continue;
            }
            Measure after = before;
            visit(after, [&](Note& n) {
                if (n.drumSource == source) {
                    n.drumArticulation =
                        static_cast<std::uint8_t>(id == n.pitch.midiNumber() ? 0 : id);
                    n.effects.hatPedal = {};
                }
            });
            commands.push_back(std::make_unique<ReplaceMeasure>(track, s, m, std::move(after)));
        }
    }
    return std::make_unique<CommandGroup>("Assign percussion source", std::move(commands));
}

std::unique_ptr<Command> extractDrums(const Song& song, std::size_t track, DrumGroup group,
                                      std::string name) {
    const auto& original = song.track(track);
    if (original.instrument().kind != InstrumentKind::Percussion || group >= DrumGroup::Count) {
        throw std::invalid_argument("Invalid percussion group");
    }
    Track target = original;
    target.setName(std::move(name));
    std::vector<std::unique_ptr<Command>> commands;
    const auto chosen = [group](const Note& n) {
        return drumSound(drumId(n)).group == group;
    };
    const auto keep = [&](Beat& beat, bool moved) {
        const bool struck = !beat.isRest();
        const auto remove = [&](const Note& n) {
            return chosen(n) != moved;
        };
        std::erase_if(beat.notes, remove);
        for (auto& grace : beat.graces) {
            std::erase_if(grace.notes, remove);
        }
        std::erase_if(beat.graces, [](const Grace& grace) { return grace.notes.empty(); });
        if (beat.isRest()) {
            if (!beat.graces.empty()) {
                throw std::invalid_argument("Cannot separate grace notes from their main beat");
            }
            if (moved) {
                beat.effects = {};
            } else if (struck) {
                detail::makeRest(beat); // a rest keeps the marks of its place
            }
        }
        if (moved) {
            beat.chord.reset();
            beat.text.reset();
            beat.lyrics.reset();
        }
    };
    for (std::size_t s = 0; s < original.staffCount(); ++s) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            const Measure& before = original.staff(s).measure(m);
            if (before.isEmpty()) {
                continue;
            }
            Measure& moved = target.staff(s).measure(m);
            bool changed = false;
            for (auto& voice : moved.voices) {
                for (auto& beat : voice.beats) {
                    keep(beat, true);
                    changed |= !beat.isRest();
                }
            }
            if (!changed) {
                continue;
            }
            Measure remaining = before;
            for (auto& voice : remaining.voices) {
                for (auto& beat : voice.beats) {
                    keep(beat, false);
                }
            }
            commands.push_back(std::make_unique<ReplaceMeasure>(track, s, m, std::move(remaining)));
        }
    }
    if (commands.empty()) {
        return nullptr;
    }
    // A group solo only applies inside the kit containing the group.
    // Leaving an invisible solo behind would mute every remaining stroke.
    if (original.instrument().kit) {
        auto remaining = kitOf(song, track);
        const auto i = static_cast<std::size_t>(group);
        auto separated = remaining;
        separated.levels = {};
        separated.levels[i] = remaining.levels[i];
        SharedOptional<DrumKit> own;
        if (separated != DrumKit{}) {
            own = SharedOptional<DrumKit>(std::move(separated));
        }
        target.swapDrumKit(own);
        if (remaining.levels[i] != DrumLevel{}) {
            remaining.levels[i] = {};
            commands.push_back(std::make_unique<ChangeKit>(track, std::move(remaining)));
        }
    }
    commands.push_back(std::make_unique<InsertTrack>(track + 1, std::move(target)));
    return std::make_unique<CommandGroup>("Extract percussion", std::move(commands));
}
} // namespace ghostnote::core
