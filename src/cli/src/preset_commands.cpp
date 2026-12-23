// SPDX-License-Identifier: AGPL-3.0-or-later
// `ghostnote-cli presets` and `preset-save` (ADR-0457): Ghostnote's own presets
// and the player's, listed, searched, saved from a song and deleted. They are
// opened into a song by the edit steps effect-preset and chain-preset.
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/preset_library.hpp>

#include "common.hpp"
#include "json_writer.hpp"
#include <CLI/CLI.hpp>

#include <charconv>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

namespace io = ::ghostnote::io;

struct PresetsOptions {
    std::string kind;
    bool chains = false;
    std::string folder;
    std::string search;
    std::vector<std::string> remove;
};

struct PresetSaveOptions {
    std::string file;
    std::string chain;
    std::optional<std::size_t> effect;
    std::string name;
    std::string tags;
    std::string folder;
    std::string replace;
    std::string out;
    bool force = false; // with --out
};

// One preset as the list shows it.
struct Listed {
    std::string_view source; // "ghostnote" or "player"
    std::string id;          // Ghostnote's: what the steps call it; the player's: its file
    std::string name;
    std::span<const std::string> tags;
    std::optional<core::EffectKind> kind;
    const core::PresetFile* file = nullptr; // none for a preset of ADR-0430's table
    std::string problem;
};

std::string joined(std::span<const std::string> words) {
    std::string text;
    for (const std::string& word : words) {
        text += text.empty() ? word : ", " + word;
    }
    return text;
}

// The kinds of a chain preset's effects, in order.
std::vector<std::string_view> kindsOf(const core::PresetFile& preset) {
    std::vector<std::string_view> kinds;
    kinds.reserve(preset.effects.size());
    for (const core::Effect& effect : preset.effects) {
        kinds.push_back(core::nameOf(effect.kind));
    }
    return kinds;
}

void writeListed(JsonWriter& out, const Listed& listed) {
    out.beginObject().field("source", listed.source);
    out.field(listed.source == "player" ? "file" : "id", listed.id);
    out.field("name", listed.name);
    if (listed.kind) {
        out.field("kind", core::nameOf(*listed.kind));
    } else if (listed.file != nullptr && listed.file->chain) {
        out.key("chain").beginArray();
        for (const std::string_view kind : kindsOf(*listed.file)) {
            out.value(kind);
        }
        out.endArray();
    }
    if (!listed.tags.empty()) {
        out.key("tags").beginArray();
        for (const std::string& tag : listed.tags) {
            out.value(tag);
        }
        out.endArray();
    }
    if (!listed.problem.empty()) {
        out.field("problem", listed.problem);
    }
    out.endObject();
}

void printListed(const Listed& listed) {
    std::string what = listed.kind ? std::string(core::nameOf(*listed.kind))
                       : listed.file != nullptr && listed.file->chain ? "chain"
                                                                      : "unread";
    std::string line = std::format("{} {} {}", listed.source, what, listed.id);
    if (listed.name != listed.id) {
        line += std::format(" \"{}\"", listed.name);
    }
    if (listed.file != nullptr && listed.file->chain) {
        std::string kinds;
        for (const std::string_view kind : kindsOf(*listed.file)) {
            kinds += kinds.empty() ? std::string(kind) : std::format(" > {}", kind);
        }
        line += std::format(": {}", kinds);
    }
    if (!listed.tags.empty()) {
        line += std::format(" [{}]", joined(listed.tags));
    }
    if (!listed.problem.empty()) {
        line += std::format(" ({})", listed.problem);
    }
    std::cout << line << '\n';
}

