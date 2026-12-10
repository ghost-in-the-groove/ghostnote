// SPDX-License-Identifier: AGPL-3.0-or-later
#include "com_apartment.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <objbase.h> // CoIncrementMTAUsage()
#endif

namespace ghostnote::audio::detail {

void letOtherThreadsUseCom() {
#ifdef _WIN32
    static const bool kept = [] {
        CO_MTA_USAGE_COOKIE cookie{};
        return SUCCEEDED(CoIncrementMTAUsage(&cookie)); // never released: for the process's life
    }();
    static_cast<void>(kept);
#endif
}

} // namespace ghostnote::audio::detail
