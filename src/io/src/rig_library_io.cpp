// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/personal_library_store.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "archive.hpp"
#include "personal_library_json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

namespace fs = std::filesystem;
using core::RigLibraryEntry;
using core::RigLibraryIndex;

constexpr std::string_view kRigLibraryFormat = "ghostnote-rig-library";
constexpr detail::PersonalLibraryJsonSpec kRigIndexSpec{
    .what = "rig library index",
    .version = kRigLibraryFormatVersion,
    .entriesKey = "rigs",
    .format = kRigLibraryFormat,
    .requireEntries = true,
};

bool hasRigExtension(const fs::path& path) {
    return core::equalsIgnoringAsciiCase(files::utf8(path.extension()), core::kRigFileExtension);
}

std::int64_t modifiedOf(const fs::path& path, std::error_code& ec) {
    const fs::file_time_type time = fs::last_write_time(path, ec);
    return ec ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
}

// Size and date of a file now.
std::expected<core::RigFileStat, RigLibraryError> statOf(const fs::path& path, std::string file) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        return std::unexpected(
            RigLibraryError{std::format("cannot read the size of {}: {}", file, ec.message()),
                            RigLibraryProblem::ReadFile});
    }
    const std::int64_t modified = modifiedOf(path, ec);
    if (ec) {
        return std::unexpected(
            RigLibraryError{std::format("cannot read the date of {}: {}", file, ec.message()),
                            RigLibraryProblem::ReadFile});
    }
    return core::RigFileStat{.file = std::move(file), .size = size, .modified = modified};
}

std::string unexpectedText(const FormatError& failure) {
    return failure.message;
}

std::expected<void, RigLibraryError> writeIndex(const fs::path& folder,
                                                const RigLibraryIndex& index) {
    auto written = writePersonalLibraryFile(folder / std::string(kRigIndexFile),
                                            serializeRigLibraryIndex(index));
    if (!written) {
        return std::unexpected(RigLibraryError{
            std::format("cannot write the rig library's index: {}", written.error()),
            RigLibraryProblem::WriteIndex});
    }
    return {};
}

RigLibraryEntry* find(RigLibraryIndex& index, std::string_view file) {
    const auto it = std::ranges::find(index.entries, file, &RigLibraryEntry::file);
    return it == index.entries.end() ? nullptr : &*it;
}

std::expected<RigLibraryEntry*, RigLibraryError> entryOf(RigLibraryIndex& index,
                                                         std::string_view file) {
    if (RigLibraryEntry* entry = find(index, file)) {
        return entry;
    }
    return std::unexpected(RigLibraryError{std::format("no rig file {} in the library", file),
                                           RigLibraryProblem::NoSuchFile});
}

void keepOrdered(RigLibraryIndex& index) {
    std::ranges::sort(index.entries, [](const RigLibraryEntry& a, const RigLibraryEntry& b) {
        return core::rigFileBefore(a.file, b.file);
    });
}

// Writes the rig of `file` again with `change` made to it and its tags, and
// brings the entry to the file as it is now.
template <typename Change>
std::expected<void, RigLibraryError> rewrite(const fs::path& folder, RigLibraryIndex& index,
                                             std::string_view file, Change change) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    RigLibraryEntry& entry = **found;
    const fs::path path = folder / files::pathFromUtf8(file);
    auto opened = openRigFile(path);
    if (!opened) {
        return std::unexpected(
            RigLibraryError{std::format("cannot open {}: {}", file, opened.error().message),
                            RigLibraryProblem::Open});
    }
    if (opened->leftOut) {
        return std::unexpected(RigLibraryError{
            std::format("{} opens with warnings ({}); writing it again would lose what they say",
                        file, toString(opened->warnings.front())),
            RigLibraryProblem::Other});
    }
    try {
        change(opened->rig, opened->tags);
        saveRigFile(opened->rig, path, opened->tags);
    } catch (const std::exception& failure) {
        return std::unexpected(RigLibraryError{
            std::format("cannot write {}: {}", file, failure.what()), RigLibraryProblem::Write});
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
    const detail::PersonalLibraryJsonWriter writer =
        detail::startPersonalLibraryJson(kRigLibraryFormatVersion, "rigs", kRigLibraryFormat);
    yyjson_mut_doc* doc = writer.doc.get();
    yyjson_mut_obj_add_uint(doc, writer.root, "lastRecent", index.lastRecent);
    for (const RigLibraryEntry& entry : index.entries) {
        yyjson_mut_val* object = yyjson_mut_obj(doc);
        detail::addJsonString(doc, object, "file", entry.file);
        yyjson_mut_obj_add_uint(doc, object, "size", entry.size);
        yyjson_mut_obj_add_sint(doc, object, "modified", entry.modified);
        if (!entry.error.empty()) {
            detail::addJsonString(doc, object, "error", entry.error);
        } else {
            detail::addJsonString(doc, object, "name", entry.name);
            if (entry.tags.style) {
                detail::addJsonString(doc, object, "style", core::nameOf(*entry.tags.style));
            }
            if (entry.tags.gain) {
                detail::addJsonString(doc, object, "gain", core::nameOf(*entry.tags.gain));
            }
        }
        if (entry.favourite) {
            yyjson_mut_obj_add_bool(doc, object, "favourite", true);
        }
        if (entry.recent != 0) {
            yyjson_mut_obj_add_uint(doc, object, "recent", entry.recent);
        }
        yyjson_mut_arr_append(writer.entries, object);
    }
    return detail::finishPersonalLibraryJson(writer, /*pretty=*/false);
}

