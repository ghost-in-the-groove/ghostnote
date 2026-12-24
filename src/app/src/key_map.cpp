// SPDX-License-Identifier: AGPL-3.0-or-later
#include "key_map.hpp"

#include "key_names.hpp"
#include "keyboard_guide.hpp"
#include "score_key_rules.hpp"
#include <QKeyCombination>
#include <QKeySequence>
#include <QSettings>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::app {

namespace {

// A command's keys by default: `keys` (portable text), the first the one its
// menu item showed before keys could be chosen, then the platform's standard
// keys for `standard` not among them (Ctrl+F4 to close on Windows).
struct DefaultKeys {
    std::string_view command;
    std::optional<QKeySequence::StandardKey> standard;
    std::array<std::string_view, 2> keys{};
};

using Standard = QKeySequence::StandardKey;

// In the menus' order. The keys the window had before they could be chosen.
const std::array kDefaults{
    DefaultKeys{.command = "file.new", .standard = Standard::New, .keys = {"Ctrl+N"}},
    DefaultKeys{.command = "file.open", .standard = Standard::Open, .keys = {"Ctrl+O"}},
    DefaultKeys{.command = "file.close", .standard = Standard::Close, .keys = {"Ctrl+W"}},
    DefaultKeys{.command = "file.save", .standard = Standard::Save, .keys = {"Ctrl+S"}},
    DefaultKeys{.command = "file.saveAs", .standard = Standard::SaveAs, .keys = {"Ctrl+Shift+S"}},
    DefaultKeys{.command = "file.exportPdf", .standard = Standard::Print, .keys = {"Ctrl+P"}},
    DefaultKeys{.command = "file.quit", .standard = std::nullopt, .keys = {"Ctrl+Q"}},
    DefaultKeys{.command = "edit.undo", .standard = Standard::Undo, .keys = {"Ctrl+Z"}},
    DefaultKeys{.command = "edit.redo", .standard = Standard::Redo, .keys = {"Ctrl+Y"}},
    DefaultKeys{.command = "edit.copy", .standard = std::nullopt, .keys = {"Ctrl+C"}},
    DefaultKeys{.command = "edit.paste", .standard = std::nullopt, .keys = {"Ctrl+V"}},
    DefaultKeys{.command = "edit.pasteAsNew", .standard = std::nullopt, .keys = {"Ctrl+Shift+V"}},
    DefaultKeys{.command = "edit.selectAll", .standard = std::nullopt, .keys = {"Ctrl+A"}},
    DefaultKeys{.command = "edit.insertMeasure", .standard = std::nullopt, .keys = {"Ctrl+Ins"}},
    DefaultKeys{
        .command = "edit.deleteMeasure", .standard = std::nullopt, .keys = {"Ctrl+Shift+Del"}},
    DefaultKeys{.command = "edit.insertMode", .standard = std::nullopt, .keys = {"Ctrl+Shift+I"}},
    DefaultKeys{
        .command = "edit.fillWithRests", .standard = std::nullopt, .keys = {"Ctrl+Shift+R"}},
    DefaultKeys{.command = "edit.chooseFrets", .standard = std::nullopt, .keys = {"Ctrl+Shift+F"}},
    DefaultKeys{.command = "edit.measure", .standard = std::nullopt, .keys = {"Ctrl+M"}},
    DefaultKeys{.command = "edit.chord", .standard = std::nullopt, .keys = {"Ctrl+K"}},
    DefaultKeys{.command = "edit.text", .standard = std::nullopt, .keys = {"Ctrl+T"}},
    DefaultKeys{.command = "edit.lyrics", .standard = std::nullopt, .keys = {"Ctrl+Shift+L"}},
    DefaultKeys{
        .command = "edit.preferences", .standard = Standard::Preferences, .keys = {"Ctrl+,"}},
    DefaultKeys{
        .command = "roll.resetVelocity", .standard = std::nullopt, .keys = {"Ctrl+Shift+D"}},
    DefaultKeys{
        .command = "roll.togglePlayedMode", .standard = std::nullopt, .keys = {"Ctrl+Shift+E"}},
    DefaultKeys{.command = "roll.resetTiming", .standard = std::nullopt, .keys = {"Ctrl+Shift+B"}},
    DefaultKeys{.command = "roll.quantize", .standard = std::nullopt, .keys = {"Ctrl+Shift+G"}},
    DefaultKeys{.command = "roll.humanize", .standard = std::nullopt, .keys = {"Ctrl+Shift+H"}},
    DefaultKeys{
        .command = "view.zoomIn", .standard = Standard::ZoomIn, .keys = {"Ctrl++", "Ctrl+="}},
    DefaultKeys{.command = "view.zoomOut", .standard = Standard::ZoomOut, .keys = {"Ctrl+-"}},
    DefaultKeys{.command = "view.fitWidth", .standard = std::nullopt, .keys = {"Ctrl+0"}},
    DefaultKeys{.command = "view.noteEffects", .standard = std::nullopt, .keys = {"F2"}},
    DefaultKeys{.command = "view.findSymbol", .standard = std::nullopt, .keys = {"/"}},
    DefaultKeys{.command = "view.songAndTracks", .standard = std::nullopt, .keys = {"Ctrl+I"}},
    DefaultKeys{.command = "view.tuner", .standard = std::nullopt, .keys = {"Ctrl+Shift+T"}},
    DefaultKeys{.command = "view.pianoRoll", .standard = std::nullopt, .keys = {"F3"}},
    DefaultKeys{.command = "panel.zoomIn", .standard = std::nullopt, .keys = {"Alt++", "Alt+="}},
    DefaultKeys{.command = "panel.zoomOut", .standard = std::nullopt, .keys = {"Alt+-"}},
    DefaultKeys{.command = "view.nextSong",
                .standard = Standard::NextChild,
                .keys = {"Ctrl+Tab", "Ctrl+PgDown"}},
    DefaultKeys{.command = "view.previousSong",
                .standard = Standard::PreviousChild,
                .keys = {"Ctrl+Shift+Tab", "Ctrl+PgUp"}},
    DefaultKeys{.command = "layout.moreRoom", .standard = std::nullopt, .keys = {"Alt+Right"}},
    DefaultKeys{.command = "layout.lessRoom", .standard = std::nullopt, .keys = {"Alt+Left"}},
    DefaultKeys{.command = "layout.noRoom", .standard = std::nullopt, .keys = {"Alt+0"}},
    DefaultKeys{.command = "layout.looser", .standard = std::nullopt, .keys = {"Ctrl+Alt+Right"}},
    DefaultKeys{.command = "layout.tighter", .standard = std::nullopt, .keys = {"Ctrl+Alt+Left"}},
    DefaultKeys{
        .command = "layout.spacedAsOthers", .standard = std::nullopt, .keys = {"Ctrl+Alt+Home"}},
    DefaultKeys{.command = "layout.systemBreak", .standard = std::nullopt, .keys = {"Ctrl+Return"}},
    DefaultKeys{
        .command = "layout.pageBreak", .standard = std::nullopt, .keys = {"Ctrl+Shift+Return"}},
    DefaultKeys{
        .command = "layout.keepWithBefore", .standard = std::nullopt, .keys = {"Alt+Return"}},
    DefaultKeys{.command = "sound.play", .standard = std::nullopt, .keys = {"Space"}},
    DefaultKeys{.command = "sound.stop", .standard = std::nullopt, .keys = {"Home"}},
    DefaultKeys{.command = "sound.loop", .standard = std::nullopt, .keys = {"Ctrl+L"}},
    DefaultKeys{.command = "sound.slower", .standard = std::nullopt, .keys = {"Ctrl+Shift+Down"}},
    DefaultKeys{.command = "sound.faster", .standard = std::nullopt, .keys = {"Ctrl+Shift+Up"}},
    DefaultKeys{.command = "help.findCommand",
                .standard = std::nullopt,
                .keys = {"Ctrl+E", "Ctrl+Shift+P"}},
    DefaultKeys{
        .command = "help.keyboardGuide", .standard = Standard::HelpContents, .keys = {"F1"}},
};

constexpr std::string_view kDefaultPreset = "ghostnote";
constexpr auto kGroup = "keys";
constexpr auto kPresetKey = "keyPreset";

constexpr std::array<std::string_view, 4> kPresets{
    "ghostnote",
    "guitar-pro",
    "musescore",
    "dorico",
};

struct PresetOverride {
    std::string_view command;
    std::array<std::string_view, 2> keys{};
};

// Published non-typing shortcuts that differ from Ghostnote's defaults,
// paired with collision-free fallbacks when a shared key moves.
constexpr std::array<PresetOverride, 5> kGuitarProOverrides{{
    {.command = "edit.measure", .keys = {"Ctrl+T"}},
    {.command = "edit.text", .keys = {"Alt+T"}},
    {.command = "view.songAndTracks", .keys = {"F3"}},
    {.command = "view.pianoRoll", .keys = {"F7"}},
    {.command = "sound.loop", .keys = {"F9"}},
}};

constexpr std::array<PresetOverride, 7> kMuseScoreOverrides{{
    {.command = "edit.redo", .keys = {"Ctrl+Shift+Z"}},
    {.command = "edit.lyrics", .keys = {"Ctrl+L"}},
    {.command = "view.noteEffects", .keys = {"F9"}},
    {.command = "view.songAndTracks", .keys = {"F10"}},
    {.command = "layout.systemBreak", .keys = {"Ctrl+Shift+Return"}},
    {.command = "layout.pageBreak", .keys = {"Ctrl+Return"}},
    {.command = "sound.loop", .keys = {"Ctrl+Shift+L"}},
}};

constexpr std::array<PresetOverride, 7> kDoricoOverrides{{
    {.command = "edit.redo", .keys = {"Ctrl+Shift+Z"}},
    {.command = "edit.chord", .keys = {"Alt+Shift+Q"}},
    {.command = "edit.text", .keys = {"Alt+Shift+X"}},
    {.command = "edit.lyrics", .keys = {"Alt+Shift+L"}},
    {.command = "view.songAndTracks", .keys = {"Ctrl+1"}},
    {.command = "view.pianoRoll", .keys = {"Ctrl+8"}},
    {.command = "sound.loop", .keys = {"Ctrl+Shift+L"}},
}};

QLatin1StringView latin1(std::string_view text) {
    return QLatin1StringView(text.data(), static_cast<qsizetype>(text.size()));
}

bool isPreset(const QString& preset) {
    return std::ranges::any_of(kPresets,
                               [&preset](std::string_view id) { return preset == latin1(id); });
}

std::span<const PresetOverride> overridesFor(const QString& preset) {
    if (preset == QLatin1StringView("guitar-pro")) {
        return kGuitarProOverrides;
    }
    if (preset == QLatin1StringView("musescore")) {
        return kMuseScoreOverrides;
    }
    if (preset == QLatin1StringView("dorico")) {
        return kDoricoOverrides;
    }
    return {};
}

// One key, Enter as Return, Shift and Tab as Backtab (as a key event has
// it) and the keypad as the keys it types.
std::optional<QKeyCombination> combination(const QKeySequence& sequence) {
    if (sequence.count() != 1) {
        return std::nullopt;
    }
    QKeyCombination key = sequence[0];
    Qt::Key code = key.key();
    if (code == Qt::Key_Enter) {
        code = Qt::Key_Return;
    } else if (code == Qt::Key_Tab && key.keyboardModifiers().testFlag(Qt::ShiftModifier)) {
        code = Qt::Key_Backtab;
    }
    if (code == Qt::Key_unknown || code == 0) {
        return std::nullopt;
    }
    return QKeyCombination(key.keyboardModifiers() & ~Qt::KeypadModifier, code);
}

QString portableText(const QKeySequence& sequence) {
    const std::optional<QKeyCombination> key = combination(sequence);
    return key ? QKeySequence(*key).toString(QKeySequence::PortableText) : QString();
}

// `text` (portable) the way keys are compared: "" when it is no key.
QString normal(const QString& text) {
    return portableText(QKeySequence(text, QKeySequence::PortableText));
}

const DefaultKeys* defaultsOf(const QString& command) {
    const auto found = std::ranges::find_if(kDefaults, [&command](const DefaultKeys& keys) {
        return command ==
               QLatin1StringView(keys.command.data(), static_cast<qsizetype>(keys.command.size()));
    });
    return found == kDefaults.end() ? nullptr : &*found;
}

bool isModifier(Qt::Key key) {
    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
        return true;
    default:
        return false;
    }
}

