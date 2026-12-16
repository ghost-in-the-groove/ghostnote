// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "archive.hpp"
#include <yyjson.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace ghostnote::io {

namespace {

namespace fs = std::filesystem;
using core::RigLibraryEntry;
using core::RigLibraryIndex;

using MutDocPtr = std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)>;
using DocPtr = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

char lowerAscii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool hasRigExtension(const fs::path& path) {
    std::string extension = files::utf8(path.extension());
    std::ranges::transform(extension, extension.begin(), lowerAscii);
    return extension == core::kRigFileExtension;
}

// A name that stays inside the library's folder.
bool isPlainFileName(std::string_view file) {
    return !file.empty() && file != "." && file != ".." &&
           file.find_first_of("/\\") == std::string_view::npos &&
           file.find('\0') == std::string_view::npos;
}

std::int64_t modifiedOf(const fs::path& path, std::error_code& ec) {
    const fs::file_time_type time = fs::last_write_time(path, ec);
    return ec ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
}

// Size and date of a file now.
std::expected<core::RigFileStat, std::string> statOf(const fs::path& path, std::string file) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        return std::unexpected(std::format("cannot read the size of {}: {}", file, ec.message()));
    }
    const std::int64_t modified = modifiedOf(path, ec);
    if (ec) {
        return std::unexpected(std::format("cannot read the date of {}: {}", file, ec.message()));
    }
    return core::RigFileStat{.file = std::move(file), .size = size, .modified = modified};
}

std::string unexpectedText(const FormatError& failure) {
    return failure.message;
}

std::expected<void, std::string> writeIndex(const fs::path& folder, const RigLibraryIndex& index) {
    try {
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            return std::unexpected(
                std::format("cannot make the rig library's folder: {}", ec.message()));
        }
        detail::writeFileAtomically(folder / std::string(kRigIndexFile),
                                    serializeRigLibraryIndex(index));
        return {};
    } catch (const std::exception& failure) {
        return std::unexpected(
            std::format("cannot write the rig library's index: {}", failure.what()));
    }
}

RigLibraryEntry* find(RigLibraryIndex& index, std::string_view file) {
    const auto it = std::ranges::find(index.entries, file, &RigLibraryEntry::file);
    return it == index.entries.end() ? nullptr : &*it;
}

std::expected<RigLibraryEntry*, std::string> entryOf(RigLibraryIndex& index,
                                                     std::string_view file) {
    if (RigLibraryEntry* entry = find(index, file)) {
        return entry;
    }
    return std::unexpected(std::format("no rig file {} in the library", file));
}

void keepOrdered(RigLibraryIndex& index) {
    std::ranges::sort(index.entries, [](const RigLibraryEntry& a, const RigLibraryEntry& b) {
        return core::rigFileBefore(a.file, b.file);
    });
}

// Writes the rig of `file` again with `change` made to it and its tags, and
// brings the entry to the file as it is now.
template <typename Change>
std::expected<void, std::string> rewrite(const fs::path& folder, RigLibraryIndex& index,
                                         std::string_view file, Change change) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    RigLibraryEntry& entry = **found;
    const fs::path path = folder / files::pathFromUtf8(file);
    auto opened = openRigFile(path);
    if (!opened) {
        return std::unexpected(std::format("cannot open {}: {}", file, opened.error().message));
    }
    if (!opened->warnings.empty()) {
        return std::unexpected(
            std::format("{} opens with warnings ({}); writing it again would lose what they say",
                        file, opened->warnings.front()));
    }
    try {
        change(opened->rig, opened->tags);
        saveRigFile(opened->rig, path, opened->tags);
    } catch (const std::exception& failure) {
        return std::unexpected(std::format("cannot write {}: {}", file, failure.what()));
    }
    auto stat = statOf(path, std::string(file));
    if (!stat) {
        return std::unexpected(stat.error());
    }
    entry.name = opened->rig.name;
    entry.tags = opened->tags;
    entry.size = stat->size;
    entry.modified = stat->modified;
    entry.error.clear();
    return writeIndex(folder, index);
}

} // namespace

