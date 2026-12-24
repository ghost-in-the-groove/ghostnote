// SPDX-License-Identifier: AGPL-3.0-or-later
// QML types whose classes live in ghostnote_app_view, where the app tests reach
// them without a QML engine.
#pragma once

#include <QObject>
#include <QtQml/qqmlengine.h>
#include <QtQml/qqmlregistration.h>
#include <chord_library_model.hpp>
#include <command_search.hpp>
#include <instrument_choices.hpp>
#include <key_map.hpp>
#include <lower_panel.hpp>
#include <panel_layout.hpp>
#include <recent_scores.hpp>
#include <score_marks.hpp>
#include <song_template_chooser.hpp>
#include <symbol_preferences.hpp>
#include <themes.hpp>
#include <updates.hpp>
#include <window_state.hpp>

namespace ghostnote::app {

/// ChordLibraryModel, as `ChordLibraryModel` in Ghostnote.App: personal
/// chord libraries, favourites, filtering and target recall (CH-14).
struct ChordLibraryModelForeign {
    Q_GADGET
    QML_FOREIGN(ChordLibraryModel)
    QML_NAMED_ELEMENT(ChordLibraryModel)
};

/// CommandSearch, as `CommandSearch` in Ghostnote.App (ADR-0135).
struct CommandSearchForeign {
    Q_GADGET
    QML_FOREIGN(CommandSearch)
    QML_NAMED_ELEMENT(CommandSearch)
};

/// KeyMap, as the singleton `KeyMap` in Ghostnote.App (ADR-0202): one map of
/// keys for every window and dialog.
struct KeyMapForeign {
    Q_GADGET
    QML_FOREIGN(KeyMap)
    QML_NAMED_ELEMENT(KeyMap)
    QML_SINGLETON

public:
    static KeyMap* create(QQmlEngine*, QJSEngine*) { return new KeyMap; }
};

/// LowerLanes, as `LowerLanes` in Ghostnote.App (ADR-0265).
struct LowerLanesForeign {
    Q_GADGET
    QML_FOREIGN(LowerLanes)
    QML_NAMED_ELEMENT(LowerLanes)
};

/// TimeAxis, the type of the lower panel's time axis in QML, made there as
/// `TimeAxis` on the score's sequence (ScoreTimeAxis, ADR-0265).
struct TimeAxisForeign {
    Q_GADGET
    QML_FOREIGN(TimeAxis)
    QML_ANONYMOUS
};

/// RecentScores, as `RecentScores` in Ghostnote.App.
struct RecentScoresForeign {
    Q_GADGET
    QML_FOREIGN(RecentScores)
    QML_NAMED_ELEMENT(RecentScores)
};

/// SongTemplateChooser, as `SongTemplateChooser` in Ghostnote.App: built-in
/// and personal song templates with preview and management (IT-11, IT-12).
struct SongTemplateChooserForeign {
    Q_GADGET
    QML_FOREIGN(SongTemplateChooser)
    QML_NAMED_ELEMENT(SongTemplateChooser)
};

/// InstrumentChoices, as `InstrumentChoices` in Ghostnote.App: user favourites
/// and recent instrument choices, separate from the read-only catalogue.
struct InstrumentChoicesForeign {
    Q_GADGET
    QML_FOREIGN(InstrumentChoices)
    QML_NAMED_ELEMENT(InstrumentChoices)
};

/// Themes, as the singleton `Themes` in Ghostnote.App (ADR-0288): the theme
/// every window and dialog shows, which Theme.qml reads its colours from.
struct ThemesForeign {
    Q_GADGET
    QML_FOREIGN(Themes)
    QML_NAMED_ELEMENT(Themes)
    QML_SINGLETON

public:
    static Themes* create(QQmlEngine*, QJSEngine*) { return new Themes; }
};

/// ThemeColours, the type of `Themes.colours`, read in QML by name.
struct ThemeColoursForeign {
    Q_GADGET
    QML_FOREIGN(ThemeColours)
    QML_ANONYMOUS
};

/// PageColours, the type of `Themes.page`, read in QML by name.
struct PageColoursForeign {
    Q_GADGET
    QML_FOREIGN(PageColours)
    QML_ANONYMOUS
};

/// ScoreMarks, as the singleton `ScoreMarks` in Ghostnote.App (ADR-0491), and
/// MarkLook, the type of what it says of each mark, read in QML by name.
struct ScoreMarksForeign {
    Q_GADGET
    QML_FOREIGN(ScoreMarks)
    QML_NAMED_ELEMENT(ScoreMarks)
    QML_SINGLETON

public:
    static ScoreMarks* create(QQmlEngine*, QJSEngine*) { return new ScoreMarks; }
};

struct MarkLookForeign {
    Q_GADGET
    QML_FOREIGN(MarkLook)
    QML_ANONYMOUS
};

/// Updates, as `Updates` in Ghostnote.App (ADR-0192).
struct UpdatesForeign {
    Q_GADGET
    QML_FOREIGN(Updates)
    QML_NAMED_ELEMENT(Updates)
};

/// PanelLayout, as `PanelLayout` in Ghostnote.App (ADR-0421), with its edges
/// and its panels, which only it makes.
struct PanelLayoutForeign {
    Q_GADGET
    QML_FOREIGN(PanelLayout)
    QML_NAMED_ELEMENT(PanelLayout)
};

struct PanelPlaceForeign {
    Q_GADGET
    QML_FOREIGN(PanelPlace)
    QML_NAMED_ELEMENT(PanelPlace)
    QML_UNCREATABLE("Each PanelLayout makes its edges.")
};

struct PanelEntryForeign {
    Q_GADGET
    QML_FOREIGN(PanelEntry)
    QML_NAMED_ELEMENT(PanelEntry)
    QML_UNCREATABLE("Each PanelLayout makes its panels.")
};

/// SymbolPreferences, as `SymbolPreferences` in Ghostnote.App (ADR-0476).
struct SymbolPreferencesForeign {
    Q_GADGET
    QML_FOREIGN(SymbolPreferences)
    QML_NAMED_ELEMENT(SymbolPreferences)
};

/// WindowState, as `WindowState` in Ghostnote.App.
struct WindowStateForeign {
    Q_GADGET
    QML_FOREIGN(WindowState)
    QML_NAMED_ELEMENT(WindowState)
};

} // namespace ghostnote::app
