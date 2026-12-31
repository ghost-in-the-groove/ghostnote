// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/files/file_name.hpp>

#include "audio_budgets.hpp"
#include "decimal.hpp"
#include "sfz_path.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <system_error>
#include <unordered_map>

namespace ghostnote::audio {
namespace {

constexpr auto kMaxFrameIndex = static_cast<std::int64_t>(detail::kMaxDecodedSamples);

struct WholeRange {
    std::int64_t min = 0;
    std::int64_t max = 0;
};

constexpr WholeRange kVelocityRange{0, 128};
constexpr WholeRange kTransposeRange{-127, 127};
constexpr WholeRange kSeqRange{1, 1024};
constexpr WholeRange kGroupRange{0, 1'000'000'000};
constexpr WholeRange kSampleEndRange{-1, kMaxFrameIndex};
constexpr WholeRange kSampleOffsetRange{0, kMaxFrameIndex};
constexpr WholeRange kSwitchKeyRange{-1, core::kMidiMax};

constexpr SfzRange kPitchKeytrackRange{-1200.0, 1200.0, 100.0};
constexpr SfzRange kAmpVeltrackRange{-100.0, 100.0, 100.0};
constexpr SfzRange kAmpKeytrackRange{-96.0, 24.0, 0.0};
constexpr SfzRange kAmpVelcurveGainRange{0.0, 1.0, 0.0};
constexpr SfzRange kLoRandRange{0.0, 1.0, 0.0};
constexpr SfzRange kHiRandRange{0.0, 1.0, 1.0};
constexpr SfzRange kRtDecayRange{0.0, 200.0, 0.0};
constexpr SfzRange kReleaseTailRange{0.0, 100.0, 0.0};
constexpr SfzRange kReleaseTailTimeRange{0.0, 100.0, 0.0};
constexpr SfzRange kDragFollowRange{-1.0, 144.0, -1.0};
constexpr SfzRange kPickupResonanceRange{0.0, 20000.0, 0.0};
constexpr SfzRange kPickupResonanceQRange{0.1, 20.0, 1.0};
constexpr SfzRange kPalmRange{0.0, 10000.0, 0.0};
constexpr SfzRange kPalmFrequencyRange{20.0, 20000.0, 400.0};
constexpr SfzRange kAmpRandomRange{0.0, 24.0, 0.0};
constexpr SfzRange kPitchRandomRange{0.0, 9600.0, 0.0};

int clampWholeToInt(int value, WholeRange range) noexcept {
    return static_cast<int>(std::clamp<std::int64_t>(value, range.min, range.max));
}

struct StringHash {
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept {
        return std::hash<std::string_view>{}(text);
    }
};

bool isNameChar(char c) noexcept {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$';
}

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return result;
}

// A whole number at the start of `text`; what follows it is ignored, as
// players ignore it ("64 " or "100.0" read as 64 and 100).
template <typename T>
std::optional<T> number(std::string_view text) noexcept {
    text = trim(text);
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end == text.data()) {
        return std::nullopt;
    }
    return value;
}

template <>
std::optional<double> number<double>(std::string_view text) noexcept {
    return detail::parseDecimal(trim(text));
}

// The opcode's name with every run of digits as "N": "lfo02_pitch_oncc113"
// is "lfoN_pitch_onccN".
std::string kindOf(std::string_view name) {
    std::string kind;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(name[i])) != 0) {
            if (kind.empty() || kind.back() != 'N') {
                kind += 'N';
            }
            while (i + 1 < name.size() &&
                   std::isdigit(static_cast<unsigned char>(name[i + 1])) != 0) {
                ++i;
            }
        } else {
            kind += name[i];
        }
    }
    return kind;
}

// The number at the end of `name` after `prefix` ("locc64" -> 64), when the
// name is that prefix and digits only.
std::optional<int> suffixNumber(std::string_view name, std::string_view prefix) noexcept {
    if (!name.starts_with(prefix) || name.size() == prefix.size()) {
        return std::nullopt;
    }
    const std::string_view digits = name.substr(prefix.size());
    if (!std::ranges::all_of(
            digits, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
        return std::nullopt;
    }
    return number<int>(digits);
}

// What an opcode Ghostnote does not play would do at the standing controller
// values (ADR-0473, section 2). Opcodes are read as sfizz names them.
struct NotPlayedOpcode {
    std::string_view name;
    std::string_view value;
};

using StandingValues = std::array<int, core::kMidiValues>;

// A name that ends in "cc" and a number: what comes before the "cc", and the
// number ("pan_oncc10" -> "pan_on", 10).
std::optional<std::pair<std::string_view, int>> controllerSuffix(std::string_view name) noexcept {
    std::size_t digits = name.size();
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(name[digits - 1])) != 0) {
        --digits;
    }
    if (digits == name.size() || digits < 2 || name.substr(digits - 2, 2) != "cc" ||
        name.size() - digits > 3) {
        return std::nullopt;
    }
    int cc = 0;
    for (const char c : name.substr(digits)) {
        cc = cc * 10 + (c - '0');
    }
    return std::pair{name.substr(0, digits - 2), cc};
}

// Whether the standard curve `index` is 0 where its controller is: linear,
// square and square root are; bipolar and inverted ones, and curves a file
// draws itself (index 7 on), are not.
bool curveZeroAtZero(std::string_view index) noexcept {
    const auto curve = number<int>(index);
    return curve && (*curve == 0 || *curve == 4 || *curve == 5);
}

bool isZero(std::string_view value) noexcept {
    const auto parsed = number<double>(value);
    return parsed && *parsed == 0.0;
}

// The LFO or envelope an opcode belongs to ("lfo01", "pitchlfo"), or empty.
std::string_view familyOf(std::string_view name) noexcept {
    for (const std::string_view fixed : {"pitchlfo_", "amplfo_", "fillfo_", "pitcheg_", "fileg_"}) {
        if (name.starts_with(fixed)) {
            return name.substr(0, fixed.size() - 1);
        }
    }
    for (const std::string_view numbered : {"lfo", "eg"}) {
        if (!name.starts_with(numbered)) {
            continue;
        }
        std::size_t end = numbered.size();
        while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end])) != 0) {
            ++end;
        }
        if (end > numbered.size() && end < name.size() && name[end] == '_') {
            return name.substr(0, end);
        }
    }
    return {};
}

