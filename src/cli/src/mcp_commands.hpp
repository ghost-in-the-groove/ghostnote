// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
namespace CLI {
class App;
}
namespace ghostnote::cli {
struct Context;
void addMcpCommands(CLI::App& app, Context& context);
} // namespace ghostnote::cli