// A letter, a digit or a sign of any layout.
bool isCharacter(Qt::Key key) {
    return key != Qt::Key_Space && key < Qt::Key_Escape;
}

// Keys that type or move the caret in the score with Shift or none.
bool types(Qt::Key key) {
    if (isCharacter(key)) {
        return key != Qt::Key_Slash; // the score reads none (ADR-0477)
    }
    switch (key) {
    case Qt::Key_Escape:
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
    case Qt::Key_Backspace:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Insert:
    case Qt::Key_Delete:
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        return true;
    default:
        return false;
    }
}

std::unique_ptr<QSettings> settingsAt(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

} // namespace

KeyMap::KeyMap(QObject* parent) : QObject(parent) {
    refresh();
}

QStringList KeyMap::defaultCommands() {
    QStringList commands;
    commands.reserve(static_cast<qsizetype>(kDefaults.size()));
    for (const DefaultKeys& keys : kDefaults) {
        commands << QString::fromLatin1(keys.command.data(),
                                        static_cast<qsizetype>(keys.command.size()));
    }
    return commands;
}

QStringList KeyMap::presets() {
    QStringList ids;
    ids.reserve(static_cast<qsizetype>(kPresets.size()));
    for (const std::string_view id : kPresets) {
        ids << QString::fromLatin1(id.data(), static_cast<qsizetype>(id.size()));
    }
    return ids;
}

