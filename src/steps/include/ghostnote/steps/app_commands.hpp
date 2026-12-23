// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's commands and how ghostnote-cli reaches each (ADR-0233): by a step
// of edit, or not at all because the command is the window's own (playing,
// the view, files, settings, help). A test holds the table to the commands
// the window has, so that a panel's new command comes with its step.
#pragma once

#include <span>
#include <string_view>

namespace ghostnote::steps {

struct AppCommand {
    /// As the menus (`command:`) and the command palette name it;
    /// "symbol.slide.*" for a family the palette names with what follows
    /// ("symbol.slide.shift").
    /// A menu item without an id is "menu: " and where it is ("menu: Sound >
    /// Saved loops > a loop").
    std::string_view id;
    /// The steps that do it, by their forms, separated by ", ": "paste <m>
    /// insert". Empty when it needs the window.
    std::string_view steps;
    /// Why it needs the window: "playing", "view", "files", "settings" or
    /// "help". Empty when steps do it.
    std::string_view window;
    /// A ghostnote-cli command that does the same outside the window, if any:
    /// "export", "play --metronome".
    std::string_view command;
};

/// Every command of the app, the menus' first in their order, then the
/// palette's.
[[nodiscard]] std::span<const AppCommand> appCommands() noexcept;

/// Why a command may need the window, in the order the help names them.
[[nodiscard]] std::span<const std::string_view> windowReasons() noexcept;

} // namespace ghostnote::steps
