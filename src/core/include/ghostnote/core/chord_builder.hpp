// SPDX-License-Identifier: AGPL-3.0-or-later
// Chord name search, structured builder state and live explorer session
// model (CH-02).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Resolution status of a user-entered chord name query.
enum class ChordQueryStatus {
    Empty,
    Resolved,
    Partial,
    UnsupportedSuffix,
    InvalidRoot,
};

template <>
struct EnumNames<ChordQueryStatus> {
    static constexpr std::array<std::string_view, 5> kNames{{
        "empty",
        "resolved",
        "partial",
        "unsupported-suffix",
        "invalid-root",
    }};
};
static_assert(namesEnd(ChordQueryStatus::InvalidRoot));

/// Editable parameters for constructing a chord from structured controls.
struct ChordBuilderState {
    ChordPitch root{Step::C, 0};
    ChordQuality quality = ChordQuality::Major;
    ChordSeventh seventh = ChordSeventh::None;
    bool hasSixth = false;
    std::vector<int> extensions{};
    std::vector<ChordInterval> addedTones{};
    std::vector<ChordInterval> alterations{};
    std::vector<int> omissions{};
    std::optional<ChordPitch> bass{};

    friend bool operator==(const ChordBuilderState&, const ChordBuilderState&) = default;
};

/// A candidate chord symbol returned for empty, partial or related queries.
struct ChordQuerySuggestion {
    std::string symbol{};
    std::string label{};
    std::string family{};
    ChordAnalysis analysis{};
};

/// Result of resolving or diagnosing a typed chord query string.
struct ChordQueryResult {
    ChordQueryStatus status = ChordQueryStatus::Empty;
    std::string rawQuery{};
    std::string normalizedQuery{};
    std::optional<ChordAnalysis> analysis{};
    std::optional<ChordBuilderState> builderState{};
    std::string message{};
    std::vector<ChordQuerySuggestion> suggestions{};
};

/// Normalizes whitespace, spoken accidentals/qualities, casing on root and slash
/// bass, and UTF-8 music glyphs into a form parseChordDescription() understands.
[[nodiscard]] std::string normalizeChordQuery(std::string_view query);

/// Converts structured builder state into a canonical ChordDescription.
[[nodiscard]] ChordDescription toChordDescription(const ChordBuilderState& state);

/// Extracts editable builder controls from a parsed ChordDescription.
[[nodiscard]] ChordBuilderState builderStateFromDescription(const ChordDescription& description);

/// Builds and analyzes a chord directly from structured builder controls.
[[nodiscard]] ChordAnalysis buildChord(const ChordBuilderState& state);

/// Searches and parses a chord name query, producing an explicit status,
/// constituent analysis/builder state when resolved, and valid suggestions.
[[nodiscard]] ChordQueryResult queryChordByName(std::string_view query,
                                                std::size_t maxSuggestions = 12);

/// Stateful editing session shared by chord explorer interfaces. Unresolved
/// queries diagnose the input without overwriting `activeSymbol()` or
/// `originalSymbol()`, while preserving access to free-text symbol editing.
class ChordExplorerSession {
public:
    ChordExplorerSession();

    /// Starts or resets an editing session for `existingSymbol` (empty for new).
    void openForSymbol(std::string_view existingSymbol = {});

    /// Updates the typed query; only resolved queries advance `activeSymbol()`.
    void setQuery(std::string_view query);

    /// Updates the structured builder controls and synchronizes the query and
    /// active symbol to the constructed chord's canonical name. Of two controls
    /// no name says together, the one that changed stays: a diminished seventh
    /// is a diminished chord's, a power chord has no sixth, seventh or extension.
    void setBuilderState(const ChordBuilderState& state);

    /// Switches whether free-text mode is active for non-standard symbols.
    void setFreeTextMode(bool enabled) noexcept { freeTextMode_ = enabled; }
    [[nodiscard]] bool isFreeTextMode() const noexcept { return freeTextMode_; }

    /// Applies an arbitrary free-text symbol (such as "N.C." or a custom tag)
    /// when free-text editing is used; whitespace-only input is ignored so an
    /// empty edit never destroys the original symbol unless cleared explicitly.
    bool applyFreeTextSymbol(std::string_view symbol);

    /// Restores `activeSymbol()`, `builderState()`, and `analysis()` back to
    /// `originalSymbol()`.
    void cancel();

    [[nodiscard]] const std::string& originalSymbol() const noexcept { return originalSymbol_; }
    [[nodiscard]] const std::string& activeSymbol() const noexcept { return activeSymbol_; }
    [[nodiscard]] const std::string& query() const noexcept { return query_; }
    [[nodiscard]] const ChordQueryResult& queryResult() const noexcept { return queryResult_; }
    [[nodiscard]] const ChordBuilderState& builderState() const noexcept { return builderState_; }
    [[nodiscard]] const ChordAnalysis& analysis() const noexcept { return analysis_; }

private:
    std::string originalSymbol_{};
    std::string activeSymbol_{};
    std::string query_{};
    ChordQueryResult queryResult_{};
    ChordBuilderState builderState_{};
    ChordAnalysis analysis_{};
    bool freeTextMode_ = false;
};

} // namespace ghostnote::core