QString KeyMap::presetLabel(const QString& preset) {
    if (preset == QLatin1StringView("ghostnote")) {
        return tr("Ghostnote");
    }
    if (preset == QLatin1StringView("guitar-pro")) {
        return tr("Guitar Pro");
    }
    if (preset == QLatin1StringView("musescore")) {
        return tr("MuseScore");
    }
    if (preset == QLatin1StringView("dorico")) {
        return tr("Dorico");
    }
    return {};
}

QVariantList KeyMap::presetKeys(const QString& preset) const {
    const bool own = preset == latin1(kDefaultPreset);
    const auto first = [this](const QStringList& keys) {
        return keys.isEmpty() ? QString() : label(keys.front());
    };
    QVariantList changes;
    for (const PresetOverride& entry : own ? std::span(kDoricoOverrides) : overridesFor(preset)) {
        const QString command = latin1(entry.command);
        changes.append(QVariantMap{
            {QStringLiteral("command"), command},
            {QStringLiteral("keys"), first(defaultKeys(command, preset))},
            {QStringLiteral("own"), first(defaultKeys(command))},
        });
    }
    return changes;
}

QStringList KeyMap::defaultKeys(const QString& command) {
    const DefaultKeys* defaults = defaultsOf(command);
    if (defaults == nullptr) {
        return {};
    }
    QStringList keys;
    const auto add = [&keys](const QString& key) {
        if (!key.isEmpty() && !keys.contains(key)) {
            keys << key;
        }
    };
    for (const std::string_view key : defaults->keys) {
        if (!key.empty()) {
            add(normal(QString::fromLatin1(key.data(), static_cast<qsizetype>(key.size()))));
        }
    }
    if (defaults->standard) {
        for (const QKeySequence& key : QKeySequence::keyBindings(*defaults->standard)) {
            add(portableText(key));
        }
    }
    return keys;
}

