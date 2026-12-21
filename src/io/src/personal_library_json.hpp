// SPDX-License-Identifier: AGPL-3.0-or-later
// The JSON shape every one-file personal library shares (ADR-0459): an object
// with kPersonalLibraryVersionKey and an array of entries under a key of its
// own. Private to io.
#pragma once

#include <ghostnote/io/personal_library_store.hpp>

#include <yyjson.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

struct JsonDocFree {
    void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};
struct JsonMutDocFree {
    void operator()(yyjson_mut_doc* doc) const noexcept { yyjson_mut_doc_free(doc); }
};
using JsonDoc = std::unique_ptr<yyjson_doc, JsonDocFree>;
using JsonMutDoc = std::unique_ptr<yyjson_mut_doc, JsonMutDocFree>;

/// Shape expected of a personal library JSON file.
struct PersonalLibraryJsonSpec {
    /// Human-readable file kind for error messages (e.g. "personal tunings").
    std::string_view what;
    int version = 1;
    const char* entriesKey = nullptr;
    /// Optional `"format"` string required on the root object.
    std::string_view format{};
    /// When false, a missing `entriesKey` yields `entries == nullptr`.
    bool requireEntries = false;
};

/// A personal library file's text, parsed.
struct PersonalLibraryJson {
    JsonDoc doc;
    yyjson_val* root = nullptr;
    /// The array of entries, or null when `entriesKey` was absent and optional.
    yyjson_val* entries = nullptr;
};

/// Parses `text` according to `spec`. Anything outside `spec` makes the whole
/// file unreadable.
[[nodiscard]] std::expected<PersonalLibraryJson, std::string>
parsePersonalLibraryJson(std::string_view text, const PersonalLibraryJsonSpec& spec);

/// A new document holding an object with the optional format, the version, and
/// the array of entries under `entriesKey` to fill.
struct PersonalLibraryJsonWriter {
    JsonMutDoc doc;
    yyjson_mut_val* root = nullptr;
    yyjson_mut_val* entries = nullptr;
};
[[nodiscard]] PersonalLibraryJsonWriter
startPersonalLibraryJson(int version, const char* entriesKey, std::string_view format = {});

/// The document as text (`YYJSON_WRITE_PRETTY_TWO_SPACES` with a trailing
/// newline when `pretty`, compact `YYJSON_WRITE_NOFLAG` otherwise).
[[nodiscard]] std::string finishPersonalLibraryJson(const PersonalLibraryJsonWriter& writer,
                                                    bool pretty = true);

/// The string under `key` in `object`, if it is one.
[[nodiscard]] std::optional<std::string_view> jsonString(yyjson_val* object, const char* key);

/// Adds `key: value` to `object`, copying `value`'s bytes into `doc`'s pool.
void addJsonString(yyjson_mut_doc* doc, yyjson_mut_val* object, const char* key,
                   std::string_view value);

/// True when `file` is a non-empty single path segment that stays inside its folder.
[[nodiscard]] bool isPlainFileName(std::string_view file) noexcept;

/// "Entry <n> ('<name>'): <reason>", n counted from 1, the name when the
/// entry has one.
[[nodiscard]] std::string entryProblem(std::size_t index, yyjson_val* entry,
                                       std::string_view reason);

/// Iterates `entries` (no-op when null), collecting an entryProblem() line for
/// each entry where `takeEntry(yyjson_val*)` returns a non-empty problem.
template <typename TakeEntry>
void collectPersonalLibraryEntries(yyjson_val* entries, std::vector<std::string>& problems,
                                   TakeEntry&& takeEntry) {
    if (entries == nullptr) {
        return;
    }
    std::size_t index = 0;
    yyjson_arr_iter iter = yyjson_arr_iter_with(entries);
    while (yyjson_val* entry = yyjson_arr_iter_next(&iter)) {
        if (std::optional<std::string> problem = takeEntry(entry)) {
            problems.push_back(entryProblem(index, entry, *problem));
        }
        ++index;
    }
}

/// Iterates `entries` (no-op when null), aborting on the first entry where
/// `readEntry(yyjson_val*)` returns an error.
template <typename ReadEntry>
[[nodiscard]] std::expected<void, std::string> forEachPersonalLibraryEntry(yyjson_val* entries,
                                                                           ReadEntry&& readEntry) {
    if (entries == nullptr) {
        return {};
    }
    yyjson_arr_iter iter = yyjson_arr_iter_with(entries);
    while (yyjson_val* entry = yyjson_arr_iter_next(&iter)) {
        if (auto result = readEntry(entry); !result) {
            return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

/// Parses a personal library JSON document, runs `readRoot(load, root)`, and
/// iterates its entries with `takeEntry(load, entry)` collecting problems into
/// `load.problems`.
template <typename MakeEmpty, typename ReadRoot, typename TakeEntry>
[[nodiscard]] auto parsePersonalLibrary(std::string_view text, const PersonalLibraryJsonSpec& spec,
                                        MakeEmpty&& makeEmpty, ReadRoot&& readRoot,
                                        TakeEntry&& takeEntry)
    -> std::expected<std::invoke_result_t<MakeEmpty>, std::string> {
    auto parsed = parsePersonalLibraryJson(text, spec);
    if (!parsed) {
        return std::unexpected(std::move(parsed.error()));
    }
    auto load = makeEmpty();
    if (auto rootOk = readRoot(load, parsed->root); !rootOk) {
        return std::unexpected(std::move(rootOk.error()));
    }
    collectPersonalLibraryEntries(parsed->entries, load.problems,
                                  [&](yyjson_val* entry) { return takeEntry(load, entry); });
    return load;
}

/// Overload of parsePersonalLibrary() when no extra root fields need reading.
template <typename MakeEmpty, typename TakeEntry>
[[nodiscard]] auto parsePersonalLibrary(std::string_view text, const PersonalLibraryJsonSpec& spec,
                                        MakeEmpty&& makeEmpty, TakeEntry&& takeEntry)
    -> std::expected<std::invoke_result_t<MakeEmpty>, std::string> {
    using Load = std::invoke_result_t<MakeEmpty>;
    return parsePersonalLibrary(
        text, spec, std::forward<MakeEmpty>(makeEmpty),
        [](Load&, yyjson_val*) -> std::expected<void, std::string> { return {}; },
        std::forward<TakeEntry>(takeEntry));
}

/// Reads `path` via readPersonalLibraryFile(), returning `makeEmpty()` when the
/// file does not exist yet or `parse(text)` otherwise.
template <typename MakeEmpty, typename Parse>
[[nodiscard]] auto loadPersonalLibraryFile(const std::filesystem::path& path, MakeEmpty&& makeEmpty,
                                           Parse&& parse)
    -> std::expected<std::invoke_result_t<MakeEmpty>, std::string> {
    auto text = readPersonalLibraryFile(path);
    if (!text) {
        return std::unexpected(std::move(text.error()));
    }
    if (!*text) {
        return makeEmpty();
    }
    return parse(**text);
}

} // namespace ghostnote::io::detail
