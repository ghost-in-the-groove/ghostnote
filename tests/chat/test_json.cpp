// SPDX-License-Identifier: AGPL-3.0-or-later
#include "json.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace {
using namespace ghostnote::chat;
TEST_CASE("Wire JSON quotes text without shortening it", "[chat]") {
    const std::string_view input("x\0\n\"\\", 5);
    auto doc = json::parse(R"({"name":)" + json::quote(input) + "}");
    REQUIRE(doc);
    auto* root = yyjson_doc_get_root(doc.get());
    CHECK(json::text(json::member(root, "name")) == input);
    CHECK(json::text(json::member(root, "other")).empty());
    constexpr std::string_view expected = R"({"name":"x\u0000\n\"\\"})";
    CHECK(json::write(root) == expected);
    CHECK(json::quote({}) == R"("")");
}

TEST_CASE("Wire JSON rejects ambiguous keys and caps the tree", "[chat]") {
    constexpr std::string_view duplicate = R"({"params":{"id":1,"\u0069d":2}})";
    CHECK_FALSE(json::parse(duplicate));
    CHECK_FALSE(json::parse(std::string(json::kMaxBytes, ' ') + "0"));
    CHECK_FALSE(json::parse(std::string(65, '[') + std::string(65, ']')));
    CHECK(json::parse(std::string(64, '[') + std::string(64, ']')));
    std::string many = "[";
    for (int i = 0; i < 65535; ++i) {
        many += "1,";
    }
    CHECK_FALSE(json::parse(many + "0]"));
}
} // namespace
