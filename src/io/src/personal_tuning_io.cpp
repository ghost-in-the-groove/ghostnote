// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/publication.hpp>
#include <ghostnote/io/personal_tuning_io.hpp>

#include <yyjson.h>

#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace ghostnote::io {

namespace {

constexpr int kFormatVersion = 1;

struct MutDocDeleter {
    void operator()(yyjson_mut_doc* doc) const noexcept { yyjson_mut_doc_free(doc); }
};

struct DocDeleter {
    void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};

struct CStrDeleter {
    void operator()(char* ptr) const noexcept { std::free(ptr); }
};

std::optional<std::string_view> readStringField(yyjson_val* obj, const char* key) {
    yyjson_val* val = yyjson_obj_get(obj, key);
    if (!yyjson_is_str(val)) {
        return std::nullopt;
    }
    return std::string_view(yyjson_get_str(val), yyjson_get_len(val));
}

} // namespace

std::string serializePersonalTuningsJson(const core::PersonalTuningLibrary& library) {
    std::unique_ptr<yyjson_mut_doc, MutDocDeleter> doc(yyjson_mut_doc_new(nullptr));
    yyjson_mut_val* root = yyjson_mut_obj(doc.get());
    yyjson_mut_doc_set_root(doc.get(), root);

    yyjson_mut_obj_add_int(doc.get(), root, "version", kFormatVersion);
    yyjson_mut_val* arr = yyjson_mut_arr(doc.get());
    yyjson_mut_obj_add_val(doc.get(), root, "tunings", arr);

    for (const auto& entry : library.personalPresets()) {
        yyjson_mut_val* obj = yyjson_mut_obj(doc.get());
        yyjson_mut_obj_add_strcpy(doc.get(), obj, "id", entry.id.c_str());
        yyjson_mut_obj_add_strcpy(doc.get(), obj, "name", entry.name.c_str());
        const std::string_view familyName = core::nameOf(entry.family);
        yyjson_mut_obj_add_strncpy(doc.get(), obj, "family", familyName.data(), familyName.size());
        yyjson_mut_obj_add_int(doc.get(), obj, "stringCount", entry.stringCount());
        const std::string_view orderName = core::nameOf(entry.stringOrder);
        yyjson_mut_obj_add_strncpy(doc.get(), obj, "stringOrder", orderName.data(),
                                   orderName.size());
        const std::string openStrings = entry.tuning.toString();
        yyjson_mut_obj_add_strcpy(doc.get(), obj, "openStrings", openStrings.c_str());
        yyjson_mut_arr_append(arr, obj);
    }

    std::size_t len = 0;
    std::unique_ptr<char, CStrDeleter> raw(yyjson_mut_write(doc.get(), YYJSON_WRITE_PRETTY, &len));
    if (!raw) {
        return {};
    }
    return std::string(raw.get(), len);
}

