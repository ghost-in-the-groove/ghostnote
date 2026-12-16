// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/pedal.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr std::uint8_t kNoteOn = 0x90;
constexpr std::uint8_t kController = 0xB0;
constexpr std::uint8_t kProgram = 0xC0;
constexpr std::uint8_t kChannelPressure = 0xD0;
constexpr std::uint8_t kPitchBend = 0xE0;
constexpr std::uint8_t kFirstChannelMode = 120; // controllers from here are not a pedal's
constexpr std::uint8_t kMostPercent = 100;
constexpr std::uint8_t kPressed = 64; // a controller at this value or above is down

std::uint8_t kindOf(std::uint8_t status) {
    return static_cast<std::uint8_t>(status & 0xF0U);
}

std::uint8_t channelOf(std::uint8_t status) {
    return static_cast<std::uint8_t>(status & 0x0FU);
}

// The words of `text` between spaces.
std::vector<std::string_view> words(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t start = text.find_first_not_of(' ', at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = std::min(text.find(' ', start), text.size());
        out.push_back(text.substr(start, end - start));
        at = end;
    }
    return out;
}

// `word` as a whole number in `base` from 0 to `most`.
std::optional<unsigned> parseNumber(std::string_view word, int base, unsigned most) {
    unsigned value = 0;
    const char* end = word.data() + word.size();
    const auto [last, error] = std::from_chars(word.data(), end, value, base);
    if (word.empty() || error != std::errc{} || last != end || value > most) {
        return std::nullopt;
    }
    return value;
}

// The data bytes a channel message of this kind carries.
std::size_t dataBytes(std::uint8_t kind) {
    return kind == kProgram || kind == kChannelPressure ? 1 : 2;
}

// Whether `trigger` is a controller press of the same controller as `source`.
bool sameController(const PedalTrigger& trigger, const PedalSource& source) {
    return trigger.kind == PedalTrigger::Kind::Controller &&
           source.kind == PedalSource::Kind::Controller && trigger.number == source.number &&
           trigger.channel == source.channel;
}

constexpr std::array<std::string_view, kPedalActions.size()> kActionNames{"play-pause", "next-page",
                                                                          "previous-page"};

} // namespace

std::string MidiMessage::toString() const {
    if (dataBytes(kindOf(status)) == 1) {
        return std::format("{:02X} {:02X}", status, data1);
    }
    return std::format("{:02X} {:02X} {:02X}", status, data1, data2);
}

std::optional<MidiMessage> MidiMessage::parse(std::string_view text) {
    const std::vector<std::string_view> bytes = words(text);
    if (bytes.empty()) {
        return std::nullopt;
    }
    const auto status = parseNumber(bytes[0], 16, 0xEF);
    if (!status || *status < 0x80) {
        return std::nullopt; // a channel message's status byte
    }
    MidiMessage message{.status = static_cast<std::uint8_t>(*status)};
    if (bytes.size() != 1 + dataBytes(kindOf(message.status))) {
        return std::nullopt;
    }
    const auto first = parseNumber(bytes[1], 16, 0x7F);
    if (!first) {
        return std::nullopt;
    }
    message.data1 = static_cast<std::uint8_t>(*first);
    if (bytes.size() == 3) {
        const auto second = parseNumber(bytes[2], 16, 0x7F);
        if (!second) {
            return std::nullopt;
        }
        message.data2 = static_cast<std::uint8_t>(*second);
    }
    return message;
}

std::string_view pedalActionName(PedalAction action) noexcept {
    return kActionNames[static_cast<std::size_t>(action)];
}

std::optional<PedalAction> pedalActionNamed(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kActionNames.size(); ++i) {
        if (kActionNames[i] == name) {
            return kPedalActions[i];
        }
    }
    return std::nullopt;
}

std::string PedalTrigger::toString() const {
    const std::string_view word = kind == Kind::Controller ? "cc"
                                  : kind == Kind::Note     ? "note"
                                                           : "program";
    return std::format("{} {} ch {}", word, number, channel + 1);
}

std::optional<PedalTrigger> PedalTrigger::parse(std::string_view text) {
    const std::vector<std::string_view> parts = words(text);
    if (parts.size() != 4 || parts[2] != "ch") {
        return std::nullopt;
    }
    PedalTrigger trigger;
    if (parts[0] == "cc") {
        trigger.kind = Kind::Controller;
    } else if (parts[0] == "note") {
        trigger.kind = Kind::Note;
    } else if (parts[0] == "program") {
        trigger.kind = Kind::Program;
    } else {
        return std::nullopt;
    }
    const auto value = parseNumber(parts[1], 10, 127);
    const auto channel = parseNumber(parts[3], 10, 16);
    if (!value || !channel || *channel == 0) {
        return std::nullopt;
    }
    trigger.number = static_cast<std::uint8_t>(*value);
    trigger.channel = static_cast<std::uint8_t>(*channel - 1);
    return trigger;
}

