// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/lyric_sheet.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/steps/json_writer.hpp>
#include <ghostnote/steps/lyrics_reply.hpp>

#include <format>
#include <string_view>
#include <vector>

namespace ghostnote::steps {

namespace {

std::string rowJson(const core::LyricSheet& sheet, std::size_t index) {
    const core::LyricRow& row = sheet.rows()[index];
    const core::LyricStanza& stanza = sheet.stanzas()[row.stanza];
    const auto notes = sheet.notes(index);
    JsonWriter out;
    out.beginObject().field("row", index);
    if (!stanza.section.empty()) {
        out.field("section", stanza.section);
    }
    out.field("verse", stanza.pass);
    if (!stanza.played) {
        out.field("played", false);
    }
    out.field("first", notes.front().place.measure)
        .field("last", notes.back().place.measure)
        .field("notes", notes.size())
        .field("text", row.line.text);
    if (!row.line.syllables.empty()) {
        out.key("syllables").beginArray();
        for (std::size_t k = 0; k < row.line.syllables.size(); ++k) {
            out.value(row.line.syllable(k));
        }
        out.endArray().key("at").beginArray();
        for (const std::size_t note : row.line.notes) {
            out.value(note);
        }
        out.endArray()
            .field("leftover", sheet.leftover(index))
            .field("settled", sheet.settled(index));
    }
    return out.endObject().text();
}

std::string rowText(const core::LyricSheet& sheet, std::size_t index) {
    const core::LyricRow& row = sheet.rows()[index];
    const core::LyricStanza& stanza = sheet.stanzas()[row.stanza];
    const auto notes = sheet.notes(index);
    std::string text = std::format(
        "{}: {}{}verse {}{}, measures {} to {}, {} notes", index, stanza.section,
        stanza.section.empty() ? "" : ", ", stanza.pass, stanza.played ? "" : " (not played)",
        notes.front().place.measure, notes.back().place.measure, notes.size());
    for (std::size_t k = 0; k < row.line.syllables.size(); ++k) {
        text +=
            std::format("{}{}@{}", k == 0 ? ": " : " ", row.line.syllable(k), row.line.notes[k]);
    }
    if (const std::size_t left = sheet.leftover(index); left > 0) {
        text += std::format(" ({} without a note)", left);
    }
    return text;
}

} // namespace

std::expected<std::string, Failure> lyricsReply(const core::Song& song,
                                                const LyricsOptions& options, bool json) {
    if (options.track >= song.trackCount()) {
        return std::unexpected(
            Failure{.message = std::format("--track: no track {}: the song has {}", options.track,
                                           song.trackCount())});
    }
    const core::Track& track = song.track(options.track);
    if (options.staff >= track.staffCount()) {
        return std::unexpected(
            Failure{.message = std::format("--staff: no staff {}: the track has {}", options.staff,
                                           track.staffCount())});
    }
    const core::SyllableRule rule = options.rule.value_or(
        core::syllableRuleOf(track.staff(options.staff), core::SyllableRule::Spanish));
    const core::LyricSheet sheet(song, options.track, options.staff, rule);
    std::vector<std::string> rows;
    std::vector<std::size_t> sizes;
    rows.reserve(sheet.rows().size());
    sizes.reserve(sheet.rows().size());
    for (std::size_t row = 0; row < sheet.rows().size(); ++row) {
        rows.push_back(json ? rowJson(sheet, row) : rowText(sheet, row));
        sizes.push_back(rows.back().size() + 1);
    }
    if (const auto failure = pageFailure(options.page, rows.size(), "rows")) {
        return std::unexpected(*failure);
    }
    const auto reply = [&](const ReplyPage& page) {
        if (!json) {
            std::string text = std::format("syllables: {}\n", core::nameOf(rule));
            for (std::size_t i = page.from; i < page.end; ++i) {
                (text += rows[i]) += '\n';
            }
            return page.more == 0 ? text : text + moreText(page, "rows");
        }
        JsonWriter out;
        out.beginObject()
            .field("track", options.track)
            .field("staff", options.staff)
            .field("syllables", core::nameOf(rule))
            .key("rows")
            .beginArray();
        for (std::size_t i = page.from; i < page.end; ++i) {
            out.raw(rows[i]);
        }
        out.endArray();
        writeMore(out, page);
        out.endObject();
        return out.text() + '\n';
    };
    const std::size_t fixed = reply(ReplyPage{}).size();
    return reply(replyPage(sizes, options.page.from, options.page.maxBytes, fixed));
}

} // namespace ghostnote::steps
