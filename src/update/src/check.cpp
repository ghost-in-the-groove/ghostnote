// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/update/check.hpp>

#include <yyjson.h>

#include <array>
#include <charconv>
#include <chrono>
#include <format>
#include <memory>
#include <utility>

namespace ghostnote::update {

namespace {

using Document = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

Document read(std::string_view json) {
    return {yyjson_read(json.data(), json.size(), YYJSON_READ_NOFLAG), &yyjson_doc_free};
}

yyjson_val* member(yyjson_val* object, std::string_view key) {
    return yyjson_is_obj(object) ? yyjson_obj_getn(object, key.data(), key.size()) : nullptr;
}

std::string_view textOf(yyjson_val* value) {
    return yyjson_is_str(value) ? std::string_view(yyjson_get_str(value), yyjson_get_len(value))
                                : std::string_view();
}

// Why an answer that should be a list is not one: GitHub's own message when
// it sent one (a limit reached, a repository not found).
std::string notAList(yyjson_val* root, std::string_view what) {
    const std::string_view message = textOf(member(root, "message"));
    return message.empty() ? std::format("GitHub's answer is not a list of {}", what)
                           : std::format("GitHub answered: {}", message);
}

// A run of `count` digits at `at`, as a number.
std::optional<int> digitsAt(std::string_view text, std::size_t at, std::size_t count) {
    if (at + count > text.size()) {
        return std::nullopt;
    }
    int value = 0;
    for (const char c : text.substr(at, count)) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        value = (value * 10) + (c - '0');
    }
    return value;
}

// A time as GitHub writes it, "2026-11-28T13:02:11Z" or with an offset such
// as "+01:00", in seconds since 1970 (UTC).
std::optional<std::int64_t> parseTime(std::string_view text) {
    const auto year = digitsAt(text, 0, 4);
    const auto month = digitsAt(text, 5, 2);
    const auto day = digitsAt(text, 8, 2);
    const auto hour = digitsAt(text, 11, 2);
    const auto minute = digitsAt(text, 14, 2);
    const auto second = digitsAt(text, 17, 2);
    if (!year || !month || !day || !hour || !minute || !second || text[4] != '-' ||
        text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':' || *hour > 23 ||
        *minute > 59 || *second > 60) {
        return std::nullopt;
    }
    const std::chrono::year_month_day date{std::chrono::year{*year},
                                           std::chrono::month{static_cast<unsigned>(*month)},
                                           std::chrono::day{static_cast<unsigned>(*day)}};
    if (!date.ok()) {
        return std::nullopt;
    }
    std::int64_t offset = 0;
    const std::string_view zone = text.substr(19);
    if (zone.size() == 6 && (zone[0] == '+' || zone[0] == '-') && zone[3] == ':') {
        const auto zoneHours = digitsAt(zone, 1, 2);
        const auto zoneMinutes = digitsAt(zone, 4, 2);
        if (!zoneHours || !zoneMinutes) {
            return std::nullopt;
        }
        offset = (((*zoneHours * 60) + *zoneMinutes) * 60) * (zone[0] == '-' ? -1 : 1);
    } else if (zone != "Z") {
        return std::nullopt;
    }
    const std::int64_t days = std::chrono::sys_days{date}.time_since_epoch().count();
    return (days * 86400) + (*hour * 3600) + (*minute * 60) + *second - offset;
}

// Seconds since 1970 as GitHub's API takes a time: "2026-11-28T13:02:11Z".
std::string formatTime(std::int64_t seconds) {
    std::int64_t days = seconds / 86400;
    std::int64_t rest = seconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    const std::chrono::year_month_day date{
        std::chrono::sys_days{std::chrono::days{static_cast<std::chrono::days::rep>(days)}}};
    return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", static_cast<int>(date.year()),
                       static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                       rest / 3600, (rest / 60) % 60, rest % 60);
}

// The day of a time GitHub wrote, "2026-11-28"; empty when it is not one.
std::string dayOf(std::string_view time) {
    return parseTime(time).has_value() ? std::string(time.substr(0, 10)) : std::string();
}