QStringList KeyMap::defaultKeys(const QString& command, const QString& preset) {
    if (!isPreset(preset)) {
        return {};
    }
    if (preset != latin1(kDefaultPreset)) {
        const std::span<const PresetOverride> overrides = overridesFor(preset);
        const auto found = std::ranges::find_if(overrides, [&command](const PresetOverride& entry) {
            return command == latin1(entry.command);
        });
        if (found != overrides.end()) {
            QStringList keys;
            for (const std::string_view key : found->keys) {
                if (!key.empty()) {
                    const QString normalized =
                        normal(QString::fromLatin1(key.data(), static_cast<qsizetype>(key.size())));
                    if (!normalized.isEmpty() && !keys.contains(normalized)) {
                        keys << normalized;
                    }
                }
            }
            return keys;
        }
    }
    return defaultKeys(command);
}

void KeyMap::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        const std::unique_ptr<QSettings> settings = settingsAt(settingsFile_);
        const QString savedPreset = settings->value(QLatin1StringView(kPresetKey)).toString();
        const QString nextPreset =
            isPreset(savedPreset)
                ? savedPreset
                : QString::fromLatin1(kDefaultPreset.data(),
                                      static_cast<qsizetype>(kDefaultPreset.size()));
        const bool presetWasChanged = (nextPreset != preset_);
        preset_ = nextPreset;
        settings->beginGroup(QLatin1StringView(kGroup));
        chosen_.clear();
        // Two programs open at once may each have given a key to a command.
        QStringList taken;
        for (const QString& command : settings->childKeys()) {
            QStringList keys;
            for (const QString& key : settings->value(command).toStringList()) {
                if (const QString kept = normal(key);
                    !kept.isEmpty() && refusal(kept).isEmpty() && !taken.contains(kept)) {
                    keys << kept;
                }
            }
            taken << keys;
            if (keys != defaultKeys(command, preset_)) {
                chosen_.insert(command, keys);
            }
        }
        settings->endGroup();
        kept_ = chosen_;
        keptPreset_ = preset_;
        refresh();
        if (presetWasChanged) {
            emit presetChanged();
        }
    }
    emit rememberChanged();
}

