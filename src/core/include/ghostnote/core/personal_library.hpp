// SPDX-License-Identifier: AGPL-3.0-or-later
// A personal library: the named entries a player keeps beside the ones that
// come with the program (ADR-0459). Tunings, chords and song templates each
// bring their entry type and its validation through a traits class; the rules
// for names, ids, copies and what a built-in allows live here once.
#pragma once

#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/names.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// Why a change to a personal library was refused.
enum class PersonalLibraryError : std::uint8_t {
    None,
    EmptyName,
    DuplicateName,
    BuiltInReadOnly,
    NotFound,
    InvalidEntry,
    ConfirmationRequired,
};

template <>
struct EnumNames<PersonalLibraryError> {
    static constexpr std::array<std::string_view, 7> kNames{{
        "none",
        "empty-name",
        "duplicate-name",
        "built-in-read-only",
        "not-found",
        "invalid-entry",
        "confirmation-required",
    }};
};
static_assert(namesEnd(PersonalLibraryError::ConfirmationRequired));

/// What a change to a personal library did.
template <class Entry>
struct PersonalLibraryResult {
    bool ok = false;
    PersonalLibraryError error = PersonalLibraryError::None;
    /// A sentence for the player, success or not.
    std::string message{};
    /// The entry as it was saved, renamed, copied or removed.
    std::optional<Entry> entry{};
    /// The entry whose name the change ran into, to replace or rename it.
    std::optional<std::string> conflictingId{};
};

/// The id a personal entry called `name` gets: "personal-" and the name's
/// ASCII letters and digits in small letters, other runs as '-' (`fallback`
/// when none is left), then "-2", "-3", ... while `taken` says it is used.
/// Ids are safe as file names.
template <class Taken>
[[nodiscard]] std::string personalEntryId(std::string_view name, std::string_view fallback,
                                          const Taken& taken) {
    std::string slug;
    slug.reserve(name.size());
    bool lastDash = true;
    for (const char ch : name) {
        const char lower = asciiLower(ch);
        if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
            slug.push_back(lower);
            lastDash = false;
        } else if (!lastDash) {
            slug.push_back('-');
            lastDash = true;
        }
    }
    while (!slug.empty() && slug.back() == '-') {
        slug.pop_back();
    }
    const std::string base = "personal-" + (slug.empty() ? std::string(fallback) : slug);
    std::string candidate = base;
    for (int n = 2; taken(std::string_view(candidate)); ++n) {
        candidate = std::format("{}-{}", base, n);
    }
    return candidate;
}

/// The name a copy of `name` gets: "<name> (Copy)", then "<name> (Copy 2)",
/// "<name> (Copy 3)", ... while `taken` says it is used; `word` is "Copy" in
/// the caller's language.
template <class Taken>
[[nodiscard]] std::string personalCopyName(std::string_view name, const Taken& taken,
                                           std::string_view word = "Copy") {
    std::string candidate = std::format("{} ({})", name, word);
    for (int n = 2; taken(std::string_view(candidate)); ++n) {
        candidate = std::format("{} ({} {})", name, word, n);
    }
    return candidate;
}

/// The personal entries of one kind, in the player's order, and the rules
/// they keep:
///
/// - a name is trimmed and never empty; two personal entries never share a
///   name with ASCII case ignored, and when `Traits::kBuiltInNamesReserved`
///   none takes a built-in's name or id either;
/// - each has an id no other entry has (personalEntryId());
/// - built-ins are read-only: they are copied, never renamed, changed or
///   removed;
/// - every entry that comes in, saved or read from a file, passes
///   `Traits::validate()`, which may also tidy it.
///
/// `Traits` gives `Entry`, `kNoun` (as in "A personal tuning named ..."),
/// `kBuiltInNamesReserved`, `id(entry)` and `name(entry)` (both as const
/// and as mutable references), `builtIns()` (a span that lives as long as
/// the program) and `validate(Entry&) -> std::optional<std::string>`.
template <class Traits>
class PersonalLibrary {
public:
    using Entry = typename Traits::Entry;
    using Result = PersonalLibraryResult<Entry>;

