// SPDX-License-Identifier: AGPL-3.0-or-later
// A reply cut into pages (ADR-0234). That read, find and edit --changes keep
// to the bytes is held by the cases of tests/cli/cases/reply_bytes.toml.
#include <ghostnote/steps/reply_pages.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <vector>

using ghostnote::steps::kMoreBytes;
using ghostnote::steps::ReplyPage;
using ghostnote::steps::replyPage;

TEST_CASE("Reply pages: everything when it all fits", "[cli][pages]") {
    const std::vector<std::size_t> sizes{100, 200, 300};
    CHECK(replyPage(sizes, 0, 1000, 400) == ReplyPage{.from = 0, .end = 3});
    // Exactly the bytes asked for: the line that says more is not needed.
    CHECK(replyPage(sizes, 0, 1000, 400).more == 0);
    CHECK(replyPage(sizes, 1, 600, 100) == ReplyPage{.from = 1, .end = 3});
    CHECK(replyPage({}, 0, 512, 0) == ReplyPage{});
}

TEST_CASE("Reply pages: as many as fit, keeping room to say how many more", "[cli][pages]") {
    const std::vector<std::size_t> sizes(10, 100); // 1000 bytes
    // 600 bytes, 100 of them fixed: 500 - kMoreBytes leave room for 4.
    const ReplyPage first = replyPage(sizes, 0, 600, 100);
    CHECK(first == ReplyPage{.from = 0, .end = 4, .more = 6, .moreBytes = 600});
    CHECK(100 + 4 * 100 + kMoreBytes <= 600);
    // The next page starts where the first ended, the last takes the rest.
    const ReplyPage second = replyPage(sizes, first.end, 600, 100);
    CHECK(second == ReplyPage{.from = 4, .end = 8, .more = 2, .moreBytes = 200});
    CHECK(replyPage(sizes, second.end, 600, 100) == ReplyPage{.from = 8, .end = 10});
}

TEST_CASE("Reply pages: one item at least, even larger than the reply", "[cli][pages]") {
    const std::vector<std::size_t> sizes{5000, 10, 10};
    CHECK(replyPage(sizes, 0, 4096, 0) ==
          ReplyPage{.from = 0, .end = 1, .more = 2, .moreBytes = 20});
    // The fixed part alone over the reply: still one item.
    CHECK(replyPage(sizes, 1, 512, 600) ==
          ReplyPage{.from = 1, .end = 2, .more = 1, .moreBytes = 10});
}

TEST_CASE("Reply pages: a start past the end is an empty page", "[cli][pages]") {
    const std::vector<std::size_t> sizes{10, 10};
    CHECK(replyPage(sizes, 2, 512, 0) == ReplyPage{.from = 2, .end = 2});
    CHECK(replyPage(sizes, 7, 512, 0) == ReplyPage{.from = 2, .end = 2});
}