std::expected<RigLibraryIndex, RigLibraryError> parseRigLibraryIndex(std::string_view jsonText) {
    auto parsed = detail::parsePersonalLibraryJson(jsonText, kRigIndexSpec);
    if (!parsed) {
        return std::unexpected(
            RigLibraryError{std::move(parsed.error()), RigLibraryProblem::DamagedIndex});
    }
    RigLibraryIndex index;
    if (yyjson_val* last = yyjson_obj_get(parsed->root, "lastRecent"); yyjson_is_uint(last)) {
        index.lastRecent = yyjson_get_uint(last);
    }
    std::unordered_set<std::string_view> seen;
    auto readAll = detail::forEachPersonalLibraryEntry(
        parsed->entries, [&](yyjson_val* object) -> std::expected<void, std::string> {
            if (!yyjson_is_obj(object)) {
                return std::unexpected("an entry of the index is not an object");
            }
            RigLibraryEntry entry;
            const auto file = detail::jsonString(object, "file");
            if (!file || !detail::isPlainFileName(*file)) {
                return std::unexpected("an entry of the index has no usable file name");
            }
            if (!seen.insert(*file).second) {
                return std::unexpected(std::format("the index lists {} twice", *file));
            }
            entry.file = std::string(*file);
            yyjson_val* size = yyjson_obj_get(object, "size");
            yyjson_val* modified = yyjson_obj_get(object, "modified");
            if (!yyjson_is_uint(size) || !yyjson_is_int(modified)) {
                return std::unexpected(
                    std::format("the index lacks the size or date of {}", *file));
            }
            entry.size = yyjson_get_uint(size);
            entry.modified = yyjson_get_sint(modified);
            if (const auto error = detail::jsonString(object, "error")) {
                entry.error = std::string(*error);
            }
            if (const auto name = detail::jsonString(object, "name")) {
                entry.name = std::string(*name);
            }
            if (const auto style = detail::jsonString(object, "style")) {
                entry.tags.style = core::parseName<core::RigStyle>(*style);
                if (!entry.tags.style) {
                    return std::unexpected(
                        std::format("the index gives {} the style {}", *file, *style));
                }
            }
            if (const auto gain = detail::jsonString(object, "gain")) {
                entry.tags.gain = core::parseName<core::RigGain>(*gain);
                if (!entry.tags.gain) {
                    return std::unexpected(
                        std::format("the index gives {} the gain {}", *file, *gain));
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
            return {};
        });
    if (!readAll) {
        return std::unexpected(
            RigLibraryError{std::move(readAll.error()), RigLibraryProblem::DamagedIndex});
    }
    keepOrdered(index);
    return index;
}

RigSummaryReader fileSummaryReader() {
    return [](const fs::path& path) -> std::expected<RigFileSummary, std::string> {
        return readRigFileSummary(path).transform_error(unexpectedText);
    };
}

std::expected<RigLibraryListing, RigLibraryError> listRigLibrary(const fs::path& folder,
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
            return std::unexpected(
                RigLibraryError{std::format("cannot list the rig library: {}", ec.message()),
                                RigLibraryProblem::List});
        }
        return listing;
    }
    const fs::path indexPath = folder / std::string(kRigIndexFile);
    if (fs::exists(indexPath, ec)) {
        auto text = readPersonalLibraryFile(indexPath);
        if (!text) {
            listing.rebuilt = true;
            listing.indexProblem = std::move(text.error());
        } else if (*text) {
            auto parsed = parseRigLibraryIndex(**text);
            if (parsed) {
                onDisk = std::move(*parsed);
            } else {
                listing.rebuilt = true;
                listing.indexProblem = std::move(parsed.error().message);
                listing.indexProblemKind = parsed.error().problem;
            }
        }
        if (listing.rebuilt) {
            // The index is rebuilt and written again: the marks it held
            // (favourites, recent) are kept aside rather than written over.
            if (auto aside = keepUnreadableAside(indexPath); aside && !aside->empty()) {
                listing.indexProblem +=
                    std::format(" (kept as {})", files::utf8(aside->filename()));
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
        return std::unexpected(RigLibraryError{
            std::format("cannot list the rig library: {}", ec.message()), RigLibraryProblem::List});
    }
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) {
            return std::unexpected(
                RigLibraryError{std::format("cannot list the rig library: {}", ec.message()),
                                RigLibraryProblem::List});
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
            if (listing.indexProblem.empty()) {
                listing.indexProblem = std::move(written.error().message);
                listing.indexProblemKind = written.error().problem;
            } else {
                listing.indexProblem += "; " + written.error().message;
            }
        }
    }
    return listing;
}