    [[nodiscard]] std::span<const Entry> entries() const noexcept { return entries_; }

    /// The personal entry with this exact id.
    [[nodiscard]] const Entry* find(std::string_view id) const noexcept {
        const auto it = std::ranges::find_if(
            entries_, [&](const Entry& entry) { return Traits::id(entry) == id; });
        return it == entries_.end() ? nullptr : &*it;
    }
    [[nodiscard]] Entry* find(std::string_view id) noexcept {
        return const_cast<Entry*>(std::as_const(*this).find(id));
    }

    /// The personal entry whose name or id is `nameOrId`, trimmed, ASCII case
    /// ignored.
    [[nodiscard]] const Entry* findByName(std::string_view nameOrId) const noexcept {
        const std::string_view wanted = trimAscii(nameOrId);
        if (wanted.empty()) {
            return nullptr;
        }
        const auto it = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return equalsIgnoringAsciiCase(Traits::name(entry), wanted) ||
                   equalsIgnoringAsciiCase(Traits::id(entry), wanted);
        });
        return it == entries_.end() ? nullptr : &*it;
    }

    /// The built-in entry with this exact id.
    [[nodiscard]] static const Entry* findBuiltIn(std::string_view id) {
        const std::span<const Entry> builtIns = Traits::builtIns();
        const auto it = std::ranges::find_if(
            builtIns, [&](const Entry& entry) { return Traits::id(entry) == id; });
        return it == builtIns.end() ? nullptr : &*it;
    }

    /// The built-in entry whose name or id is `nameOrId`, trimmed, ASCII case
    /// ignored.
    [[nodiscard]] static const Entry* findBuiltInByName(std::string_view nameOrId) {
        const std::string_view wanted = trimAscii(nameOrId);
        if (wanted.empty()) {
            return nullptr;
        }
        const std::span<const Entry> builtIns = Traits::builtIns();
        const auto it = std::ranges::find_if(builtIns, [&](const Entry& entry) {
            return equalsIgnoringAsciiCase(Traits::name(entry), wanted) ||
                   equalsIgnoringAsciiCase(Traits::id(entry), wanted);
        });
        return it == builtIns.end() ? nullptr : &*it;
    }

    /// The personal or else the built-in entry with this exact id.
    [[nodiscard]] const Entry* findAny(std::string_view id) const {
        const Entry* personal = find(id);
        return personal != nullptr ? personal : findBuiltIn(id);
    }

    /// Saves `entry` under its name. When a personal entry already has that
    /// name, replaces it (keeping its id) only if `confirmReplace`, and else
    /// fails with ConfirmationRequired naming it. A new entry keeps its id
    /// when it has a free one.
    Result save(Entry entry, bool confirmReplace = false) {
        Traits::name(entry) = std::string(trimAscii(Traits::name(entry)));
        if (std::optional<Result> refused = checkIncoming(entry)) {
            return std::move(*refused);
        }
        const std::string& name = Traits::name(entry);
        if (Entry* existing = findNamed(name, {})) {
            if (!confirmReplace) {
                return failure(PersonalLibraryError::ConfirmationRequired,
                               std::format("A personal {} named '{}' already exists. Confirm "
                                           "replacement to overwrite it.",
                                           Traits::kNoun, Traits::name(*existing)),
                               Traits::id(*existing));
            }
            Traits::id(entry) = Traits::id(*existing);
            *existing = std::move(entry);
            return success(
                std::format("Replaced personal {} '{}'.", Traits::kNoun, Traits::name(*existing)),
                *existing);
        }
        std::string& id = Traits::id(entry);
        id = std::string(trimAscii(id));
        if (id.empty() || findAny(id) != nullptr) {
            id = uniqueId(name);
        }
        entries_.push_back(std::move(entry));
        return success(
            std::format("Saved personal {} '{}'.", Traits::kNoun, Traits::name(entries_.back())),
            entries_.back());
    }

    /// Puts `entry` in the place of the personal entry `id`, keeping that id.
    Result replace(std::string_view id, Entry entry) {
        if (std::optional<Result> refused = checkPersonal(id, "changed")) {
            return std::move(*refused);
        }
        Traits::name(entry) = std::string(trimAscii(Traits::name(entry)));
        if (std::optional<Result> refused = checkIncoming(entry)) {
            return std::move(*refused);
        }
        if (std::optional<Result> refused = checkFree(Traits::name(entry), id)) {
            return std::move(*refused);
        }
        Entry* target = find(id);
        Traits::id(entry) = Traits::id(*target);
        *target = std::move(entry);
        return success(
            std::format("Updated personal {} '{}'.", Traits::kNoun, Traits::name(*target)),
            *target);
    }

    /// Adds an editable copy of the personal or built-in entry `sourceId`,
    /// called `newName`, or personalCopyName() of its name with `copyWord` when
    /// that is empty.
    Result duplicate(std::string_view sourceId, std::string_view newName = {},
                     std::string_view copyWord = "Copy") {
        const Entry* source = findAny(sourceId);
        if (source == nullptr) {
            return failure(
                PersonalLibraryError::NotFound,
                std::format("There is no {} with the id '{}'.", Traits::kNoun, sourceId));
        }
        Entry copy = *source;
        if (newName.empty()) {
            Traits::name(copy) = personalCopyName(
                Traits::name(*source), [&](std::string_view name) { return nameTaken(name); },
                copyWord);
        } else {
            Traits::name(copy) = std::string(trimAscii(newName));
            if (Traits::name(copy).empty()) {
                return failure(PersonalLibraryError::EmptyName,
                               std::format("Enter a name for the {}.", Traits::kNoun));
            }
            if (std::optional<Result> refused = checkFree(Traits::name(copy), {})) {
                return std::move(*refused);
            }
        }
        if (const std::optional<std::string> invalid = Traits::validate(copy)) {
            return failure(PersonalLibraryError::InvalidEntry, *invalid);
        }
        Traits::id(copy) = uniqueId(Traits::name(copy));
        entries_.push_back(std::move(copy));
        return success(std::format("Created editable {} copy '{}'.", Traits::kNoun,
                                   Traits::name(entries_.back())),
                       entries_.back());
    }

    /// Renames the personal entry `id`.
    Result rename(std::string_view id, std::string_view newName) {
        if (std::optional<Result> refused = checkPersonal(id, "renamed")) {
            return std::move(*refused);
        }
        const std::string_view name = trimAscii(newName);
        if (name.empty()) {
            return failure(PersonalLibraryError::EmptyName,
                           std::format("Enter a name for the {}.", Traits::kNoun));
        }
        if (std::optional<Result> refused = checkFree(name, id)) {
            return std::move(*refused);
        }
        Entry* target = find(id);
        Traits::name(*target) = std::string(name);
        return success(
            std::format("Renamed personal {} to '{}'.", Traits::kNoun, Traits::name(*target)),
            *target);
    }

    /// Removes the personal entry `id`.
    Result remove(std::string_view id) {
        if (std::optional<Result> refused = checkPersonal(id, "removed")) {
            return std::move(*refused);
        }
        const auto it = std::ranges::find_if(
            entries_, [&](const Entry& entry) { return Traits::id(entry) == id; });
        Entry removed = std::move(*it);
        entries_.erase(it);
        return success(
            std::format("Removed personal {} '{}'.", Traits::kNoun, Traits::name(removed)),
            removed);
    }

    /// Adds an entry read from a file, under the same rules as save() but
    /// never replacing one. Returns why it was not added.
    [[nodiscard]] std::optional<std::string> addLoaded(Entry entry) {
        Traits::name(entry) = std::string(trimAscii(Traits::name(entry)));
        if (std::optional<Result> refused = checkIncoming(entry)) {
            return std::move(refused->message);
        }
        if (findNamed(Traits::name(entry), {}) != nullptr) {
            return std::format("another personal {} is called '{}'", Traits::kNoun,
                               Traits::name(entry));
        }
        std::string& id = Traits::id(entry);
        id = std::string(trimAscii(id));
        if (id.empty() || findAny(id) != nullptr) {
            id = uniqueId(Traits::name(entry));
        }
        entries_.push_back(std::move(entry));
        return std::nullopt;
    }

    void clear() noexcept { entries_.clear(); }

