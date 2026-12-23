// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/personal_library_store.hpp>
#include <ghostnote/io/song_template_io.hpp>

#include "archive.hpp"
#include <yyjson.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

namespace fs = std::filesystem;

struct MutDocDeleter {
    void operator()(yyjson_mut_doc* doc) const noexcept { yyjson_mut_doc_free(doc); }
};

struct DocDeleter {
    void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};

struct CStrDeleter {
    void operator()(char* ptr) const noexcept { std::free(ptr); }
};

using MutDocPtr = std::unique_ptr<yyjson_mut_doc, MutDocDeleter>;
using DocPtr = std::unique_ptr<yyjson_doc, DocDeleter>;
using CStrPtr = std::unique_ptr<char, CStrDeleter>;

bool hasTemplateExtension(const fs::path& path) {
    return core::equalsIgnoringAsciiCase(files::utf8(path.extension()), kSongTemplateExtension);
}

TemplateFileProblem makeProblem(TemplateFileProblemKind kind, std::string message,
                                const fs::path& path = {}) {
    TemplateFileProblem problem;
    problem.path = path;
    problem.fileName = path.empty() ? std::string{} : files::utf8(path.filename());
    problem.kind = kind;
    problem.message = std::move(message);
    return problem;
}

std::optional<std::string_view> readStringField(yyjson_val* obj, const char* key) {
    yyjson_val* val = yyjson_obj_get(obj, key);
    if (!yyjson_is_str(val)) {
        return std::nullopt;
    }
    return std::string_view(yyjson_get_str(val), yyjson_get_len(val));
}

bool readBoolField(yyjson_val* obj, const char* key, bool fallback, bool& ok) {
    yyjson_val* val = yyjson_obj_get(obj, key);
    if (val == nullptr) {
        return fallback;
    }
    if (!yyjson_is_bool(val)) {
        ok = false;
        return fallback;
    }
    return yyjson_get_bool(val);
}

std::string_view viewModeName(core::TemplateViewMode mode) noexcept {
    return mode == core::TemplateViewMode::Continuous ? "continuous" : "page";
}

std::optional<core::TemplateViewMode> parseViewMode(std::string_view text) noexcept {
    if (text == "page") {
        return core::TemplateViewMode::Page;
    }
    if (text == "continuous") {
        return core::TemplateViewMode::Continuous;
    }
    return std::nullopt;
}

std::string_view readingDirectionName(core::TemplateReadingDirection dir) noexcept {
    return dir == core::TemplateReadingDirection::Horizontal ? "horizontal" : "vertical";
}

std::optional<core::TemplateReadingDirection>
parseReadingDirection(std::string_view text) noexcept {
    if (text == "vertical") {
        return core::TemplateReadingDirection::Vertical;
    }
    if (text == "horizontal") {
        return core::TemplateReadingDirection::Horizontal;
    }
    return std::nullopt;
}

void appendUnique(std::vector<std::string>& out, std::string value) {
    if (!value.empty() && std::ranges::find(out, value) == out.end()) {
        out.push_back(std::move(value));
    }
}

void appendUnique(std::vector<Loss>& out, Loss value) {
    if (std::ranges::find(out, value) == out.end()) {
        out.push_back(std::move(value));
    }
}

void sanitizeMissingRigAssets(core::Song& song, std::vector<std::string>& missingSounds,
                              std::vector<Loss>& warnings) {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.rigs().empty()) {
            continue;
        }
        bool changed = false;
        std::vector<core::Rig> rigs = track.rigs();
        for (core::Rig& rig : rigs) {
            for (core::RigBlock& block : rig.blocks) {
                if (block.files.empty()) {
                    continue;
                }
                std::vector<core::AssetRef> kept;
                kept.reserve(block.files.size());
                for (const core::AssetRef& asset : block.files) {
                    if (asset && asset->missing()) {
                        const std::string_view assetName =
                            asset->about().name.empty() ? core::nameOf(block.effect.kind)
                                                        : std::string_view(asset->about().name);
                        const std::string label =
                            track.name().empty()
                                ? std::string(assetName)
                                : std::format("{} / {}: {}", track.name(), rig.name, assetName);
                        appendUnique(missingSounds, label);
                        appendUnique(warnings,
                                     Loss{.what = core::kMissingSoundPhrase, .args = {label}});
                        block.effect.bypassed = true;
                        changed = true;
                    } else if (asset) {
                        kept.push_back(asset);
                    }
                }
                block.files = std::move(kept);
            }
        }
        if (changed) {
            song.setRigs(t, std::move(rigs));
        }
    }
}

bool isValidPlainTemplateId(std::string_view id) noexcept {
    if (id.empty() || id == "." || id == "..") {
        return false;
    }
    return id.find_first_of("/\\:") == std::string_view::npos &&
           id.find('\0') == std::string_view::npos;
}

} // namespace

