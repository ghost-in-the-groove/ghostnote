// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace ghostnote::cli {

/// Forward standard input and output to a private socket in the running app.
int runMcpRelay();

} // namespace ghostnote::cli
