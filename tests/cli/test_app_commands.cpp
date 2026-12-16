// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's commands and how ghostnote-cli reaches each (ADR-0233). That the
// table holds every command the window has is held by the case
// cli.app_commands_match_the_window, which reads the window's QML.
#include <ghostnote/steps/app_commands.hpp>
#include <ghostnote/steps/edit_steps.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::steps::AppCommand;
using ghostnote::steps::appCommands;

namespace {

// The words of a step's form, or of a step an app command names: "<...>" a
// value with what follows it to the next space ("<time>...",
// "<C|D|E>[octave]"), "[...]" a group the step may leave out, any other word as
// written.
std::vector<std::string_view> wordsOf(std::string_view text) {
    std::vector<std::string_view> words;
    std::size_t at = 0;
    while (at < text.size()) {
        if (text[at] == ' ') {
            ++at;
            continue;
        }
        std::size_t end = at;
        if (const char open = text[at]; open == '<' || open == '[') {
            const char close = open == '<' ? '>' : ']';
            for (int depth = 0; end < text.size(); ++end) {
                if (text[end] == open) {
                    ++depth;
                } else if (text[end] == close && --depth == 0) {
                    break;
                }
            }
        }
        end = std::min(text.find(' ', end), text.size());
        words.push_back(text.substr(at, end - at));
        at = end;
    }
    return words;
}

bool isGroup(std::string_view word) {
    return word.starts_with('[') && word.ends_with(']');
}

bool isValue(std::string_view word) {
    return word.starts_with('<') || word.contains('|');
}

// The words a value is one of when it names them ("<on|off>",
// "al-fine|al-coda"); none when it takes any ("<track>", "<1|2|none>",
// "<percent 50..200|none>").
std::vector<std::string_view> choicesOf(std::string_view value) {
    if (value.starts_with('<')) {
        value = value.substr(1, value.find('>') - 1);
    }
    std::vector<std::string_view> choices;
    if (!value.contains('|')) {
        return choices;
    }
    for (std::size_t at = 0; at <= value.size();) {
        const std::size_t end = std::min(value.find('|', at), value.size());
        const std::string_view choice = value.substr(at, end - at);
        if (choice.empty() || choice.front() < 'a' || choice.front() > 'z' ||
            choice.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") !=
                std::string_view::npos) {
            return {};
        }
        choices.push_back(choice);
        at = end + 1;
    }
    return choices;
}

// Whether a step's word gives the form's value: a word among its choices, a
// value of its own whose choices are among them, or a value it names
// ("<feel>"); never "..." for what is left out.
bool givesValue(std::string_view form, std::string_view use) {
    constexpr std::string_view kMore = "...";
    const bool repeats = form.ends_with(kMore);
    if (repeats) {
        form.remove_suffix(kMore.size());
    }
    if (use.ends_with(kMore)) {
        if (!repeats) {
            return false;
        }
        use.remove_suffix(kMore.size());
    }
    if (use.empty()) {
        return false;
    }
    const auto choices = choicesOf(form);
    if (choices.empty()) {
        return true;
    }
    const auto among = [&choices](std::string_view choice) {
        return std::ranges::find(choices, choice) != choices.end();
    };
    if (!isValue(use)) {
        return among(use);
    }
    const auto given = choicesOf(use);
    return given.empty() ? !use.contains('|') : std::ranges::all_of(given, among);
}

// Whether the words of a step fit a form's: its words as written, its values
// given, its groups there or left out, a value that repeats given once or more.
bool fits(std::span<const std::string_view> form, std::span<const std::string_view> use) {
    if (form.empty()) {
        return use.empty();
    }
    const std::string_view word = form.front();
    const auto rest = form.subspan(1);
    if (isGroup(word)) {
        if (fits(rest, use)) {
            return true;
        }
        auto inside = wordsOf(word.substr(1, word.size() - 2));
        inside.insert(inside.end(), rest.begin(), rest.end());
        return fits(inside, use);
    }
    if (use.empty()) {
        return false;
    }
    if (!isValue(word)) {
        return word == use.front() && fits(rest, use.subspan(1));
    }
    if (!givesValue(word, use.front())) {
        return false;
    }
    return (word.ends_with("...") && fits(form, use.subspan(1))) || fits(rest, use.subspan(1));
}

// Whether a step an app command names is one of the forms the steps declare,
// written as its form is or with some of its values given ("paste <m> [track
// <t>] insert" of "paste <m> [track <t>] [insert]").
bool declared(std::string_view step) {
    std::string plain(step);
    std::erase(plain, '[');
    std::erase(plain, ']');
    const auto words = wordsOf(plain);
    return std::ranges::any_of(ghostnote::steps::stepForms(), [&words](std::string_view form) {
        return fits(wordsOf(form), words);
    });
}

} // namespace

TEST_CASE("App commands: each by steps there are, or in the window for a reason",
          "[cli][commands]") {
    const auto reasons = ghostnote::steps::windowReasons();
    std::set<std::string_view> ids;
    for (const AppCommand& command : appCommands()) {
        CAPTURE(command.id);
        CHECK(ids.insert(command.id).second); // listed once
        CHECK(command.steps.empty() != command.window.empty());
        if (!command.window.empty()) {
            CHECK(std::ranges::find(reasons, command.window) != reasons.end());
        }
        // "time <m> <N/D>, key <m> <key>": each a form the steps declare.
        std::string_view steps = command.steps;
        while (!steps.empty()) {
            const std::size_t comma = std::min(steps.find(", "), steps.size());
            const std::string_view step = steps.substr(0, comma);
            CAPTURE(step);
            CHECK(declared(step));
            steps.remove_prefix(std::min(comma + 2, steps.size()));
        }
    }
    CHECK(appCommands().size() > 150);
}

TEST_CASE("App commands: a step named is a declared form, some of its values given",
          "[cli][commands]") {
    CHECK(declared("paste <m> [track <t>] insert"));
    CHECK(declared("mix-change <track> <m> <volume|pan> <value|none> [at <n/d>] [gradual]"));
    CHECK(declared("measure-spacing <m> none [track <t>]"));
    CHECK(declared("ending <m> <time>..."));
    CHECK(declared("jump <m> <jump> [<then>]"));
    CHECK(declared("pitch <C|D|E|F|G|A|B><octave> [add]"));
    // A word the form does not take, a value left as "...", a word too many.
    CHECK_FALSE(declared("tempo-gradual <m> maybe"));
    CHECK_FALSE(declared("mix-change <track> <m> <volume|tempo> <value|none>"));
    CHECK_FALSE(declared("repeat <m> ..."));
    CHECK_FALSE(declared("insert-measures <at> <n> <n>"));
    CHECK_FALSE(declared("unknown <m>"));
}