int runPresets(bool json, const PresetsOptions& options) {
    std::optional<core::EffectKind> kind;
    if (!options.kind.empty()) {
        kind = core::parseName<core::EffectKind>(options.kind);
        if (!kind) {
            return usageError(std::format("no kind of effect {}; ghostnote-cli effects lists them",
                                          options.kind));
        }
        if (options.chains) {
            return usageError("--kind lists one kind's presets, --chains the chains'");
        }
    }
    const std::filesystem::path folder = files::pathFromUtf8(options.folder);
    for (const std::string& file : options.remove) {
        if (options.folder.empty()) {
            return usageError("--remove deletes a file of the --folder");
        }
        if (auto removed = io::removePresetFromFolder(folder, file); !removed) {
            return fail(removed.error());
        }
    }
    std::vector<io::FolderPreset> mine;
    if (!options.folder.empty()) {
        auto listed = io::listPresetFolder(folder);
        if (!listed) {
            return fail(listed.error());
        }
        mine = std::move(*listed);
    }

    // Whether a preset of `presetKind` (none: a chain's) is listed.
    const auto wanted = [&](std::optional<core::EffectKind> presetKind) {
        if (options.chains) {
            return !presetKind.has_value();
        }
        return !kind || presetKind == kind;
    };
    std::vector<Listed> shown;
    std::size_t total = 0;
    for (const core::EffectKind each : core::enumValues<core::EffectKind>()) {
        for (const core::EffectPreset& preset : core::effectPresets(each)) {
            ++total;
            if (wanted(each) && core::presetFound(preset.name, {}, options.search)) {
                shown.push_back({.source = "ghostnote",
                                 .id = std::string(preset.name),
                                 .name = std::string(preset.name),
                                 .tags = {},
                                 .kind = each,
                                 .file = nullptr,
                                 .problem = {}});
            }
        }
    }
    for (const io::BuiltinPreset& builtin : io::builtinPresets()) {
        ++total;
        const core::PresetFile& preset = builtin.preset;
        if (wanted(preset.kind()) && (core::presetFound(preset.name, preset.tags, options.search) ||
                                      core::presetFound(builtin.id, {}, options.search))) {
            shown.push_back({.source = "ghostnote",
                             .id = builtin.id,
                             .name = preset.name,
                             .tags = preset.tags,
                             .kind = preset.kind(),
                             .file = &preset,
                             .problem = {}});
        }
    }
    for (const io::FolderPreset& file : mine) {
        ++total;
        const core::PresetFile& preset = file.preset;
        const bool found = file.unreadable
                               ? options.search.empty() && !kind && !options.chains
                               : wanted(preset.kind()) &&
                                     core::presetFound(preset.name, preset.tags, options.search);
        if (found) {
            shown.push_back({.source = "player",
                             .id = file.file,
                             .name = file.unreadable ? file.file : preset.name,
                             .tags = preset.tags,
                             .kind = preset.kind(),
                             .file = file.unreadable ? nullptr : &preset,
                             .problem = file.problem});
        }
    }

    if (json) {
        JsonWriter out;
        out.beginObject().field("total", total).field("shown", shown.size());
        out.key("presets").beginArray();
        for (const Listed& listed : shown) {
            writeListed(out, listed);
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    } else {
        for (const Listed& listed : shown) {
            printListed(listed);
        }
    }
    return kExitOk;
}

// A chain named as meters names it: master, reverb, delay or a track's number.
std::optional<core::ChainPlace> placeOf(std::string_view text, const core::Song& song) {
    for (const core::Bus bus : core::enumValues<core::Bus>()) {
        if (text == core::nameOf(bus)) {
            return core::ChainPlace::ofBus(bus);
        }
    }
    std::size_t track = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), track);
    if (error != std::errc{} || end != text.data() + text.size() || track >= song.trackCount()) {
        return std::nullopt;
    }
    return core::ChainPlace::ofTrack(track);
}

