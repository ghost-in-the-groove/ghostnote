// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/section_passage.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view trimView(std::string_view text) noexcept {
    while (!text.empty() && isAsciiSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isAsciiSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

std::string buildExplanation(std::size_t boundaryMeasure, std::size_t effectiveEndMeasure,
                             std::string_view existingBoundaryName,
                             const std::vector<SectionSpan>& interiorBoundaries) {
    // User-facing measure numbers are 1-based.
    const std::size_t start1 = boundaryMeasure + 1;
    const std::size_t end1 = effectiveEndMeasure + 1;
    std::string text = "Starts at measure " + std::to_string(start1) +
                       " and continues through measure " + std::to_string(end1);
    if (!existingBoundaryName.empty()) {
        text += " (replaces existing section '" + std::string(existingBoundaryName) + "')";
    }
    if (!interiorBoundaries.empty()) {
        text += "; existing section";
        if (interiorBoundaries.size() > 1) {
            text += "s";
        }
        text += " inside the selection: ";
        for (std::size_t i = 0; i < interiorBoundaries.size(); ++i) {
            if (i > 0) {
                text += ", ";
            }
            text += "'" + interiorBoundaries[i].name + "' (m." +
                    std::to_string(interiorBoundaries[i].startMeasure + 1) + ")";
        }
    }
    text.push_back('.');
    return text;
}

} // namespace

std::vector<SectionSpan> songSectionSpans(const Song& song) {
    std::vector<SectionSpan> spans;
    const std::size_t count = song.measureCount();
    for (std::size_t m = 0; m < count; ++m) {
        const std::string& label = song.measureHeader(m).section;
        if (!label.empty()) {
            if (!spans.empty()) {
                spans.back().endMeasure = m - 1;
            }
            SectionSpan span;
            span.name = label;
            span.startMeasure = m;
            span.endMeasure = count - 1;
            spans.push_back(std::move(span));
        }
    }
    return spans;
}

SectionPassagePreview previewSectionFromSelection(const Song& song,
                                                  std::size_t firstSelectedMeasure,
                                                  std::size_t lastSelectedMeasure) {
    SectionPassagePreview preview;
    const std::size_t count = song.measureCount();
    if (count == 0) {
        preview.explanation = "The song has no measures.";
        return preview;
    }

    const std::size_t lo = std::min(firstSelectedMeasure, lastSelectedMeasure);
    const std::size_t hi = std::max(firstSelectedMeasure, lastSelectedMeasure);
    if (lo >= count || hi >= count) {
        preview.explanation = "Selected measures are outside the song.";
        return preview;
    }

    preview.valid = true;
    preview.boundaryMeasure = lo;
    preview.selectionEndMeasure = hi;
    preview.existingBoundaryName = song.measureHeader(lo).section;
    preview.requiresReplaceConfirmation = !preview.existingBoundaryName.empty();

    std::size_t nextBoundary = count;
    for (std::size_t m = lo + 1; m < count; ++m) {
        if (!song.measureHeader(m).section.empty()) {
            nextBoundary = m;
            break;
        }
    }
    preview.effectiveEndMeasure = nextBoundary - 1;

    const std::vector<SectionSpan> allSpans = songSectionSpans(song);
    for (const SectionSpan& span : allSpans) {
        if (span.startMeasure > lo && span.startMeasure <= hi) {
            preview.interiorBoundaries.push_back(span);
        }
    }

    preview.explanation =
        buildExplanation(preview.boundaryMeasure, preview.effectiveEndMeasure,
                         preview.existingBoundaryName, preview.interiorBoundaries);
    return preview;
}

SectionPassageResult planSectionFromSelection(const Song& song, std::size_t firstSelectedMeasure,
                                              std::size_t lastSelectedMeasure,
                                              std::string_view newName, bool confirmReplace) {
    SectionPassageResult result;
    result.preview = previewSectionFromSelection(song, firstSelectedMeasure, lastSelectedMeasure);
    if (!result.preview.valid) {
        result.status = SectionPassageStatus::OutOfRange;
        result.message = result.preview.explanation;
        return result;
    }

    const std::string_view trimmed = trimView(newName);
    if (trimmed.empty()) {
        result.status = SectionPassageStatus::EmptyName;
        result.message = "Enter a name for the section.";
        return result;
    }

    if (result.preview.existingBoundaryName == trimmed) {
        result.status = SectionPassageStatus::Unchanged;
        result.message = "Measure " + std::to_string(result.preview.boundaryMeasure + 1) +
                         " is already named '" + std::string(trimmed) + "'.";
        return result;
    }

    if (result.preview.requiresReplaceConfirmation && !confirmReplace) {
        result.status = SectionPassageStatus::ConfirmationRequired;
        result.message = "Measure " + std::to_string(result.preview.boundaryMeasure + 1) +
                         " already starts section '" + result.preview.existingBoundaryName +
                         "'. Confirm before replacing it with '" + std::string(trimmed) + "'.";
        return result;
    }

    result.command = changeSection(song, result.preview.boundaryMeasure, std::string(trimmed));
    result.status =
        result.command ? SectionPassageStatus::Applied : SectionPassageStatus::Unchanged;
    result.message = "Named section '" + std::string(trimmed) + "' starting at measure " +
                     std::to_string(result.preview.boundaryMeasure + 1) + ".";
    return result;
}

} // namespace ghostnote::core
