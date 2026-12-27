// SPDX-License-Identifier: AGPL-3.0-or-later
// The preferences the window keeps, each declared once (ADR-0462): its key,
// its kind, its default, the range or the choices it accepts and the section
// of Settings it belongs to. WindowState reads, writes, validates and clamps
// from this table, and shows it to QML so that the dialog and the menus ask
// it for a default or a range instead of repeating one.
#pragma once

#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/notation/score_style.hpp>

#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::app::preferences {

/// What a preference holds.
enum class Kind {
    Flag,    ///< on or off
    Range,   ///< a whole number, clamped to [low, high]
    Numbers, ///< one of a few whole numbers
    Names,   ///< one of a few names
    Text     ///< any text; whoever owns the value validates it
};

/// One preference. `key` is the settings key and the name of the property
/// WindowState exposes it as; `section` is a category of the Settings dialog
/// (PreferencesCatalog.qml).
struct Preference {
    std::string_view key{};
    std::string_view section{};
    Kind kind = Kind::Flag;
    int defaultNumber = 0; ///< Flag: 0 or 1; Range and Numbers: the value
    std::string_view defaultText{};
    int low = 0;
    int high = 0;
    std::span<const int> numbers{};
    std::span<const std::string_view> names{};

    [[nodiscard]] constexpr bool defaultFlag() const noexcept { return defaultNumber != 0; }

    /// What a whole number becomes in this preference: clamped in a range, as
    /// it is when it is one of the numbers; nothing otherwise.
    [[nodiscard]] constexpr std::optional<int> acceptNumber(int value) const noexcept {
        switch (kind) {
        case Kind::Range:
            return std::clamp(value, low, high);
        case Kind::Numbers:
            return std::ranges::find(numbers, value) != numbers.end() ? std::optional(value)
                                                                      : std::nullopt;
        default:
            return std::nullopt;
        }
    }

    /// The name as it is when this preference takes it; nothing otherwise.
    [[nodiscard]] constexpr std::optional<std::string_view>
    acceptName(std::string_view name) const noexcept {
        if (kind == Kind::Text) {
            return name;
        }
        if (kind == Kind::Names && std::ranges::find(names, name) != names.end()) {
            return name;
        }
        return std::nullopt;
    }
};

constexpr Preference flag(std::string_view key, std::string_view section, bool initial) {
    return {.key = key, .section = section, .kind = Kind::Flag, .defaultNumber = initial ? 1 : 0};
}

constexpr Preference range(std::string_view key, std::string_view section, int initial, int low,
                           int high) {
    return {.key = key,
            .section = section,
            .kind = Kind::Range,
            .defaultNumber = initial,
            .low = low,
            .high = high};
}

constexpr Preference numbers(std::string_view key, std::string_view section, int initial,
                             std::span<const int> choices) {
    return {.key = key,
            .section = section,
            .kind = Kind::Numbers,
            .defaultNumber = initial,
            .numbers = choices};
}

constexpr Preference names(std::string_view key, std::string_view section, std::string_view initial,
                           std::span<const std::string_view> choices) {
    return {.key = key,
            .section = section,
            .kind = Kind::Names,
            .defaultText = initial,
            .names = choices};
}

constexpr Preference text(std::string_view key, std::string_view section,
                          std::string_view initial = {}) {
    return {.key = key, .section = section, .kind = Kind::Text, .defaultText = initial};
}

/// The choices that are not a list of their own.
inline constexpr std::array<int, 4> kInterfaceScales{90, 100, 110, 120};
/// How long a digit waits for a second one, in milliseconds; 0 waits for
/// another key.
inline constexpr std::array<int, 3> kSecondDigitTimes{700, 1500, 0};
inline constexpr std::array<std::string_view, 3> kAppearances{"system", "light", "dark"};
/// The languages the interface is written in, and the system's when it is one
/// of them.
inline constexpr std::array<std::string_view, 3> kLanguages{"system", "es", "en"};
/// What shows when the app starts without a file.
inline constexpr std::array<std::string_view, 3> kStarts{"welcome", "last", "new"};
/// What the zoom follows: "" for the zoom chosen by hand.
inline constexpr std::array<std::string_view, 5> kMasterPositions{"corner", "bottom", "top",
                                                                  "header", "button"};
/// How the lower panel marks its open tab, and what folds it (ADR-0488).
inline constexpr std::array<std::string_view, 3> kLowerTabStyles{"folder", "pill", "line"};
inline constexpr std::array<std::string_view, 4> kLowerFoldButtons{"panel", "grip", "round",
                                                                   "none"};
/// What the zoom follows: "" for the zoom chosen by hand.
inline constexpr std::array<std::string_view, 3> kZoomFits{"page", "width", ""};

/// How the caret and its measure show on the score (ADR-0491): the measure in
/// a wash of its own, the caret's string filled as well, or the rest dimmed.
inline constexpr std::array<std::string_view, 3> kCaretLooks{"soft", "filled", "dim"};

/// How the score helps while one writes on it (WritingAids, ADR-0503).
inline constexpr std::array<std::string_view, 3> kWritingNotices{"all", "important", "none"};
inline constexpr std::array<std::string_view, 3> kNoteDrags{"chosen", "any", "never"};
inline constexpr std::array<std::string_view, 2> kStringProposals{"hand", "caret"};
inline constexpr std::array<std::string_view, 3> kTakenStrings{"avoid", "regroup", "replace"};
inline constexpr std::array<std::string_view, 3> kOverChords{"point", "replace", "join"};
inline constexpr std::array<std::string_view, 2> kStaffDigits{"string", "fret"};

