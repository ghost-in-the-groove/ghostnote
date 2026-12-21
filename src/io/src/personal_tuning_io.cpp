// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/personal_tuning_io.hpp>

#include "personal_library_json.hpp"

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::io {

namespace {

constexpr detail::PersonalLibraryJsonSpec kTuningsSpec{
    .what = "personal tunings",
    .version = kPersonalTuningsFormatVersion,
    .entriesKey = "tunings",
};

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
        detail::addJsonString(doc, obj, "id", entry.id);
        detail::addJsonString(doc, obj, "name", entry.name);
        detail::addJsonString(doc, obj, "family", core::nameOf(entry.family));
        yyjson_mut_obj_add_int(doc, obj, "stringCount", entry.stringCount());
        detail::addJsonString(doc, obj, "stringOrder", core::nameOf(entry.stringOrder));
        detail::addJsonString(doc, obj, "openStrings", entry.tuning.toString());
        yyjson_mut_arr_append(writer.entries, obj);
    }
    return detail::finishPersonalLibraryJson(writer);
}

std::expected<PersonalTuningsLoad, std::string> parsePersonalTuningsJson(std::string_view json) {
    return detail::parsePersonalLibrary(
        json, kTuningsSpec, [] { return PersonalTuningsLoad{}; },
        [](PersonalTuningsLoad& load, yyjson_val* item) -> std::optional<std::string> {
            std::expected<core::TuningPresetEntry, std::string> entry = readEntry(item);
            if (!entry) {
                return std::move(entry.error());
            }
            return load.library.addLoadedEntry(std::move(*entry));
        });
}

std::expected<void, std::string>
savePersonalTuningsFile(const std::filesystem::path& path,
                        const core::PersonalTuningLibrary& library) {
    return writePersonalLibraryFile(path, serializePersonalTuningsJson(library));
}

std::expected<PersonalTuningsLoad, std::string>
loadPersonalTuningsFile(const std::filesystem::path& path) {
    return detail::loadPersonalLibraryFile(
        path, [] { return PersonalTuningsLoad{}; }, parsePersonalTuningsJson);
}

} // namespace ghostnote::io
