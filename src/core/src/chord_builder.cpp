// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_builder.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr std::string_view kStepLetters = "CDEFGAB";

constexpr Step stepFromUpper(char ch) noexcept {
    switch (ch) {
    case 'C':
        return Step::C;
    case 'D':
        return Step::D;
    case 'E':
        return Step::E;
    case 'F':
        return Step::F;
    case 'G':
        return Step::G;
    case 'A':
        return Step::A;
    case 'B':
        return Step::B;
    default:
        return Step::C;
    }
}

constexpr char upperAscii(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - ('a' - 'A')) : ch;
}

constexpr char lowerAscii(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

constexpr bool isAsciiAlphaNum(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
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

std::string lowerAsciiString(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(lowerAscii(ch));
    }
    return out;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lowerAscii(a[i]) != lowerAscii(b[i])) {
            return false;
        }
    }
    return true;
}

// Replaces UTF-8 music symbols (#, b, dim, half-diminished, delta) with ASCII equivalents.
std::string normalizeMusicSymbols(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    std::size_t i = 0;
    while (i < text.size()) {
        const std::string_view rest = text.substr(i);
        if (rest.starts_with("\xE2\x99\xAF")) { // U+266F sharp
            out.push_back('#');
            i += 3;
        } else if (rest.starts_with("\xE2\x99\xAD")) { // U+266D flat
            out.push_back('b');
            i += 3;
        } else if (rest.starts_with("\xC2\xB0")) { // U+00B0 degree (dim)
            out.append("dim");
            i += 2;
        } else if (rest.starts_with("\xC3\xB8"
                                    "7") ||
                   rest.starts_with("\xC3\x98"
                                    "7")) {
            out.append("m7b5");
            i += 3;
        } else if (rest.starts_with("\xC3\xB8") || rest.starts_with("\xC3\x98")) {
            out.append("m7b5");
            i += 2;
        } else if (rest.starts_with("\xCE\x94")) { // U+0394 Greek delta
            i += 2;
            if (i < text.size() && (text[i] >= '0' && text[i] <= '9')) {
                out.append("maj");
            } else {
                out.append("maj7");
            }
        } else if (rest.starts_with("\xE2\x88\x86")) { // U+2206 increment delta
            i += 3;
            if (i < text.size() && (text[i] >= '0' && text[i] <= '9')) {
                out.append("maj");
            } else {
                out.append("maj7");
            }
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

// Parses a leading pitch letter and optional accidentals (direct '#'/'b' or
// spoken "sharp"/"flat"), consuming trailing spaces before the rest of the text.
struct ParsedLeadPitch {
    std::string canonical;
    std::size_t consumed = 0;
    bool malformedAccidental = false;
};

std::optional<ParsedLeadPitch> parseLeadPitch(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    const char letter = upperAscii(text[0]);
    if (kStepLetters.find(letter) == std::string_view::npos) {
        return std::nullopt;
    }

    ParsedLeadPitch parsed;
    parsed.canonical.push_back(letter);
    std::size_t pos = 1;

    // Spoken multi-word accidental when separated by whitespace (e.g. "C sharp m7", "Bb", "C double
    // flat").
    const auto matchWord = [&](std::size_t offset,
                               std::string_view word) -> std::optional<std::size_t> {
        while (offset < text.size() && isAsciiSpace(text[offset])) {
            ++offset;
        }
        if (offset + word.size() > text.size()) {
            return std::nullopt;
        }
        if (!equalsIgnoreCase(text.substr(offset, word.size()), word)) {
            return std::nullopt;
        }
        const std::size_t after = offset + word.size();
        if (after < text.size() && isAsciiAlphaNum(text[after])) {
            return std::nullopt;
        }
        return after;
    };

    if (pos < text.size() && (text[pos] == '#' || text[pos] == 'b')) {
        const char kind = text[pos];
        int count = 0;
        while (pos < text.size() && (text[pos] == '#' || text[pos] == 'b')) {
            if (text[pos] != kind || count >= 2) {
                parsed.malformedAccidental = true;
                while (pos < text.size() && (text[pos] == '#' || text[pos] == 'b')) {
                    parsed.canonical.push_back(text[pos]);
                    ++pos;
                }
                parsed.consumed = pos;
                return parsed;
            }
            parsed.canonical.push_back(kind);
            ++count;
            ++pos;
        }
        parsed.consumed = pos;
        return parsed;
    }

    if (const auto afterDouble = matchWord(pos, "double sharp")) {
        parsed.canonical.append("##");
        parsed.consumed = *afterDouble;
        return parsed;
    }
    if (const auto afterDouble = matchWord(pos, "double flat")) {
        parsed.canonical.append("bb");
        parsed.consumed = *afterDouble;
        return parsed;
    }
    if (const auto afterSharp = matchWord(pos, "sharp")) {
        parsed.canonical.push_back('#');
        parsed.consumed = *afterSharp;
        return parsed;
    }
    if (const auto afterFlat = matchWord(pos, "flat")) {
        parsed.canonical.push_back('b');
        parsed.consumed = *afterFlat;
        return parsed;
    }

    parsed.consumed = pos;
    return parsed;
}

// Rewrites spoken quality tokens and removes internal whitespace from a suffix
// (" minor 7 " -> "m7", " major " -> "", " half-diminished " -> "m7b5").
std::string normalizeSuffixTokens(std::string_view suffix) {
    suffix = trimView(suffix);
    if (suffix.empty()) {
        return {};
    }

    struct TokenRule {
        std::string_view from;
        std::string_view to;
    };
    static constexpr std::array<TokenRule, 11> kRules{{
        {"half-diminished", "m7b5"},
        {"half diminished", "m7b5"},
        {"half-dim", "m7b5"},
        {"half dim", "m7b5"},
        {"diminished", "dim"},
        {"augmented", "aug"},
        {"suspended", "sus"},
        {"dominant", ""},
        {"major", "maj"},
        {"minor", "m"},
        {" ", ""},
    }};

    std::string out(suffix);
    // Normalize tabs/newlines into spaces so word replacement works uniformly.
    for (char& ch : out) {
        if (isAsciiSpace(ch)) {
            ch = ' ';
        }
    }

    for (const auto& rule : kRules) {
        if (rule.from == " ") {
            std::erase(out, ' ');
            continue;
        }
        std::size_t searchFrom = 0;
        while (searchFrom + rule.from.size() <= out.size()) {
            const std::string lowerOut = lowerAsciiString(out);
            const std::size_t found = lowerOut.find(rule.from, searchFrom);
            if (found == std::string::npos) {
                break;
            }
            const bool leftOk = (found == 0 || !isAsciiAlphaNum(out[found - 1]));
            const std::size_t after = found + rule.from.size();
            // Allow "major7" / "minor7" / "diminished7" even when immediately followed by digits.
            const bool rightOk =
                (after == out.size() || !((out[after] >= 'a' && out[after] <= 'z') ||
                                          (out[after] >= 'A' && out[after] <= 'Z')));
            if (leftOk && rightOk) {
                out.replace(found, rule.from.size(), rule.to);
                searchFrom = found + rule.to.size();
            } else {
                searchFrom = found + 1;
            }
        }
    }

    // "Cmaj" (from "C major") without trailing extension/number refers to major triad "C".
    if (equalsIgnoreCase(out, "maj")) {
        out.clear();
    }
    return out;
}

bool isValidStrictPitch(std::string_view text) noexcept {
    if (text.empty() || kStepLetters.find(text[0]) == std::string_view::npos) {
        return false;
    }
    std::size_t pos = 1;
    char kind = '\0';
    while (pos < text.size()) {
        const char ch = text[pos];
        if (ch != '#' && ch != 'b') {
            return false;
        }
        if (kind == '\0') {
            kind = ch;
        } else if (kind != ch) {
            return false;
        }
        if (pos >= 2 && kind == text[1] && pos > 2) {
            return false;
        }
        ++pos;
    }
    return pos <= 3;
}

std::vector<std::string_view> splitAliases(std::string_view aliases) {
    std::vector<std::string_view> result;
    std::size_t pos = 0;
    while (pos < aliases.size()) {
        const std::size_t comma = aliases.find(',', pos);
        const std::string_view piece =
            trimView(comma == std::string_view::npos ? aliases.substr(pos)
                                                     : aliases.substr(pos, comma - pos));
        if (!piece.empty()) {
            result.push_back(piece);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return result;
}

bool isLikelyPartialSuffix(std::string_view suffix, bool hasTrailingSlash) {
    if (hasTrailingSlash) {
        return true;
    }
    if (suffix.empty()) {
        return false;
    }
    if (suffix.ends_with('(') || suffix.ends_with('/') || suffix.ends_with('b') ||
        suffix.ends_with('#')) {
        // Distinguish valid complete suffixes ending in 'b'/'#'? None exist in standard vocabulary;
        // e.g. "m7b5" ends in '5', while "m7b", "7#", "maj7(" are incomplete prefixes.
        return true;
    }

    // Check unbalanced open parenthesis like "m(maj" or "7(b9".
    int depth = 0;
    for (char ch : suffix) {
        if (ch == '(') {
            ++depth;
        } else if (ch == ')') {
            --depth;
        }
    }
    if (depth > 0) {
        return true;
    }

    const std::string lowerSuffix = lowerAsciiString(suffix);
    for (const auto& entry : chordVocabulary()) {
        if (entry.suffix == "/bass") {
            continue;
        }
        if (lowerAsciiString(entry.suffix).starts_with(lowerSuffix) &&
            lowerAsciiString(entry.suffix) != lowerSuffix) {
            return true;
        }
        for (const std::string_view alias : splitAliases(entry.aliases)) {
            const std::string normAlias = normalizeSuffixTokens(normalizeMusicSymbols(alias));
            if (!normAlias.empty() && lowerAsciiString(normAlias).starts_with(lowerSuffix) &&
                lowerAsciiString(normAlias) != lowerSuffix) {
                return true;
            }
        }
    }
    return false;
}

std::optional<ChordQuerySuggestion> makeSuggestion(std::string_view symbol, std::string_view label,
                                                   std::string_view family) {
    const std::optional<ChordAnalysis> analysis = describeChordName(symbol);
    if (!analysis) {
        return std::nullopt;
    }
    ChordQuerySuggestion suggestion;
    suggestion.symbol = analysis->canonicalName;
    suggestion.label = std::string(label);
    suggestion.family = std::string(family);
    suggestion.analysis = *analysis;
    return suggestion;
}

void appendUniqueSuggestion(std::vector<ChordQuerySuggestion>& out,
                            std::optional<ChordQuerySuggestion> candidate,
                            std::size_t maxSuggestions) {
    if (!candidate || out.size() >= maxSuggestions) {
        return;
    }
    const bool duplicate = std::ranges::any_of(out, [&](const ChordQuerySuggestion& existing) {
        return existing.symbol == candidate->symbol;
    });
    if (!duplicate) {
        out.push_back(std::move(*candidate));
    }
}

std::vector<ChordQuerySuggestion> buildDefaultSuggestions(std::size_t maxSuggestions) {
    std::vector<ChordQuerySuggestion> out;
    for (const auto& entry : chordVocabulary()) {
        if (out.size() >= maxSuggestions) {
            break;
        }
        if (entry.example.empty()) {
            continue;
        }
        appendUniqueSuggestion(out, makeSuggestion(entry.example, entry.label, entry.family),
                               maxSuggestions);
    }
    return out;
}

std::vector<ChordQuerySuggestion> buildSuggestionsForRoot(const ChordPitch& root,
                                                          std::string_view suffixFilter,
                                                          std::optional<std::string> rawBass,
                                                          bool includeSlashInversions,
                                                          std::size_t maxSuggestions) {
    std::vector<ChordQuerySuggestion> out;
    const std::string rootText = root.toString();
    const std::string lowerFilter = lowerAsciiString(suffixFilter);

    const auto tryVocabMatches = [&](bool prefixMatchOnly) {
        for (const auto& entry : chordVocabulary()) {
            if (out.size() >= maxSuggestions) {
                return;
            }
            if (entry.suffix == "/bass") {
                continue;
            }
            if (prefixMatchOnly && !lowerFilter.empty()) {
                bool matches = lowerAsciiString(entry.suffix).starts_with(lowerFilter);
                if (!matches) {
                    for (const std::string_view alias : splitAliases(entry.aliases)) {
                        if (lowerAsciiString(alias).starts_with(lowerFilter)) {
                            matches = true;
                            break;
                        }
                    }
                }
                if (!matches) {
                    continue;
                }
            }
            std::string sym = rootText;
            sym.append(entry.suffix);
            if (rawBass) {
                sym.push_back('/');
                sym.append(*rawBass);
            }
            appendUniqueSuggestion(out, makeSuggestion(sym, entry.label, entry.family),
                                   maxSuggestions);
        }
    };

    if (includeSlashInversions) {
        ChordDescription baseDesc;
        baseDesc.root = root;
        const ChordAnalysis triad = describeChord(baseDesc);
        for (const auto& tone : triad.tones) {
            if (tone.outsideChord || tone.pitch == root) {
                continue;
            }
            const std::string slashSym = rootText + "/" + tone.pitch.toString();
            appendUniqueSuggestion(out, makeSuggestion(slashSym, "Slash Bass / Inversion", "slash"),
                                   maxSuggestions);
        }
    }

    if (!lowerFilter.empty()) {
        tryVocabMatches(true);
    }
    tryVocabMatches(false);
    return out;
}

} // namespace

std::string normalizeChordQuery(std::string_view query) {
    const std::string_view trimmed = trimView(query);
    if (trimmed.empty()) {
        return {};
    }

    const std::string ascii = normalizeMusicSymbols(trimmed);
    const std::optional<ParsedLeadPitch> leadRoot = parseLeadPitch(ascii);
    if (!leadRoot) {
        return std::string(trimmed);
    }

    std::string rest = ascii.substr(leadRoot->consumed);
    // Look for trailing slash bass ("C / E" -> "C/E", preserving "C6/9").
    std::string bassPart;
    bool trailingSlash = false;
    const std::size_t slashPos = rest.rfind('/');
    if (slashPos != std::string::npos) {
        const std::string_view afterSlash = trimView(std::string_view(rest).substr(slashPos + 1));
        if (afterSlash.empty()) {
            // Keep trailing '/' distinct from "C6/9" by preserving it only when nothing numeric
            // follows.
            trailingSlash = true;
            rest.resize(slashPos);
        } else {
            const bool numericSlash =
                std::ranges::all_of(afterSlash, [](char ch) { return ch >= '0' && ch <= '9'; });
            if (!numericSlash) {
                if (const auto parsedBass = parseLeadPitch(afterSlash);
                    parsedBass && parsedBass->consumed == afterSlash.size()) {
                    bassPart = "/" + parsedBass->canonical;
                    rest.resize(slashPos);
                } else {
                    // Preserve unparsed bass verbatim without spaces so error diagnosis names it
                    // clearly.
                    bassPart = "/" + std::string(afterSlash);
                    rest.resize(slashPos);
                }
            }
        }
    }

    std::string out = leadRoot->canonical;
    out.append(normalizeSuffixTokens(rest));
    if (trailingSlash) {
        out.push_back('/');
    } else {
        out.append(bassPart);
    }
    return out;
}

ChordDescription toChordDescription(const ChordBuilderState& state) {
    ChordDescription desc;
    desc.root = state.root;
    desc.quality = state.quality;
    desc.seventh = state.seventh;
    desc.hasSixth = state.hasSixth;
    desc.extensions = state.extensions;
    desc.addedTones = state.addedTones;
    desc.alterations = state.alterations;
    desc.omissions = state.omissions;
    desc.bass = state.bass;
    desc.writtenName = desc.canonicalName();
    return desc;
}

ChordBuilderState builderStateFromDescription(const ChordDescription& description) {
    ChordBuilderState state;
    state.root = description.root;
    state.quality = description.quality;
    state.seventh = description.seventh;
    state.hasSixth = description.hasSixth;
    state.extensions = description.extensions;
    state.addedTones = description.addedTones;
    state.alterations = description.alterations;
    state.omissions = description.omissions;
    state.bass = description.bass;
    return state;
}

ChordAnalysis buildChord(const ChordBuilderState& state) {
    return describeChord(toChordDescription(state));
}

ChordQueryResult queryChordByName(std::string_view query, std::size_t maxSuggestions) {
    ChordQueryResult result;
    result.rawQuery = std::string(query);

    const std::string_view trimmed = trimView(query);
    if (trimmed.empty()) {
        result.status = ChordQueryStatus::Empty;
        result.message = "Enter a chord name (for example C, Am7, F#m7b5 or C/E).";
        result.suggestions = buildDefaultSuggestions(maxSuggestions);
        return result;
    }

    result.normalizedQuery = normalizeChordQuery(trimmed);

    const std::string normalizedAscii = normalizeMusicSymbols(trimmed);
    const std::optional<ParsedLeadPitch> leadRoot = parseLeadPitch(normalizedAscii);
    if (!leadRoot || leadRoot->malformedAccidental || !isValidStrictPitch(leadRoot->canonical)) {
        result.status = ChordQueryStatus::InvalidRoot;
        result.message = "Chord names must start with a note letter A through G and at most two # "
                         "or b accidentals.";
        if (leadRoot) {
            ChordPitch fallbackRoot{stepFromUpper(leadRoot->canonical[0]), 0};
            result.suggestions =
                buildSuggestionsForRoot(fallbackRoot, "", std::nullopt, false, maxSuggestions);
        } else {
            result.suggestions = buildDefaultSuggestions(maxSuggestions);
        }
        return result;
    }

    const ChordPitch rootPitch = [](std::string_view canonical) {
        ChordPitch pitch;
        pitch.step = stepFromUpper(canonical[0]);
        for (std::size_t i = 1; i < canonical.size(); ++i) {
            pitch.alter += (canonical[i] == '#') ? 1 : -1;
        }
        return pitch;
    }(leadRoot->canonical);

    if (const std::optional<ChordDescription> parsed =
            parseChordDescription(result.normalizedQuery)) {
        result.status = ChordQueryStatus::Resolved;
        result.analysis = describeChord(*parsed);
        result.builderState = builderStateFromDescription(*parsed);
        result.message = "Resolved " + result.analysis->canonicalName;
        std::optional<std::string> bassStr;
        if (parsed->bass) {
            bassStr = parsed->bass->toString();
        }
        result.suggestions = buildSuggestionsForRoot(rootPitch, "", bassStr, false, maxSuggestions);
        return result;
    }

    // Separate suffix and potential slash bass for partial vs unsupported diagnostics.
    std::string_view normRest =
        std::string_view(result.normalizedQuery).substr(leadRoot->canonical.size());
    bool hasTrailingSlash = false;
    std::string_view suffixOnly = normRest;
    std::optional<std::string> invalidBassText;
    if (const std::size_t slash = normRest.rfind('/'); slash != std::string_view::npos) {
        const std::string_view afterSlash = normRest.substr(slash + 1);
        if (afterSlash.empty()) {
            hasTrailingSlash = true;
            suffixOnly = normRest.substr(0, slash);
        } else if (!std::ranges::all_of(afterSlash,
                                        [](char ch) { return ch >= '0' && ch <= '9'; })) {
            if (!isValidStrictPitch(afterSlash)) {
                invalidBassText = std::string(afterSlash);
            }
            suffixOnly = normRest.substr(0, slash);
        }
    }

    if (invalidBassText) {
        result.status = ChordQueryStatus::UnsupportedSuffix;
        result.message = "Unsupported slash bass '" + *invalidBassText +
                         "'; expected a note letter A through G.";
        result.suggestions =
            buildSuggestionsForRoot(rootPitch, "", std::nullopt, true, maxSuggestions);
        return result;
    }

    if (isLikelyPartialSuffix(suffixOnly, hasTrailingSlash)) {
        result.status = ChordQueryStatus::Partial;
        result.message = hasTrailingSlash
                             ? "Enter a bass note (A through G) after '/'."
                             : "Finish the chord suffix or pick a matching suggestion.";
        result.suggestions = buildSuggestionsForRoot(rootPitch, suffixOnly, std::nullopt,
                                                     hasTrailingSlash, maxSuggestions);
        return result;
    }

    result.status = ChordQueryStatus::UnsupportedSuffix;
    result.message = "Unsupported chord suffix '" + std::string(normRest) + "'.";
    result.suggestions =
        buildSuggestionsForRoot(rootPitch, suffixOnly, std::nullopt, false, maxSuggestions);
    return result;
}

ChordExplorerSession::ChordExplorerSession() {
    openForSymbol({});
}

void ChordExplorerSession::openForSymbol(std::string_view existingSymbol) {
    const std::string_view trimmed = trimView(existingSymbol);
    originalSymbol_ = std::string(trimmed);
    freeTextMode_ = false;

    if (trimmed.empty()) {
        builderState_ = ChordBuilderState{};
        analysis_ = buildChord(builderState_);
        activeSymbol_.clear();
        query_.clear();
        queryResult_ = queryChordByName({});
        return;
    }

    query_ = std::string(trimmed);
    queryResult_ = queryChordByName(trimmed);
    if (queryResult_.status == ChordQueryStatus::Resolved && queryResult_.analysis &&
        queryResult_.builderState) {
        activeSymbol_ = queryResult_.analysis->canonicalName;
        analysis_ = *queryResult_.analysis;
        builderState_ = *queryResult_.builderState;
    } else {
        // Unparsed custom symbol (e.g. "N.C.") stays intact as original/active fallback.
        activeSymbol_ = originalSymbol_;
        builderState_ = ChordBuilderState{};
        analysis_ = buildChord(builderState_);
    }
}

void ChordExplorerSession::setQuery(std::string_view query) {
    query_ = std::string(query);
    queryResult_ = queryChordByName(query);
    if (queryResult_.status == ChordQueryStatus::Resolved && queryResult_.analysis &&
        queryResult_.builderState) {
        activeSymbol_ = queryResult_.analysis->canonicalName;
        analysis_ = *queryResult_.analysis;
        builderState_ = *queryResult_.builderState;
    }
    // Intentionally leave `activeSymbol_`, `originalSymbol_`, `builderState_` and `analysis_`
    // untouched when `queryResult_.status != ChordQueryStatus::Resolved`.
}

void ChordExplorerSession::setBuilderState(const ChordBuilderState& state) {
    builderState_ = state;
    analysis_ = buildChord(builderState_);
    activeSymbol_ = analysis_.canonicalName;
    query_ = activeSymbol_;
    queryResult_ = queryChordByName(query_);
}

bool ChordExplorerSession::applyFreeTextSymbol(std::string_view symbol) {
    const std::string_view trimmed = trimView(symbol);
    if (trimmed.empty()) {
        return false;
    }
    freeTextMode_ = true;
    query_ = std::string(trimmed);
    queryResult_ = queryChordByName(trimmed);
    activeSymbol_ = std::string(trimmed);
    if (queryResult_.status == ChordQueryStatus::Resolved && queryResult_.analysis &&
        queryResult_.builderState) {
        analysis_ = *queryResult_.analysis;
        builderState_ = *queryResult_.builderState;
    }
    return true;
}

void ChordExplorerSession::cancel() {
    openForSymbol(originalSymbol_);
}

} // namespace ghostnote::core