// Whether a member of an LFO or envelope sets how deep it reaches its
// target, rather than its speed, timing or shape.
bool isDepth(std::string_view family, std::string_view name) noexcept {
    const std::string_view param = name.substr(family.size() + 1);
    if (!std::isdigit(static_cast<unsigned char>(family.back()))) {
        return param.starts_with("depth") || param.starts_with("vel2depth");
    }
    for (const std::string_view shape :
         {"freq",    "phase", "delay",  "fade",    "count",  "wave",   "offset",
          "ratio",   "scale", "steps",  "step",    "smooth", "beats",  "sub",
          "time",    "level", "shape",  "sustain", "loop",   "points", "dynamic",
          "freerun", "start", "attack", "hold",    "decay",  "release"}) {
        if (param.starts_with(shape)) {
            return false;
        }
    }
    return true;
}

// A modulation by a controller or aftertouch that adds nothing at the
// standing values. Ranges (`loccN`, `xfin_hiccN`) choose regions and are
// never idle.
bool controllerIdle(const NotPlayedOpcode& opcode, std::span<const NotPlayedOpcode> region,
                    const StandingValues& standing) {
    if (opcode.name.ends_with("chanaft") || opcode.name.ends_with("polyaft")) {
        const std::string_view base = opcode.name.substr(0, opcode.name.size() - 7);
        return !base.ends_with("lo") && !base.ends_with("hi");
    }
    const auto suffix = controllerSuffix(opcode.name);
    if (!suffix || suffix->second < 0) {
        return false;
    }
    const auto cc = static_cast<std::size_t>(suffix->second);
    if (cc >= core::kMidiValues || standing[cc] != 0) {
        return false;
    }
    const std::string_view base = suffix->first;
    if (base.ends_with("curve")) {
        return curveZeroAtZero(opcode.value);
    }
    if (base.ends_with("step") || base.ends_with("smooth")) {
        return true;
    }
    if (base.ends_with("lo") || base.ends_with("hi")) {
        return false;
    }
    // "pan_oncc10" is shaped by "pan_curvecc10"; "pitchlfo_depthcc1" by none.
    std::string_view target = base;
    if (target.ends_with("_on")) {
        target.remove_suffix(3);
    } else if (target.ends_with('_')) {
        target.remove_suffix(1);
    }
    for (const NotPlayedOpcode& other : region) {
        const auto shaper = controllerSuffix(other.name);
        if (shaper && shaper->second == suffix->second && shaper->first.ends_with("_curve") &&
            shaper->first.substr(0, shaper->first.size() - 6) == target) {
            return curveZeroAtZero(other.value);
        }
    }
    return true;
}

// Whether 0 is what an opcode does when it is not written, so writing 0
// changes nothing: amounts of chance, offsets and tracking, a peak's gain.
// Not `width` (100) or `cutoff` (no filter), whose 0 sounds.
bool zeroIsUnset(std::string_view name) noexcept {
    for (const std::string_view unset :
         {"resonance", "resonance2", "pan", "position", "delay", "offset", "delay_random",
          "cutoff_random", "fil_random", "fil_keytrack", "fil2_keytrack", "fil_veltrack",
          "fil2_veltrack", "fil_gain", "fil2_gain", "pitch_veltrack"}) {
        if (name == unset) {
            return true;
        }
    }
    return name.starts_with("eq") && name.ends_with("_gain");
}

// Whether an opcode not played changes nothing at the standing values.
bool idleAtRest(const NotPlayedOpcode& opcode, std::span<const NotPlayedOpcode> region,
                const StandingValues& standing) {
    const std::string_view family = familyOf(opcode.name);
    const auto depthIdle = [&](const NotPlayedOpcode& depth) {
        return isZero(depth.value) || controllerIdle(depth, region, standing);
    };
    if (family.empty()) {
        return (zeroIsUnset(opcode.name) && isZero(opcode.value)) ||
               controllerIdle(opcode, region, standing);
    }
    if (isDepth(family, opcode.name)) {
        return depthIdle(opcode);
    }
    // Its speed, timing or shape: idle when every depth of it is.
    if (controllerIdle(opcode, region, standing)) {
        return true;
    }
    return std::ranges::all_of(region, [&](const NotPlayedOpcode& other) {
        return familyOf(other.name) != family || !isDepth(family, other.name) || depthIdle(other);
    });
}

// Why an opcode Ghostnote leaves out on purpose changes nothing it plays; empty
// for one it does not play and should. A region these alone reach is played
// whole (ADR-0473).
std::optional<std::string_view> ignoredReason(std::string_view name) {
    if (name.starts_with("bend_")) {
        return "the pitch wheel's range and steps: the score bends each note itself";
    }
    if (name.find("_smoothcc") != std::string_view::npos) {
        return "smoothing of a controller, which keeps its value while a note sounds";
    }
    if (name.starts_with("hint_") || name == "sample_quality") {
        return "a setting for another player's engine";
    }
    if (name == "global_label" || name == "master_label" || name == "group_label" ||
        name == "region_label") {
        return "a name, which changes no sound";
    }
    return std::nullopt;
}

// What setting an opcode on a region did.
enum class Applied : std::uint8_t {
    Played,
    Ignored,   ///< left out on purpose (ignoredReason())
    NotPlayed, ///< left out, and the region does not sound as written
};

using Opcode = std::pair<std::string, std::string>;

enum class Level : std::uint8_t { Control, Global, Master, Group, Region, Skipped };

class Parser {
public:
    Parser(const SfzIncludeReader& include, const detail::SfzBudget& budget)
        : include_(include), budget_(budget) {}

