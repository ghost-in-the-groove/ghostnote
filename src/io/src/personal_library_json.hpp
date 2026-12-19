// SPDX-License-Identifier: AGPL-3.0-or-later
// The JSON shape every one-file personal library shares (ADR-0459): an object
// with kPersonalLibraryVersionKey and an array of entries under a key of its
// own. Private to io.
#pragma once

#include <ghostnote/io/personal_library_store.hpp>

#include <yyjson.h>

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::io::detail {

struct JsonDocFree {
    void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};
struct JsonMutDocFree {
    void operator()(yyjson_mut_doc* doc) const noexcept { yyjson_mut_doc_free(doc); }
};
using JsonDoc = std::unique_ptr<yyjson_doc, JsonDocFree>;
using JsonMutDoc = std::unique_ptr<yyjson_mut_doc, JsonMutDocFree>;

/// A personal library file's text, parsed.
struct PersonalLibraryJson {
    JsonDoc doc;
    yyjson_val* root = nullptr;
    /// The array of entries.
    yyjson_val* entries = nullptr;
};

/// Parses `text` as the file of a personal library (`what`, as in "personal
/// tunings"): an object whose version is `version` and whose `entriesKey` is
/// an array. Anything else makes the whole file unreadable.
[[nodiscard]] std::expected<PersonalLibraryJson, std::string>
parsePersonalLibraryJson(std::string_view text, std::string_view what, int version,
                         const char* entriesKey);

/// A new document holding an object with the version, and the array of
/// entries under `entriesKey` to fill.
struct PersonalLibraryJsonWriter {
    JsonMutDoc doc;
    yyjson_mut_val* root = nullptr;
    yyjson_mut_val* entries = nullptr;
};
[[nodiscard]] PersonalLibraryJsonWriter startPersonalLibraryJson(int version,
                                                                 const char* entriesKey);

/// The document as indented text with a line end after it.
[[nodiscard]] std::string finishPersonalLibraryJson(const PersonalLibraryJsonWriter& writer);

/// The string under `key` in `object`, if it is one.
[[nodiscard]] std::optional<std::string_view> jsonString(yyjson_val* object, const char* key);

/// "Entry <n> ('<name>'): <reason>", n counted from 1, the name when the
/// entry has one.
[[nodiscard]] std::string entryProblem(std::size_t index, yyjson_val* entry,
                                       std::string_view reason);

} // namespace ghostnote::io::detail