void KeyMap::setPreset(const QString& preset) {
    if (preset == preset_ || !isPreset(preset)) {
        return;
    }
    preset_ = preset;
    store();
    refresh();
    emit presetChanged();
}

void KeyMap::setSettingsFile(const QString& file) {
    settingsFile_ = file;
}

void KeyMap::setMenuTitles(const QStringList& titles) {
    if (titles == menuTitles_) {
        return;
    }
    menuTitles_ = titles;
    emit menuTitlesChanged();
}

bool KeyMap::takenByChosen(const QString& key) const {
    for (auto it = chosen_.constBegin(); it != chosen_.constEnd(); ++it) {
        if (it->contains(key)) {
            return true;
        }
    }
    return false;
}

QStringList KeyMap::keys(const QString& command) const {
    const auto found = chosen_.constFind(command);
    if (found != chosen_.constEnd()) {
        return *found;
    }
    QStringList result = defaultKeys(command, preset_);
    if (!chosen_.isEmpty()) {
        result.removeIf([this](const QString& key) { return takenByChosen(key); });
    }
    return result;
}

bool KeyMap::isDefault(const QString& command) const {
    return !chosen_.contains(command);
}

void KeyMap::refresh() {
    labels_.clear();
    sequences_.clear();
    const auto add = [this](const QString& command, const QStringList& keys) {
        labels_.insert(command, keys.isEmpty() ? QString() : label(keys.front()));
        QStringList all;
        for (const QString& key : keys) {
            all << key;
            if (key.endsWith(QLatin1StringView("Return"))) {
                all << key.chopped(6) + QStringLiteral("Enter");
            }
        }
        sequences_.insert(command, all);
    };
    for (const QString& command : defaultCommands()) {
        add(command, keys(command));
    }
    for (auto it = chosen_.constBegin(); it != chosen_.constEnd(); ++it) {
        add(it.key(), *it);
    }
    emit changed();
}