    std::expected<void, std::string> parse(std::string_view text, int depth) {
        if (depth > budget_.maxIncludeDepth) {
            return std::unexpected(
                std::format("includes nest more than {} deep", budget_.maxIncludeDepth));
        }
        if (text.size() > budget_.maxPreprocessedBytes - inputBytes_) {
            return std::unexpected(std::format("SFZ text exceeds the {} byte preprocessing limit",
                                               budget_.maxPreprocessedBytes));
        }
        inputBytes_ += text.size();

        const std::string clean = withoutComments(text);
        std::size_t start = 0;
        while (start <= clean.size()) {
            const std::size_t end = std::min(clean.find('\n', start), clean.size());
            const std::string_view rawLine = std::string_view(clean).substr(start, end - start);
            if (rawLine.size() > budget_.maxLineLength) {
                return std::unexpected(
                    std::format("SFZ line exceeds the {} byte limit", budget_.maxLineLength));
            }
            const std::string_view line = trim(rawLine);
            start = end + 1;
            if (line.starts_with("#define")) {
                if (auto ok = define(line.substr(7)); !ok) {
                    return ok;
                }
            } else if (line.starts_with("#include")) {
                if (auto included = includeFile(line.substr(8), depth); !included) {
                    return included;
                }
            } else if (!line.empty()) {
                if (defines_.empty() || line.find('$') == std::string_view::npos) {
                    if (line.size() > budget_.maxPreprocessedBytes - expandedBytes_) {
                        return std::unexpected(
                            std::format("SFZ text exceeds the {} byte preprocessing limit",
                                        budget_.maxPreprocessedBytes));
                    }
                    expandedBytes_ += line.size();
                    if (auto ok = scan(line); !ok) {
                        return ok;
                    }
                } else {
                    auto expanded = substituted(line);
                    if (!expanded) {
                        return std::unexpected(expanded.error());
                    }
                    if (auto ok = scan(*expanded); !ok) {
                        return ok;
                    }
                }
            }
        }
        return {};
    }

