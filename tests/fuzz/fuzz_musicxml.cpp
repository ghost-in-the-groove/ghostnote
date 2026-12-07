// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fuzz_harnesses.hpp"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    return ghostnote::fuzz::musicxml(ghostnote::fuzz::safeSpan(data, size));
}