QString KeyMap::owner(const QString& key) const {
    const QString wanted = normal(key);
    if (wanted.isEmpty()) {
        return {};
    }
    for (auto it = chosen_.constBegin(); it != chosen_.constEnd(); ++it) {
        if (it->contains(wanted)) {
            return it.key();
        }
    }
    for (const QString& command : defaultCommands()) {
        if (!chosen_.contains(command) && defaultKeys(command, preset_).contains(wanted)) {
            return command;
        }
    }
    return {};
}

QString KeyMap::refusal(const QString& key) const {
    const std::optional<QKeyCombination> pressed =
        combination(QKeySequence(key, QKeySequence::PortableText));
    if (!pressed || isModifier(pressed->key())) {
        return tr("Press the keys to give it, with Ctrl or Alt if they type.");
    }
    const bool plain = (pressed->keyboardModifiers() & ~Qt::ShiftModifier) == Qt::NoModifier;
    // The keys the score reads with Ctrl or Alt, by the rules it follows
    // (ADR-0032, ADR-0050): kept for it whatever the modifiers say.
    static const std::vector<QKeyCombination> kept = reservedScoreKeys();
    const bool score = std::ranges::find(kept, *pressed) != kept.end();
    if ((plain && types(pressed->key())) || score) {
        return tr("%1 types in the score or moves through it: choose keys with Ctrl or Alt, "
                  "or a function key.")
            .arg(label(QKeySequence(*pressed).toString(QKeySequence::PortableText)));
    }
    // Windows takes AltGr for Ctrl and Alt: on keyboards with AltGr (French,
    // German, Spanish...) the keys would be the character it types there, in
    // the score and in every text field.
    const Qt::KeyboardModifiers altGr = Qt::ControlModifier | Qt::AltModifier;
    if ((pressed->keyboardModifiers() & altGr) == altGr && isCharacter(pressed->key())) {
        return tr("%1 is AltGr on many keyboards, which types a character with it: choose "
                  "other keys.")
            .arg(label(QKeySequence(*pressed).toString(QKeySequence::PortableText)));
    }
    // The menu bar takes its menus' keys first (none on macOS, where a title
    // has no such letter).
    const QKeySequence wanted(*pressed);
    for (const QString& title : menuTitles_) {
        if (QKeySequence::mnemonic(title) == wanted) {
            return tr("%1 opens the “%2” menu: choose other keys.")
                .arg(label(wanted.toString(QKeySequence::PortableText)),
                     QString(title).remove(QLatin1Char('&')));
        }
    }
    return {};
}

QString KeyMap::portable(int key, int modifiers) const {
    const auto code = static_cast<Qt::Key>(key);
    if (isModifier(code)) {
        return {};
    }
    Qt::KeyboardModifiers held(modifiers);
    // A digit or a sign that took Shift to type (a digit on AZERTY, "+" or
    // "!" on most keyboards) is matched without it, as Qt matches shortcuts:
    // kept with Shift, the keys could never be pressed again. A letter keeps
    // its Shift.
    const bool letter = code >= Qt::Key_A && code <= Qt::Key_Z;
    if (isCharacter(code) && !letter && !held.testFlag(Qt::KeypadModifier)) {
        held &= ~Qt::ShiftModifier;
    }
    const QKeyCombination pressed(held, code);
    return portableText(QKeySequence(pressed));
}

