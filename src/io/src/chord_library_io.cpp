// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/publication.hpp>
#include <ghostnote/io/chord_library_io.hpp>

#include <yyjson.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::io {

namespace {

using MutDocPtr = std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)>;
using DocPtr = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

void addStr(yyjson_mut_doc* doc, yyjson_mut_val* obj, const char* key, std::string_view value) {
    yyjson_mut_obj_add_strn(doc, obj, key, value.data(), value.size());
}

void removeTempQuietly(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

} // namespace

std::string serializeChordLibraryJson(const core::ChordLibrary& library) {
    MutDocPtr doc(yyjson_mut_doc_new(nullptr), &yyjson_mut_doc_free);
    yyjson_mut_val* root = yyjson_mut_obj(doc.get());
    yyjson_mut_doc_set_root(doc.get(), root);

    yyjson_mut_obj_add_int(doc.get(), root, "version", kChordLibraryFormatVersion);

    yyjson_mut_val* builtinFavs = yyjson_mut_arr(doc.get());
    for (const std::string& id : library.builtinFavouriteIds()) {
        yyjson_mut_arr_add_strn(doc.get(), builtinFavs, id.data(), id.size());
    }
    yyjson_mut_obj_add_val(doc.get(), root, "builtinFavourites", builtinFavs);

    yyjson_mut_val* itemsArr = yyjson_mut_arr(doc.get());
    for (const core::ChordLibraryItem& item : library.personalItems()) {
        yyjson_mut_val* entry = yyjson_mut_obj(doc.get());
        addStr(doc.get(), entry, "id", item.id);
        addStr(doc.get(), entry, "name", item.name);
        addStr(doc.get(), entry, "chordSymbol", item.chordSymbol);
        addStr(doc.get(), entry, "tuning", item.tuning);
        yyjson_mut_obj_add_int(doc.get(), entry, "stringCount", item.stringCount);
        yyjson_mut_obj_add_int(doc.get(), entry, "capo", item.capo);
        yyjson_mut_obj_add_bool(doc.get(), entry, "favourite", item.favourite);

        if (item.relativeFrets) {
            yyjson_mut_val* fretsArr = yyjson_mut_arr(doc.get());
            for (const int fret : *item.relativeFrets) {
                yyjson_mut_arr_add_int(doc.get(), fretsArr, fret);
            }
            yyjson_mut_obj_add_val(doc.get(), entry, "relativeFrets", fretsArr);
        }

        yyjson_mut_val* tagsArr = yyjson_mut_arr(doc.get());
        for (const std::string& tag : item.tags) {
            yyjson_mut_arr_add_strn(doc.get(), tagsArr, tag.data(), tag.size());
        }
        yyjson_mut_obj_add_val(doc.get(), entry, "tags", tagsArr);
        yyjson_mut_arr_add_val(itemsArr, entry);
    }
    yyjson_mut_obj_add_val(doc.get(), root, "items", itemsArr);

    std::size_t outLen = 0;
    char* written = yyjson_mut_write(doc.get(), YYJSON_WRITE_PRETTY_TWO_SPACES, &outLen);
    if (written == nullptr) {
        return {};
    }
    std::string result(written, outLen);
    std::free(written);
    result.push_back('\n');
    return result;
}

