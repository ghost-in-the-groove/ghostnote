// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours of the window as they would be with one option of Settings at a
// value it does not have: what the previews are drawn in (ADR-0490).
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    required property PreferenceValues values
    /// The option on show and the value it is shown with.
    property string prefId
    property var value

    /// What an option is worth on this stage.
    function now(id: string): var {
        return id === prefId && value !== undefined ? value : values.read(id);
    }

    /// The window is dark; a drawing of day beside night sets its own.
    property bool dark: prefId === "darkTheme" || prefId === "darkThemePage"
                        || (prefId !== "lightTheme" && prefId !== "lightThemePage"
                            && (now("appearance") === "dark" || (now("appearance") === "system" && Themes.systemDark)))
    readonly property string theme: now(dark ? "darkTheme" : "lightTheme")
    readonly property var look: Themes.look(theme, prefId === "themePalette" && theme === Themes.current
                                                   ? value : Themes.paletteChoices[theme] ?? "",
                                            now(dark ? "darkThemePage" : "lightThemePage"))
    readonly property var colours: look.colours
    readonly property var page: look.page
    readonly property color wash: Qt.alpha(colours.accentInk, dark ? 0.22 : 0.13)
    /// Over a light page of a dark window, as over the score's (Theme).
    readonly property color veil: dark && !look.pageDark ? Theme.pageVeil : "transparent"
}
