// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/update/check.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

using namespace ghostnote::update;

namespace {

const std::string kCommit = "1111111111111111111111111111111111111111";
const std::string kHead = "2222222222222222222222222222222222222222";
// 2026-11-20T09:15:30Z.
constexpr std::int64_t kCommitTime = 1795166130;

Build build(std::string version = "0.2.0", std::string commit = kCommit) {
    return Build{
        .version = std::move(version), .commit = std::move(commit), .commitTime = kCommitTime};
}

// GitHub's list of releases, shortened to what a check reads.
constexpr std::string_view kReleases = R"([
  {"tag_name": "v0.4.0", "draft": true, "prerelease": true,
   "html_url": "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/untagged-1",
   "published_at": null},
  {"tag_name": "v0.3.0", "draft": false, "prerelease": true,
   "html_url": "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0",
   "published_at": "2026-12-01T10:00:00Z"},
  {"tag_name": "nightly", "draft": false, "prerelease": true,
   "html_url": "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/nightly",
   "published_at": "2026-12-02T10:00:00Z"},
  {"tag_name": "v0.2.0", "draft": false, "prerelease": true,
   "html_url": "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.2.0",
   "published_at": "2026-11-20T10:00:00Z"}
])";

// GitHub's list of commits on main, one a page, shortened.
constexpr std::string_view kMain = R"([
  {"sha": "2222222222222222222222222222222222222222",
   "commit": {"message": "Draw the staves' lines dimmer\r\n\r\nWhy it matters.",
              "committer": {"name": "GitHub", "date": "2026-11-28T00:30:00+01:00"}}}
])";

constexpr std::string_view kMainLink =
    R"(<https://api.github.com/repositories/1/commits?sha=main&per_page=1&since=2026-11-20T09%3A15%3A31Z&page=2>; rel="next", )"
    R"(<https://api.github.com/repositories/1/commits?sha=main&per_page=1&since=2026-11-20T09%3A15%3A31Z&page=37>; rel="last")";

const std::string kMainUrl = "https://api.github.com/repos/ghost-in-the-groove/ghostnote/commits"
                             "?sha=main&per_page=1&since=2026-11-20T09:15:31Z";

} // namespace

TEST_CASE("Versions: three numbers, with or without a v", "[update]") {
    CHECK(parseVersion("0.1.0") == VersionNumber{.major = 0, .minor = 1, .patch = 0});
    CHECK(parseVersion("v1.2.3") == VersionNumber{.major = 1, .minor = 2, .patch = 3});
    CHECK(parseVersion("10.20.30") == VersionNumber{.major = 10, .minor = 20, .patch = 30});
    for (const std::string_view text : {"", "v", "1.2", "1.2.3.4", "v1.2.3-rc1", "1..2", "-1.2.3",
                                        "1.+2.3", "a.b.c", "1.2.3 ", "V1.2.3", "nightly"}) {
        INFO(text);
        CHECK_FALSE(parseVersion(text).has_value());
    }
    // Numbers compare as numbers, not as text.
    CHECK(*parseVersion("0.10.0") > *parseVersion("0.9.9"));
    CHECK(*parseVersion("1.0.0") > *parseVersion("0.99.99"));
}

TEST_CASE("Statuses have the names JSON and QML use", "[update]") {
    CHECK(statusName(Status::upToDate) == "up-to-date");
    CHECK(statusName(Status::newRelease) == "new-release");
    CHECK(statusName(Status::newOnMain) == "new-on-main");
    CHECK(statusName(Status::unknownBuild) == "unknown-build");
}

