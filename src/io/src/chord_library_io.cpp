// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/chord_library_io.hpp>

#include "personal_library_json.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

constexpr detail::PersonalLibraryJsonSpec kChordLibrarySpec{
    .what = "chord library",
    .version = kChordLibraryFormatVersion,
    .entriesKey = "items",
};

std::expected<void, std::string> readBuiltinFavourites(yyjson_val* root,
                                                       core::ChordLibrary& library) {
    yyjson_val* favourites = yyjson_obj_get(root, "builtinFavourites");
    if (favourites == nullptr) {
        return {};
    }
    if (!yyjson_is_arr(favourites)) {
        return std::unexpected("In the chord library file, 'builtinFavourites' is not a list.");
    }
    std::vector<std::string> ids;
    ids.reserve(yyjson_arr_size(favourites));
    yyjson_arr_iter iter = yyjson_arr_iter_with(favourites);
    while (yyjson_val* id = yyjson_arr_iter_next(&iter)) {
        if (!yyjson_is_str(id)) {
            return std::unexpected(
                "In the chord library file, 'builtinFavourites' is not all text.");
        }
        ids.emplace_back(yyjson_get_str(id), yyjson_get_len(id));
    }
    library.setBuiltinFavouriteIds(ids);
    return {};
}

// The item an entry holds, or why it cannot be taken.
std::expected<core::ChordLibraryItem, std::string> readItem(yyjson_val* obj) {
    if (!yyjson_is_obj(obj)) {
        return std::unexpected("it is not an object");
    }
    core::ChordLibraryItem item;
    const auto name = detail::jsonString(obj, "name");
    const auto symbol = detail::jsonString(obj, "chordSymbol");
    if (!name || !symbol) {
        return std::unexpected("it lacks a name or chordSymbol");
    }
    item.name = std::string(*name);
    item.chordSymbol = std::string(*symbol);
    item.id = std::string(detail::jsonString(obj, "id").value_or(std::string_view{}));
    item.tuning = std::string(detail::jsonString(obj, "tuning").value_or(std::string_view{}));
    if (yyjson_val* v = yyjson_obj_get(obj, "stringCount"); yyjson_is_int(v)) {
        item.stringCount = static_cast<int>(yyjson_get_sint(v));
    }
    if (yyjson_val* v = yyjson_obj_get(obj, "capo"); yyjson_is_int(v)) {
        item.capo = static_cast<int>(yyjson_get_sint(v));
    }
    if (yyjson_val* v = yyjson_obj_get(obj, "favourite"); yyjson_is_bool(v)) {
        item.favourite = yyjson_get_bool(v);
    }
    if (yyjson_val* frets = yyjson_obj_get(obj, "relativeFrets")) {
        if (!yyjson_is_arr(frets)) {
            return std::unexpected("its relativeFrets are not a list");
        }
        std::vector<int> values;
        values.reserve(yyjson_arr_size(frets));
        yyjson_arr_iter iter = yyjson_arr_iter_with(frets);
        while (yyjson_val* fret = yyjson_arr_iter_next(&iter)) {
            if (!yyjson_is_int(fret)) {
                return std::unexpected("its relativeFrets are not all whole numbers");
            }
            values.push_back(static_cast<int>(yyjson_get_sint(fret)));
        }
        item.relativeFrets = std::move(values);
    }
    if (yyjson_val* tags = yyjson_obj_get(obj, "tags")) {
        if (!yyjson_is_arr(tags)) {
            return std::unexpected("its tags are not a list");
        }
        yyjson_arr_iter iter = yyjson_arr_iter_with(tags);
        while (yyjson_val* tag = yyjson_arr_iter_next(&iter)) {
            if (!yyjson_is_str(tag)) {
                return std::unexpected("its tags are not all text");
            }
            item.tags.emplace_back(yyjson_get_str(tag), yyjson_get_len(tag));
        }
    }
    return item;
}

} // namespace

std::string serializeChordLibraryJson(const core::ChordLibrary& library) {
    const detail::PersonalLibraryJsonWriter writer =
        detail::startPersonalLibraryJson(kChordLibraryFormatVersion, "items");
    yyjson_mut_doc* doc = writer.doc.get();

    yyjson_mut_val* favourites = yyjson_mut_arr(doc);
    for (const std::string& id : library.builtinFavouriteIds()) {
        yyjson_mut_arr_add_strncpy(doc, favourites, id.data(), id.size());
    }
    yyjson_mut_obj_add_val(doc, writer.root, "builtinFavourites", favourites);

    for (const core::ChordLibraryItem& item : library.personalItems()) {
        yyjson_mut_val* entry = yyjson_mut_obj(doc);
        detail::addJsonString(doc, entry, "id", item.id);
        detail::addJsonString(doc, entry, "name", item.name);
        detail::addJsonString(doc, entry, "chordSymbol", item.chordSymbol);
        detail::addJsonString(doc, entry, "tuning", item.tuning);
        yyjson_mut_obj_add_int(doc, entry, "stringCount", item.stringCount);
        yyjson_mut_obj_add_int(doc, entry, "capo", item.capo);
        yyjson_mut_obj_add_bool(doc, entry, "favourite", item.favourite);
        if (item.relativeFrets) {
            yyjson_mut_val* frets = yyjson_mut_arr(doc);
            for (const int fret : *item.relativeFrets) {
                yyjson_mut_arr_add_int(doc, frets, fret);
            }
            yyjson_mut_obj_add_val(doc, entry, "relativeFrets", frets);
        }
        yyjson_mut_val* tags = yyjson_mut_arr(doc);
        for (const std::string& tag : item.tags) {
            yyjson_mut_arr_add_strncpy(doc, tags, tag.data(), tag.size());
        }
        yyjson_mut_obj_add_val(doc, entry, "tags", tags);
        yyjson_mut_arr_append(writer.entries, entry);
    }
    return detail::finishPersonalLibraryJson(writer);
}

std::expected<ChordLibraryLoad, std::string> parseChordLibraryJson(std::string_view jsonText,
                                                                   bool includeBuiltins) {
    return detail::parsePersonalLibrary(
        jsonText, kChordLibrarySpec,
        [includeBuiltins] {
            return ChordLibraryLoad{.library = core::ChordLibrary(includeBuiltins), .problems = {}};
        },
        [](ChordLibraryLoad& load, yyjson_val* root) {
            return readBuiltinFavourites(root, load.library);
        },
        [](ChordLibraryLoad& load, yyjson_val* obj) -> std::optional<std::string> {
            std::expected<core::ChordLibraryItem, std::string> item = readItem(obj);
            if (!item) {
                return std::move(item.error());
            }
            return load.library.addLoadedItem(std::move(*item));
        });
}

std::expected<void, std::string> saveChordLibrary(const core::ChordLibrary& library,
                                                  const std::filesystem::path& path) {
    return writePersonalLibraryFile(path, serializeChordLibraryJson(library));
}

std::expected<ChordLibraryLoad, std::string> loadChordLibrary(const std::filesystem::path& path,
                                                              bool includeBuiltins) {
    return detail::loadPersonalLibraryFile(
        path,
        [includeBuiltins] {
            return ChordLibraryLoad{.library = core::ChordLibrary(includeBuiltins), .problems = {}};
        },
        [includeBuiltins](std::string_view text) {
            return parseChordLibraryJson(text, includeBuiltins);
        });
}

} // namespace ghostnote::io
