// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/song_changes.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/json_writer.hpp>
#include <ghostnote/steps/reply_pages.hpp>

namespace ghostnote::steps {
/// A reply that may be long, cut into pages (ADR-0234): the bytes it may take
/// (--max-bytes) and the item its page starts from (--from).
struct PageOptions {
    std::size_t maxBytes = kReplyBytes;
    std::size_t from = 0;
};

/// Why --max-bytes asks for what a reply may not take, or --from starts past
/// the `count` items there are (`items` names them: "lines"), if either does.
[[nodiscard]] std::optional<Failure> pageFailure(const PageOptions& options, std::size_t count,
                                                 std::string_view items);

/// The line a page ends with when there are more items after it: "more: 43
/// lines, 3120 bytes: --from 37".
[[nodiscard]] std::string moreText(const ReplyPage& page, std::string_view items);

/// The same as a field of a JSON reply, when there are more:
/// "more": {"count", "bytes", "from"}.
void writeMore(JsonWriter& json, const ReplyPage& page);

/// `[{"kind":"voice-incomplete","track":0,...,"beat":null,"note":null}, ...]`
void writeIssues(JsonWriter& json, const core::Song& song, std::span<const core::Issue> issues);

/// One issue as the song's summary prints it: "voice-incomplete (track 0,
/// staff 0, measure 1, voice 0): 3/4 short, rests 4 2".
[[nodiscard]] std::string issueText(const core::Song& song, const core::Issue& issue);

/// `{"shifts":1,"frets":10,"stretches":0}`: how the fretting hand moves
/// (ADR-0196).
void writeHandMoves(JsonWriter& json, const core::HandMoves& moves);

/// "1 shift over 10 frets, 0 stretches".
[[nodiscard]] std::string handMovesText(const core::HandMoves& moves);

void writeRun(JsonWriter& out, const core::Document& doc, const StepState& state);
std::string runText(const core::Document& doc, const StepState& state);

[[nodiscard]] std::string changesReply(bool json, const core::Song& before,
                                       const core::Document& doc, const StepState& state,
                                       std::size_t maxBytes, core::SongChanges* details = nullptr);
struct RangeOptions {
    std::vector<std::size_t> measures; // FIRST LAST
    std::vector<std::size_t> tracks;
    PageOptions page;
};

struct FindOptions {
    RangeOptions range;
    std::string notes;
    std::string technique;
    std::string section;
    bool sections = false;
    bool outline = false;
    bool issues = false;
};

[[nodiscard]] std::expected<std::string, Failure> readReply(const core::Song& song,
                                                            const RangeOptions& options, bool json);
[[nodiscard]] std::optional<Failure> findFailure(const FindOptions& options);
[[nodiscard]] std::expected<std::string, Failure> findReply(const core::Song& song,
                                                            const FindOptions& options, bool json);
} // namespace ghostnote::steps
