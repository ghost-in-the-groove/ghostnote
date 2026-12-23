// SPDX-License-Identifier: AGPL-3.0-or-later
// Guitar Pro 7-8 recording track, embedded assets, and sync points import (ADR-0385).
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/gp_recording.hpp>

#include "archive.hpp"
#include "gp_recording_reader.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "key_index.hpp"
#include "utf8.hpp"
#include "warnings.hpp"
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

constexpr std::string_view kFormat = "Guitar Pro";
constexpr double kDefaultVolume = 0.8;
constexpr double kMaxVolume = 2.0;
constexpr std::size_t kChannelStripVolumeIndex = 12;
constexpr std::size_t kMaxAssets = 4096;
constexpr std::size_t kMaxSyncPoints = 250'000;
constexpr std::size_t kMaxSafeFilenameBytes = 200;

struct AssetRecord {
    std::string id{};
    std::string originalFilePath{};
    std::string originalFileSha1{};
    std::string embeddedFilePath{};
    std::string embeddedFileStoredPath{};
};

std::string_view textOf(pugi::xml_node node) {
    return node.text().get();
}

std::string_view trimmedView(std::string_view text) noexcept {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string cleanText(pugi::xml_node node) {
    std::string value(trimmedView(textOf(node)));
    detail::sanitizeUtf8InPlace(value);
    return value;
}

std::optional<int> intOf(std::string_view text) noexcept {
    const std::string_view clean = trimmedView(text);
    if (clean.empty()) {
        return std::nullopt;
    }
    int value = 0;
    const auto [end, error] = std::from_chars(clean.data(), clean.data() + clean.size(), value);
    if (error != std::errc{} || end != clean.data() + clean.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<double> doubleOf(std::string_view text) {
    const std::string_view clean = trimmedView(text);
    if (clean.empty()) {
        return std::nullopt;
    }
    // Reject hex-float syntax so only standard decimal/scientific numbers parse.
    if (clean.starts_with("0x") || clean.starts_with("0X") || clean.starts_with("-0x") ||
        clean.starts_with("-0X") || clean.starts_with("+0x") || clean.starts_with("+0X")) {
        return std::nullopt;
    }
    const std::string copy(clean);
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    if (end != copy.c_str() + copy.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value == 0.0 ? 0.0 : value;
}

bool asciiEqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        auto lower = [](unsigned char ch) noexcept -> unsigned char {
            return ch >= 'A' && ch <= 'Z' ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
        };
        if (lower(static_cast<unsigned char>(a[i])) != lower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::optional<bool> boolOf(std::string_view text) noexcept {
    const std::string_view clean = trimmedView(text);
    if (clean.empty()) {
        return std::nullopt;
    }
    if (clean == "1" || asciiEqualsIgnoreCase(clean, "true") ||
        asciiEqualsIgnoreCase(clean, "yes")) {
        return true;
    }
    if (clean == "0" || asciiEqualsIgnoreCase(clean, "false") ||
        asciiEqualsIgnoreCase(clean, "no")) {
        return false;
    }
    return std::nullopt;
}

std::pair<bool, std::optional<double>> channelStripVolumeAt(std::string_view parameters,
                                                            std::size_t targetIndex) {
    std::size_t at = 0;
    std::size_t index = 0;
    while (at < parameters.size()) {
        const auto start = parameters.find_first_not_of(" \t\r\n", at);
        if (start == std::string_view::npos) {
            break;
        }
        auto end = parameters.find_first_of(" \t\r\n", start);
        end = end == std::string_view::npos ? parameters.size() : end;
        if (index == targetIndex) {
            const std::optional<double> parsed = doubleOf(parameters.substr(start, end - start));
            return {true, parsed};
        }
        ++index;
        at = end;
    }
    return {false, std::nullopt};
}

bool isAsciiAlpha(unsigned char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool isControlOrNul(unsigned char ch) noexcept {
    return ch < 0x20U || ch == 0x7FU;
}

bool isWindowsForbiddenFilenameChar(unsigned char ch) noexcept {
    switch (ch) {
    case '<':
    case '>':
    case ':':
    case '"':
    case '/':
    case '\\':
    case '|':
    case '?':
    case '*':
        return true;
    default:
        return false;
    }
}

bool isWindowsReservedStem(std::string_view stem) noexcept {
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) {
        stem.remove_suffix(1);
    }
    if (stem.empty()) {
        return false;
    }
    constexpr std::array<std::string_view, 26> kReserved{
        "CON",  "PRN",  "AUX",  "NUL",  "CONIN$", "CONOUT$", "COM0", "COM1", "COM2",
        "COM3", "COM4", "COM5", "COM6", "COM7",   "COM8",    "COM9", "LPT0", "LPT1",
        "LPT2", "LPT3", "LPT4", "LPT5", "LPT6",   "LPT7",    "LPT8", "LPT9"};
    return std::ranges::any_of(
        kReserved, [stem](std::string_view name) { return asciiEqualsIgnoreCase(stem, name); });
}

/// Validates and normalizes a zip-relative asset path. Rejects NUL bytes, control
/// characters, invalid UTF-8, drive letters, colons, leading/trailing separators,
/// and any `..` traversal segment.
std::optional<std::string> normalizeArchiveAssetPath(std::string_view rawPath, bool& sawUnsafe) {
    const std::string_view clean = trimmedView(rawPath);
    if (clean.empty()) {
        return std::nullopt;
    }
    for (const char ch : clean) {
        const auto byte = static_cast<unsigned char>(ch);
        if (isControlOrNul(byte) || byte == ':') {
            sawUnsafe = true;
            return std::nullopt;
        }
    }
    if (!detail::isValidUtf8(clean)) {
        sawUnsafe = true;
        return std::nullopt;
    }
    if (clean.front() == '/' || clean.front() == '\\' || clean.back() == '/' ||
        clean.back() == '\\') {
        sawUnsafe = true;
        return std::nullopt;
    }
    std::string normalized;
    normalized.reserve(clean.size());
    std::size_t pos = 0;
    while (pos < clean.size()) {
        const std::size_t sep = clean.find_first_of("/\\", pos);
        const std::string_view segment =
            sep == std::string_view::npos ? clean.substr(pos) : clean.substr(pos, sep - pos);
        pos = sep == std::string_view::npos ? clean.size() : sep + 1;
        if (segment == "..") {
            sawUnsafe = true;
            return std::nullopt;
        }
        if (segment.empty() || segment == ".") {
            continue;
        }
        if (!normalized.empty()) {
            normalized.push_back('/');
        }
        normalized.append(segment);
    }
    if (normalized.empty()) {
        sawUnsafe = true;
        return std::nullopt;
    }
    return normalized;
}

std::string sanitizeUtf8DroppingControl(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size();) {
        const auto byte = static_cast<unsigned char>(input[i]);
        if (byte < 0x80U) {
            if (!isControlOrNul(byte)) {
                out.push_back(input[i]);
            }
            ++i;
            continue;
        }
        const std::size_t len = detail::utf8SequenceLength(input, i);
        if (len == 0) {
            out.push_back('_');
            ++i;
            continue;
        }
        out.append(input, i, len);
        i += len;
    }
    return out;
}

std::size_t utf8FloorBoundary(std::string_view text, std::size_t maxBytes) noexcept {
    if (text.size() <= maxBytes) {
        return text.size();
    }
    std::size_t pos = maxBytes;
    while (pos > 0 && (static_cast<unsigned char>(text[pos]) & 0xC0U) == 0x80U) {
        --pos;
    }
    return pos;
}

double parseBackingTrackVolume(pugi::xml_node backingTrack, detail::Warnings& warnings,
                               bool& hasExplicitVolume) {
    pugi::xml_node strip = backingTrack.child("ChannelStrip");
    if (!strip) {
        strip = backingTrack.child("RSE").child("ChannelStrip");
    }
    if (!strip) {
        return kDefaultVolume;
    }

    double volume = kDefaultVolume;
    const pugi::xml_node paramsNode = strip.child("Parameters");
    if (paramsNode && !trimmedView(textOf(paramsNode)).empty()) {
        const auto [foundIndex, parsed] =
            channelStripVolumeAt(textOf(paramsNode), kChannelStripVolumeIndex);
        if (foundIndex) {
            if (parsed) {
                volume = *parsed;
                hasExplicitVolume = true;
            } else {
                warnings.add({}, "invalid backing track volume ignored");
            }
        }
    }

    const std::string_view bypassed = textOf(strip.child("ByPassedAutomations"));
    const bool volumeBypassed = bypassed.find("DSPParam_12") != std::string_view::npos;
    if (!volumeBypassed) {
        for (const pugi::xml_node automation : strip.child("Automations").children("Automation")) {
            if (trimmedView(textOf(automation.child("Type"))) != "DSPParam_12") {
                continue;
            }
            const std::optional<int> bar = intOf(textOf(automation.child("Bar")));
            const std::string_view posText = trimmedView(textOf(automation.child("Position")));
            const std::optional<double> pos =
                posText.empty() ? std::optional(0.0) : doubleOf(posText);
            if ((!automation.child("Bar") || (bar && *bar == 0)) && pos && *pos == 0.0) {
                const std::optional<double> autoVol = doubleOf(textOf(automation.child("Value")));
                if (autoVol) {
                    volume = *autoVol;
                    hasExplicitVolume = true;
                } else if (!trimmedView(textOf(automation.child("Value"))).empty()) {
                    warnings.add({}, "invalid backing track volume ignored");
                }
            }
        }
    }
    return std::clamp(volume, 0.0, kMaxVolume);
}

pugi::xml_node syncField(pugi::xml_node syncValue, pugi::xml_node value, pugi::xml_node automation,
                         const char* name) {
    if (const pugi::xml_node node = syncValue.child(name)) {
        return node;
    }
    if (const pugi::xml_node node = value.child(name)) {
        return node;
    }
    return automation.child(name);
}

std::optional<double> parseNonNegativeTempo(pugi::xml_node node) {
    if (!node || trimmedView(textOf(node)).empty()) {
        return 0.0;
    }
    const std::optional<double> parsed = doubleOf(textOf(node));
    if (!parsed || *parsed < 0.0) {
        return 0.0;
    }
    return *parsed;
}

std::vector<GpSyncPoint> parseSyncPoints(pugi::xml_node root, double referenceFrameRateHz,
                                         detail::Warnings& warnings) {
    std::vector<GpSyncPoint> points;
    std::size_t rawCount = 0;

    for (const pugi::xml_node automation :
         root.child("MasterTrack").child("Automations").children("Automation")) {
        if (trimmedView(textOf(automation.child("Type"))) != "SyncPoint") {
            continue;
        }
        ++rawCount;
        detail::checkLimit(kFormat, "sync points", rawCount, kMaxSyncPoints);

        const pugi::xml_node value = automation.child("Value");
        const pugi::xml_node syncValue =
            value.child("SyncPointValue") ? value.child("SyncPointValue") : value;

        // Bar index from <Automation><Bar>, falling back to <BarIndex> or <Value><Bar>.
        int rawBar = 0;
        pugi::xml_node barNode = automation.child("Bar");
        if (!barNode || trimmedView(textOf(barNode)).empty()) {
            barNode = syncField(syncValue, value, automation, "BarIndex");
        }
        if (!barNode || trimmedView(textOf(barNode)).empty()) {
            barNode = syncField(syncValue, value, automation, "Bar");
        }
        if (barNode && !trimmedView(textOf(barNode)).empty()) {
            const std::optional<int> parsedBar = intOf(textOf(barNode));
            if (!parsedBar || *parsedBar < 0 ||
                static_cast<std::size_t>(*parsedBar) > detail::kDefaultImportBudget.maxMeasures) {
                warnings.add({}, "invalid or negative sync point dropped");
                continue;
            }
            rawBar = *parsedBar;
        }

        // Optional <Position> fraction in [0, 1).
        double position = 0.0;
        pugi::xml_node posNode = automation.child("Position");
        if (!posNode || trimmedView(textOf(posNode)).empty()) {
            posNode = syncField(syncValue, value, automation, "Position");
        }
        if (posNode && !trimmedView(textOf(posNode)).empty()) {
            const std::optional<double> parsedPos = doubleOf(textOf(posNode));
            if (!parsedPos || *parsedPos < 0.0 || *parsedPos >= 1.0) {
                warnings.add({}, "invalid or negative sync point dropped");
                continue;
            }
            position = *parsedPos;
        }

        // Optional <BarOccurrence>.
        int barOccurrence = 0;
        if (const pugi::xml_node occNode = syncField(syncValue, value, automation, "BarOccurrence");
            occNode && !trimmedView(textOf(occNode)).empty()) {
            const std::optional<int> parsedOcc = intOf(textOf(occNode));
            if (!parsedOcc || *parsedOcc < 0) {
                warnings.add({}, "invalid or negative sync point dropped");
                continue;
            }
            barOccurrence = *parsedOcc;
        }

        // Recording offset from <Seconds>, <MillisecondOffset>, or <FrameOffset>.
        std::optional<double> recordingSeconds;
        if (const pugi::xml_node secNode = syncField(syncValue, value, automation, "Seconds");
            secNode && !trimmedView(textOf(secNode)).empty()) {
            recordingSeconds = doubleOf(textOf(secNode));
        } else if (const pugi::xml_node msNode =
                       syncField(syncValue, value, automation, "MillisecondOffset");
                   msNode && !trimmedView(textOf(msNode)).empty()) {
            if (const std::optional<double> ms = doubleOf(textOf(msNode))) {
                const double seconds = *ms / 1000.0;
                if (std::isfinite(seconds)) {
                    recordingSeconds = seconds == 0.0 ? 0.0 : seconds;
                }
            }
        } else if (const pugi::xml_node frameNode =
                       syncField(syncValue, value, automation, "FrameOffset");
                   frameNode && !trimmedView(textOf(frameNode)).empty()) {
            if (const std::optional<double> frames = doubleOf(textOf(frameNode))) {
                const double seconds = *frames / referenceFrameRateHz;
                if (std::isfinite(seconds)) {
                    recordingSeconds = seconds == 0.0 ? 0.0 : seconds;
                }
            }
        }

        if (!recordingSeconds || !std::isfinite(*recordingSeconds) || *recordingSeconds < 0.0) {
            warnings.add({}, "invalid or negative sync point dropped");
            continue;
        }

        const double modifiedTempo =
            parseNonNegativeTempo(syncField(syncValue, value, automation, "ModifiedTempo"))
                .value_or(0.0);
        const double originalTempo =
            parseNonNegativeTempo(syncField(syncValue, value, automation, "OriginalTempo"))
                .value_or(0.0);

        points.push_back(GpSyncPoint{
            .measure = static_cast<std::size_t>(rawBar),
            .position = position,
            .barOccurrence = barOccurrence,
            .recordingSeconds = *recordingSeconds,
            .modifiedTempo = modifiedTempo,
            .originalTempo = originalTempo,
        });
    }

    std::ranges::stable_sort(points, [](const GpSyncPoint& a, const GpSyncPoint& b) {
        return std::tie(a.measure, a.position, a.barOccurrence) <
               std::tie(b.measure, b.position, b.barOccurrence);
    });

    std::size_t uniqueCount = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (uniqueCount > 0 && points[uniqueCount - 1].measure == points[i].measure &&
            points[uniqueCount - 1].position == points[i].position &&
            points[uniqueCount - 1].barOccurrence == points[i].barOccurrence) {
            points[uniqueCount - 1] = points[i]; // latest duplicate wins
        } else {
            points[uniqueCount++] = points[i];
        }
    }
    points.resize(uniqueCount);
    return points;
}

std::string chooseSuggestedFilename(std::initializer_list<std::string_view> candidates) {
    std::string fallback;
    for (const std::string_view raw : candidates) {
        if (trimmedView(raw).empty()) {
            continue;
        }
        std::string sanitized = sanitizeRecordingFilename(raw);
        if (sanitized == "recording.audio") {
            continue;
        }
        if (sanitized.find('.') != std::string::npos) {
            return sanitized;
        }
        if (fallback.empty()) {
            fallback = std::move(sanitized);
        }
    }
    return fallback.empty() ? std::string("recording.audio") : fallback;
}

std::optional<std::string> findZipCandidate(const std::string& normalizedPath,
                                            const std::vector<std::string>& archiveNames,
                                            const detail::KeyIndex& archiveIndex) {
    auto contains = [&](std::string_view candidate) {
        return archiveIndex.find(
                   archiveNames.size(), [&] { return detail::hashText(candidate); },
                   [&](std::size_t i) { return archiveNames[i] == candidate; }) !=
               detail::KeyIndex::kNotFound;
    };
    if (contains(normalizedPath)) {
        return normalizedPath;
    }
    if (!normalizedPath.starts_with("Content/")) {
        std::string prefixed = "Content/" + normalizedPath;
        if (contains(prefixed)) {
            return prefixed;
        }
    }
    return std::nullopt;
}

std::optional<GpRecordingInfo>
readRecordingRoot(pugi::xml_node root, const GpRecordingOptions& options, detail::ZipReader* zip) {
    detail::Warnings warnings;

    // 1. Parse <Assets> and index by id.
    std::vector<AssetRecord> assets;
    detail::KeyIndex assetIndex;
    for (const pugi::xml_node assetNode : root.child("Assets").children("Asset")) {
        detail::checkLimit(kFormat, "assets", assets.size() + 1, kMaxAssets);
        std::string id(trimmedView(assetNode.attribute("id").value()));
        detail::sanitizeUtf8InPlace(id);
        AssetRecord record{
            .id = std::move(id),
            .originalFilePath = cleanText(assetNode.child("OriginalFilePath")),
            .originalFileSha1 = cleanText(assetNode.child("OriginalFileSha1")),
            .embeddedFilePath = cleanText(assetNode.child("EmbeddedFilePath")),
            .embeddedFileStoredPath = cleanText(assetNode.child("EmbeddedFileStoredPath")),
        };
        if (record.originalFileSha1.empty()) {
            record.originalFileSha1 = cleanText(assetNode.child("OriginalFileSHA1"));
        }
        if (!record.id.empty()) {
            const std::size_t existing = assetIndex.find(
                assets.size(), [&] { return detail::hashText(record.id); },
                [&](std::size_t i) { return assets[i].id == record.id; });
            if (existing != detail::KeyIndex::kNotFound) {
                assets[existing] = std::move(record);
                continue;
            }
        }
        assets.push_back(std::move(record));
        assetIndex.record(assets.size(),
                          [&](std::size_t i) { return detail::hashText(assets[i].id); });
    }

    // 2. Parse <BackingTrack>.
    pugi::xml_node backingTrack = root.child("BackingTrack");
    if (!backingTrack) {
        backingTrack = root.child("MasterTrack").child("BackingTrack");
    }

    GpRecordingInfo info;
    std::string assetId;
    std::string directEmbeddedPath;
    std::string directStoredPath;
    bool hasExplicitVolume = false;
    bool enabledElementPresent = false;

    if (backingTrack) {
        info.name = cleanText(backingTrack.child("Name"));
        info.originalFilePath = cleanText(backingTrack.child("OriginalFilePath"));
        info.originalFileSha1 = cleanText(backingTrack.child("OriginalFileSha1"));
        if (info.originalFileSha1.empty()) {
            info.originalFileSha1 = cleanText(backingTrack.child("OriginalFileSHA1"));
        }
        info.source = cleanText(backingTrack.child("Source"));
        assetId = cleanText(backingTrack.child("AssetId"));
        directEmbeddedPath = cleanText(backingTrack.child("EmbeddedFilePath"));
        directStoredPath = cleanText(backingTrack.child("EmbeddedFileStoredPath"));

        if (const pugi::xml_node enabledNode = backingTrack.child("Enabled");
            enabledNode && !trimmedView(textOf(enabledNode)).empty()) {
            enabledElementPresent = true;
            if (const std::optional<bool> parsedEnabled = boolOf(textOf(enabledNode))) {
                info.enabled = *parsedEnabled;
            } else {
                warnings.add({}, "invalid backing track enabled flag ignored");
            }
        }

        const std::string_view playbackState =
            trimmedView(textOf(backingTrack.child("PlaybackState")));
        info.muted = playbackState == "Mute";
        info.solo = playbackState == "Solo";

        if (const pugi::xml_node padNode = backingTrack.child("FramePadding");
            padNode && !trimmedView(textOf(padNode)).empty()) {
            if (const std::optional<double> frames = doubleOf(textOf(padNode))) {
                const double seconds = *frames / options.referenceFrameRateHz;
                if (std::isfinite(seconds)) {
                    info.framePaddingSeconds = seconds == 0.0 ? 0.0 : seconds;
                } else {
                    warnings.add({}, "invalid backing track frame padding ignored");
                }
            } else {
                warnings.add({}, "invalid backing track frame padding ignored");
            }
        }

        info.volume = parseBackingTrackVolume(backingTrack, warnings, hasExplicitVolume);
    }

    // 3. Parse <MasterTrack><Automations> SyncPoints.
    info.syncPoints = parseSyncPoints(root, options.referenceFrameRateHz, warnings);

    const bool hasBackingTrackData =
        backingTrack &&
        (!info.name.empty() || !info.originalFilePath.empty() || !info.originalFileSha1.empty() ||
         !info.source.empty() || !directEmbeddedPath.empty() || !directStoredPath.empty() ||
         (!assetId.empty() && assetId != "-1") || info.muted || info.solo || hasExplicitVolume ||
         info.framePaddingSeconds != 0.0 || (enabledElementPresent && info.enabled));

    if (!hasBackingTrackData && assets.empty() && info.syncPoints.empty()) {
        return std::nullopt;
    }

    // 4. Link asset metadata.
    const AssetRecord* linkedAsset = nullptr;
    if (!assetId.empty() && assetId != "-1") {
        const std::size_t found = assetIndex.find(
            assets.size(), [&] { return detail::hashText(assetId); },
            [&](std::size_t i) { return assets[i].id == assetId; });
        if (found != detail::KeyIndex::kNotFound) {
            linkedAsset = &assets[found];
        } else {
            warnings.add({}, "referenced backing track asset missing");
        }
    } else if (assetId.empty()) {
        if (assets.size() == 1) {
            linkedAsset = &assets[0];
        } else if (assets.size() > 1) {
            warnings.add({}, "multiple assets without AssetId ignored");
        }
    }

    if (linkedAsset != nullptr) {
        if (info.originalFilePath.empty()) {
            info.originalFilePath = linkedAsset->originalFilePath;
        }
        if (info.originalFileSha1.empty()) {
            info.originalFileSha1 = linkedAsset->originalFileSha1;
        }
    }

    // 5. Resolve archive asset path and optionally inflate bounded audio bytes.
    std::vector<std::string_view> rawArchiveCandidates;
    if (linkedAsset != nullptr) {
        if (!linkedAsset->embeddedFileStoredPath.empty()) {
            rawArchiveCandidates.push_back(linkedAsset->embeddedFileStoredPath);
        }
        if (!linkedAsset->embeddedFilePath.empty()) {
            rawArchiveCandidates.push_back(linkedAsset->embeddedFilePath);
        }
    }
    if (!directStoredPath.empty()) {
        rawArchiveCandidates.push_back(directStoredPath);
    }
    if (!directEmbeddedPath.empty()) {
        rawArchiveCandidates.push_back(directEmbeddedPath);
    }

    std::vector<std::string> archiveNames;
    detail::KeyIndex archiveIndex;
    if (zip != nullptr && !rawArchiveCandidates.empty()) {
        archiveNames = zip->names();
        archiveIndex.build(archiveNames.size(),
                           [&](std::size_t i) { return detail::hashText(archiveNames[i]); });
    }

    bool sawUnsafePath = false;
    bool sawSafeArchiveCandidate = false;
    for (const std::string_view rawCandidate : rawArchiveCandidates) {
        const std::optional<std::string> normalized =
            normalizeArchiveAssetPath(rawCandidate, sawUnsafePath);
        if (!normalized) {
            continue;
        }
        sawSafeArchiveCandidate = true;
        if (zip == nullptr) {
            if (info.embeddedArchivePath.empty()) {
                info.embeddedArchivePath = *normalized;
            }
            continue;
        }
        const std::optional<std::string> matched =
            findZipCandidate(*normalized, archiveNames, archiveIndex);
        if (!matched) {
            continue;
        }
        info.embeddedArchivePath = *matched;
        if (options.loadEmbeddedAudio) {
            std::optional<std::string> payload = zip->entry(*matched, options.maxAssetBytes);
            if (payload) {
                info.embeddedAudioBytes.assign(
                    reinterpret_cast<const std::uint8_t*>(payload->data()),
                    reinterpret_cast<const std::uint8_t*>(payload->data()) + payload->size());
                if (info.embeddedAudioBytes.empty()) {
                    warnings.add({}, "embedded backing track audio is empty");
                }
            }
        }
        break;
    }

    if (sawUnsafePath) {
        warnings.add({}, "unsafe embedded backing track path ignored");
    }
    if (zip != nullptr && sawSafeArchiveCandidate && info.embeddedArchivePath.empty()) {
        warnings.add({}, "embedded backing track asset missing from archive");
    }

    auto safeIfValidArchive = [](std::string_view raw) -> std::string_view {
        bool ignored = false;
        return normalizeArchiveAssetPath(raw, ignored).has_value() ? raw : std::string_view{};
    };
    info.suggestedFilename = chooseSuggestedFilename({
        linkedAsset != nullptr ? safeIfValidArchive(linkedAsset->embeddedFilePath)
                               : std::string_view{},
        safeIfValidArchive(directEmbeddedPath),
        std::string_view(info.originalFilePath),
        std::string_view(info.embeddedArchivePath),
        linkedAsset != nullptr ? safeIfValidArchive(linkedAsset->embeddedFileStoredPath)
                               : std::string_view{},
        safeIfValidArchive(directStoredPath),
        linkedAsset != nullptr ? std::string_view(linkedAsset->embeddedFilePath)
                               : std::string_view{},
        std::string_view(directEmbeddedPath),
        std::string_view(info.name),
    });

    info.warnings = warnings.losses();
    return info;
}

std::expected<std::optional<GpRecordingInfo>, FormatError>
parseGpifRecording(std::string& mutableXml, const GpRecordingOptions& options,
                   detail::ZipReader* zip) {
    if (!std::isfinite(options.referenceFrameRateHz) || options.referenceFrameRateHz <= 0.0) {
        return std::unexpected(
            FormatError{"Guitar Pro: reference frame rate must be finite and positive"});
    }

    pugi::xml_document document;
    const pugi::xml_parse_result parsed = document.load_buffer_inplace(
        mutableXml.data(), mutableXml.size(), pugi::parse_default | pugi::parse_embed_pcdata);
    if (!parsed) {
        return std::unexpected(FormatError{std::format("Guitar Pro: damaged score: {} at byte {}",
                                                       parsed.description(), parsed.offset)});
    }
    const pugi::xml_node root = document.child("GPIF");
    if (!root) {
        return std::unexpected(FormatError{"Guitar Pro: the score has no <GPIF> element"});
    }

    return readRecordingRoot(root, options, zip);
}

std::expected<std::optional<GpRecordingInfo>, FormatError>
readGpRecordingArchive(std::span<const std::uint8_t> gpBytes, const GpRecordingOptions& options) {
    if (!std::isfinite(options.referenceFrameRateHz) || options.referenceFrameRateHz <= 0.0) {
        return std::unexpected(
            FormatError{"Guitar Pro: reference frame rate must be finite and positive"});
    }
    if (!detail::looksLikeZip(gpBytes)) {
        return std::unexpected(FormatError{"Guitar Pro: not a Guitar Pro 7-8 (.gp) zip archive"});
    }
    detail::ZipReader zip(gpBytes, options.maxArchiveBytes);
    if (!zip.ok()) {
        return std::unexpected(FormatError{"Guitar Pro: damaged zip archive"});
    }
    const std::size_t scoreLimit =
        std::min(detail::kDefaultImportBudget.maxEntryBytes, options.maxArchiveBytes);
    std::optional<std::string> score = zip.entry("Content/score.gpif", scoreLimit);
    if (!score) {
        return std::unexpected(
            FormatError{"Guitar Pro: no Content/score.gpif in the archive (not a Guitar Pro 7 "
                        "or 8 file)"});
    }
    return parseGpifRecording(*score, options, &zip);
}

} // namespace

std::expected<std::optional<GpRecordingInfo>, FormatError>
detail::readGpRecordingMetadata(pugi::xml_node root, ZipReader& zip) {
    try {
        return readRecordingRoot(root, {.loadEmbeddedAudio = false}, &zip);
    } catch (...) {
        return std::unexpected(detail::caughtFormatError(kFormat));
    }
}

std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecording(std::span<const std::uint8_t> gpBytes, const GpRecordingOptions& options) {
    try {
        return readGpRecordingArchive(gpBytes, options);
    } catch (...) {
        return std::unexpected(detail::caughtFormatError(kFormat));
    }
}

std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecordingFile(const std::filesystem::path& path, const GpRecordingOptions& options) {
    const std::size_t fileLimit =
        std::min(detail::kDefaultImportBudget.maxArchiveBytes,
                 std::max(detail::kDefaultImportBudget.maxFileBytes, options.maxArchiveBytes));
    return detail::readFile(path, fileLimit)
        .and_then([&options](const std::vector<std::uint8_t>& bytes) {
            return importGpRecording(bytes, options);
        });
}

std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecordingFromGpif(std::string_view xml, double referenceFrameRateHz) {
    try {
        std::string buffer(xml);
        GpRecordingOptions options;
        options.loadEmbeddedAudio = false;
        options.referenceFrameRateHz = referenceFrameRateHz;
        return parseGpifRecording(buffer, options, nullptr);
    } catch (...) {
        return std::unexpected(detail::caughtFormatError(kFormat));
    }
}

std::string sanitizeRecordingFilename(std::string_view rawPathOrName) {
    std::string cleaned = sanitizeUtf8DroppingControl(rawPathOrName);
    const std::string_view trimmed = trimmedView(cleaned);
    if (trimmed.empty()) {
        return "recording.audio";
    }

    // If the input ends with a directory separator, there is no filename component.
    if (trimmed.back() == '/' || trimmed.back() == '\\') {
        return "recording.audio";
    }

    std::string_view component = trimmed;
    const std::size_t lastSep = component.find_last_of("/\\");
    if (lastSep != std::string_view::npos) {
        component = component.substr(lastSep + 1);
    } else if (component.size() >= 2 && isAsciiAlpha(static_cast<unsigned char>(component[0])) &&
               component[1] == ':') {
        component.remove_prefix(2);
    }

    component = trimmedView(component);
    if (component.empty() || component == "." || component == "..") {
        return "recording.audio";
    }

    // Replace Windows-forbidden characters and collapse consecutive dots so ".."
    // never survives inside a filename.
    std::string safe;
    safe.reserve(component.size());
    bool previousDot = false;
    for (const char ch : component) {
        const auto byte = static_cast<unsigned char>(ch);
        const char outChar = isWindowsForbiddenFilenameChar(byte) ? '_' : ch;
        if (outChar == '.') {
            if (previousDot) {
                continue;
            }
            previousDot = true;
        } else {
            previousDot = false;
        }
        safe.push_back(outChar);
    }

    while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) {
        safe.pop_back();
    }

    bool hadLeadingDot = false;
    while (!safe.empty() && (safe.front() == ' ' || safe.front() == '.')) {
        if (safe.front() == '.') {
            hadLeadingDot = true;
        }
        safe.erase(safe.begin());
    }

    if (safe.empty() || safe == "." || safe == "..") {
        return "recording.audio";
    }
    // Reject pure hidden dotfile names such as ".mp3" or ".bashrc" with no stem.
    if (hadLeadingDot && safe.find('.') == std::string::npos) {
        return "recording.audio";
    }

    // Enforce bounded length while preserving a clean extension.
    if (safe.size() > kMaxSafeFilenameBytes) {
        const std::size_t dotPos = safe.rfind('.');
        std::string ext;
        if (dotPos != std::string::npos && dotPos > 0 && safe.size() - dotPos <= 32) {
            ext = safe.substr(dotPos);
        }
        const std::size_t stemBudget =
            kMaxSafeFilenameBytes > ext.size() ? kMaxSafeFilenameBytes - ext.size() : 1U;
        const std::size_t cut = utf8FloorBoundary(safe, stemBudget);
        safe.resize(cut);
        while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) {
            safe.pop_back();
        }
        if (safe.empty()) {
            return "recording.audio";
        }
        safe.append(ext);
    }

    const std::size_t firstDot = safe.find('.');
    const std::string_view stem = std::string_view(safe).substr(0, firstDot);
    if (stem.empty()) {
        return "recording.audio";
    }
    if (isWindowsReservedStem(stem)) {
        safe.insert(safe.begin(), '_');
    }

    return safe;
}