fs::path personalTemplateFilePath(const fs::path& directory, std::string_view id) {
    if (!isValidPlainTemplateId(id)) {
        return {};
    }
    return directory / files::pathFromUtf8(std::string(id) + std::string(kSongTemplateExtension));
}

std::string serializeSongTemplateJson(const core::SongTemplate& tmpl) {
    MutDocPtr doc(yyjson_mut_doc_new(nullptr));
    yyjson_mut_val* root = yyjson_mut_obj(doc.get());
    yyjson_mut_doc_set_root(doc.get(), root);

    yyjson_mut_obj_add_int(doc.get(), root, "formatVersion", tmpl.formatVersion);
    yyjson_mut_obj_add_strcpy(doc.get(), root, "id", tmpl.id.c_str());
    yyjson_mut_obj_add_strcpy(doc.get(), root, "name", tmpl.name.c_str());
    if (!tmpl.description.empty()) {
        yyjson_mut_obj_add_strcpy(doc.get(), root, "description", tmpl.description.c_str());
    }

    yyjson_mut_val* included = yyjson_mut_obj(doc.get());
    yyjson_mut_obj_add_bool(doc.get(), included, "ensemble", tmpl.included.includeEnsemble);
    yyjson_mut_obj_add_bool(doc.get(), included, "scoreSetup", tmpl.included.includeScoreSetup);
    yyjson_mut_obj_add_bool(doc.get(), included, "structure", tmpl.included.includeStructure);
    yyjson_mut_obj_add_bool(doc.get(), included, "sound", tmpl.included.includeSound);
    yyjson_mut_obj_add_bool(doc.get(), included, "music", tmpl.included.includeMusic);
    yyjson_mut_obj_add_val(doc.get(), root, "included", included);

    yyjson_mut_val* viewHints = yyjson_mut_obj(doc.get());
    const std::string_view vm = viewModeName(tmpl.viewHints.viewMode);
    const std::string_view rd = readingDirectionName(tmpl.viewHints.readingDirection);
    yyjson_mut_obj_add_strncpy(doc.get(), viewHints, "viewMode", vm.data(), vm.size());
    yyjson_mut_obj_add_strncpy(doc.get(), viewHints, "readingDirection", rd.data(), rd.size());
    yyjson_mut_obj_add_bool(doc.get(), viewHints, "showNotation", tmpl.viewHints.showNotation);
    yyjson_mut_obj_add_bool(doc.get(), viewHints, "showTablature", tmpl.viewHints.showTablature);
    yyjson_mut_obj_add_val(doc.get(), root, "viewHints", viewHints);

    if (!tmpl.missingSounds.empty()) {
        yyjson_mut_val* missing = yyjson_mut_arr(doc.get());
        for (const std::string& label : tmpl.missingSounds) {
            yyjson_mut_arr_add_strcpy(doc.get(), missing, label.c_str());
        }
        yyjson_mut_obj_add_val(doc.get(), root, "missingSounds", missing);
    }

    const std::string songJson = songToJson(tmpl.song);
    DocPtr songDoc(yyjson_read(songJson.data(), songJson.size(), 0));
    if (!songDoc) {
        return {};
    }
    yyjson_mut_val* songVal = yyjson_val_mut_copy(doc.get(), yyjson_doc_get_root(songDoc.get()));
    yyjson_mut_obj_add_val(doc.get(), root, "song", songVal);

    std::size_t len = 0;
    CStrPtr raw(yyjson_mut_write(doc.get(), YYJSON_WRITE_PRETTY, &len));
    if (!raw) {
        return {};
    }
    return std::string(raw.get(), len);
}