std::expected<core::ChordLibrary, std::string> parseChordLibraryJson(std::string_view jsonText,
                                                                     bool includeBuiltins) {
    yyjson_read_err err{};
    std::string buffer(jsonText);
    DocPtr doc(yyjson_read_opts(buffer.data(), buffer.size(), 0, nullptr, &err), &yyjson_doc_free);
    if (!doc) {
        return std::unexpected(
            std::format("Invalid chord library JSON: {}", err.msg ? err.msg : "parse error"));
    }

    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        return std::unexpected("Chord library JSON root must be an object.");
    }

    yyjson_val* versionVal = yyjson_obj_get(root, "version");
    if (!yyjson_is_int(versionVal)) {
        return std::unexpected("Chord library JSON is missing integer 'version'.");
    }
    const std::int64_t version = yyjson_get_sint(versionVal);
    if (version != kChordLibraryFormatVersion) {
        return std::unexpected(std::format("Unsupported chord library version: {}.", version));
    }

    core::ChordLibrary library(includeBuiltins);

    if (yyjson_val* builtinFavs = yyjson_obj_get(root, "builtinFavourites")) {
        if (!yyjson_is_arr(builtinFavs)) {
            return std::unexpected("'builtinFavourites' must be an array.");
        }
        std::vector<std::string> ids;
        yyjson_arr_iter iter = yyjson_arr_iter_with(builtinFavs);
        while (yyjson_val* el = yyjson_arr_iter_next(&iter)) {
            if (!yyjson_is_str(el)) {
                return std::unexpected("Each entry in 'builtinFavourites' must be a string.");
            }
            ids.emplace_back(yyjson_get_str(el), yyjson_get_len(el));
        }
        library.setBuiltinFavouriteIds(ids);
    }

    std::vector<core::ChordLibraryItem> loadedItems;
    if (yyjson_val* itemsArr = yyjson_obj_get(root, "items")) {
        if (!yyjson_is_arr(itemsArr)) {
            return std::unexpected("'items' must be an array.");
        }
        yyjson_arr_iter iter = yyjson_arr_iter_with(itemsArr);
        while (yyjson_val* obj = yyjson_arr_iter_next(&iter)) {
            if (!yyjson_is_obj(obj)) {
                return std::unexpected("Each entry in 'items' must be an object.");
            }
            core::ChordLibraryItem item;
            if (yyjson_val* v = yyjson_obj_get(obj, "id"); yyjson_is_str(v)) {
                item.id.assign(yyjson_get_str(v), yyjson_get_len(v));
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "name"); yyjson_is_str(v)) {
                item.name.assign(yyjson_get_str(v), yyjson_get_len(v));
            } else {
                return std::unexpected("Chord library item is missing string 'name'.");
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "chordSymbol"); yyjson_is_str(v)) {
                item.chordSymbol.assign(yyjson_get_str(v), yyjson_get_len(v));
            } else {
                return std::unexpected("Chord library item is missing string 'chordSymbol'.");
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "tuning"); yyjson_is_str(v)) {
                item.tuning.assign(yyjson_get_str(v), yyjson_get_len(v));
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "stringCount"); yyjson_is_int(v)) {
                item.stringCount = static_cast<int>(yyjson_get_sint(v));
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "capo"); yyjson_is_int(v)) {
                item.capo = static_cast<int>(yyjson_get_sint(v));
            }
            if (yyjson_val* v = yyjson_obj_get(obj, "favourite"); yyjson_is_bool(v)) {
                item.favourite = yyjson_get_bool(v);
            }
            if (yyjson_val* fretsArr = yyjson_obj_get(obj, "relativeFrets")) {
                if (!yyjson_is_arr(fretsArr)) {
                    return std::unexpected("'relativeFrets' must be an array.");
                }
                std::vector<int> frets;
                yyjson_arr_iter fIter = yyjson_arr_iter_with(fretsArr);
                while (yyjson_val* fVal = yyjson_arr_iter_next(&fIter)) {
                    if (!yyjson_is_int(fVal)) {
                        return std::unexpected("Each entry in 'relativeFrets' must be an integer.");
                    }
                    frets.push_back(static_cast<int>(yyjson_get_sint(fVal)));
                }
                item.relativeFrets = std::move(frets);
            }
            if (yyjson_val* tagsArr = yyjson_obj_get(obj, "tags")) {
                if (!yyjson_is_arr(tagsArr)) {
                    return std::unexpected("'tags' must be an array.");
                }
                yyjson_arr_iter tIter = yyjson_arr_iter_with(tagsArr);
                while (yyjson_val* tVal = yyjson_arr_iter_next(&tIter)) {
                    if (!yyjson_is_str(tVal)) {
                        return std::unexpected("Each entry in 'tags' must be a string.");
                    }
                    item.tags.emplace_back(yyjson_get_str(tVal), yyjson_get_len(tVal));
                }
            }
            loadedItems.push_back(std::move(item));
        }
    }

    library.replacePersonalItems(std::move(loadedItems));
    return library;
}

std::expected<void, std::string> saveChordLibrary(const core::ChordLibrary& library,
                                                  const std::filesystem::path& path) {
    if (path.has_parent_path()) {
        std::error_code dirEc;
        std::filesystem::create_directories(path.parent_path(), dirEc);
        if (dirEc) {
            return std::unexpected(
                std::format("Cannot create chord library folder: {}", dirEc.message()));
        }
    }

    const std::string payload = serializeChordLibraryJson(library);
    const std::filesystem::path temp = files::temporaryBeside(path, ".part");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return std::unexpected(std::format("Cannot open temporary chord library file: {}",
                                               std::system_category().message(errno)));
        }
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out) {
            removeTempQuietly(temp);
            return std::unexpected("Failed while writing temporary chord library file.");
        }
    }

    if (const std::error_code ec = files::renameOver(temp, path)) {
        removeTempQuietly(temp);
        return std::unexpected(std::format("Cannot save chord library file: {}", ec.message()));
    }
    return {};
}

std::expected<core::ChordLibrary, std::string> loadChordLibrary(const std::filesystem::path& path,
                                                                bool includeBuiltins) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            return std::unexpected(
                std::format("Cannot inspect chord library file: {}", ec.message()));
        }
        return core::ChordLibrary(includeBuiltins);
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected(std::format("Cannot open chord library file: {}",
                                           std::system_category().message(errno)));
    }
    std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) {
        return std::unexpected("Failed while reading chord library file.");
    }
    return parseChordLibraryJson(contents, includeBuiltins);
}

} // namespace ghostnote::io