std::expected<std::filesystem::path, FormatError>
writeGpRecordingAudioFile(const GpRecordingInfo& info, const std::filesystem::path& directory) {
    try {
        if (info.embeddedAudioBytes.empty()) {
            return std::unexpected(FormatError{"Guitar Pro: no embedded audio bytes to write"});
        }
        if (directory.empty() ||
            directory.native().find(static_cast<std::filesystem::path::value_type>(0)) !=
                std::filesystem::path::string_type::npos) {
            return std::unexpected(FormatError{"Guitar Pro: invalid target directory"});
        }

        std::error_code ec;
        const auto dirStatus = std::filesystem::status(directory, ec);
        if (ec || !std::filesystem::exists(dirStatus) ||
            !std::filesystem::is_directory(dirStatus)) {
            return std::unexpected(
                FormatError{"Guitar Pro: target directory does not exist or is not a directory"});
        }

        const std::string_view rawCandidate =
            !info.suggestedFilename.empty()
                ? std::string_view(info.suggestedFilename)
                : (!info.embeddedArchivePath.empty()
                       ? std::string_view(info.embeddedArchivePath)
                       : (!info.originalFilePath.empty() ? std::string_view(info.originalFilePath)
                                                         : std::string_view(info.name)));
        const std::string safeName = sanitizeRecordingFilename(rawCandidate);
        const std::filesystem::path safeLeaf = files::pathFromUtf8(safeName);
        if (safeLeaf.empty() || safeLeaf.is_absolute() || safeLeaf.has_root_path() ||
            safeLeaf.has_parent_path() || safeLeaf.filename() != safeLeaf) {
            return std::unexpected(FormatError{"Guitar Pro: unsafe target recording filename"});
        }

        const std::filesystem::path targetPath = directory / safeLeaf;
        std::error_code linkEc;
        const auto targetLinkStatus = std::filesystem::symlink_status(targetPath, linkEc);
        if (linkEc && linkEc != std::errc::no_such_file_or_directory) {
            return std::unexpected(FormatError{"Guitar Pro: cannot inspect target path"});
        }
        if (std::filesystem::is_symlink(targetLinkStatus) ||
            (std::filesystem::exists(targetLinkStatus) &&
             !std::filesystem::is_regular_file(targetLinkStatus))) {
            return std::unexpected(
                FormatError{"Guitar Pro: target path is a symlink or non-regular file"});
        }

        const std::filesystem::path canonicalDir = std::filesystem::weakly_canonical(directory, ec);
        std::error_code targetEc;
        const std::filesystem::path canonicalTarget =
            std::filesystem::weakly_canonical(targetPath, targetEc);
        if (ec || targetEc || canonicalTarget.parent_path() != canonicalDir) {
            return std::unexpected(FormatError{"Guitar Pro: target path escapes target directory"});
        }

        const std::string_view bytesView(
            reinterpret_cast<const char*>(info.embeddedAudioBytes.data()),
            info.embeddedAudioBytes.size());
        detail::writeFileAtomically(targetPath, bytesView);
        return targetPath;
    } catch (...) {
        return std::unexpected(detail::caughtFormatError(kFormat));
    }
}

} // namespace ghostnote::io