    std::expected<SfzProgram, std::string> finish() {
        if (auto ok = endRegion(); !ok) {
            return std::unexpected(ok.error());
        }
        SfzCoverage& coverage = program_.coverage;
        coverage.regions = program_.regions.size();
        coverage.playedWhole = playedWhole_;
        coverage.notPlayed.reserve(notPlayed_.size());
        for (const auto& [opcode, regions] : notPlayed_) {
            coverage.notPlayed.push_back({.opcode = opcode, .regions = regions});
        }
        std::ranges::stable_sort(coverage.notPlayed, std::ranges::greater{},
                                 &SfzOpcodeCount::regions);
        coverage.idle.reserve(idle_.size());
        for (const auto& [opcode, regions] : idle_) {
            coverage.idle.push_back({.opcode = opcode, .regions = regions});
        }
        std::ranges::stable_sort(coverage.idle, std::ranges::greater{}, &SfzOpcodeCount::regions);
        coverage.ignored.reserve(ignored_.size());
        for (const auto& [opcode, why] : ignored_) {
            coverage.ignored.push_back({.opcode = opcode, .why = why});
        }
        program_.skippedHeaders.assign(skipped_.begin(), skipped_.end());
        return std::move(program_);
    }

private:
    // The text with `//` comments to the end of their line and `/* */` blocks
    // blanked out; lines stay where they were.
    static std::string withoutComments(std::string_view text) {
        std::string result;
        result.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                while (i < text.size() && text[i] != '\n') {
                    ++i;
                }
                if (i < text.size()) {
                    result += '\n';
                }
            } else if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                i += 2;
                while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) {
                    if (text[i] == '\n') {
                        result += '\n';
                    }
                    ++i;
                }
                ++i;
                result += ' ';
            } else if (text[i] == '\r') {
                result += ' ';
            } else {
                result += text[i];
            }
        }
        return result;
    }

    std::expected<void, std::string> define(std::string_view rest) {
        rest = trim(rest);
        const std::size_t space = rest.find_first_of(" \t");
        if (space == std::string_view::npos || !rest.starts_with('$')) {
            return {};
        }
        const std::string_view name = rest.substr(0, space);
        const std::string_view rawValue = trim(rest.substr(space));
        std::string value;
        if (!defines_.empty() && rawValue.find('$') != std::string_view::npos) {
            auto expanded = substituted(rawValue);
            if (!expanded) {
                return std::unexpected(expanded.error());
            }
            value = *std::move(expanded);
        } else {
            value = std::string(rawValue);
        }
        const auto existing = defines_.find(name);
        if (existing == defines_.end()) {
            if (defines_.size() >= budget_.maxDefines) {
                return std::unexpected(
                    std::format("SFZ defines exceed the {} entry limit", budget_.maxDefines));
            }
            const std::size_t added = name.size() + value.size();
            if (added > budget_.maxPreprocessedBytes - defineBytes_) {
                return std::unexpected(
                    std::format("SFZ defines exceed the {} byte preprocessing limit",
                                budget_.maxPreprocessedBytes));
            }
            defineBytes_ += added;
            defines_.emplace(std::string(name), std::move(value));
            // Keep distinct name lengths sorted longest-first once at insertion so
            // "$VEL" never eats the start of "$VELOCITY", without re-sorting all defines.
            const auto pos =
                std::ranges::lower_bound(defineLengths_, name.size(), std::greater<>{});
            if (pos == defineLengths_.end() || *pos != name.size()) {
                defineLengths_.insert(pos, name.size());
            }
        } else {
            const std::size_t baseBytes = defineBytes_ - existing->second.size();
            if (value.size() > budget_.maxPreprocessedBytes - baseBytes) {
                return std::unexpected(
                    std::format("SFZ defines exceed the {} byte preprocessing limit",
                                budget_.maxPreprocessedBytes));
            }
            defineBytes_ = baseBytes + value.size();
            existing->second = std::move(value);
        }
        return {};
    }

    // Single-pass left-to-right macro substitution bounded by line length and total
    // preprocessed bytes; replacements are never re-scanned.
    std::expected<std::string, std::string> substituted(std::string_view line) {
        if (defines_.empty() || line.find('$') == std::string_view::npos) {
            if (line.size() > budget_.maxPreprocessedBytes - expandedBytes_) {
                return std::unexpected(
                    std::format("SFZ text exceeds the {} byte preprocessing limit",
                                budget_.maxPreprocessedBytes));
            }
            expandedBytes_ += line.size();
            return std::string(line);
        }
        std::string result;
        std::size_t pos = 0;
        while (pos < line.size()) {
            const std::size_t dollar = line.find('$', pos);
            if (dollar == std::string_view::npos) {
                const std::string_view tail = line.substr(pos);
                if (tail.size() > budget_.maxLineLength - result.size()) {
                    return std::unexpected(std::format(
                        "SFZ expanded line exceeds the {} byte limit", budget_.maxLineLength));
                }
                result.append(tail);
                break;
            }
            const std::string_view prefix = line.substr(pos, dollar - pos);
            if (prefix.size() > budget_.maxLineLength - result.size()) {
                return std::unexpected(std::format("SFZ expanded line exceeds the {} byte limit",
                                                   budget_.maxLineLength));
            }
            result.append(prefix);
            const std::size_t avail = line.size() - dollar;
            bool matched = false;
            for (const std::size_t len : defineLengths_) {
                if (len > avail) {
                    continue;
                }
                const auto found = defines_.find(line.substr(dollar, len));
                if (found != defines_.end()) {
                    if (found->second.size() > budget_.maxLineLength - result.size()) {
                        return std::unexpected(std::format(
                            "SFZ expanded line exceeds the {} byte limit", budget_.maxLineLength));
                    }
                    result.append(found->second);
                    pos = dollar + len;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                if (1 > budget_.maxLineLength - result.size()) {
                    return std::unexpected(std::format(
                        "SFZ expanded line exceeds the {} byte limit", budget_.maxLineLength));
                }
                result.push_back('$');
                pos = dollar + 1;
            }
        }
        if (result.size() > budget_.maxPreprocessedBytes - expandedBytes_) {
            return std::unexpected(std::format("SFZ text exceeds the {} byte preprocessing limit",
                                               budget_.maxPreprocessedBytes));
        }
        expandedBytes_ += result.size();
        return result;
    }

    // Libraries include the same maps from many lines (a full drum kit reaches
    // a few hundred files from several hundred more lines), so lines and files
    // are counted apart and each file is read once.
    std::expected<void, std::string> includeFile(std::string_view rest, int depth) {
        if (includeLines_ >= budget_.maxIncludeLines) {
            return std::unexpected(
                std::format("includes exceed the {} line limit", budget_.maxIncludeLines));
        }
        ++includeLines_;
        auto path = substituted(trim(rest));
        if (!path) {
            return std::unexpected(path.error());
        }
        std::string_view name = *path;
        if (name.size() >= 2 && name.front() == '"') {
            const std::size_t close = name.find('"', 1);
            name = close != std::string_view::npos ? name.substr(1, close - 1) : name.substr(1);
        }
        if (name.find('\0') != std::string_view::npos) {
            return std::unexpected(std::string("cannot include path with NUL byte"));
        }
        auto known = included_.find(name);
        if (known == included_.end()) {
            if (included_.size() >= budget_.maxIncludeFiles) {
                return std::unexpected(
                    std::format("includes exceed the {} file limit", budget_.maxIncludeFiles));
            }
            auto text = include_(name);
            if (!text) {
                return std::unexpected(std::format("cannot include {}: {}", name, text.error()));
            }
            known = included_.emplace(std::string(name), std::move(*text)).first;
        }
        // The map's nodes stay put while the included text includes more.
        return parse(known->second, depth + 1);
    }

    // Headers and opcodes on one line. A value runs to the next opcode or
    // header, so a sample path may hold spaces.
    std::expected<void, std::string> scan(std::string_view line) {
        std::size_t i = 0;
        while (i < line.size()) {
            if (line[i] == '<') {
                const std::size_t close = line.find('>', i);
                if (close == std::string_view::npos) {
                    return {};
                }
                if (auto ok = header(lower(trim(line.substr(i + 1, close - i - 1)))); !ok) {
                    return ok;
                }
                i = close + 1;
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(line[i])) != 0) {
                ++i;
                continue;
            }
            const std::size_t equals = line.find('=', i);
            if (equals == std::string_view::npos) {
                return {};
            }
            const std::string name = lower(trim(line.substr(i, equals - i)));
            const std::size_t valueStart = equals + 1;
            const std::size_t valueEnd = nextToken(line, valueStart);
            opcode(name, std::string(trim(line.substr(valueStart, valueEnd - valueStart))));
            i = valueEnd;
        }
        return {};
    }

    // Where the value starting at `from` ends: at the next header, or at the
    // space before the next `name=`.
    static std::size_t nextToken(std::string_view line, std::size_t from) {
        for (std::size_t i = from; i < line.size(); ++i) {
            if (line[i] == '<') {
                return i;
            }
            if (std::isspace(static_cast<unsigned char>(line[i])) == 0) {
                continue;
            }
            std::size_t name = i;
            while (name < line.size() &&
                   std::isspace(static_cast<unsigned char>(line[name])) != 0) {
                ++name;
            }
            std::size_t after = name;
            while (after < line.size() && isNameChar(line[after])) {
                ++after;
            }
            if (after > name && after < line.size() && line[after] == '=') {
                return i;
            }
        }
        return line.size();
    }

    std::expected<void, std::string> header(const std::string& name) {
        if (auto ok = endRegion(); !ok) {
            return ok;
        }
        if (name == "control") {
            level_ = Level::Control;
        } else if (name == "global") {
            level_ = Level::Global;
            global_.clear();
            master_.clear();
            group_.clear();
        } else if (name == "master") {
            level_ = Level::Master;
            master_.clear();
            group_.clear();
        } else if (name == "group") {
            level_ = Level::Group;
            group_.clear();
        } else if (name == "region") {
            level_ = Level::Region;
            inRegion_ = true;
            region_.clear();
        } else {
            level_ = Level::Skipped;
            skipped_.insert(name);
        }
        return {};
    }

    void opcode(const std::string& name, std::string value) {
        switch (level_) {
        case Level::Control:
            control(name, value);
            break;
        case Level::Global:
            global_.emplace_back(name, std::move(value));
            break;
        case Level::Master:
            master_.emplace_back(name, std::move(value));
            break;
        case Level::Group:
            group_.emplace_back(name, std::move(value));
            break;
        case Level::Region:
            region_.emplace_back(name, std::move(value));
            break;
        case Level::Skipped:
            break;
        }
    }

    void control(const std::string& name, const std::string& value) {
        if (name == "default_path") {
            defaultPath_ = value;
            std::ranges::replace(defaultPath_, '\\', '/');
        } else if (const auto cc = suffixNumber(name, "set_cc"); cc) {
            if (core::isMidi(*cc)) {
                // Libraries write halves ("63.5"): the nearest value.
                program_.ccDefaults[static_cast<std::size_t>(*cc)] = core::clampMidi(
                    static_cast<int>(std::lround(number<double>(value).value_or(0.0))));
            }
        } else if (const auto label = suffixNumber(name, "label_cc"); label) {
            if (core::isMidi(*label)) {
                program_.ccLabels[static_cast<std::size_t>(*label)] = value;
            }
        } else if (const auto key = suffixNumber(name, "label_key"); key) {
            if (core::isMidi(*key)) {
                program_.keyLabels[static_cast<std::size_t>(*key)] = value;
            }
        } else if (const auto why = ignoredReason(name); why) {
            ignored_.try_emplace(kindOf(name), *why);
        } else {
            // It reaches every region after it, until the end of the file.
            std::string kind = kindOf(name);
            notPlayed_.try_emplace(kind, 0);
            if (std::ranges::find(controlNotPlayed_, kind) == controlNotPlayed_.end()) {
                controlNotPlayed_.push_back(std::move(kind));
            }
        }
    }

    std::expected<void, std::string> endRegion() {
        if (!inRegion_) {
            return {};
        }
        inRegion_ = false;
        SfzRegion region;
        regionNotPlayed_.clear();
        regionIdle_.clear();
        notPlayedOpcodes_.clear();
        for (const auto* opcodes : {&global_, &master_, &group_, &region_}) {
            for (const auto& [name, value] : *opcodes) {
                switch (apply(region, name, value)) {
                case Applied::Played:
                    break;
                case Applied::Ignored:
                    if (const auto why = ignoredReason(name); why) {
                        ignored_.try_emplace(kindOf(name), *why);
                    }
                    break;
                case Applied::NotPlayed:
                    notPlayedOpcodes_.push_back({.name = name, .value = value});
                    break;
                }
            }
        }
        for (const NotPlayedOpcode& opcode : notPlayedOpcodes_) {
            (idleAtRest(opcode, notPlayedOpcodes_, program_.ccDefaults) ? regionIdle_
                                                                        : regionNotPlayed_)
                .push_back(kindOf(opcode.name));
        }
        if (region.sample.empty()) {
            for (std::string& kind : regionNotPlayed_) {
                notPlayed_.try_emplace(std::move(kind), 0);
            }
            for (std::string& kind : regionIdle_) {
                idle_.try_emplace(std::move(kind), 0);
            }
            return {};
        }
        if (program_.regions.size() >= budget_.maxRegions) {
            return std::unexpected(
                std::format("SFZ instrument exceeds the {} region limit", budget_.maxRegions));
        }
        // A kind counts once per region, however many of its opcodes reach it.
        regionNotPlayed_.insert(regionNotPlayed_.end(), controlNotPlayed_.begin(),
                                controlNotPlayed_.end());
        std::ranges::sort(regionNotPlayed_);
        const auto repeated = std::ranges::unique(regionNotPlayed_);
        regionNotPlayed_.erase(repeated.begin(), repeated.end());
        // A kind idle in one opcode and played in no other counts as idle.
        std::ranges::sort(regionIdle_);
        const auto idleRepeated = std::ranges::unique(regionIdle_);
        regionIdle_.erase(idleRepeated.begin(), idleRepeated.end());
        for (std::string& kind : regionIdle_) {
            if (!std::ranges::binary_search(regionNotPlayed_, kind)) {
                ++idle_.try_emplace(std::move(kind), 0).first->second;
            }
        }
        for (std::string& kind : regionNotPlayed_) {
            ++notPlayed_.try_emplace(std::move(kind), 0).first->second;
        }
        if (regionNotPlayed_.empty()) {
            ++playedWhole_;
        }
        if (!region.sample.starts_with('*') && !detail::hasRootOrDrivePrefix(region.sample)) {
            region.sample = defaultPath_ + region.sample;
        }
        clampRegionBounds(region);
        program_.regions.push_back(std::move(region));
        return {};
    }

    // Sets one opcode on a region, and says whether Ghostnote plays it.
    static Applied apply(SfzRegion& region, const std::string& name, const std::string& value) {
        const auto key = [&value] {
            return sfzKey(value);
        };
        const auto real = [&value] {
            return number<double>(value);
        };
        const auto whole = [&value] {
            return number<std::int64_t>(value);
        };
        const auto setKey = [&](int& field) {
            if (const auto k = key(); k) {
                field = *k;
            }
        };
        const auto setClampedReal = [&](double& field, SfzRange range) {
            if (const auto v = real(); v && std::isfinite(*v)) {
                field = std::clamp(*v, range.min, range.max);
            }
        };
        const auto setClampedInt = [&](int& field, WholeRange range) {
            if (const auto v = whole(); v) {
                field = static_cast<int>(std::clamp(*v, range.min, range.max));
            }
        };
        const auto setClampedWhole = [&](std::int64_t& field, WholeRange range) {
            if (const auto v = whole(); v) {
                field = std::clamp(*v, range.min, range.max);
            }
        };

        if (const auto modulation = ccModulation(name); modulation) {
            if (const auto depth = real();
                depth && std::isfinite(*depth) && core::isMidi(modulation->second)) {
                auto& list = region.ccModulations;
                std::erase_if(list, [&](const SfzCcModulation& m) {
                    return m.target == modulation->first && m.cc == modulation->second;
                });
                list.push_back({.target = modulation->first,
                                .cc = modulation->second,
                                .depth = clampTargetDepth(modulation->first, *depth)});
            }
        } else if (name == "sample") {
            region.sample = value;
            std::ranges::replace(region.sample, '\\', '/');
        } else if (name == "key") {
            if (const auto k = key(); k) {
                region.loKey = region.hiKey = region.keyCenter = *k;
            }
        } else if (name == "lokey") {
            setKey(region.loKey);
        } else if (name == "hikey") {
            setKey(region.hiKey);
        } else if (name == "lovel") {
            setClampedInt(region.loVel, kVelocityRange);
        } else if (name == "hivel") {
            setClampedInt(region.hiVel, kVelocityRange);
        } else if (name == "pitch_keycenter") {
            setKey(region.keyCenter);
        } else if (name == "tune" || name == "pitch") {
            setClampedReal(region.tune, sfzTargetRange(SfzTarget::Tune));
        } else if (name == "transpose") {
            setClampedInt(region.transpose, kTransposeRange);
        } else if (name == "pitch_keytrack") {
            setClampedReal(region.pitchKeytrack, kPitchKeytrackRange);
        } else if (name == "volume" || name == "gain") {
            setClampedReal(region.volume, sfzTargetRange(SfzTarget::Volume));
        } else if (name == "amplitude") {
            setClampedReal(region.amplitude, sfzTargetRange(SfzTarget::Amplitude));
        } else if (name == "amp_veltrack") {
            setClampedReal(region.ampVeltrack, kAmpVeltrackRange);
        } else if (name == "amp_keytrack") {
            setClampedReal(region.ampKeytrack, kAmpKeytrackRange);
        } else if (name == "amp_keycenter") {
            setKey(region.ampKeycenter);
        } else if (const auto velocity = suffixNumber(name, "amp_velcurve_"); velocity) {
            const auto gain = real();
            if (!gain || !std::isfinite(*gain) || !core::isMidi(*velocity)) {
                return Applied::Played;
            }
            std::erase_if(region.ampVelcurve,
                          [&](const auto& point) { return point.first == *velocity; });
            region.ampVelcurve.emplace_back(*velocity, clampSfzValue(*gain, kAmpVelcurveGainRange));
            std::ranges::sort(region.ampVelcurve);
        } else if (name == "ampeg_delay") {
            setClampedReal(region.ampegDelay, sfzTargetRange(SfzTarget::AmpegDelay));
        } else if (name == "ampeg_attack") {
            setClampedReal(region.ampegAttack, sfzTargetRange(SfzTarget::AmpegAttack));
        } else if (name == "ampeg_hold") {
            setClampedReal(region.ampegHold, sfzTargetRange(SfzTarget::AmpegHold));
        } else if (name == "ampeg_decay") {
            setClampedReal(region.ampegDecay, sfzTargetRange(SfzTarget::AmpegDecay));
        } else if (name == "ampeg_sustain") {
            setClampedReal(region.ampegSustain, sfzTargetRange(SfzTarget::AmpegSustain));
        } else if (name == "ampeg_release") {
            setClampedReal(region.ampegRelease, sfzTargetRange(SfzTarget::AmpegRelease));
        } else if (name == "ampeg_release_tail") {
            setClampedReal(region.releaseTail, kReleaseTailRange);
        } else if (name == "ampeg_release_tail_time") {
            setClampedReal(region.releaseTailTime, kReleaseTailTimeRange);
        } else if (name == "drag_follow") {
            setClampedReal(region.dragFollow, kDragFollowRange);
        } else if (name == "pickup_resonance") {
            setClampedReal(region.pickupResonance, kPickupResonanceRange);
        } else if (name == "pickup_resonance_q") {
            setClampedReal(region.pickupResonanceQ, kPickupResonanceQRange);
        } else if (name == "palm_loss") {
            setClampedReal(region.palmLoss, kPalmRange);
        } else if (name == "palm_damp") {
            setClampedReal(region.palmDamp, kPalmRange);
        } else if (name == "palm_damp_freq") {
            setClampedReal(region.palmDampFrequency, kPalmFrequencyRange);
        } else if (name == "seq_length") {
            setClampedInt(region.seqLength, kSeqRange);
        } else if (name == "seq_position") {
            setClampedInt(region.seqPosition, kSeqRange);
        } else if (name == "lorand") {
            setClampedReal(region.loRand, kLoRandRange);
        } else if (name == "hirand") {
            setClampedReal(region.hiRand, kHiRandRange);
        } else if (name == "trigger") {
            const std::string kind = lower(value);
            region.trigger = kind == "release" || kind == "release_key" ? SfzTrigger::Release
                             : kind == "first"                          ? SfzTrigger::First
                             : kind == "legato"                         ? SfzTrigger::Legato
                                                                        : SfzTrigger::Attack;
        } else if (const auto lo = suffixNumber(name, "locc"); lo) {
            ccRange(region, *lo).lo = core::clampMidi(number<int>(value).value_or(0));
        } else if (const auto hi = suffixNumber(name, "hicc"); hi) {
            ccRange(region, *hi).hi = core::clampMidi(number<int>(value).value_or(core::kMidiMax));
        } else if (name == "sw_lokey") {
            setKey(region.swLoKey);
        } else if (name == "sw_hikey") {
            setKey(region.swHiKey);
        } else if (name == "sw_last") {
            setKey(region.swLast);
        } else if (name == "sw_default") {
            setKey(region.swDefault);
        } else if (name == "group" || name == "polyphony_group") {
            setClampedWhole(region.group, kGroupRange);
        } else if (name == "off_by") {
            setClampedWhole(region.offBy, kGroupRange);
        } else if (name == "off_mode") {
            region.offFast = lower(value) != "normal";
        } else if (name == "loop_mode" || name == "loopmode") {
            const std::string mode = lower(value);
            region.loopModeSet = true;
            region.loopMode = mode == "one_shot"          ? SfzLoopMode::OneShot
                              : mode == "loop_continuous" ? SfzLoopMode::Continuous
                              : mode == "loop_sustain"    ? SfzLoopMode::Sustain
                                                          : SfzLoopMode::NoLoop;
        } else if (name == "loop_start" || name == "loopstart") {
            setClampedWhole(region.loopStart, kSampleEndRange);
        } else if (name == "loop_end" || name == "loopend") {
            setClampedWhole(region.loopEnd, kSampleEndRange);
        } else if (name == "offset") {
            setClampedWhole(region.offset, kSampleOffsetRange);
        } else if (name == "end") {
            setClampedWhole(region.end, kSampleEndRange);
        } else if (name == "amp_random") {
            setClampedReal(region.ampRandom, kAmpRandomRange);
        } else if (name == "pitch_random") {
            setClampedReal(region.pitchRandom, kPitchRandomRange);
        } else if (name == "offset_random") {
            setClampedWhole(region.offsetRandom, kSampleOffsetRange);
        } else if (name == "rt_decay") {
            setClampedReal(region.rtDecay, kRtDecayRange);
        } else if (name == "sw_label") {
            region.swLabel = value;
        } else if (name == "region_label" && value == "PickScrape") {
            region.scrape = true;
        } else {
            return ignoredReason(name) ? Applied::Ignored : Applied::NotPlayed;
        }
        return Applied::Played;
    }

    // What a controller opcode moves and the controller: "amplitude_oncc100"
    // and "amplitude_cc100" are both {Amplitude, 100}.
    static std::optional<std::pair<SfzTarget, int>> ccModulation(std::string_view name) {
        struct Kind {
            std::string_view prefix;
            SfzTarget target;
        };
        static constexpr std::array<Kind, 22> kKinds{{
            {"amplitude_oncc", SfzTarget::Amplitude},
            {"amplitude_cc", SfzTarget::Amplitude},
            {"volume_oncc", SfzTarget::Volume},
            {"gain_oncc", SfzTarget::Volume},
            {"gain_cc", SfzTarget::Volume},
            {"tune_oncc", SfzTarget::Tune},
            {"tune_cc", SfzTarget::Tune},
            {"pitch_oncc", SfzTarget::Tune},
            {"pitch_cc", SfzTarget::Tune},
            {"ampeg_delay_oncc", SfzTarget::AmpegDelay},
            {"ampeg_delaycc", SfzTarget::AmpegDelay},
            {"ampeg_attack_oncc", SfzTarget::AmpegAttack},
            {"ampeg_attackcc", SfzTarget::AmpegAttack},
            {"ampeg_hold_oncc", SfzTarget::AmpegHold},
            {"ampeg_holdcc", SfzTarget::AmpegHold},
            {"ampeg_decay_oncc", SfzTarget::AmpegDecay},
            {"ampeg_decaycc", SfzTarget::AmpegDecay},
            {"ampeg_sustain_oncc", SfzTarget::AmpegSustain},
            {"ampeg_sustaincc", SfzTarget::AmpegSustain},
            {"ampeg_release_oncc", SfzTarget::AmpegRelease},
            {"ampeg_releasecc", SfzTarget::AmpegRelease},
            {"volume_cc", SfzTarget::Volume},
        }};
        for (const Kind& kind : kKinds) {
            if (const auto cc = suffixNumber(name, kind.prefix); cc) {
                return std::pair{kind.target, *cc};
            }
        }
        return std::nullopt;
    }

    static SfzCcRange& ccRange(SfzRegion& region, int cc) {
        const auto found = std::ranges::find(region.ccRanges, cc, &SfzCcRange::cc);
        if (found != region.ccRanges.end()) {
            return *found;
        }
        return region.ccRanges.emplace_back(SfzCcRange{.cc = cc});
    }

    const SfzIncludeReader& include_;
    detail::SfzBudget budget_;
    SfzProgram program_;
    Level level_ = Level::Control;
    std::vector<Opcode> global_;
    std::vector<Opcode> master_;
    std::vector<Opcode> group_;
    std::vector<Opcode> region_;
    bool inRegion_ = false;
    std::string defaultPath_;
    std::unordered_map<std::string, std::string, StringHash, std::equal_to<>> defines_;
    std::vector<std::size_t> defineLengths_;
    std::size_t includeLines_ = 0;
    /// The text of each file included, by the name it was included with.
    std::unordered_map<std::string, std::string, StringHash, std::equal_to<>> included_;
    std::size_t inputBytes_ = 0;
    std::size_t expandedBytes_ = 0;
    std::size_t defineBytes_ = 0;
    /// Opcodes not played, by kind, with the regions each reaches.
    std::map<std::string, std::size_t, std::less<>> notPlayed_;
    std::map<std::string, std::string_view, std::less<>> ignored_;
    std::vector<std::string> controlNotPlayed_; ///< kinds a `<control>` wrote, in force
    std::vector<std::string> regionNotPlayed_;  ///< the region being folded's, reused
    std::vector<std::string> regionIdle_;       ///< the same, for idle kinds
    std::map<std::string, std::size_t, std::less<>> idle_;
    std::vector<NotPlayedOpcode> notPlayedOpcodes_; ///< views into the headers, reused
    std::size_t playedWhole_ = 0;
    std::set<std::string> skipped_;
};

} // namespace