std::string serializeRigLibraryIndex(const RigLibraryIndex& index) {
    const MutDocPtr doc(yyjson_mut_doc_new(nullptr), &yyjson_mut_doc_free);
    yyjson_mut_val* root = yyjson_mut_obj(doc.get());
    yyjson_mut_doc_set_root(doc.get(), root);
    yyjson_mut_obj_add_str(doc.get(), root, "format", "ghostnote-rig-library");
    yyjson_mut_obj_add_int(doc.get(), root, "formatVersion", kRigLibraryFormatVersion);
    yyjson_mut_obj_add_uint(doc.get(), root, "lastRecent", index.lastRecent);
    yyjson_mut_val* rigs = yyjson_mut_arr(doc.get());
    for (const RigLibraryEntry& entry : index.entries) {
        yyjson_mut_val* object = yyjson_mut_obj(doc.get());
        yyjson_mut_obj_add_strn(doc.get(), object, "file", entry.file.data(), entry.file.size());
        yyjson_mut_obj_add_uint(doc.get(), object, "size", entry.size);
        yyjson_mut_obj_add_sint(doc.get(), object, "modified", entry.modified);
        if (!entry.error.empty()) {
            yyjson_mut_obj_add_strn(doc.get(), object, "error", entry.error.data(),
                                    entry.error.size());
        } else {
            yyjson_mut_obj_add_strn(doc.get(), object, "name", entry.name.data(),
                                    entry.name.size());
            if (entry.tags.style) {
                const std::string_view style = core::nameOf(*entry.tags.style);
                yyjson_mut_obj_add_strn(doc.get(), object, "style", style.data(), style.size());
            }
            if (entry.tags.gain) {
                const std::string_view gain = core::nameOf(*entry.tags.gain);
                yyjson_mut_obj_add_strn(doc.get(), object, "gain", gain.data(), gain.size());
            }
        }
        if (entry.favourite) {
            yyjson_mut_obj_add_bool(doc.get(), object, "favourite", true);
        }
        if (entry.recent != 0) {
            yyjson_mut_obj_add_uint(doc.get(), object, "recent", entry.recent);
        }
        yyjson_mut_arr_add_val(rigs, object);
    }
    yyjson_mut_obj_add_val(doc.get(), root, "rigs", rigs);
    size_t length = 0;
    char* text = yyjson_mut_write(doc.get(), YYJSON_WRITE_NOFLAG, &length);
    std::string out(text != nullptr ? text : "", length);
    std::free(text);
    return out;
}

std::expected<RigLibraryIndex, std::string> parseRigLibraryIndex(std::string_view jsonText) {
    const DocPtr doc(yyjson_read(jsonText.data(), jsonText.size(), YYJSON_READ_NOFLAG),
                     &yyjson_doc_free);
    if (!doc) {
        return std::unexpected("the index is not JSON");
    }
    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        return std::unexpected("the index is not a JSON object");
    }
    yyjson_val* format = yyjson_obj_get(root, "format");
    if (!yyjson_is_str(format) ||
        std::string_view(yyjson_get_str(format)) != "ghostnote-rig-library") {
        return std::unexpected("not a rig library index");
    }
    yyjson_val* version = yyjson_obj_get(root, "formatVersion");
    if (!yyjson_is_int(version) || yyjson_get_sint(version) != kRigLibraryFormatVersion) {
        return std::unexpected("the index is of another version");
    }
    yyjson_val* rigs = yyjson_obj_get(root, "rigs");
    if (!yyjson_is_arr(rigs)) {
        return std::unexpected("the index has no list of rigs");
    }
    RigLibraryIndex index;
    if (yyjson_val* last = yyjson_obj_get(root, "lastRecent"); yyjson_is_uint(last)) {
        index.lastRecent = yyjson_get_uint(last);
    }
    std::unordered_set<std::string> seen;
    const auto text = [](yyjson_val* object, const char* key) -> std::optional<std::string> {
        yyjson_val* value = yyjson_obj_get(object, key);
        if (!yyjson_is_str(value)) {
            return std::nullopt;
        }
        return std::string(yyjson_get_str(value), yyjson_get_len(value));
    };
    yyjson_arr_iter iter = yyjson_arr_iter_with(rigs);
    while (yyjson_val* object = yyjson_arr_iter_next(&iter)) {
        if (!yyjson_is_obj(object)) {
            return std::unexpected("an entry of the index is not an object");
        }
        RigLibraryEntry entry;
        const auto file = text(object, "file");
        if (!file || !isPlainFileName(*file)) {
            return std::unexpected("an entry of the index has no usable file name");
        }
        if (!seen.insert(*file).second) {
            return std::unexpected(std::format("the index lists {} twice", *file));
        }
        entry.file = *file;
        yyjson_val* size = yyjson_obj_get(object, "size");
        yyjson_val* modified = yyjson_obj_get(object, "modified");
        if (!yyjson_is_uint(size) || !yyjson_is_int(modified)) {
            return std::unexpected(std::format("the index lacks the size or date of {}", *file));
        }
        entry.size = yyjson_get_uint(size);
        entry.modified = yyjson_get_sint(modified);
        entry.error = text(object, "error").value_or("");
        entry.name = text(object, "name").value_or("");
        if (const auto style = text(object, "style")) {
            entry.tags.style = core::parseName<core::RigStyle>(*style);
            if (!entry.tags.style) {
                return std::unexpected(
                    std::format("the index gives {} the style {}", *file, *style));
            }
        }
        if (const auto gain = text(object, "gain")) {
            entry.tags.gain = core::parseName<core::RigGain>(*gain);
            if (!entry.tags.gain) {
                return std::unexpected(std::format("the index gives {} the gain {}", *file, *gain));
            }
        }
        if (yyjson_val* favourite = yyjson_obj_get(object, "favourite");
            yyjson_is_bool(favourite)) {
            entry.favourite = yyjson_get_bool(favourite);
        }
        if (yyjson_val* recent = yyjson_obj_get(object, "recent"); yyjson_is_uint(recent)) {
            entry.recent = yyjson_get_uint(recent);
            index.lastRecent = std::max(index.lastRecent, entry.recent);
        }
        index.entries.push_back(std::move(entry));
    }
    keepOrdered(index);
    return index;
}

