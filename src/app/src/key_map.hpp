// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys of the window's commands, as they come and as the player chose
// them (ADR-0202), apart from QML so that they are tested.
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace ghostnote::app {

/// Which keys run which command of the window. Each command is named by an id
/// that stays from one start and one language to the next ("file.open",
/// "edit.chord"); the menus' items carry it. A command has keys by default
/// from the active preset ("ghostnote", "guitar-pro", "musescore", "dorico"):
/// the ones Ghostnote's menu item showed first, then the platform's standard
/// ones where it has some (Ctrl+F4 to close on Windows), overridden for shared
/// non-typing commands by the chosen preset; the player can give a command
/// others, take its keys away or restore them, and player-chosen keys always
/// win over the preset's. A key runs one command only: given to another, it
/// leaves the one that had it. Keys that type in the score (letters, digits,
/// arrows, Delete...) cannot be given.
///
/// The active preset (when not "ghostnote") and the keys chosen are kept in
/// the settings, under "keyPreset" and "keys", only for the commands whose keys
/// are not the active preset's defaults, and only while `remember` is on (off
/// for checks and screenshots); they are read when it turns on.
class KeyMap : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    /// The active default key set: "ghostnote", "guitar-pro", "musescore" or
    /// "dorico". Unknown ids are ignored.
    Q_PROPERTY(QString preset READ preset WRITE setPreset NOTIFY presetChanged)
    /// The first key of each command as the platform writes it, for the
    /// menus and the tooltips: {"file.open": "Ctrl+O"}; empty for a command
    /// without keys.
    Q_PROPERTY(QVariantMap labels READ labels NOTIFY changed)
    /// Each command's keys as a Shortcut takes them, Return also as Enter:
    /// {"layout.systemBreak": ["Ctrl+Return", "Ctrl+Enter"]}.
    Q_PROPERTY(QVariantMap sequences READ sequences NOTIFY changed)
    /// The titles of the menu bar's menus in the language shown, with the "&"
    /// before the letter that opens each with Alt ("&File"): those keys are
    /// the menus' and no command is given them. Set before `remember`, so
    /// that keys kept from another language are left out too.
    Q_PROPERTY(QStringList menuTitles READ menuTitles WRITE setMenuTitles NOTIFY menuTitlesChanged)

public:
    explicit KeyMap(QObject* parent = nullptr);

    /// The commands that have keys by default, in the menus' order.
    [[nodiscard]] static QStringList defaultCommands();
    /// The built-in key sets, in the picker's order.
    Q_INVOKABLE [[nodiscard]] static QStringList presets();
    /// The translated display name of `preset`, or empty when unknown.
    Q_INVOKABLE [[nodiscard]] static QString presetLabel(const QString& preset);
    /// What choosing `preset` changes, for a preview of it: {command, keys,
    /// own} with the keys as the platform writes them, `own` Ghostnote's. For
    /// Ghostnote's own set, the same commands another set changes.
    Q_INVOKABLE [[nodiscard]] QVariantList presetKeys(const QString& preset) const;
    /// A command's keys by default in Ghostnote's own set, as portable text
    /// ("Ctrl+O"): the one its menu item shows first, then the platform's
    /// standard keys; none for a command without.
    [[nodiscard]] static QStringList defaultKeys(const QString& command);
    /// A command's keys by default in `preset`, as portable text; none for an
    /// unknown command or preset.
    [[nodiscard]] static QStringList defaultKeys(const QString& command, const QString& preset);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);
    [[nodiscard]] QString preset() const { return preset_; }
    void setPreset(const QString& preset);
    /// Keeps the keys in this INI file instead of the app's settings (tests).
    void setSettingsFile(const QString& file);

    [[nodiscard]] QStringList menuTitles() const { return menuTitles_; }
    void setMenuTitles(const QStringList& titles);

    [[nodiscard]] QVariantMap labels() const { return labels_; }
    [[nodiscard]] QVariantMap sequences() const { return sequences_; }

    /// A command's keys as portable text, the first shown in the menus.
    Q_INVOKABLE [[nodiscard]] QStringList keys(const QString& command) const;
    /// Whether a command has its keys by default.
    Q_INVOKABLE [[nodiscard]] bool isDefault(const QString& command) const;
    /// Whether any command's keys are not the defaults.
    Q_INVOKABLE [[nodiscard]] bool anyChosen() const { return !chosen_.isEmpty(); }
    /// The command whose keys include `key` (portable text), else empty.
    Q_INVOKABLE [[nodiscard]] QString owner(const QString& key) const;
    /// Why `key` cannot be given to a command, empty when it can: it types
    /// in the score, it is AltGr and a character (Ctrl+Alt+0 types "}" on a
    /// German keyboard), it opens a menu, or it is no key.
    Q_INVOKABLE [[nodiscard]] QString refusal(const QString& key) const;
    /// The key a key event pressed, as portable text: Enter as Return, the
    /// keypad as the keys it types, a digit or a sign without the Shift it
    /// took to type ("Ctrl+1" for Ctrl, Shift and 1 on AZERTY), as Qt matches
    /// shortcuts; empty while only modifiers are down.
    Q_INVOKABLE [[nodiscard]] QString portable(int key, int modifiers) const;
    /// `key` (portable text) as the platform writes it ("⌘O" on macOS).
    Q_INVOKABLE [[nodiscard]] QString label(const QString& key) const;
    /// A tooltip: `text`, then `keys` (a label) when there are some, joined
    /// by a unit separator: the tip draws them as a keycap at its right
    /// (ToolTipStyle.qml). `KeyMap.tip(qsTr("Close song"),
    /// KeyMap.labels["file.close"])`.
    Q_INVOKABLE [[nodiscard]] QString tip(const QString& text, const QString& keys) const;
    /// The keyboard guide (keyboardGuide(), ADR-0205) as Help ▸ Keyboard
    /// guide shows it: [{title, effects, lines: [{keys, through, what}]}],
    /// each key as the platform writes it, a command's line with the keys the
    /// player gives it now (none: no keys).
    Q_INVOKABLE [[nodiscard]] QVariantList guide() const;

    /// Gives `key` to `command`, after its other keys, taking it from the
    /// command that had it. Nothing for a key refusal() refuses.
    Q_INVOKABLE void addKey(const QString& command, const QString& key);
    /// Takes `key` from `command`.
    Q_INVOKABLE void removeKey(const QString& command, const QString& key);
    /// Gives `command` its keys by default again, taking them from the
    /// commands they were given to.
    Q_INVOKABLE void restore(const QString& command);
    /// Every command's keys by default.
    Q_INVOKABLE void restoreAll();

signals:
    void rememberChanged();
    void presetChanged();
    void changed();
    void menuTitlesChanged();

private:
    // Whether any player-chosen command currently owns `key` (portable text).
    [[nodiscard]] bool takenByChosen(const QString& key) const;
    // Sets a command's keys, kept apart only when not the active preset's defaults.
    void set(const QString& command, const QStringList& keys);
    // Writes what changed of the preset and the keys chosen to the settings,
    // while remember_.
    void store();
    // Works out labels_ and sequences_ again, then emits changed().
    void refresh();

    QHash<QString, QStringList> chosen_; // commands whose keys are not the defaults
    QString preset_ = QStringLiteral("ghostnote");
    // Both as they were last read from the settings or written to them.
    QHash<QString, QStringList> kept_;
    QString keptPreset_ = preset_;
    // Worked out once a change, not at each of the menus' many reads.
    QVariantMap labels_;
    QVariantMap sequences_;
    QStringList menuTitles_;
    bool remember_ = false;
    QString settingsFile_;
};

} // namespace ghostnote::app