std::optional<PedalTrigger> pressOf(const MidiMessage& message) noexcept {
    const std::uint8_t channel = channelOf(message.status);
    switch (kindOf(message.status)) {
    case kController:
        if (message.data2 >= kPressed) {
            return PedalTrigger{.kind = PedalTrigger::Kind::Controller,
                                .number = message.data1,
                                .channel = channel};
        }
        return std::nullopt;
    case kNoteOn:
        if (message.data2 > 0) {
            return PedalTrigger{
                .kind = PedalTrigger::Kind::Note, .number = message.data1, .channel = channel};
        }
        return std::nullopt;
    case kProgram:
        return PedalTrigger{
            .kind = PedalTrigger::Kind::Program, .number = message.data1, .channel = channel};
    default:
        return std::nullopt;
    }
}

std::string PedalSource::toString() const {
    switch (kind) {
    case Kind::Controller:
        return std::format("cc {} ch {}", number, channel + 1);
    case Kind::PitchBend:
        return std::format("bend ch {}", channel + 1);
    case Kind::Pressure:
        break;
    }
    return std::format("pressure ch {}", channel + 1);
}

std::optional<PedalSource> PedalSource::parse(std::string_view text) {
    const std::vector<std::string_view> parts = words(text);
    PedalSource source;
    std::size_t channelWord = 0;
    if (parts.size() == 4 && parts[0] == "cc") {
        const auto number = parseNumber(parts[1], 10, kFirstChannelMode - 1U);
        if (!number) {
            return std::nullopt;
        }
        source.number = static_cast<std::uint8_t>(*number);
        channelWord = 2;
    } else if (parts.size() == 3 && (parts[0] == "bend" || parts[0] == "pressure")) {
        source.kind = parts[0] == "bend" ? Kind::PitchBend : Kind::Pressure;
        channelWord = 1;
    } else {
        return std::nullopt;
    }
    if (parts[channelWord] != "ch") {
        return std::nullopt;
    }
    const auto channel = parseNumber(parts[channelWord + 1], 10, 16);
    if (!channel || *channel == 0) {
        return std::nullopt;
    }
    source.channel = static_cast<std::uint8_t>(*channel - 1);
    return source;
}

std::optional<PedalSource> sourceOf(const MidiMessage& message) noexcept {
    const std::uint8_t channel = channelOf(message.status);
    switch (kindOf(message.status)) {
    case kController:
        if (message.data1 < kFirstChannelMode) {
            return PedalSource{
                .kind = PedalSource::Kind::Controller, .number = message.data1, .channel = channel};
        }
        return std::nullopt;
    case kPitchBend:
        return PedalSource{.kind = PedalSource::Kind::PitchBend, .number = 0, .channel = channel};
    case kChannelPressure:
        return PedalSource{.kind = PedalSource::Kind::Pressure, .number = 0, .channel = channel};
    default:
        return std::nullopt;
    }
}

std::optional<double> positionOf(const MidiMessage& message) noexcept {
    switch (kindOf(message.status)) {
    case kController:
        if (message.data1 < kFirstChannelMode) {
            return message.data2 / 127.0;
        }
        return std::nullopt;
    case kPitchBend:
        return static_cast<double>(message.data1 | (message.data2 << 7)) / 16383.0;
    case kChannelPressure:
        return message.data1 / 127.0;
    default:
        return std::nullopt;
    }
}

double PedalMacro::valueAt(double position) const noexcept {
    const double at = std::clamp(position, 0.0, 1.0);
    return (heel + (toe - heel) * at) / kMostPercent;
}

std::string PedalMacro::toString() const {
    return std::format("{} from {} to {}", source.toString(), heel, toe);
}

std::optional<PedalMacro> PedalMacro::parse(std::string_view text) {
    const std::vector<std::string_view> parts = words(text);
    const std::size_t sourceWords = !parts.empty() && parts[0] == "cc" ? 4 : 3;
    if (parts.size() != sourceWords && parts.size() != sourceWords + 4) {
        return std::nullopt;
    }
    // The source's words are the first ones: find where they end in `text`.
    std::size_t end = 0;
    for (std::size_t i = 0; i < sourceWords; ++i) {
        end = static_cast<std::size_t>(parts[i].data() - text.data()) + parts[i].size();
    }
    const auto source = PedalSource::parse(text.substr(0, end));
    if (!source) {
        return std::nullopt;
    }
    PedalMacro macro{.source = *source};
    if (parts.size() == sourceWords) {
        return macro;
    }
    const auto heel = parseNumber(parts[sourceWords + 1], 10, kMostPercent);
    const auto toe = parseNumber(parts[sourceWords + 3], 10, kMostPercent);
    if (parts[sourceWords] != "from" || parts[sourceWords + 2] != "to" || !heel || !toe) {
        return std::nullopt;
    }
    macro.heel = static_cast<std::uint8_t>(*heel);
    macro.toe = static_cast<std::uint8_t>(*toe);
    return macro;
}