RigSummaryReader fileSummaryReader() {
    return [](const fs::path& path) -> std::expected<RigFileSummary, std::string> {
        return readRigFileSummary(path).transform_error(unexpectedText);
    };
}

std::expected<RigLibraryListing, std::string> listRigLibrary(const fs::path& folder,
                                                             const RigSummaryReader& reader,
                                                             const RigLibraryIndex* known) {
    const RigSummaryReader& read = reader ? reader : fileSummaryReader();
    RigLibraryListing listing;
    RigLibraryIndex start;
    // What index.json holds, to tell whether it needs writing.
    std::optional<RigLibraryIndex> onDisk;
    std::error_code ec;
    const bool folderExists = fs::is_directory(folder, ec);
    if (!folderExists) {
        if (ec && ec != std::errc::no_such_file_or_directory && ec != std::errc::not_a_directory) {
            return std::unexpected(std::format("cannot list the rig library: {}", ec.message()));
        }
        return listing;
    }
    const fs::path indexPath = folder / std::string(kRigIndexFile);
    if (fs::exists(indexPath, ec)) {
        auto bytes = detail::readFile(indexPath, 16U << 20U);
        if (!bytes) {
            listing.rebuilt = true;
            listing.indexProblem = bytes.error().message;
        } else {
            auto parsed = parseRigLibraryIndex(
                std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
            if (parsed) {
                onDisk = std::move(*parsed);
            } else {
                listing.rebuilt = true;
                listing.indexProblem = parsed.error();
            }
        }
    } else {
        listing.rebuilt = true;
    }
    start = known != nullptr ? *known : onDisk.value_or(RigLibraryIndex{});
    if (known != nullptr) {
        listing.rebuilt = false;
    }

    std::vector<core::RigFileStat> found;
    fs::directory_iterator it(folder, ec);
    if (ec) {
        return std::unexpected(std::format("cannot list the rig library: {}", ec.message()));
    }
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) {
            return std::unexpected(std::format("cannot list the rig library: {}", ec.message()));
        }
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc || !hasRigExtension(it->path())) {
            continue;
        }
        if (auto stat = statOf(it->path(), files::utf8(it->path().filename()))) {
            found.push_back(std::move(*stat));
        }
    }
    core::RigLibraryPlan plan = core::reconcileRigLibrary(start, std::move(found));
    for (const std::size_t place : plan.toRead) {
        RigLibraryEntry& entry = plan.index.entries[place];
        const auto summary = read(folder / files::pathFromUtf8(entry.file));
        ++listing.opened;
        if (summary) {
            entry.name = summary->name;
            entry.tags = summary->tags;
            entry.error.clear();
        } else {
            entry.name.clear();
            entry.tags = {};
            entry.error = summary.error().empty() ? "cannot be read" : summary.error();
        }
    }
    listing.index = std::move(plan.index);
    if (!onDisk || *onDisk != listing.index) {
        if (auto written = writeIndex(folder, listing.index); !written) {
            listing.indexProblem = listing.indexProblem.empty()
                                       ? written.error()
                                       : listing.indexProblem + "; " + written.error();
        }
    }
    return listing;
}

