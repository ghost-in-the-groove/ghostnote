// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets the window offers (ADR-0413, section 7; ADR-0457): Ghostnote's
// own (core's table of named settings, ADR-0430, and the preset files carried
// in the program) and the player's (the preset files of the settings
// folder's "presets"), listed for one kind of effect or for whole chains,
// found by words, saved and deleted. Whatever holds the effects uses it: the
// chain's editor, and a rig's.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>

#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::app {

class EffectPresetStore {
public:
    /// Where a preset comes from.
    enum class Source : std::uint8_t {
        Table,   ///< core's table of named settings of a kind (ADR-0430)
        Builtin, ///< a preset file carried in the program
        Player,  ///< a preset file of the player's folder
    };

    /// One preset as a list shows it.
    struct Entry {
        Source source = Source::Table;
        /// Its name as the window writes it (Ghostnote's translated).
        QString title;
        QStringList tags;
        /// The player's: its file's name in the folder; Ghostnote's: the name
        /// `ghostnote-cli` calls it by.
        QString file;
        /// The kind of effect it is for; none for a chain's.
        std::optional<core::EffectKind> kind;
        /// A table preset's place in core::effectPresets(kind).
        std::size_t table = 0;
        /// What a file holds; none for a table preset and a file that could
        /// not be read.
        std::shared_ptr<const core::PresetFile> preset;
        /// Why the file could not be read, or what was left out of it.
        QString problem;

        /// Whether choosing it would open something: a table preset, or a file read.
        [[nodiscard]] bool usable() const noexcept { return source == Source::Table || preset; }
    };

    /// The store of the window: the "presets" folder of the app's data folder.
    [[nodiscard]] static EffectPresetStore& shared();

    explicit EffectPresetStore(std::filesystem::path folder);

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    /// Uses another folder (a test's): its files are read when next asked for.
    void setFolder(std::filesystem::path folder);

    /// The presets of an effect of `kind` that `search` finds (words in the
    /// name or tags): Ghostnote's first, its table's then its files', then
    /// the player's by title. The folder is read the first time.
    [[nodiscard]] std::vector<Entry> effectPresets(core::EffectKind kind, const QString& search);
    /// The same for whole chains.
    [[nodiscard]] std::vector<Entry> chainPresets(const QString& search);

    /// The values preset `entry` gives an effect `now` of its kind, every
    /// parameter in order: a file's every value; a table preset's named
    /// values over `now`'s. Empty when the entry opens nothing into it.
    [[nodiscard]] static std::vector<double> valuesFor(const Entry& entry, const core::Effect& now);

    /// The tag that makes a player's preset the player's own default for its
    /// kind: a block of that kind starts from it (ADR-0457).
    static constexpr std::string_view kDefaultTag = core::kDefaultPresetTag;
    /// The player's own default for `kind`: the first of the player's presets
    /// of the kind (by title) tagged kDefaultTag that opens; none for no such file.
    [[nodiscard]] std::optional<Entry> defaultOf(core::EffectKind kind);

    /// The player's preset of `kind` (of whole chains for none) called `name`,
    /// capitals aside; none for no such one. Saving under that name writes over
    /// it, so that no two of the player's are called alike.
    [[nodiscard]] std::optional<Entry> playersNamed(std::optional<core::EffectKind> kind,
                                                    const QString& name);
    /// Whether `file` is one of the player's.
    [[nodiscard]] bool holds(const QString& file);

    /// Writes `preset` into the folder as a new file named after it, or over
    /// the player's file `replace`. Returns the file's name, or why nothing
    /// was written.
    [[nodiscard]] std::expected<QString, QString> save(const core::PresetFile& preset,
                                                       const QString& replace = {});
    /// Deletes the player's file `file`.
    [[nodiscard]] std::expected<void, QString> remove(const QString& file);
    /// Reads the folder again when next asked (another program may have
    /// changed it).
    void forget() noexcept { listed_ = false; }

    /// How many of the player's files are listed, and why the folder could
    /// not be (empty when it could).
    [[nodiscard]] std::size_t playerCount();
    [[nodiscard]] const QString& problem() const noexcept { return problem_; }

private:
    void ensureListed();
    [[nodiscard]] std::vector<Entry> listed(std::optional<core::EffectKind> kind,
                                            const QString& search);

    std::filesystem::path folder_;
    bool listed_ = false;
    QString problem_;
    std::vector<Entry> player_; // the player's files, by title
};

/// A preset's tags as the window writes them: "warm, vocal".
[[nodiscard]] QString presetTagsText(std::span<const std::string> tags);

} // namespace ghostnote::app