void clampRegionBounds(SfzRegion& region) {
    region.loKey = core::clampMidi(region.loKey);
    region.hiKey = core::clampMidi(region.hiKey);
    region.loVel = clampWholeToInt(region.loVel, kVelocityRange);
    region.hiVel = clampWholeToInt(region.hiVel, kVelocityRange);
    region.keyCenter = core::clampMidi(region.keyCenter);
    region.tune = clampTargetValue(SfzTarget::Tune, region.tune);
    region.transpose = clampWholeToInt(region.transpose, kTransposeRange);
    region.pitchKeytrack = clampSfzValue(region.pitchKeytrack, kPitchKeytrackRange);
    region.volume = clampTargetValue(SfzTarget::Volume, region.volume);
    region.amplitude = clampTargetValue(SfzTarget::Amplitude, region.amplitude);
    region.ampVeltrack = clampSfzValue(region.ampVeltrack, kAmpVeltrackRange);
    region.ampKeytrack = clampSfzValue(region.ampKeytrack, kAmpKeytrackRange);
    region.ampKeycenter = core::clampMidi(region.ampKeycenter);
    for (auto& [velocity, gain] : region.ampVelcurve) {
        velocity = core::clampMidi(velocity);
        gain = clampSfzValue(gain, kAmpVelcurveGainRange);
    }
    if (!std::ranges::is_sorted(region.ampVelcurve)) {
        std::ranges::sort(region.ampVelcurve);
    }
    region.ampegDelay = clampTargetValue(SfzTarget::AmpegDelay, region.ampegDelay);
    region.ampegAttack = clampTargetValue(SfzTarget::AmpegAttack, region.ampegAttack);
    region.ampegHold = clampTargetValue(SfzTarget::AmpegHold, region.ampegHold);
    region.ampegDecay = clampTargetValue(SfzTarget::AmpegDecay, region.ampegDecay);
    region.ampegSustain = clampTargetValue(SfzTarget::AmpegSustain, region.ampegSustain);
    region.ampegRelease = clampTargetValue(SfzTarget::AmpegRelease, region.ampegRelease);
    region.releaseTail = clampSfzValue(region.releaseTail, kReleaseTailRange);
    region.releaseTailTime = clampSfzValue(region.releaseTailTime, kReleaseTailTimeRange);
    region.dragFollow = clampSfzValue(region.dragFollow, kDragFollowRange);
    region.pickupResonance = clampSfzValue(region.pickupResonance, kPickupResonanceRange);
    region.pickupResonanceQ = clampSfzValue(region.pickupResonanceQ, kPickupResonanceQRange);
    region.palmLoss = clampSfzValue(region.palmLoss, kPalmRange);
    region.palmDamp = clampSfzValue(region.palmDamp, kPalmRange);
    region.palmDampFrequency = clampSfzValue(region.palmDampFrequency, kPalmFrequencyRange);
    region.seqLength = clampWholeToInt(region.seqLength, kSeqRange);
    region.seqPosition = clampWholeToInt(region.seqPosition, kSeqRange);
    region.loRand = clampSfzValue(region.loRand, kLoRandRange);
    region.hiRand = clampSfzValue(region.hiRand, kHiRandRange);
    for (SfzCcRange& range : region.ccRanges) {
        range.lo = core::clampMidi(range.lo);
        range.hi = core::clampMidi(range.hi);
    }
    region.swLoKey = clampWholeToInt(region.swLoKey, kSwitchKeyRange);
    region.swHiKey = clampWholeToInt(region.swHiKey, kSwitchKeyRange);
    region.swLast = clampWholeToInt(region.swLast, kSwitchKeyRange);
    region.swDefault = clampWholeToInt(region.swDefault, kSwitchKeyRange);
    region.group = std::clamp(region.group, kGroupRange.min, kGroupRange.max);
    region.offBy = std::clamp(region.offBy, kGroupRange.min, kGroupRange.max);
    region.loopStart = std::clamp(region.loopStart, kSampleEndRange.min, kSampleEndRange.max);
    region.loopEnd = std::clamp(region.loopEnd, kSampleEndRange.min, kSampleEndRange.max);
    region.offset = std::clamp(region.offset, kSampleOffsetRange.min, kSampleOffsetRange.max);
    region.end = std::clamp(region.end, kSampleEndRange.min, kSampleEndRange.max);
    region.ampRandom = clampSfzValue(region.ampRandom, kAmpRandomRange);
    region.pitchRandom = clampSfzValue(region.pitchRandom, kPitchRandomRange);
    region.offsetRandom =
        std::clamp(region.offsetRandom, kSampleOffsetRange.min, kSampleOffsetRange.max);
    region.rtDecay = clampSfzValue(region.rtDecay, kRtDecayRange);
    for (SfzCcModulation& mod : region.ccModulations) {
        mod.depth = clampTargetDepth(mod.target, mod.depth);
    }
}

