// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/message_context.hpp>
#include <ghostnote/chat/tools.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {
using namespace ghostnote;

struct ContextHost final : chat::Host {
    core::Song score;
    explicit ContextHost(std::size_t count = 4) {
        score.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        score.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-bass")));
        score.track(0).setName("Lead Guitar");
        score.track(1).setName("Bass");
        score.appendMeasures(count);
        score.measureHeader(1).section = "Chorus";
        score.measureHeader(3).section = "Verse";
    }
    const core::Song& song() const override { return score; }
    void apply(std::unique_ptr<core::Command>, std::span<const steps::MeasureSpan>) override {
        FAIL("Unexpected edit");
    }
};

TEST_CASE("Only the chosen context travels and preview does not consume a summary") {
    ContextHost host;
    chat::MessageContext context;
    CHECK(context.compose(host, "@Bass", 0).empty());
    const auto preview = context.preview(host, {}, 1);
    CHECK(preview.contains("4 measures"));
    CHECK(preview.contains("Chorus"));
    CHECK_FALSE(preview.contains("write "));
    CHECK(context.compose(host, {}, 1) == preview);
    const auto header = context.compose(host, {}, 1);
    CHECK(header == chat::contextHeader(host));
    CHECK(header.size() < 300);
    CHECK(preview.size() - header.size() <= 1024);
    const auto track = context.compose(host, {}, 2);
    CHECK(track.contains("write 0 0"));
    CHECK_FALSE(track.contains("write 1 "));
    const auto song = context.compose(host, {}, 3);
    CHECK(song.contains("write 0 3"));
    CHECK(song.contains("write 1 3"));
}

TEST_CASE("Track and section mentions combine and measure numbers match the window") {
    ContextHost host;
    chat::MessageContext context;
    const auto section = context.compose(host, "Change @Bass in @Chorus.", 1);
    CHECK(section.contains("write 1 1"));
    CHECK(section.contains("write 1 2"));
    CHECK_FALSE(section.contains("write 1 3"));
    CHECK_FALSE(section.contains("write 0 "));
    const auto measures = context.compose(host, R"(Explain @"Lead Guitar" @m1-2)", 1);
    CHECK(measures.contains("write 0 0"));
    CHECK(measures.contains("write 0 1"));
    CHECK_FALSE(measures.contains("write 0 2"));
    CHECK_FALSE(measures.contains("write 1 "));
    CHECK_FALSE(context.compose(host, "@m0-4 @m5 @m3-1 a@Bass", 1).contains("write "));
    CHECK(context.mentions(host, "@m2-3 @Bass @Bass @Unknown").size() == 2);
    const auto offered = context.suggestions(host, "@Cho");
    REQUIRE(offered.size() == 1);
    CHECK(offered.front() == "@Chorus");
}

TEST_CASE("Only a changed summary is sent again and a failed send can be rolled back") {
    ContextHost host;
    chat::MessageContext context;
    const auto first = context.compose(host, {}, 1);
    context.rollback();
    CHECK(context.compose(host, {}, 1) == first);
    const auto header = chat::contextHeader(host);
    host.score.track(0).staff(0).measure(0).voices[0].beats.emplace_back();
    CHECK(context.compose(host, {}, 1) == header);
    host.score.measureHeader(1).section = "Finale";
    CHECK(context.compose(host, {}, 1).contains("Finale"));
    CHECK(context.compose(host, {}, 1) == header);
    host.score.setStartTempo(core::Tempo(95));
    CHECK(context.compose(host, {}, 1).contains("95 bpm"));
    host.score.track(1).setName("Low");
    CHECK(context.compose(host, {}, 1).contains("Low"));
    CHECK(context.compose(host, {}, 1) == header);
    context.reset();
    CHECK(context.compose(host, {}, 1).contains("Low"));
}

TEST_CASE("A widened context stops at a complete line within 32 KiB") {
    ContextHost host(3000);
    chat::MessageContext context;
    const auto song = context.compose(host, {}, 3);
    CHECK(song.size() <= 32768);
    CHECK(song.size() > 32000);
    CHECK(song.ends_with("..."));
}
} // namespace
