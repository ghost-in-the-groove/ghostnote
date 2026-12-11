// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace ghostnote::audio::detail {

/// JUCE opens Windows devices through COM, which it starts only on its message
/// thread, the main thread. Keeping the process's multithreaded apartment
/// alive lets any other thread use COM without joining an apartment itself, so
/// that a device can open on a worker (ADR-0122). Call before a worker opens a
/// device; the first call keeps the apartment for the process's life.
/// Elsewhere there is nothing to do.
void letOtherThreadsUseCom();

} // namespace ghostnote::audio::detail