std::optional<int> sfzKey(std::string_view text) {
    text = trim(text);
    if (text.empty()) {
        return std::nullopt;
    }
    if (std::isdigit(static_cast<unsigned char>(text.front())) != 0) {
        const auto key = number<int>(text);
        if (!key || !core::isMidi(*key)) {
            return std::nullopt;
        }
        return key;
    }
    static constexpr std::array<int, 7> kSteps{9, 11, 0, 2, 4, 5, 7}; // a b c d e f g
    const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
    if (letter < 'a' || letter > 'g') {
        return std::nullopt;
    }
    int semitone = kSteps[static_cast<std::size_t>(letter - 'a')];
    text.remove_prefix(1);
    if (!text.empty() && text.front() == '#') {
        ++semitone;
        text.remove_prefix(1);
    } else if (!text.empty() && text.front() == 'b') {
        --semitone;
        text.remove_prefix(1);
    }
    const auto octave = number<int>(text);
    if (!octave || *octave < -2 || *octave > 10) {
        return std::nullopt;
    }
    const int key = (*octave + 1) * core::kSemitonesPerOctave + semitone;
    if (!core::isMidi(key)) {
        return std::nullopt;
    }
    return key;
}

namespace detail {

std::expected<SfzProgram, std::string>
parseSfzBounded(std::string_view text, const SfzIncludeReader& include, const SfzBudget& budget) {
    Parser parser(include, budget);
    if (auto parsed = parser.parse(text, 0); !parsed) {
        return std::unexpected(parsed.error());
    }
    return parser.finish();
}

std::expected<SfzReadResult, std::string> readSfzWithRoot(const std::filesystem::path& path,
                                                          const SfzBudget& budget) {
    const auto text = readRegularTextFile(path, kMaxSfzTextBytes);
    if (!text) {
        return std::unexpected(text.error());
    }
    const std::filesystem::path folder =
        path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    auto root = SfzRoot::open(folder);
    if (!root) {
        return std::unexpected(std::format("{}: {}", files::genericUtf8(path), root.error()));
    }
    auto program = parseSfzBounded(
        *text,
        [&](std::string_view name) -> std::expected<std::string, std::string> {
            auto resolved = root->resolve(name);
            if (!resolved) {
                return std::unexpected(resolved.error());
            }
            return readRegularTextFile(*resolved, kMaxSfzTextBytes);
        },
        budget);
    if (!program) {
        return std::unexpected(std::format("{}: {}", files::genericUtf8(path), program.error()));
    }
    return SfzReadResult{.program = std::move(*program), .root = std::move(*root)};
}

} // namespace detail

std::expected<SfzProgram, std::string> parseSfz(std::string_view text,
                                                const SfzIncludeReader& include) {
    return detail::parseSfzBounded(text, include, {});
}

std::expected<SfzProgram, std::string> readSfz(const std::filesystem::path& path) {
    auto result = detail::readSfzWithRoot(path);
    if (!result) {
        return std::unexpected(std::move(result.error()));
    }
    return std::move(result->program);
}

} // namespace ghostnote::audio