/// The faces of the score, named as `notation::kScoreFaces` names them.
inline constexpr std::array<std::string_view, notation::kScoreFaces.size()> kFaceNames = [] {
    std::array<std::string_view, notation::kScoreFaces.size()> faces;
    std::ranges::transform(notation::kScoreFaces, faces.begin(),
                           [](const notation::FaceSpec& face) { return face.name; });
    return faces;
}();

/// The categories of Settings a preference belongs to (PreferencesCatalog.qml).
inline constexpr std::array<std::string_view, 6> kSections{"general", "appearance", "editor",
                                                           "score",   "panels",     "playback"};

/// Every preference of the window. Adding one is a line here, a property on
/// WindowState with that key, and its row in Settings.
inline constexpr std::array kAll{
    names("language", "general", "system", kLanguages), // read as the app starts (main.cpp)
    names("startWith", "general", "welcome", kStarts),
    names("appearance", "appearance", "system", kAppearances),
    text("lightTheme", "appearance"),
    text("darkTheme", "appearance"),
    text("lightThemePage", "appearance"),
    text("darkThemePage", "appearance"),
    numbers("interfaceScale", "appearance", 100, kInterfaceScales),
    flag("reduceMotion", "appearance", false),
    numbers("secondDigit", "editor", 700, kSecondDigitTimes),
    flag("hearOnEntry", "editor", true),
    flag("extendOnWriteAdvance", "editor", false),
    flag("showVoiceGaps", "editor", true),
    flag("fillOnWriteAdvance", "editor", false),
    flag("writingPreview", "editor", true),
    flag("writingKeys", "editor", true),
    names("writingNotices", "editor", "all", kWritingNotices),
    names("noteDrag", "editor", "chosen", kNoteDrags),
    names("stringProposal", "editor", "hand", kStringProposals),
    names("takenString", "editor", "avoid", kTakenStrings),
    names("overChord", "editor", "point", kOverChords),
    names("staffDigits", "editor", "string", kStaffDigits),
    flag("writingAdvance", "editor", true),
    names("scoreStyle", "score", "Bravura", kFaceNames),
    names("staffStroke", "score", "auto", notation::kStaffStrokes),
    text("symbolDrawings", "score"), // notation::SymbolDrawings::toString()
    text("symbolColours", "score"),  // notation::SymbolColours::toString()
    text("symbolPalettes", "score"), // the reader's own (SymbolPreferences)
    names("caretLook", "score", "soft", kCaretLooks),
    text("scoreMarks", "score"), // the colours of the marks (MarkChoices::toString())
    range("measureWidth", "score", core::LayoutSettings::kDefaultDensity,
          core::LayoutSettings::kMinDensity, core::LayoutSettings::kMaxDensity),
    flag("continuous", "score", false),
    flag("horizontalReading", "score", false),
    flag("layoutMarks", "score", false),
    flag("noteTechniques", "score", true),
    flag("playedStrokes", "score", false),
    flag("dimInactiveVoices", "score", true),
    names("zoomFit", "score", "page", kZoomFits),
    flag("lowerPanelFullWidth", "panels", true),
    names("lowerTabStyle", "panels", "line", kLowerTabStyles),
    names("lowerFoldButton", "panels", "panel", kLowerFoldButtons),
    flag("lowerPanelFolded", "panels", false),
    range("lowerPanelHeight", "panels", 460, 48, 4000),
    names("masterPosition", "panels", "corner", kMasterPositions),
    range("tracksRowHeight", "panels", 0, 0, 140), // 0: shared out by the tracks
    range("metronomeVolume", "playback", 70, 0, 100),
};

/// The preference with this key; nothing when there is none.
[[nodiscard]] constexpr const Preference* find(std::string_view key) noexcept {
    const auto found = std::ranges::find(kAll, key, &Preference::key);
    return found != kAll.end() ? &*found : nullptr;
}

/// Stops the program: a key asked for that the table does not hold. Not
/// constexpr, so that asking for one in a constant does not compile.
[[noreturn]] void unknownPreference(std::string_view key);

/// The preference with this key, which must be in the table (an error at
/// compile time when it is used in a constant).
[[nodiscard]] constexpr const Preference& get(std::string_view key) {
    const Preference* found = find(key);
    if (found == nullptr) {
        unknownPreference(key);
    }
    return *found;
}

[[nodiscard]] inline QString defaultText(std::string_view key) {
    const std::string_view value = get(key).defaultText;
    return QString::fromLatin1(value.data(), static_cast<qsizetype>(value.size()));
}

/// The value as QML and QSettings hold it: a bool, an int or a string.
[[nodiscard]] QVariant defaultValue(const Preference& preference);

/// What `stored` (read from the settings) is for this preference: kept as it
/// is when it fits, clamped into a range, otherwise the default.
[[nodiscard]] QVariant readBack(const Preference& preference, const QVariant& stored);

/// One preference as a map for QML: `key`, `section`, `kind` ("flag",
/// "range", "numbers", "names" or "text"), `default`, `min` and `max` for a
/// range and `choices` for numbers and names.
[[nodiscard]] QVariantMap describe(const Preference& preference);

/// The whole table, in order, as maps.
[[nodiscard]] QVariantList describeAll();

} // namespace ghostnote::app::preferences