int runPresetSave(bool json, const PresetSaveOptions& options) {
    if (options.folder.empty() == options.out.empty()) {
        return usageError("give --folder (the player's presets) or --out (a file), not both");
    }
    if (!options.replace.empty() && options.folder.empty()) {
        return usageError("--replace writes over a file of the --folder");
    }
    const auto opened = openSong(options.file);
    if (!opened) {
        return fail(opened.error());
    }
    const core::Song& song = *opened;
    const std::optional<core::ChainPlace> place = placeOf(options.chain, song);
    if (!place) {
        return usageError(
            std::format("no chain {}: a track's number, reverb, delay or master", options.chain));
    }
    const std::vector<core::Effect>& chain = song.effects(*place);
    core::PresetFile preset;
    try {
        std::vector<std::string> tags = core::presetTags(options.tags);
        if (options.effect) {
            if (*options.effect >= chain.size()) {
                return usageError(
                    std::format("no effect {}; the chain has {}", *options.effect, chain.size()));
            }
            preset = core::effectPresetOf(chain[*options.effect], options.name, std::move(tags));
        } else {
            preset = core::chainPresetOf(chain, options.name, std::move(tags));
        }
    } catch (const std::invalid_argument& refused) {
        return usageError(refused.what());
    }
    std::string written;
    if (!options.out.empty()) {
        if (const auto refused = refusedOutput(files::pathFromUtf8(options.out), options.force,
                                               files::pathFromUtf8(options.file))) {
            return fail(*refused);
        }
        try {
            io::savePresetFile(preset, files::pathFromUtf8(options.out));
        } catch (const std::exception& error) {
            return fail(std::format("cannot write {}: {}", options.out, error.what()));
        }
        written = options.out;
    } else {
        auto saved = io::savePresetInFolder(files::pathFromUtf8(options.folder), preset,
                                            options.replace.empty() ? nullptr : &options.replace);
        if (!saved) {
            return fail(saved.error());
        }
        written = *saved;
    }
    if (json) {
        JsonWriter reply;
        reply.beginObject().field("saved", written).field("name", preset.name);
        if (const auto presetKind = preset.kind()) {
            reply.field("kind", core::nameOf(*presetKind));
        } else {
            reply.field("effects", preset.effects.size());
        }
        reply.endObject();
        std::cout << reply.text() << '\n';
    } else {
        std::cout << std::format("saved preset \"{}\" to {}\n", preset.name, written);
    }
    return kExitOk;
}

} // namespace

void addPresetCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<PresetsOptions>();
    auto* presets = app.add_subcommand("presets", "List presets");
    presets->add_option("--kind", options->kind, "Only the presets of this kind of effect");
    presets->add_flag("--chains", options->chains, "Only the presets of whole chains");
    presets->add_option("--folder", options->folder,
                        "The player's preset files in this folder, listed after Ghostnote's");
    presets->add_option("--search", options->search, "Words in a preset's name or tags");
    presets->add_option("--remove", options->remove, "Delete a preset file of the --folder");
    presets->callback(
        [&context, options] { context.exitCode = runPresets(context.json, *options); });

    auto save = std::make_shared<PresetSaveOptions>();
    auto* saveCommand = app.add_subcommand("preset-save", "Save an effect or chain as a preset");
    saveCommand->add_option("file", save->file, "A .ghost file or any file import reads")
        ->required();
    saveCommand->add_option("chain", save->chain, "A track's number, reverb, delay or master")
        ->required();
    saveCommand->add_option("effect", save->effect,
                            "The effect, counted from 0; none saves the whole chain");
    saveCommand->add_option("--name", save->name, "The preset's name")->required();
    saveCommand->add_option("--tags", save->tags, "Its tags, separated by commas");
    saveCommand->add_option("--folder", save->folder,
                            "Save it among the player's presets, in this folder, as a file named "
                            "after it");
    saveCommand->add_option("--replace", save->replace,
                            "With --folder: write over this file of the folder");
    saveCommand->add_option("--out", save->out, "Save it as this file (.ghostpreset)");
    saveCommand->add_flag("--force", save->force, "With --out: replace the file if it exists");
    saveCommand->callback(
        [&context, save] { context.exitCode = runPresetSave(context.json, *save); });
}

} // namespace ghostnote::cli