std::expected<std::string, std::string>
saveRigInLibrary(const fs::path& folder, RigLibraryIndex& index, const core::Rig& rig,
                 const core::RigTags& tags, const std::string* replace) {
    std::string file;
    RigLibraryEntry* target = nullptr;
    if (replace != nullptr) {
        auto found = entryOf(index, *replace);
        if (!found) {
            return std::unexpected(found.error());
        }
        target = *found;
        file = *replace;
    } else {
        std::error_code ec;
        file = core::rigFileNameFor(rig.name, [&](std::string_view candidate) {
            std::string lowered(candidate);
            std::ranges::transform(lowered, lowered.begin(), lowerAscii);
            const bool listed = std::ranges::any_of(index.entries, [&](const RigLibraryEntry& e) {
                std::string other = e.file;
                std::ranges::transform(other, other.begin(), lowerAscii);
                return other == lowered;
            });
            return listed || fs::exists(folder / files::pathFromUtf8(candidate), ec);
        });
    }
    const fs::path path = folder / files::pathFromUtf8(file);
    try {
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            return std::unexpected(
                std::format("cannot make the rig library's folder: {}", ec.message()));
        }
        saveRigFile(rig, path, tags);
    } catch (const std::exception& failure) {
        return std::unexpected(std::format("cannot save the rig: {}", failure.what()));
    }
    auto stat = statOf(path, file);
    if (!stat) {
        return std::unexpected(stat.error());
    }
    if (target == nullptr) {
        RigLibraryEntry added;
        added.file = file;
        index.entries.push_back(std::move(added));
        keepOrdered(index);
        target = find(index, file);
    }
    target->name = rig.name;
    target->tags = tags;
    target->size = stat->size;
    target->modified = stat->modified;
    target->error.clear();
    if (auto written = writeIndex(folder, index); !written) {
        return std::unexpected(written.error());
    }
    return file;
}

std::expected<void, std::string> renameRigInLibrary(const fs::path& folder, RigLibraryIndex& index,
                                                    std::string_view file, std::string_view name) {
    if (name.find_first_not_of(" \t") == std::string_view::npos) {
        return std::unexpected("a rig needs a name");
    }
    return rewrite(folder, index, file,
                   [&](core::Rig& rig, core::RigTags&) { rig.name = std::string(name); });
}

std::expected<void, std::string> setRigLibraryTags(const fs::path& folder, RigLibraryIndex& index,
                                                   std::string_view file,
                                                   const core::RigTags& tags) {
    return rewrite(folder, index, file, [&](core::Rig&, core::RigTags& held) { held = tags; });
}

std::expected<void, std::string>
removeRigFromLibrary(const fs::path& folder, RigLibraryIndex& index, std::string_view file) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    std::error_code ec;
    fs::remove(folder / files::pathFromUtf8(file), ec);
    if (ec) {
        return std::unexpected(std::format("cannot delete {}: {}", file, ec.message()));
    }
    std::erase_if(index.entries, [&](const RigLibraryEntry& entry) { return entry.file == file; });
    return writeIndex(folder, index);
}

std::expected<void, std::string> setRigLibraryFavourite(const fs::path& folder,
                                                        RigLibraryIndex& index,
                                                        std::string_view file, bool favourite) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    if ((*found)->favourite == favourite) {
        return {};
    }
    (*found)->favourite = favourite;
    return writeIndex(folder, index);
}

std::expected<void, std::string>
noteRigLibraryRecent(const fs::path& folder, RigLibraryIndex& index, std::string_view file) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    (*found)->recent = ++index.lastRecent;
    return writeIndex(folder, index);
}

std::expected<RigImport, std::string>
openRigFromLibrary(const fs::path& folder, const RigLibraryIndex& index, std::string_view file) {
    if (std::ranges::find(index.entries, file, &RigLibraryEntry::file) == index.entries.end()) {
        return std::unexpected(std::format("no rig file {} in the library", file));
    }
    return openRigFile(folder / files::pathFromUtf8(file))
        .transform_error([&](const FormatError& failure) {
            return std::format("cannot open {}: {}", file, failure.message);
        });
}

} // namespace ghostnote::io