// The number of the last page a Link header names (rel="last"), as GitHub
// pages its lists: with one item a page, how many items there are.
std::optional<int> lastPage(std::string_view link) {
    std::size_t start = 0;
    while (start < link.size()) {
        const std::size_t comma = link.find(',', start);
        const std::string_view part = link.substr(
            start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
        start = comma == std::string_view::npos ? link.size() : comma + 1;
        const std::size_t open = part.find('<');
        const std::size_t close = part.find('>');
        if (part.find("rel=\"last\"") == std::string_view::npos || open == std::string_view::npos ||
            close == std::string_view::npos || close < open) {
            continue;
        }
        const std::string_view url = part.substr(open + 1, close - open - 1);
        // The query's `page`, not its `per_page`.
        for (std::size_t at = url.find("page="); at != std::string_view::npos;
             at = url.find("page=", at + 1)) {
            if (at == 0 || (url[at - 1] != '?' && url[at - 1] != '&')) {
                continue;
            }
            int page = 0;
            const char* first = url.data() + at + 5;
            const char* last = url.data() + url.size();
            const auto [end, error] = std::from_chars(first, last, page);
            if (error == std::errc() && end != first && page > 0) {
                return page;
            }
        }
    }
    return std::nullopt;
}

std::string versionText(const VersionNumber& version) {
    return std::format("{}.{}.{}", version.major, version.minor, version.patch);
}

bool isCommitSha(std::string_view text) {
    if (text.size() != 40) {
        return false;
    }
    for (const char c : text) {
        const bool digit = (c >= '0' && c <= '9');
        const bool lower = (c >= 'a' && c <= 'f');
        const bool upper = (c >= 'A' && c <= 'F');
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return true;
}

char asciiLower(char c) {
    return (c >= 'A' && c <= 'F') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool sameCommitSha(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (asciiLower(left[i]) != asciiLower(right[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

std::optional<VersionNumber> parseVersion(std::string_view text) {
    if (text.starts_with('v')) {
        text.remove_prefix(1);
    }
    std::array<int, 3> parts{};
    const char* at = text.data();
    const char* last = text.data() + text.size();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            if (at == last || *at != '.') {
                return std::nullopt;
            }
            ++at;
        }
        if (at == last || *at < '0' || *at > '9') {
            return std::nullopt;
        }
        const auto [end, error] = std::from_chars(at, last, parts[i]);
        if (error != std::errc()) {
            return std::nullopt;
        }
        at = end;
    }
    if (at != last) {
        return std::nullopt;
    }
    return VersionNumber{.major = parts[0], .minor = parts[1], .patch = parts[2]};
}

std::string_view statusName(Status status) noexcept {
    switch (status) {
    case Status::upToDate:
        return "up-to-date";
    case Status::newRelease:
        return "new-release";
    case Status::newOnMain:
        return "new-on-main";
    case Status::unknownBuild:
        return "unknown-build";
    }
    return "up-to-date";
}

Check::Check(Build build, std::string api)
    : build_(std::move(build)), api_(std::move(api)),
      next_(std::format("{}/repos/{}/releases?per_page=30", api_, kRepository)),
      result_(std::unexpected(std::string("the check is not over"))) {}

void Check::answer(std::string_view body, std::string_view link) {
    if (next_.empty()) {
        return;
    }
    if (askedMain_) {
        answerMain(body, link);
    } else {
        answerReleases(body);
    }
}

void Check::answerReleases(std::string_view body) {
    next_.clear();
    const Document document = read(body);
    yyjson_val* root = document ? yyjson_doc_get_root(document.get()) : nullptr;
    if (!yyjson_is_arr(root)) {
        result_ = std::unexpected(notAList(root, "releases"));
        return;
    }
    const std::optional<VersionNumber> current = parseVersion(build_.version);
    if (!current) {
        result_ = std::unexpected(
            std::format("this build's version \"{}\" is not a version number", build_.version));
        return;
    }
    // The highest version released, drafts left out (only their authors see them).
    std::optional<VersionNumber> newest;
    yyjson_val* newestRelease = nullptr;
    yyjson_arr_iter releases = yyjson_arr_iter_with(root);
    while (yyjson_val* release = yyjson_arr_iter_next(&releases)) {
        if (!yyjson_is_obj(release) || yyjson_is_true(member(release, "draft"))) {
            continue;
        }
        const std::optional<VersionNumber> version =
            parseVersion(textOf(member(release, "tag_name")));
        if (version && (!newest || *version > *newest)) {
            newest = version;
            newestRelease = release;
        }
    }
    if (!newest) {
        // Nothing released yet: the alpha follows main, from this build's commit on.
        if (build_.commit.empty()) {
            result_ = Finding{.status = Status::unknownBuild};
            return;
        }
        if (!isCommitSha(build_.commit)) {
            result_ = std::unexpected(
                std::format("this build's commit \"{}\" is not a commit hash", build_.commit));
            return;
        }
        askedMain_ = true;
        next_ = std::format("{}/repos/{}/commits?sha=main&per_page=1&since={}", api_, kRepository,
                            formatTime(build_.commitTime + 1));
        return;
    }
    if (*newest <= *current) {
        result_ = Finding{};
        return;
    }
    const std::string version = versionText(*newest);
    const std::string page =
        std::format("https://github.com/{}/releases/tag/v{}", kRepository, version);
    result_ = Finding{
        .status = Status::newRelease,
        .version = version,
        .date = dayOf(textOf(member(newestRelease, "published_at"))),
        .page = page,
        .download = page,
    };
}

void Check::answerMain(std::string_view body, std::string_view link) {
    next_.clear();
    const Document document = read(body);
    yyjson_val* root = document ? yyjson_doc_get_root(document.get()) : nullptr;
    if (!yyjson_is_arr(root)) {
        result_ = std::unexpected(notAList(root, "commits"));
        return;
    }
    // Nothing on main is newer than this build.
    if (yyjson_arr_size(root) == 0) {
        result_ = Finding{};
        return;
    }
    yyjson_val* newest = yyjson_arr_get_first(root);
    const std::string head(textOf(member(newest, "sha")));
    if (head.empty()) {
        result_ = std::unexpected(std::string("GitHub's newest commit on main has no name"));
        return;
    }
    if (!isCommitSha(head)) {
        result_ = std::unexpected(
            std::format("GitHub's newest commit on main \"{}\" is not a commit hash", head));
        return;
    }
    if (sameCommitSha(head, build_.commit)) {
        result_ = Finding{};
        return;
    }
    yyjson_val* commit = member(newest, "commit");
    std::string_view summary = textOf(member(commit, "message"));
    summary = summary.substr(0, summary.find('\n'));
    if (summary.ends_with('\r')) {
        summary.remove_suffix(1);
    }
    const int changes = lastPage(link).value_or(static_cast<int>(yyjson_arr_size(root)));
    result_ = Finding{
        .status = Status::newOnMain,
        .head = head,
        .changes = changes,
        .summary = std::string(summary),
        .date = dayOf(textOf(member(member(commit, "committer"), "date"))),
        .page =
            std::format("https://github.com/{}/compare/{}...{}", kRepository, build_.commit, head),
        .download = std::format(
            "https://github.com/{}/actions/workflows/package.yml?query=branch%3Amain+event%3Apush",
            kRepository),
    };
}

} // namespace ghostnote::update