std::expected<PersonalTemplateFileEntry, TemplateFileProblem>
parseSongTemplateJson(std::string_view json) {
    yyjson_read_err err{};
    DocPtr doc(yyjson_read_opts(const_cast<char*>(json.data()), json.size(), YYJSON_READ_NOFLAG,
                                nullptr, &err));
    if (!doc) {
        return std::unexpected(
            makeProblem(TemplateFileProblemKind::DamagedData,
                        std::format("Invalid song template JSON at byte {}: {}", err.pos,
                                    err.msg ? err.msg : "parse error")));
    }

    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_obj(root)) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                           "Song template JSON root must be an object."));
    }

    yyjson_val* versionVal = yyjson_obj_get(root, "formatVersion");
    if (!yyjson_is_int(versionVal)) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                           "Missing or invalid song template formatVersion."));
    }
    const std::int64_t version = yyjson_get_sint(versionVal);
    if (version != core::kSongTemplateVersion) {
        return std::unexpected(
            makeProblem(TemplateFileProblemKind::UnsupportedVersion,
                        std::format("Unsupported song template formatVersion {} (supported: {}).",
                                    version, core::kSongTemplateVersion)));
    }

    const auto id = readStringField(root, "id");
    const auto name = readStringField(root, "name");
    if (!id || id->empty() || !name || name->empty()) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                           "Song template is missing a non-empty 'id' or 'name'."));
    }

    std::string description;
    if (yyjson_val* descVal = yyjson_obj_get(root, "description")) {
        if (!yyjson_is_str(descVal)) {
            return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                               "Song template 'description' must be a string."));
        }
        description.assign(yyjson_get_str(descVal), yyjson_get_len(descVal));
    }

    core::SongTemplateOptions options{};
    if (yyjson_val* incVal = yyjson_obj_get(root, "included")) {
        if (!yyjson_is_obj(incVal)) {
            return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                               "Song template 'included' must be an object."));
        }
        bool ok = true;
        options.includeEnsemble = readBoolField(incVal, "ensemble", true, ok);
        options.includeScoreSetup = readBoolField(incVal, "scoreSetup", true, ok);
        options.includeStructure = readBoolField(incVal, "structure", true, ok);
        options.includeSound = readBoolField(incVal, "sound", false, ok);
        options.includeMusic = readBoolField(incVal, "music", false, ok);
        if (!ok) {
            return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                               "Song template 'included' flags must be booleans."));
        }
    }

    core::TemplateViewHints hints{};
    if (yyjson_val* hintsVal = yyjson_obj_get(root, "viewHints")) {
        if (!yyjson_is_obj(hintsVal)) {
            return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                               "Song template 'viewHints' must be an object."));
        }
        if (yyjson_val* vmVal = yyjson_obj_get(hintsVal, "viewMode")) {
            if (!yyjson_is_str(vmVal)) {
                return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                                   "Song template 'viewMode' must be a string."));
            }
            const auto parsed =
                parseViewMode(std::string_view(yyjson_get_str(vmVal), yyjson_get_len(vmVal)));
            if (!parsed) {
                return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                                   "Unknown song template viewMode."));
            }
            hints.viewMode = *parsed;
        }
        if (yyjson_val* rdVal = yyjson_obj_get(hintsVal, "readingDirection")) {
            if (!yyjson_is_str(rdVal)) {
                return std::unexpected(
                    makeProblem(TemplateFileProblemKind::DamagedData,
                                "Song template 'readingDirection' must be a string."));
            }
            const auto parsed = parseReadingDirection(
                std::string_view(yyjson_get_str(rdVal), yyjson_get_len(rdVal)));
            if (!parsed) {
                return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                                   "Unknown song template readingDirection."));
            }
            hints.readingDirection = *parsed;
        }
        bool ok = true;
        hints.showNotation = readBoolField(hintsVal, "showNotation", true, ok);
        hints.showTablature = readBoolField(hintsVal, "showTablature", true, ok);
        if (!ok) {
            return std::unexpected(
                makeProblem(TemplateFileProblemKind::DamagedData,
                            "Song template 'viewHints' visibility flags must be booleans."));
        }
    }

    std::vector<std::string> missingSounds;
    std::vector<Loss> warnings;
    if (yyjson_val* missingVal = yyjson_obj_get(root, "missingSounds")) {
        if (!yyjson_is_arr(missingVal)) {
            return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                               "Song template 'missingSounds' must be an array."));
        }
        yyjson_arr_iter iter = yyjson_arr_iter_with(missingVal);
        while (yyjson_val* item = yyjson_arr_iter_next(&iter)) {
            if (!yyjson_is_str(item)) {
                return std::unexpected(
                    makeProblem(TemplateFileProblemKind::DamagedData,
                                "Song template 'missingSounds' entries must be strings."));
            }
            std::string label(yyjson_get_str(item), yyjson_get_len(item));
            appendUnique(warnings, Loss{.what = core::kMissingSoundPhrase, .args = {label}});
            appendUnique(missingSounds, std::move(label));
        }
    }

    yyjson_val* songVal = yyjson_obj_get(root, "song");
    if (!yyjson_is_obj(songVal)) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                           "Song template is missing its 'song' object."));
    }
    std::size_t songLen = 0;
    CStrPtr songRaw(yyjson_val_write(songVal, 0, &songLen));
    if (!songRaw) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData,
                                           "Could not extract 'song' payload from template."));
    }

    auto imported = readSongJson(std::string_view(songRaw.get(), songLen));
    if (!imported) {
        const std::string& msg = imported.error().message;
        const TemplateFileProblemKind kind = msg.find("newer version") != std::string::npos
                                                 ? TemplateFileProblemKind::UnsupportedVersion
                                                 : TemplateFileProblemKind::DamagedData;
        return std::unexpected(makeProblem(kind, msg));
    }

    core::Song song = std::move(imported->song);
    for (Loss& warning : imported->warnings) {
        appendUnique(warnings, std::move(warning));
    }
    sanitizeMissingRigAssets(song, missingSounds, warnings);

    core::SongTemplate tmpl{
        .formatVersion = static_cast<int>(version),
        .id = std::string(*id),
        .name = std::string(*name),
        .description = std::move(description),
        .included = options,
        .viewHints = hints,
        .song = std::move(song),
        .missingSounds = std::move(missingSounds),
    };

    if (const std::optional<std::string> invalid = core::validateSongTemplate(tmpl)) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::DamagedData, *invalid));
    }

    return PersonalTemplateFileEntry{
        .path = {},
        .tmpl = std::move(tmpl),
        .warnings = std::move(warnings),
    };
}

