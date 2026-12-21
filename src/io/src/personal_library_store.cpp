// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/personal_library_store.hpp>

#include "archive.hpp"
#include "personal_library_json.hpp"

#include <cstdlib>
#include <exception>
#include <format>
#include <system_error>

namespace ghostnote::io {

std::expected<std::optional<std::string>, std::string>
readPersonalLibraryFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            return std::unexpected(
                std::format("cannot look for {}: {}", files::utf8(path), ec.message()));
        }
        return std::optional<std::string>{};
    }
    auto bytes = detail::readFile(path, kMaxPersonalLibraryBytes);
    if (!bytes) {
        return std::unexpected(std::format("{}: {}", files::utf8(path), bytes.error().message));
    }
    return std::optional<std::string>(std::in_place, bytes->begin(), bytes->end());
}

std::expected<void, std::string> writePersonalLibraryFile(const std::filesystem::path& path,
                                                          std::string_view text) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return std::unexpected(
                std::format("cannot make the folder of {}: {}", files::utf8(path), ec.message()));
        }
    }
    try {
        detail::writeFileAtomically(path, text);
    } catch (const std::exception& failure) {
        return std::unexpected(std::string(failure.what()));
    }
    return {};
}

std::expected<std::filesystem::path, std::string>
keepUnreadableAside(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return std::filesystem::path{};
    }
    constexpr int kMaxAttempts = 100;
    for (int n = 1; n <= kMaxAttempts; ++n) {
        std::filesystem::path aside = path;
        aside += n == 1 ? std::string(".unreadable") : std::format(".unreadable-{}", n);
        if (std::filesystem::exists(aside, ec) || ec) {
            continue;
        }
        std::filesystem::rename(path, aside, ec);
        if (ec) {
            return std::unexpected(
                std::format("Could not keep the unreadable file aside: {}", ec.message()));
        }
        return aside;
    }
    return std::unexpected(std::string("Could not keep the unreadable file aside: too many "
                                       "unreadable copies are already kept beside it."));
}

namespace detail {

std::expected<PersonalLibraryJson, std::string>
parsePersonalLibraryJson(std::string_view text, const PersonalLibraryJsonSpec& spec) {
    yyjson_read_err err{};
    // Without YYJSON_READ_INSITU the text is only read, never written.
    JsonDoc doc(yyjson_read_opts(const_cast<char*>(text.data()), text.size(), 0, nullptr, &err));
    if (!doc) {
        return std::unexpected(std::format("The {} file is not JSON: {} at byte {}.", spec.what,
                                           err.msg != nullptr ? err.msg : "parse error", err.pos));
    }
    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        return std::unexpected(std::format("The {} file does not hold a JSON object.", spec.what));
    }
    if (!spec.format.empty()) {
        const std::optional<std::string_view> format = jsonString(root, "format");
        if (!format || *format != spec.format) {
            return std::unexpected(
                std::format("The {} file does not match format '{}'.", spec.what, spec.format));
        }
    }
    const std::string versionKey(kPersonalLibraryVersionKey);
    yyjson_val* versionValue = yyjson_obj_get(root, versionKey.c_str());
    if (!yyjson_is_int(versionValue)) {
        return std::unexpected(std::format("The {} file has no {}.", spec.what, versionKey));
    }
    if (yyjson_get_sint(versionValue) != spec.version) {
        return std::unexpected(std::format("The {} file is version {}; this version of the "
                                           "program reads version {}.",
                                           spec.what, yyjson_get_sint(versionValue), spec.version));
    }
    yyjson_val* entries = yyjson_obj_get(root, spec.entriesKey);
    if (entries == nullptr) {
        if (spec.requireEntries) {
            return std::unexpected(
                std::format("In the {} file, '{}' is missing.", spec.what, spec.entriesKey));
        }
        // No list is no entries.
        return PersonalLibraryJson{.doc = std::move(doc), .root = root, .entries = nullptr};
    }
    if (!yyjson_is_arr(entries)) {
        return std::unexpected(
            std::format("In the {} file, '{}' is not a list.", spec.what, spec.entriesKey));
    }
    return PersonalLibraryJson{.doc = std::move(doc), .root = root, .entries = entries};
}

PersonalLibraryJsonWriter startPersonalLibraryJson(int version, const char* entriesKey,
                                                   std::string_view format) {
    PersonalLibraryJsonWriter writer{
        .doc = JsonMutDoc(yyjson_mut_doc_new(nullptr)), .root = nullptr, .entries = nullptr};
    writer.root = yyjson_mut_obj(writer.doc.get());
    yyjson_mut_doc_set_root(writer.doc.get(), writer.root);
    if (!format.empty()) {
        addJsonString(writer.doc.get(), writer.root, "format", format);
    }
    // The key is a literal, so yyjson may keep its address.
    yyjson_mut_obj_add_int(writer.doc.get(), writer.root, kPersonalLibraryVersionKey.data(),
                           version);
    writer.entries = yyjson_mut_arr(writer.doc.get());
    yyjson_mut_obj_add_val(writer.doc.get(), writer.root, entriesKey, writer.entries);
    return writer;
}

std::string finishPersonalLibraryJson(const PersonalLibraryJsonWriter& writer, bool pretty) {
    const yyjson_write_flag flags = pretty ? YYJSON_WRITE_PRETTY_TWO_SPACES : YYJSON_WRITE_NOFLAG;
    std::size_t length = 0;
    char* written = yyjson_mut_write(writer.doc.get(), flags, &length);
    if (written == nullptr) {
        return {};
    }
    std::string text(written, length);
    std::free(written);
    if (pretty) {
        text.push_back('\n');
    }
    return text;
}

std::optional<std::string_view> jsonString(yyjson_val* object, const char* key) {
    yyjson_val* value = yyjson_obj_get(object, key);
    if (!yyjson_is_str(value)) {
        return std::nullopt;
    }
    return std::string_view(yyjson_get_str(value), yyjson_get_len(value));
}

void addJsonString(yyjson_mut_doc* doc, yyjson_mut_val* object, const char* key,
                   std::string_view value) {
    yyjson_mut_obj_add_strncpy(doc, object, key, value.empty() ? "" : value.data(), value.size());
}

bool isPlainFileName(std::string_view file) noexcept {
    return !file.empty() && file != "." && file != ".." &&
           file.find_first_of("/\\") == std::string_view::npos &&
           file.find('\0') == std::string_view::npos;
}

std::string entryProblem(std::size_t index, yyjson_val* entry, std::string_view reason) {
    if (const std::optional<std::string_view> name = jsonString(entry, "name")) {
        return std::format("Entry {} ('{}'): {}", index + 1, *name, reason);
    }
    return std::format("Entry {}: {}", index + 1, reason);
}

} // namespace detail

} // namespace ghostnote::io