std::expected<std::string, RigLibraryError>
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
            const bool listed = std::ranges::any_of(index.entries, [&](const RigLibraryEntry& e) {
                return core::equalsIgnoringAsciiCase(e.file, candidate);
            });
            return listed || fs::exists(folder / files::pathFromUtf8(candidate), ec);
        });
    }
    const fs::path path = folder / files::pathFromUtf8(file);
    try {
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (ec) {
            return std::unexpected(RigLibraryError{
                std::format("cannot make the rig library's folder: {}", ec.message()),
                RigLibraryProblem::MakeFolder});
        }
        saveRigFile(rig, path, tags);
    } catch (const std::exception& failure) {
        return std::unexpected(RigLibraryError{
            std::format("cannot save the rig: {}", failure.what()), RigLibraryProblem::Save});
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

std::expected<void, RigLibraryError> renameRigInLibrary(const fs::path& folder,
                                                        RigLibraryIndex& index,
                                                        std::string_view file,
                                                        std::string_view name) {
    if (name.find_first_not_of(" \t") == std::string_view::npos) {
        return std::unexpected(RigLibraryError{"a rig needs a name", RigLibraryProblem::NoName});
    }
    return rewrite(folder, index, file,
                   [&](core::Rig& rig, core::RigTags&) { rig.name = std::string(name); });
}

std::expected<void, RigLibraryError> setRigLibraryTags(const fs::path& folder,
                                                       RigLibraryIndex& index,
                                                       std::string_view file,
                                                       const core::RigTags& tags) {
    return rewrite(folder, index, file, [&](core::Rig&, core::RigTags& held) { held = tags; });
}

std::expected<void, RigLibraryError>
removeRigFromLibrary(const fs::path& folder, RigLibraryIndex& index, std::string_view file) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    std::error_code ec;
    fs::remove(folder / files::pathFromUtf8(file), ec);
    if (ec) {
        return std::unexpected(RigLibraryError{
            std::format("cannot delete {}: {}", file, ec.message()), RigLibraryProblem::Delete});
    }
    std::erase_if(index.entries, [&](const RigLibraryEntry& entry) { return entry.file == file; });
    return writeIndex(folder, index);
}

std::expected<void, RigLibraryError> setRigLibraryFavourite(const fs::path& folder,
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

std::expected<void, RigLibraryError>
noteRigLibraryRecent(const fs::path& folder, RigLibraryIndex& index, std::string_view file) {
    auto found = entryOf(index, file);
    if (!found) {
        return std::unexpected(found.error());
    }
    (*found)->recent = ++index.lastRecent;
    return writeIndex(folder, index);
}

std::expected<RigImport, RigLibraryError>
openRigFromLibrary(const fs::path& folder, const RigLibraryIndex& index, std::string_view file) {
    if (std::ranges::find(index.entries, file, &RigLibraryEntry::file) == index.entries.end()) {
        return std::unexpected(RigLibraryError{std::format("no rig file {} in the library", file),
                                               RigLibraryProblem::NoSuchFile});
    }
    return openRigFile(folder / files::pathFromUtf8(file))
        .transform_error([&](const FormatError& failure) {
            return RigLibraryError{std::format("cannot open {}: {}", file, failure.message),
                                   RigLibraryProblem::Open};
        });
}

} // namespace ghostnote::io