TEST_CASE("This build knows its version and, in a checkout, its commit", "[update]") {
    const Build self = thisBuild();
    CHECK(self.version == GHOSTNOTE_EXPECTED_VERSION);
    if (self.commit.empty()) {
        CHECK(self.commitTime == 0);
    } else {
        CHECK(self.commit.size() == 40);
        CHECK(self.commit.find_first_not_of("0123456789abcdef") == std::string::npos);
        // Later than the first commit of the project (November 2026).
        CHECK(self.commitTime > 1'790'000'000);
    }
}

TEST_CASE("A check asks for the releases first", "[update]") {
    const Check check(build());
    CHECK(check.next() ==
          "https://api.github.com/repos/ghost-in-the-groove/ghostnote/releases?per_page=30");
    CHECK_FALSE(check.result().has_value());

    const Check local(build(), "http://127.0.0.1:8080");
    CHECK(local.next() ==
          "http://127.0.0.1:8080/repos/ghost-in-the-groove/ghostnote/releases?per_page=30");
}

TEST_CASE("A newer release: the highest version published, drafts left out", "[update]") {
    Check check(build("0.2.0"));
    check.answer(kReleases);
    CHECK(check.next().empty());
    REQUIRE(check.result().has_value());
    const Finding& found = *check.result();
    CHECK(found.status == Status::newRelease);
    CHECK(found.version == "0.3.0");
    CHECK(found.date == "2026-12-01");
    CHECK(found.page == "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0");
    CHECK(found.download == found.page);
}

TEST_CASE("No newer release: up to date, main not asked", "[update]") {
    for (const std::string_view version : {"0.3.0", "0.3.1", "1.0.0"}) {
        INFO(version);
        Check check(build(std::string(version)));
        check.answer(kReleases);
        CHECK(check.next().empty());
        REQUIRE(check.result().has_value());
        CHECK(check.result()->status == Status::upToDate);
        CHECK(check.result()->page.empty());
    }
}

TEST_CASE("Nothing released yet: the check asks main for the commits since this build",
          "[update]") {
    // No release at all, or only drafts and tags that name no version.
    for (
        const std::string_view releases :
        {std::string_view("[]"),
         std::string_view(
             R"([{"tag_name": "v0.1.0", "draft": true}, {"tag_name": "nightly", "draft": false}])")}) {
        INFO(releases);
        Check check(build());
        check.answer(releases);
        CHECK(check.next() == kMainUrl);
        CHECK_FALSE(check.result().has_value());
    }
}

TEST_CASE("Main has changes this build lacks: how many, the newest and where to read them",
          "[update]") {
    Check check(build());
    check.answer("[]");
    check.answer(kMain, kMainLink);
    CHECK(check.next().empty());
    REQUIRE(check.result().has_value());
    const Finding& found = *check.result();
    CHECK(found.status == Status::newOnMain);
    CHECK(found.head == kHead);
    // One commit a page: the last page's number counts them.
    CHECK(found.changes == 37);
    CHECK(found.summary == "Draw the staves' lines dimmer");
    // The day as GitHub wrote it.
    CHECK(found.date == "2026-11-28");
    CHECK(found.page ==
          "https://github.com/ghost-in-the-groove/ghostnote/compare/" + kCommit + "..." + kHead);
    CHECK(found.download == "https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/"
                            "package.yml?query=branch%3Amain+event%3Apush");
    CHECK(found.version.empty());
}

TEST_CASE("Main's commits on one page count themselves", "[update]") {
    Check check(build());
    check.answer("[]");
    check.answer(kMain);
    REQUIRE(check.result().has_value());
    CHECK(check.result()->changes == 1);
    // A Link header without a last page counts the same.
    Check other(build());
    other.answer("[]");
    other.answer(kMain, R"(<https://api.github.com/x?per_page=1&page=1>; rel="prev")");
    REQUIRE(other.result().has_value());
    CHECK(other.result()->changes == 1);
}

TEST_CASE("Main has nothing newer, or its newest commit is this build's: up to date", "[update]") {
    Check none(build());
    none.answer("[]");
    none.answer("[]");
    REQUIRE(none.result().has_value());
    CHECK(none.result()->status == Status::upToDate);

    Check same(build("0.2.0", kHead));
    same.answer("[]");
    same.answer(kMain, kMainLink);
    REQUIRE(same.result().has_value());
    CHECK(same.result()->status == Status::upToDate);
}

TEST_CASE("Nothing released and no commit known: the check cannot tell", "[update]") {
    Check check(build("0.2.0", ""));
    check.answer("[]");
    CHECK(check.next().empty());
    REQUIRE(check.result().has_value());
    CHECK(check.result()->status == Status::unknownBuild);
}

TEST_CASE("Answers that are not lists say why", "[update]") {
    Check limited(build());
    limited.answer(R"({"message": "API rate limit exceeded for 192.0.2.1."})");
    CHECK(limited.next().empty());
    REQUIRE_FALSE(limited.result().has_value());
    CHECK(limited.result().error() == "GitHub answered: API rate limit exceeded for 192.0.2.1.");

    Check garbled(build());
    garbled.answer("<html>not JSON</html>");
    REQUIRE_FALSE(garbled.result().has_value());
    CHECK(garbled.result().error() == "GitHub's answer is not a list of releases");

    Check main(build());
    main.answer("[]");
    main.answer(R"({"message": "Not Found"})");
    REQUIRE_FALSE(main.result().has_value());
    CHECK(main.result().error() == "GitHub answered: Not Found");

    Check nameless(build());
    nameless.answer("[]");
    nameless.answer(R"([{"commit": {}}])");
    REQUIRE_FALSE(nameless.result().has_value());
}

TEST_CASE("A build whose version is not three numbers cannot be compared", "[update]") {
    Check check(build("0.2"));
    check.answer(kReleases);
    REQUIRE_FALSE(check.result().has_value());
    CHECK(check.result().error() == "this build's version \"0.2\" is not a version number");
}

TEST_CASE("Answers after the check is over change nothing", "[update]") {
    Check check(build("0.2.0"));
    check.answer(kReleases);
    REQUIRE(check.result().has_value());
    check.answer("[]");
    REQUIRE(check.result().has_value());
    CHECK(check.result()->version == "0.3.0");
}

TEST_CASE("Times before 1970 and at its start write as GitHub reads them", "[update]") {
    // The first second after the epoch, and the second before it.
    Check start(Build{.version = "0.1.0", .commit = kCommit, .commitTime = 0});
    start.answer("[]");
    CHECK(start.next().ends_with("&since=1970-01-01T00:00:01Z"));
    Check before(Build{.version = "0.1.0", .commit = kCommit, .commitTime = -2});
    before.answer("[]");
    CHECK(before.next().ends_with("&since=1969-12-31T23:59:59Z"));
}

TEST_CASE("Release links ignore html_url and build from repository and version", "[update]") {
    for (const std::string_view hostile :
         {std::string_view(R"json("html_url": "https://evil.example/phish",)json"),
          std::string_view(R"json("html_url": "javascript:alert(1)",)json"),
          std::string_view(R"json("html_url": "file:///etc/passwd",)json"), std::string_view("")}) {
        INFO(hostile);
        const std::string body = std::format(
            R"json([{{"tag_name": "v0.3.0", "draft": false, {} "published_at": "2026-12-01T10:00:00Z"}}])json",
            hostile);
        Check check(build("0.2.0"));
        check.answer(body);
        REQUIRE(check.result().has_value());
        CHECK(check.result()->status == Status::newRelease);
        CHECK(check.result()->page ==
              "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0");
        CHECK(check.result()->download == check.result()->page);
    }
}

TEST_CASE("Commit hashes are checked as 40 hexadecimal digits", "[update]") {
    const std::string mixedCaseHead = "ABCDEF0123456789abcdef0123456789ABCDEF01";
    Check valid(build());
    valid.answer("[]");
    valid.answer(std::format(
        R"([{{"sha": "{}", "commit": {{"message": "Fix", "committer": {{"date": "2026-11-28T00:30:00Z"}}}}}}])",
        mixedCaseHead));
    REQUIRE(valid.result().has_value());
    CHECK(valid.result()->status == Status::newOnMain);
    CHECK(valid.result()->head == mixedCaseHead);
    CHECK(valid.result()->page == "https://github.com/ghost-in-the-groove/ghostnote/compare/" +
                                      kCommit + "..." + mixedCaseHead);

    Check sameMixed(build("0.2.0", "abcdef0123456789ABCDEF0123456789abcdef01"));
    sameMixed.answer("[]");
    sameMixed.answer(std::format(
        R"([{{"sha": "{}", "commit": {{"message": "Fix", "committer": {{"date": "2026-11-28T00:30:00Z"}}}}}}])",
        mixedCaseHead));
    REQUIRE(sameMixed.result().has_value());
    CHECK(sameMixed.result()->status == Status::upToDate);

    for (const std::string_view bad : {
             std::string_view("abc123"),
             std::string_view("222222222222222222222222222222222222222"),   // 39 chars
             std::string_view("22222222222222222222222222222222222222222"), // 41 chars
             std::string_view("222222222222222222222222222222222222222g"),  // non-hex
             std::string_view("../../evil"),
             std::string_view("22222222222222222222222222222222222222/x"),
             std::string_view("22222222222222222222222222222222222222?x"),
             std::string_view("22222222222222222222222222222222222222#x"),
         }) {
        INFO(bad);
        Check check(build());
        check.answer("[]");
        check.answer(std::format(
            R"([{{"sha": "{}", "commit": {{"message": "Fix", "committer": {{"date": "2026-11-28T00:30:00Z"}}}}}}])",
            bad));
        CHECK(check.next().empty());
        REQUIRE_FALSE(check.result().has_value());
    }

    Check badBuild(build("0.2.0", "../../evil"));
    badBuild.answer("[]");
    CHECK(badBuild.next().empty());
    REQUIRE_FALSE(badBuild.result().has_value());
}
