// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/personal_tuning_io.hpp>

#include "personal_library_json.hpp"

#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::io {

namespace {

constexpr std::string_view kWhat = "personal tunings";

// The preset an entry holds, or why it cannot be taken.
std::expected<core::TuningPresetEntry, std::string> readEntry(yyjson_val* item) {
    if (!yyjson_is_obj(item)) {
        return std::unexpected("it is not an object");
    }
    const auto id = detail::jsonString(item, "id");
    const auto name = detail::jsonString(item, "name");
    const auto familyText = detail::jsonString(item, "family");
    const auto orderText = detail::jsonString(item, "stringOrder");
    const auto openText = detail::jsonString(item, "openStrings");
    if (!name || !familyText || !orderText || !openText) {
        return std::unexpected("it lacks a name, family, stringOrder or openStrings");
    }
    const auto family = core::parseName<core::InstrumentFamily>(*familyText);
    if (!family) {
        return std::unexpected(std::format("the family '{}' is unknown", *familyText));
    }
    const auto order = core::parseName<core::TuningStringOrder>(*orderText);
    if (!order) {
        return std::unexpected(std::format("the stringOrder '{}' is unknown", *orderText));
    }
    const std::optional<core::Tuning> tuning = core::Tuning::parse(*openText);
    if (!tuning) {
        return std::unexpected(std::format("the openStrings '{}' are not pitches", *openText));
    }
    yyjson_val* count = yyjson_obj_get(item, "stringCount");
    if (count != nullptr &&
        (!yyjson_is_int(count) || yyjson_get_int(count) != tuning->stringCount())) {
        return std::unexpected("its stringCount does not match its pitches");
    }
    return core::TuningPresetEntry{.id = std::string(id.value_or(std::string_view{})),
                                   .name = std::string(*name),
                                   .family = *family,
                                   .tuning = *tuning,
                                   .stringOrder = *order,
                                   .builtIn = false};
}

} // namespace

std::string serializePersonalTuningsJson(const core::PersonalTuningLibrary& library) {
    const detail::PersonalLibraryJsonWriter writer =
        detail::startPersonalLibraryJson(kPersonalTuningsFormatVersion, "tunings");
    yyjson_mut_doc* doc = writer.doc.get();
    for (const core::TuningPresetEntry& entry : library.personalPresets()) {
        yyjson_mut_val* obj = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_strncpy(doc, obj, "id", entry.id.data(), entry.id.size());
        yyjson_mut_obj_add_strncpy(doc, obj, "name", entry.name.data(), entry.name.size());
        const std::string_view family = core::nameOf(entry.family);
        yyjson_mut_obj_add_strncpy(doc, obj, "family", family.data(), family.size());
        yyjson_mut_obj_add_int(doc, obj, "stringCount", entry.stringCount());
        const std::string_view order = core::nameOf(entry.stringOrder);
        yyjson_mut_obj_add_strncpy(doc, obj, "stringOrder", order.data(), order.size());
        const std::string openStrings = entry.tuning.toString();
        yyjson_mut_obj_add_strncpy(doc, obj, "openStrings", openStrings.data(), openStrings.size());
        yyjson_mut_arr_append(writer.entries, obj);
    }
    return detail::finishPersonalLibraryJson(writer);
}

std::expected<PersonalTuningsLoad, std::string> parsePersonalTuningsJson(std::string_view json) {
    auto parsed =
        detail::parsePersonalLibraryJson(json, kWhat, kPersonalTuningsFormatVersion, "tunings");
    if (!parsed) {
        return std::unexpected(std::move(parsed.error()));
    }
    PersonalTuningsLoad load;
    if (parsed->entries == nullptr) {
        return load;
    }
    std::size_t index = 0;
    yyjson_arr_iter iter = yyjson_arr_iter_with(parsed->entries);
    while (yyjson_val* item = yyjson_arr_iter_next(&iter)) {
        std::expected<core::TuningPresetEntry, std::string> entry = readEntry(item);
        std::optional<std::string> refused;
        if (entry) {
            refused = load.library.addLoadedEntry(std::move(*entry));
        } else {
            refused = std::move(entry.error());
        }
        if (refused) {
            load.problems.push_back(detail::entryProblem(index, item, *refused));
        }
        ++index;
    }
    return load;
}

std::expected<void, std::string>
savePersonalTuningsFile(const std::filesystem::path& path,
                        const core::PersonalTuningLibrary& library) {
    return writePersonalLibraryFile(path, serializePersonalTuningsJson(library));
}

std::expected<PersonalTuningsLoad, std::string>
loadPersonalTuningsFile(const std::filesystem::path& path) {
    auto text = readPersonalLibraryFile(path);
    if (!text) {
        return std::unexpected(std::move(text.error()));
    }
    if (!*text) {
        return PersonalTuningsLoad{};
    }
    return parsePersonalTuningsJson(**text);
}

} // namespace ghostnote::io