private:
    static Result failure(PersonalLibraryError error, std::string message,
                          std::optional<std::string> conflictingId = std::nullopt) {
        return Result{.ok = false,
                      .error = error,
                      .message = std::move(message),
                      .entry = std::nullopt,
                      .conflictingId = std::move(conflictingId)};
    }

    static Result success(std::string message, const Entry& entry) {
        return Result{.ok = true,
                      .error = PersonalLibraryError::None,
                      .message = std::move(message),
                      .entry = entry,
                      .conflictingId = std::nullopt};
    }

    [[nodiscard]] Entry* findNamed(std::string_view name, std::string_view exceptId) noexcept {
        const auto it = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return Traits::id(entry) != exceptId &&
                   equalsIgnoringAsciiCase(Traits::name(entry), name);
        });
        return it == entries_.end() ? nullptr : &*it;
    }

    [[nodiscard]] static bool reservedByBuiltIn(std::string_view name) {
        return Traits::kBuiltInNamesReserved && findBuiltInByName(name) != nullptr;
    }

    [[nodiscard]] bool nameTaken(std::string_view name) const {
        return findByName(name) != nullptr || reservedByBuiltIn(name);
    }

    [[nodiscard]] std::string uniqueId(std::string_view name) const {
        return personalEntryId(name, Traits::kNoun,
                               [&](std::string_view id) { return findAny(id) != nullptr; });
    }

    // An entry coming in, its name already trimmed: a name, a valid entry,
    // and neither a built-in's id nor (when reserved) its name.
    [[nodiscard]] std::optional<Result> checkIncoming(Entry& entry) const {
        if (Traits::name(entry).empty()) {
            return failure(PersonalLibraryError::EmptyName,
                           std::format("Enter a name for the {}.", Traits::kNoun));
        }
        if (const std::optional<std::string> invalid = Traits::validate(entry)) {
            return failure(PersonalLibraryError::InvalidEntry, *invalid);
        }
        if (findBuiltIn(trimAscii(Traits::id(entry))) != nullptr ||
            reservedByBuiltIn(Traits::name(entry))) {
            return failure(PersonalLibraryError::BuiltInReadOnly,
                           std::format("Built-in {} names are read-only; choose another name.",
                                       Traits::kNoun));
        }
        return std::nullopt;
    }

    // A name for the entry `exceptId` (or a new one): not a built-in's, not
    // another personal entry's.
    [[nodiscard]] std::optional<Result> checkFree(std::string_view name,
                                                  std::string_view exceptId) {
        if (reservedByBuiltIn(name)) {
            return failure(PersonalLibraryError::BuiltInReadOnly,
                           std::format("Built-in {} names are read-only; choose another name.",
                                       Traits::kNoun));
        }
        if (const Entry* other = findNamed(name, exceptId)) {
            return failure(PersonalLibraryError::DuplicateName,
                           std::format("A personal {} named '{}' already exists.", Traits::kNoun,
                                       Traits::name(*other)),
                           Traits::id(*other));
        }
        return std::nullopt;
    }

    // `id` names a personal entry, not a built-in one.
    [[nodiscard]] std::optional<Result> checkPersonal(std::string_view id,
                                                      std::string_view verb) const {
        if (findBuiltIn(id) != nullptr) {
            return failure(PersonalLibraryError::BuiltInReadOnly,
                           std::format("A built-in {} cannot be {}; duplicate it first.",
                                       Traits::kNoun, verb));
        }
        if (find(id) == nullptr) {
            return failure(
                PersonalLibraryError::NotFound,
                std::format("There is no personal {} with the id '{}'.", Traits::kNoun, id));
        }
        return std::nullopt;
    }

    std::vector<Entry> entries_{};
};

} // namespace ghostnote::core
