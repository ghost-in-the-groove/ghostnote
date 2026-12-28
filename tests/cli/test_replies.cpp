// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/steps/replies.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {
using namespace ghostnote::steps;
TEST_CASE("cli.step access distinguishes history, builtins and user paths") {
    CHECK(stepAccess("undo").effect == StepEffect::Undo);
    CHECK(stepAccess("redo").effect == StepEffect::Redo);
    CHECK(stepAccess("save").effect == StepEffect::Save);
    CHECK(stepAccess("rig-load 0 builtin:clean").path.empty());
    CHECK(stepAccess("rig-replace 0 1 a file.rig").path == "a file.rig");
    CHECK(stepAccess("block-file 0 2 3 1 none").path.empty());
    CHECK(stepAccess("block-file 0 2 3 1 none other").path == "none other");
    CHECK(stepAccess("file-find builtin:file").path == "builtin:file");
    CHECK(stepAccess("copy 0 1 from 1").usesSources);
    // A preset is told from a preset file by its ending (ADR-0457).
    CHECK(stepAccess("effect-preset 0 1 warm plate").path.empty());
    CHECK(stepAccess("effect-preset 0 1 C:/my presets/x.GhostPreset").path ==
          "C:/my presets/x.GhostPreset");
    CHECK(stepAccess("chain-preset master mastering").path.empty());
    CHECK(stepAccess("chain-preset master x.ghostpreset").path == "x.ghostpreset");
}
TEST_CASE("cli.shared replies use the same measures and changes as the command line") {
    ghostnote::core::Document doc;
    const auto before = doc.song();
    StepState state;
    runStep(doc, "add-track electric-guitar", state);
    runStep(doc, "append-measures 2", state);
    runStep(doc, "section 0 Intro", state);
    FindOptions options;
    options.sections = true;
    const auto matches = findReply(doc.song(), options, false);
    REQUIRE(matches);
    CHECK(matches->find("Intro") != std::string::npos);
    CHECK(matches->find("1 match") != std::string::npos);
    options.range.tracks = {1};
    CHECK_FALSE(findReply(doc.song(), options, false));
    CHECK(changesReply(false, before, doc, state, 4096).starts_with("changed:"));
    runStep(doc, "caret 0 0 0", state);
    runStep(doc, "lyrics 0 0 two words", state);
    CHECK_FALSE(state.warnings.empty());
}
} // namespace