PersonalTuningLoadResult parsePersonalTuningsJson(std::string_view json) {
    PersonalTuningLoadResult result;
    std::string mutableCopy(json);
    yyjson_read_err err{};
    std::unique_ptr<yyjson_doc, DocDeleter> doc(
        yyjson_read_opts(mutableCopy.data(), mutableCopy.size(), 0, nullptr, &err));
    if (!doc) {
        result.error =
            std::string("Invalid personal tunings JSON: ") + (err.msg ? err.msg : "parse error");
        return result;
    }

    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        result.error = "Personal tunings JSON root must be an object.";
        return result;
    }

    yyjson_val* versionVal = yyjson_obj_get(root, "version");
    if (!yyjson_is_int(versionVal) || yyjson_get_int(versionVal) != kFormatVersion) {
        result.error = "Unsupported or missing personal tunings format version.";
        return result;
    }

    yyjson_val* arr = yyjson_obj_get(root, "tunings");
    if (!yyjson_is_arr(arr)) {
        result.error = "Missing 'tunings' array in personal tunings JSON.";
        return result;
    }

    yyjson_arr_iter iter = yyjson_arr_iter_with(arr);
    std::size_t index = 0;
    while (yyjson_val* item = yyjson_arr_iter_next(&iter)) {
        if (!yyjson_is_obj(item)) {
            result.error = "Tuning entry #" + std::to_string(index) + " must be an object.";
            return result;
        }
        const auto id = readStringField(item, "id");
        const auto name = readStringField(item, "name");
        const auto familyStr = readStringField(item, "family");
        const auto orderStr = readStringField(item, "stringOrder");
        const auto openStr = readStringField(item, "openStrings");
        if (!id || !name || !familyStr || !orderStr || !openStr) {
            result.error =
                "Tuning entry #" + std::to_string(index) + " is missing required fields.";
            return result;
        }

        const auto family = core::parseName<core::InstrumentFamily>(*familyStr);
        if (!family) {
            result.error = "Tuning entry #" + std::to_string(index) + " has unknown family '" +
                           std::string(*familyStr) + "'.";
            return result;
        }

        const auto order = core::parseName<core::TuningStringOrder>(*orderStr);
        if (!order) {
            result.error = "Tuning entry #" + std::to_string(index) + " has unknown stringOrder '" +
                           std::string(*orderStr) + "'.";
            return result;
        }

        const std::optional<core::Tuning> tuning = core::Tuning::parse(*openStr);
        if (!tuning) {
            result.error = "Tuning entry #" + std::to_string(index) + " has invalid openStrings '" +
                           std::string(*openStr) + "'.";
            return result;
        }

        yyjson_val* countVal = yyjson_obj_get(item, "stringCount");
        if (countVal != nullptr &&
            (!yyjson_is_int(countVal) || yyjson_get_int(countVal) != tuning->stringCount())) {
            result.error =
                "Tuning entry #" + std::to_string(index) + " stringCount does not match pitches.";
            return result;
        }

        core::TuningPresetEntry entry;
        entry.id = std::string(*id);
        entry.name = std::string(*name);
        entry.family = *family;
        entry.stringOrder = *order;
        entry.tuning = *tuning;
        entry.builtIn = false;
        if (!result.library.addLoadedEntry(std::move(entry))) {
            result.error =
                "Tuning entry #" + std::to_string(index) + " has a duplicate or reserved id/name.";
            return result;
        }
        ++index;
    }

    result.ok = true;
    return result;
}

PersonalTuningSaveResult savePersonalTuningsFile(const std::filesystem::path& path,
                                                 const core::PersonalTuningLibrary& library) {
    PersonalTuningSaveResult result;
    std::error_code ec;
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            result.error = "Could not create personal tunings directory: " + ec.message();
            return result;
        }
    }

    const std::string payload = serializePersonalTuningsJson(library);
    const std::filesystem::path tempPath = files::temporaryBeside(path, ".part");
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            result.error = "Could not open temporary file for personal tunings.";
            return result;
        }
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out) {
            std::filesystem::remove(tempPath, ec);
            result.error = "Failed writing personal tunings payload.";
            return result;
        }
    }

    ec = files::renameOver(tempPath, path);
    if (ec) {
        std::error_code rmEc;
        std::filesystem::remove(tempPath, rmEc);
        result.error = "Failed publishing personal tunings file: " + ec.message();
        return result;
    }

    result.ok = true;
    return result;
}

PersonalTuningLoadResult loadPersonalTuningsFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            PersonalTuningLoadResult failed;
            failed.error = "Could not inspect personal tunings path: " + ec.message();
            return failed;
        }
        PersonalTuningLoadResult empty;
        empty.ok = true;
        return empty;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        PersonalTuningLoadResult failed;
        failed.error = "Could not open personal tunings file.";
        return failed;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (!in && !in.eof()) {
        PersonalTuningLoadResult failed;
        failed.error = "Failed reading personal tunings file.";
        return failed;
    }
    return parsePersonalTuningsJson(buffer.str());
}

} // namespace ghostnote::io