void PedalMap::bind(PedalAction action, PedalTrigger trigger) noexcept {
    for (std::size_t i = 0; i < triggers_.size(); ++i) {
        if (triggers_[i] == trigger) {
            triggers_[i].reset();
            down_[i] = false;
        }
    }
    for (std::optional<PedalMacro>& macro : macros_) {
        if (macro && sameController(trigger, macro->source)) {
            macro.reset();
        }
    }
    const auto at = static_cast<std::size_t>(action);
    triggers_[at] = trigger;
    down_[at] = false;
}

void PedalMap::unbind(PedalAction action) noexcept {
    const auto at = static_cast<std::size_t>(action);
    triggers_[at].reset();
    down_[at] = false;
}

std::optional<PedalTrigger> PedalMap::trigger(PedalAction action) const noexcept {
    return triggers_[static_cast<std::size_t>(action)];
}

void PedalMap::bindMacro(std::uint8_t slot, PedalMacro macro) noexcept {
    if (slot >= macros_.size()) {
        return;
    }
    macro.heel = std::min<std::uint8_t>(macro.heel, kMostPercent);
    macro.toe = std::min<std::uint8_t>(macro.toe, kMostPercent);
    for (std::size_t i = 0; i < macros_.size(); ++i) {
        if (i != slot && macros_[i] && macros_[i]->source == macro.source) {
            macros_[i].reset();
        }
    }
    for (std::size_t i = 0; i < triggers_.size(); ++i) {
        if (triggers_[i] && sameController(*triggers_[i], macro.source)) {
            triggers_[i].reset();
            down_[i] = false;
        }
    }
    macros_[slot] = macro;
}

void PedalMap::unbindMacro(std::uint8_t slot) noexcept {
    if (slot < macros_.size()) {
        macros_[slot].reset();
    }
}

void PedalMap::setMacroRange(std::uint8_t slot, std::uint8_t heel, std::uint8_t toe) noexcept {
    if (slot < macros_.size() && macros_[slot]) {
        macros_[slot]->heel = std::min<std::uint8_t>(heel, kMostPercent);
        macros_[slot]->toe = std::min<std::uint8_t>(toe, kMostPercent);
    }
}

std::optional<PedalMacro> PedalMap::macro(std::uint8_t slot) const noexcept {
    return slot < macros_.size() ? macros_[slot] : std::nullopt;
}

bool PedalMap::movesMacros() const noexcept {
    return std::ranges::any_of(macros_, [](const auto& macro) { return macro.has_value(); });
}

std::optional<PedalMove> PedalMap::move(const MidiMessage& message) const noexcept {
    const std::optional<PedalSource> source = sourceOf(message);
    if (!source) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < macros_.size(); ++i) {
        if (macros_[i] && macros_[i]->source == *source) {
            return PedalMove{.slot = static_cast<std::uint8_t>(i),
                             .value = macros_[i]->valueAt(*positionOf(message))};
        }
    }
    return std::nullopt;
}

std::optional<PedalAction> PedalMap::take(const MidiMessage& message) noexcept {
    const std::uint8_t kind = kindOf(message.status);
    const std::uint8_t channel = channelOf(message.status);
    for (std::size_t i = 0; i < triggers_.size(); ++i) {
        const std::optional<PedalTrigger>& trigger = triggers_[i];
        if (!trigger || trigger->channel != channel || trigger->number != message.data1) {
            continue;
        }
        switch (trigger->kind) {
        case PedalTrigger::Kind::Controller:
            if (kind == kController) {
                const bool down = message.data2 >= kPressed;
                const bool pressed = down && !down_[i];
                down_[i] = down;
                if (pressed) {
                    return kPedalActions[i];
                }
            }
            break;
        case PedalTrigger::Kind::Note:
            if (kind == kNoteOn && message.data2 > 0) {
                return kPedalActions[i];
            }
            break;
        case PedalTrigger::Kind::Program:
            if (kind == kProgram) {
                return kPedalActions[i];
            }
            break;
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::audio