PersonalTemplateSaveResult savePersonalTemplateFile(const fs::path& path,
                                                    const core::SongTemplate& tmpl) {
    return savePersonalTemplateFile(
        path, tmpl, [](const fs::path& target, std::string_view payload) {
            if (auto written = writePersonalLibraryFile(target, payload); !written) {
                throw std::runtime_error(written.error());
            }
        });
}

PersonalTemplateSaveResult savePersonalTemplateFile(const fs::path& path,
                                                    const core::SongTemplate& tmpl,
                                                    const AtomicTemplateWriter& writer) {
    PersonalTemplateSaveResult result;
    result.path = path;

    if (path.empty()) {
        result.error = "Personal template file path must not be empty.";
        return result;
    }
    if (const std::optional<std::string> invalid = core::validateSongTemplate(tmpl)) {
        result.error = "Refusing to write invalid song template: " + *invalid;
        return result;
    }

    std::error_code ec;
    const fs::path parent = path.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) {
            result.error = "Could not create personal templates directory: " + ec.message();
            return result;
        }
    }

    const std::string payload = serializeSongTemplateJson(tmpl);
    if (payload.empty()) {
        result.error = "Failed serializing song template JSON.";
        return result;
    }

    try {
        writer(path, payload);
    } catch (const std::exception& failure) {
        result.error = failure.what();
        return result;
    }

    result.ok = true;
    return result;
}

std::expected<PersonalTemplateFileEntry, TemplateFileProblem>
loadPersonalTemplateFile(const fs::path& path) {
    auto text = readPersonalLibraryFile(path);
    if (!text || !*text) {
        return std::unexpected(makeProblem(TemplateFileProblemKind::IoError,
                                           text ? std::string("the file is gone") : text.error(),
                                           path));
    }
    auto parsed = parseSongTemplateJson(**text);
    if (!parsed) {
        TemplateFileProblem problem = std::move(parsed.error());
        problem.path = path;
        problem.fileName = files::utf8(path.filename());
        return std::unexpected(problem);
    }
    parsed->path = path;
    return parsed;
}

PersonalTemplateDirectoryLoad loadPersonalTemplatesDirectory(const fs::path& directory) {
    PersonalTemplateDirectoryLoad result;
    if (directory.empty()) {
        result.error = "Personal templates directory path is empty.";
        return result;
    }

    std::error_code ec;
    if (!fs::exists(directory, ec)) {
        if (ec) {
            result.error = "Could not inspect personal templates directory: " + ec.message();
            return result;
        }
        result.ok = true;
        return result;
    }
    if (!fs::is_directory(directory, ec) || ec) {
        result.error = "Personal templates path is not a directory.";
        return result;
    }

    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, ec)) {
        if (ec) {
            result.error = "Could not list personal templates directory: " + ec.message();
            return result;
        }
        std::error_code typeEc;
        if (entry.is_regular_file(typeEc) && !typeEc && hasTemplateExtension(entry.path())) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files, [](const fs::path& a, const fs::path& b) {
        return files::utf8(a.filename()) < files::utf8(b.filename());
    });

    std::unordered_set<std::string> seenIds;
    for (const fs::path& filePath : files) {
        auto loaded = loadPersonalTemplateFile(filePath);
        if (!loaded) {
            result.problems.push_back(std::move(loaded.error()));
            continue;
        }
        if (!seenIds.insert(loaded->tmpl.id).second) {
            result.problems.push_back(makeProblem(
                TemplateFileProblemKind::DamagedData,
                std::format("Duplicate personal template id '{}'.", loaded->tmpl.id), filePath));
            continue;
        }
        result.templates.push_back(std::move(*loaded));
    }

    result.ok = true;
    return result;
}

std::expected<void, std::string> removePersonalTemplateFile(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        if (ec) {
            return std::unexpected("Could not inspect template file: " + ec.message());
        }
        return {};
    }
    if (!fs::remove(path, ec) && ec) {
        return std::unexpected("Could not remove template file: " + ec.message());
    }
    return {};
}

} // namespace ghostnote::io