QString KeyMap::label(const QString& key) const {
    const QKeySequence sequence(key, QKeySequence::PortableText);
    // Shift with Tab arrives as Backtab: written as the keys pressed.
    if (sequence.count() == 1 && sequence[0].key() == Qt::Key_Backtab) {
        return nativeKeys(QKeySequence(
            QKeyCombination(sequence[0].keyboardModifiers() | Qt::ShiftModifier, Qt::Key_Tab)));
    }
    return nativeKeys(sequence);
}

QString KeyMap::tip(const QString& text, const QString& keys) const {
    // The shared tool tip (ToolTipStyle.qml) draws what follows the unit
    // separator as a keycap.
    return keys.isEmpty() ? text : text + QChar(0x1F) + keys;
}

QVariantList KeyMap::guide() const {
    QVariantList sections;
    for (const GuideSection& section : keyboardGuide()) {
        QVariantList lines;
        lines.reserve(static_cast<qsizetype>(section.lines.size()));
        for (const GuideLine& line : section.lines) {
            QStringList shown;
            for (const QString& key : line.command.isEmpty() ? line.keys : keys(line.command)) {
                shown << label(key);
            }
            lines << QVariantMap{{QStringLiteral("keys"), shown},
                                 {QStringLiteral("through"), line.through},
                                 {QStringLiteral("what"), line.what}};
        }
        sections << QVariantMap{{QStringLiteral("title"), section.title},
                                {QStringLiteral("effects"), section.effects},
                                {QStringLiteral("lines"), lines}};
    }
    return sections;
}

void KeyMap::addKey(const QString& command, const QString& key) {
    const QString added = normal(key);
    if (command.isEmpty() || added.isEmpty() || !refusal(added).isEmpty()) {
        return;
    }
    QStringList now = keys(command);
    if (now.contains(added)) {
        return;
    }
    if (const QString had = owner(added); !had.isEmpty()) {
        QStringList left = keys(had);
        left.removeAll(added);
        set(had, left);
    }
    now << added;
    set(command, now);
    store();
    refresh();
}

void KeyMap::removeKey(const QString& command, const QString& key) {
    QStringList now = keys(command);
    if (now.removeAll(normal(key)) == 0) {
        return;
    }
    set(command, now);
    store();
    refresh();
}

void KeyMap::restore(const QString& command) {
    if (isDefault(command)) {
        return;
    }
    const QStringList defaults = defaultKeys(command, preset_);
    for (const QString& key : defaults) {
        if (const QString had = owner(key); !had.isEmpty() && had != command) {
            QStringList left = keys(had);
            left.removeAll(key);
            set(had, left);
        }
    }
    chosen_.remove(command);
    store();
    refresh();
}

void KeyMap::restoreAll() {
    if (chosen_.isEmpty()) {
        return;
    }
    chosen_.clear();
    store();
    refresh();
}

void KeyMap::set(const QString& command, const QStringList& keys) {
    if (keys == defaultKeys(command, preset_)) {
        chosen_.remove(command);
    } else {
        chosen_.insert(command, keys);
    }
}

void KeyMap::store() {
    if (!remember_) {
        return;
    }
    // Only what changed here: another program open at once keeps its own.
    const std::unique_ptr<QSettings> settings = settingsAt(settingsFile_);
    if (preset_ != keptPreset_) {
        if (preset_ == latin1(kDefaultPreset)) {
            settings->remove(QLatin1StringView(kPresetKey));
        } else {
            settings->setValue(QLatin1StringView(kPresetKey), preset_);
        }
    }
    settings->beginGroup(QLatin1StringView(kGroup));
    for (auto it = kept_.constBegin(); it != kept_.constEnd(); ++it) {
        if (!chosen_.contains(it.key())) {
            settings->remove(it.key());
        }
    }
    for (auto it = chosen_.constBegin(); it != chosen_.constEnd(); ++it) {
        const auto was = kept_.constFind(it.key());
        if (was == kept_.constEnd() || *was != *it) {
            settings->setValue(it.key(), *it);
        }
    }
    settings->endGroup();
    kept_ = chosen_;
    keptPreset_ = preset_;
}

} // namespace ghostnote::app
