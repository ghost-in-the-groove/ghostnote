// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/steps/names.hpp>
#include <ghostnote/steps/values.hpp>

#include <format>
#include <utility>

namespace ghostnote::steps {

std::expected<core::TimeSignature, Failure> readTimeSignature(std::string_view text) {
    if (const auto time = core::TimeSignature::parse(text)) {
        return *time;
    }
    return std::unexpected(
        Failure{.message = std::format("not a time signature: {}", text),
                .hint = "a time signature is beats and their note value, such as 4/4 or 6/8"});
}

std::expected<core::Tuning, Failure> readTuning(std::string_view text) {
    if (auto preset = core::Tuning::preset(text)) {
        return *preset;
    }
    if (auto strings = core::Tuning::parse(text)) {
        return *strings;
    }
    return std::unexpected(
        Failure{.message = std::format("not a tuning: {}", text),
                .hint = "a tuning is a preset (ghostnote-cli tunings lists them), or the open "
                        "strings from the lowest, such as \"D2 A2 D3 G3 B3 E4\"",
                .valid = tuningPresetIds()});
}

std::expected<core::KeySignature, Failure> readKey(std::string_view text) {
    if (const auto key = core::KeySignature::parse(text)) {
        return *key;
    }
    return std::unexpected(
        Failure{.message = std::format("not a key: {}", text),
                .hint = "a key is a tonic and major or minor, such as \"D major\" or \"Bb "
                        "minor\"; ghostnote-cli keys lists them",
                .valid = keyNames()});
}

std::expected<core::Duration, Failure> readDuration(std::string_view text) {
    if (const auto duration = core::Duration::parse(text)) {
        return *duration;
    }
    return std::unexpected(
        Failure{.message = std::format("not a duration: {}", text),
                .hint = "a duration is 1, 2, 4, 8, 16, 32, 64 or breve, a dot after for dotted "
                        "(8.), *3:2 after for a triplet (8*3:2)"});
}

std::expected<MeasureRange, Failure> readMeasures(std::span<const std::size_t> given,
                                                  std::size_t count) {
    const std::size_t last = count == 0 ? 0 : count - 1;
    if (given.empty()) {
        return MeasureRange{.first = 0, .last = last};
    }
    const MeasureRange range{.first = given[0], .last = given.size() > 1 ? given[1] : given[0]};
    if (range.first > range.last || range.last >= count) {
        return std::unexpected(
            Failure{.message = std::format("measures {} to {}: the song has {} measures",
                                           range.first, range.last, count),
                    .hint = std::format("--measures FIRST LAST, counted from 0 to {}", last)});
    }
    return range;
}

} // namespace ghostnote::steps
