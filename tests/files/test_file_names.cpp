// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/files/publication.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <system_error>

using ghostnote::files::genericUtf8;
using ghostnote::files::pathFromUtf8;
using ghostnote::files::renameOver;
using ghostnote::files::temporaryBeside;
using ghostnote::files::utf8;

namespace {

// Letters outside every ANSI code page at once: Spanish, Japanese, an emoji
// (a pair of UTF-16 surrogates on Windows).
constexpr std::u8string_view kName = u8"canción-ギター-🎸.wav";

std::string_view text(std::u8string_view name) {
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

std::string contents(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeText(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

} // namespace

TEST_CASE("File names: a path and its UTF-8 text turn into each other unchanged",
          "[files][names]") {
    const std::filesystem::path path = std::filesystem::path(u8"carpeta") / kName;
    const std::string utf8Text = utf8(path);
    CHECK(utf8Text.ends_with(text(kName)));
    CHECK(utf8Text == text(path.u8string()));
    CHECK(pathFromUtf8(utf8Text) == path);
    CHECK(pathFromUtf8(text(kName)).filename().u8string() == kName);
    CHECK(utf8(std::filesystem::path{}).empty());
    CHECK(pathFromUtf8("").empty());
}

TEST_CASE("File names: the generic text puts '/' between the folders", "[files][names]") {
    const std::filesystem::path path = std::filesystem::path(u8"carpeta") / u8"ギター" / kName;
    CHECK(genericUtf8(path) == text(path.generic_u8string()));
    CHECK(genericUtf8(path).find('\\') == std::string::npos);
}

#if defined(_WIN32)
TEST_CASE("File names: text that is not UTF-8 or a name no UTF-8 can carry never throws",
          "[files][names]") {
    // A byte that starts no sequence, a cut sequence, an overlong '/' and an
    // encoded surrogate each become U+FFFD.
    const std::filesystem::path read = pathFromUtf8("a\xff"
                                                    "b\xe3\x82"
                                                    "c\xc0\xaf"
                                                    "d\xed\xa0\x80");
    // Each byte of a broken sequence is replaced on its own.
    constexpr auto r = static_cast<wchar_t>(0xFFFD);
    CHECK(read.native() == std::wstring{L'a', r, L'b', r, r, L'c', r, r, L'd', r, r, r});
    // A lone surrogate, which NTFS allows in a name.
    const std::filesystem::path lone(std::wstring{L'x', static_cast<wchar_t>(0xD800), L'y'});
    CHECK(utf8(lone) == "x\xef\xbf\xbdy");
}
#endif

TEST_CASE("Publication: a temporary file beside its target has a name of its own",
          "[files][publication]") {
    const std::filesystem::path target = std::filesystem::path(u8"carpeta") / kName;
    std::set<std::filesystem::path> names;
    for (int i = 0; i < 100; ++i) {
        const std::filesystem::path temporary = temporaryBeside(target, ".part");
        CHECK(temporary.parent_path() == target.parent_path());
        CHECK(temporary.extension() == ".part");
        CHECK(utf8(temporary.filename()).starts_with(text(kName)));
        names.insert(temporary);
    }
    CHECK(names.size() == 100);
}

TEST_CASE("Publication: a file renamed over its target replaces it, whatever its name",
          "[files][publication]") {
    const std::filesystem::path folder =
        ghostnote::testing::temporaryPath("ghostnote-files-publication") / u8"ギター";
    const ghostnote::testing::RemovedAfter removed(folder.parent_path());
    std::filesystem::create_directories(folder);
    const std::filesystem::path target = folder / kName;
    writeText(target, "old");

    const std::filesystem::path temporary = temporaryBeside(target, ".part");
    writeText(temporary, "new");
    CHECK_FALSE(renameOver(temporary, target));
    CHECK(contents(target) == "new");
    CHECK_FALSE(std::filesystem::exists(temporary));

    // A rename that cannot happen says why, and leaves the target alone.
    const std::error_code missing = renameOver(folder / u8"ningún-ファイル", target);
    CHECK(missing);
    CHECK(contents(target) == "new");
}
