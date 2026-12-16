// SPDX-License-Identifier: AGPL-3.0-or-later
// Update subcommand: what a check for a newer Ghostnote finds in GitHub's answers
// (ADR-0192). The CLI does not go online: it reads the answers from files, so
// scripts and tests see what the app would say to them.
#include <ghostnote/update/check.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace ghostnote::cli {

namespace {

struct UpdateOptions {
    std::string releases;
    std::string main;
    std::string mainLink;
    std::optional<std::string> version;
    std::optional<std::string> commit;
    std::optional<std::int64_t> commitTime;
};

// A whole file as text; std::nullopt when it cannot be read.
std::optional<std::string> readText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!file.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return std::nullopt;
    }
    return text;
}

void printText(const update::Build& build, const update::Finding& found) {
    switch (found.status) {
    case update::Status::upToDate:
        std::cout << std::format("Ghostnote {} is up to date\n", build.version);
        break;
    case update::Status::newRelease:
        std::cout << std::format("Ghostnote {} is out ({}): {}\n", found.version, found.date,
                                 found.page);
        break;
    case update::Status::newOnMain:
        std::cout << std::format(
            "No version is released yet; main has {} change(s) since this build, "
            "the newest on {}: {}\n{}\n",
            found.changes, found.date, found.summary, found.page);
        break;
    case update::Status::unknownBuild:
        std::cout
            << "No version is released yet, and this build does not know its commit to compare "
               "with main\n";
        break;
    }
}

void printJson(const update::Build& build, const std::vector<std::string>& asked,
               const update::Finding& found) {
    JsonWriter json;
    json.beginObject()
        .key("build")
        .beginObject()
        .field("version", build.version)
        .field("commit", build.commit)
        .field("time", build.commitTime)
        .endObject()
        .key("asked")
        .beginArray();
    for (const std::string& url : asked) {
        json.value(url);
    }
    json.endArray()
        .field("status", update::statusName(found.status))
        .field("version", found.version)
        .field("head", found.head)
        .field("changes", found.changes)
        .field("summary", found.summary)
        .field("date", found.date)
        .field("page", found.page)
        .field("download", found.download)
        .endObject();
    std::cout << json.text() << '\n';
}

int runUpdateCheck(bool json, const UpdateOptions& options) {
    update::Build build = update::thisBuild();
    if (options.version) {
        build.version = *options.version;
    }
    if (options.commit) {
        build.commit = *options.commit;
    }
    if (options.commitTime) {
        build.commitTime = *options.commitTime;
    }

    update::Check check(build);
    std::vector<std::string> asked{check.next()};
    const std::optional<std::string> releases = readText(options.releases);
    if (!releases) {
        return fail(std::format("cannot read {}", options.releases));
    }
    check.answer(*releases);
    if (!check.next().empty()) {
        asked.push_back(check.next());
        if (options.main.empty()) {
            return usageError(std::format(
                "the check needs main's commits since this build (--main): {}", check.next()));
        }
        const std::optional<std::string> main = readText(options.main);
        if (!main) {
            return fail(std::format("cannot read {}", options.main));
        }
        check.answer(*main, options.mainLink);
    }
    if (!check.result()) {
        return fail(check.result().error());
    }
    if (json) {
        printJson(build, asked, *check.result());
    } else {
        printText(build, *check.result());
    }
    return kExitOk;
}

} // namespace

void addUpdateCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<UpdateOptions>();
    auto* command = app.add_subcommand(
        "update-check", "Say whether a newer Ghostnote is out, from saved GitHub answers");
    command
        ->add_option(
            "--releases", options->releases,
            "GitHub's list of releases (GET /repos/ghost-in-the-groove/ghostnote/releases)")
        ->required();
    command->add_option(
        "--main", options->main,
        "GitHub's commits on main since this build, asked for while no version is released");
    command->add_option("--main-link", options->mainLink,
                        "The Link header of that answer, which counts the commits");
    command->add_option("--build-version", options->version, "Check as a build of this version");
    command->add_option("--build-commit", options->commit, "Check as a build of this commit");
    command->add_option("--build-time", options->commitTime,
                        "Check as a build whose commit is of this time (seconds since 1970)");
    command->callback(
        [&context, options] { context.exitCode = runUpdateCheck(context.json, *options); });
}

} // namespace ghostnote::cli
