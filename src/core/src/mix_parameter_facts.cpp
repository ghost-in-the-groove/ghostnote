// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/mix_parameter_facts.hpp>

#include <format>
#include <stdexcept>

namespace ghostnote::core {

void checkMix(const TrackMix& mix) {
    for (const MixParameter parameter : {MixParameter::Volume, MixParameter::Pan}) {
        const MixParameterFacts& row = mixParameterFacts(parameter);
        if (!row.accepts(mix.*row.inMix)) {
            throw std::invalid_argument(std::format("Track: {} must be from {} to {}",
                                                    nameOf(parameter), row.low, row.high));
        }
    }
}

} // namespace ghostnote::core
