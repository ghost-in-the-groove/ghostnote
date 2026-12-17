// SPDX-License-Identifier: AGPL-3.0-or-later
// Application and window preferences (UX-12): a keyboard-navigable category
// list on the left and live-bound settings on the right, each with its current
// value, one-sentence help, scope and individual reset. Song- and
// track-specific settings stay in the Song and Track inspectors.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property WindowState windowSettings
    required property Updates updateCheck
    required property AudioController playback
    property ScoreView view: null
    property ScoreDocument document: null
    property DocumentSet documentSet: null

    signal openKeysRequested()
    signal openMixerAppearanceRequested()
    signal chooseSoundFontRequested()
    signal chooseGuitarSfzRequested()
    signal chooseBassSfzRequested()
    signal openSongInspectorRequested()

    readonly property string scopeApp: qsTr("App")
    readonly property string scopeWindow: qsTr("Window")

    readonly property string defaultLightTheme: Themes.lightThemes.length > 0
                                                ? Themes.lightThemes[0].id : ""
    readonly property string defaultDarkTheme: Themes.darkThemes.length > 0
                                               ? Themes.darkThemes[0].id : ""

    readonly property var categories: [
        {
            id: "general",
            label: qsTr("General"),
            summary: qsTr("Startup behaviour and application updates.")
        },
        {
            id: "appearance",
            label: qsTr("Appearance"),
            summary: qsTr("Window colour scheme, themes, paper, interface size, and mixer style.")
        },
        {
            id: "editor",
            label: qsTr("Editor"),
            summary: qsTr("Tablature entry timing and keyboard shortcuts.")
        },
        {
            id: "score",
            label: qsTr("Score"),
            summary: qsTr("Score scroll mode, voice dimming, and layout indicators.")
        },
        {
            id: "playback",
            label: qsTr("Playback"),
            summary: qsTr("Metronome, count-in, and score following during playback.")
        },
        {
            id: "audio",
            label: qsTr("Audio"),
            summary: qsTr("Output device and instrument sound sources.")
        },
        {
            id: "files",
            label: qsTr("Files"),
            summary: qsTr("Audio export defaults and unsaved song recovery.")
        },
        {
            id: "advanced",
            label: qsTr("Advanced"),
            summary: qsTr("Diagnostics and performance settings.")
        }
    ]

    property int currentCategory: 0
    readonly property string activeCategoryId: categories[currentCategory]?.id ?? "general"

    function selectCategory(index: int) {
        if (index < 0 || index >= categories.length || index === currentCategory)
            return;
        currentCategory = index;
        pageFlickable.contentY = 0;
        if (categories[index].id === "audio" && playback.outputDevices.length === 0
                && !playback.listingOutputDevices)
            playback.listOutputDevices();
    }

    function selectCategoryById(id: string): bool {
        const index = categories.findIndex(entry => entry.id === id);
        if (index < 0)
            return false;
        selectCategory(index);
        return true;
    }

    function moveCategory(delta: int) {
        const next = Math.max(0, Math.min(categories.length - 1, currentCategory + delta));
        if (next === currentCategory)
            return;
        selectCategory(next);
        const item = categoryList.itemAtIndex(next);
        if (item)
            item.forceActiveFocus();
    }

    function jumpCategory(index: int) {
        const bounded = Math.max(0, Math.min(categories.length - 1, index));
        selectCategory(bounded);
        const item = categoryList.itemAtIndex(bounded);
        if (item)
            item.forceActiveFocus();
    }

    objectName: "preferencesDialog"
    title: qsTr("Settings")
    modal: true
    focus: true
    width: Math.min(760, (parent ? parent.width : 760) - 48)
    standardButtons: Dialog.Close

    onOpened: {
        pageFlickable.contentY = 0;
        Qt.callLater(() => {
            const item = categoryList.itemAtIndex(root.currentCategory);
            if (item)
                item.forceActiveFocus();
        });
    }

    component PreferenceRow: Rectangle {
        id: prefRow

        required property string prefId
        required property string title
        required property string scope
        required property string valueText
        required property string helpText
        property bool isDefault: true
        default property alias controlData: controlSlot.data

        signal resetRequested()

        objectName: "prefRow-" + prefId
        Layout.fillWidth: true
        implicitHeight: rowColumn.implicitHeight + 20
        radius: Theme.radiusCard
        color: Theme.bar
        border.color: Theme.line

        ColumnLayout {
            id: rowColumn

            anchors.fill: parent
            anchors.margins: 10
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                PlainLabel {
                    Layout.fillWidth: true
                    text: prefRow.title
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    implicitWidth: scopeLabel.implicitWidth + 12
                    implicitHeight: scopeLabel.implicitHeight + 4
                    radius: Theme.radiusSmall
                    color: Theme.hover
                    border.color: Theme.line

                    PlainLabel {
                        id: scopeLabel

                        objectName: "prefScope-" + prefRow.prefId
                        anchors.centerIn: parent
                        text: prefRow.scope
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                    }
                }
                PlainLabel {
                    objectName: "prefValue-" + prefRow.prefId
                    Layout.maximumWidth: Theme.scaled(190)
                    text: prefRow.valueText
                    font.pixelSize: Theme.fontSmall
                    color: Theme.accentInk
                    elide: Text.ElideRight
                }
            }

            Label {
                objectName: "prefHelp-" + prefRow.prefId
                Layout.fillWidth: true
                text: prefRow.helpText
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                RowLayout {
                    id: controlSlot

                    spacing: 8
                }
                Item {
                    Layout.fillWidth: true
                }
                TextButton {
                    objectName: "prefReset-" + prefRow.prefId
                    text: qsTr("Reset")
                    Accessible.name: qsTr("Reset %1").arg(prefRow.title)
                    enabled: !prefRow.isDefault
                    onClicked: prefRow.resetRequested()
                }
            }
        }
    }

    component CategoryNote: Label {
        Layout.fillWidth: true
        Layout.topMargin: 2
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(220, Math.min(460,
                                                           (root.parent ? root.parent.height : 680) - 240))
            spacing: 12

            ListView {
                id: categoryList

                objectName: "preferencesCategoryList"
                Layout.preferredWidth: Theme.scaled(156)
                Layout.fillHeight: true
                clip: true
                model: root.categories
                currentIndex: root.currentCategory
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Up)
                        root.moveCategory(-1);
                    else if (event.key === Qt.Key_Down)
                        root.moveCategory(1);
                    else if (event.key === Qt.Key_Home)
                        root.jumpCategory(0);
                    else if (event.key === Qt.Key_End)
                        root.jumpCategory(root.categories.length - 1);
                    else
                        return;
                    event.accepted = true;
                }

                delegate: Rectangle {
                    id: categoryDelegate

                    required property var modelData
                    required property int index

                    readonly property bool selected: index === root.currentCategory

                    objectName: "preferencesCategory-" + modelData.id
                    width: ListView.view.width - 6
                    height: Theme.control + 4
                    radius: Theme.radiusSmall
                    color: selected ? Theme.accentWash : hover.hovered ? Theme.hover : "transparent"
                    border.width: activeFocus ? 2 : 0
                    border.color: Theme.accentInk
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.label
                    Accessible.checked: selected

                    onActiveFocusChanged: {
                        if (activeFocus)
                            ListView.view.positionViewAtIndex(index, ListView.Contain);
                    }

                    Keys.onSpacePressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }
                    Keys.onReturnPressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }
                    Keys.onEnterPressed: event => {
                        root.selectCategory(index);
                        event.accepted = true;
                    }

                    HoverHandler {
                        id: hover

                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: {
                            root.selectCategory(index);
                            categoryDelegate.forceActiveFocus();
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.leftMargin: 3
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: 16
                        radius: 1.5
                        visible: categoryDelegate.selected
                        color: Theme.accentInk
                    }

                    PlainLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        text: categoryDelegate.modelData.label
                        font.pixelSize: Theme.fontBody
                        font.weight: categoryDelegate.selected ? Font.DemiBold : Font.Normal
                        color: categoryDelegate.selected ? Theme.accentInk : Theme.ink
                        elide: Text.ElideRight
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            Flickable {
                id: pageFlickable

                objectName: "preferencesPageFlickable"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: pageColumn.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: Scroll {}

                ColumnLayout {
                    id: pageColumn

                    width: Math.max(0, pageFlickable.width - 14)
                    spacing: 10

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        PlainLabel {
                            objectName: "preferencesCategoryTitle"
                            Layout.fillWidth: true
                            text: root.categories[root.currentCategory]?.label ?? ""
                            font.pixelSize: Theme.fontTitle
                            font.weight: Font.DemiBold
                            color: Theme.ink
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: root.categories[root.currentCategory]?.summary ?? ""
                            font.pixelSize: Theme.fontSmall
                            color: Theme.inkSoft
                            wrapMode: Text.Wrap
                        }
                    }

                    Loader {
                        id: categoryPageLoader

                        objectName: "preferencesPageLoader"
                        Layout.fillWidth: true
                        sourceComponent: {
                            switch (root.activeCategoryId) {
                            case "general":
                                return generalPage;
                            case "appearance":
                                return appearancePage;
                            case "editor":
                                return editorPage;
                            case "score":
                                return scorePage;
                            case "playback":
                                return playbackPage;
                            case "audio":
                                return audioPage;
                            case "files":
                                return filesPage;
                            case "advanced":
                                return advancedPage;
                            }
                            return generalPage;
                        }
                    }
                }
            }
        }

        // Direct song and track questions to their inspectors.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: inspectorRow.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.bar
            border.color: Theme.line

            RowLayout {
                id: inspectorRow

                anchors.fill: parent
                anchors.margins: 8
                spacing: 10

                Label {
                    objectName: "preferencesInspectorNote"
                    Layout.fillWidth: true
                    text: qsTr("Looking for song or track settings? Tempo, tuning, mix, and page layout live in the Song and Track inspectors (View ▸ Song and track).")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                    wrapMode: Text.Wrap
                }
                TextButton {
                    objectName: "preferencesOpenInspector"
                    visible: root.document !== null && root.document.pageCount > 0
                    text: qsTr("Song and track…")
                    Accessible.name: qsTr("Open Song and track inspector")
                    onClicked: {
                        root.close();
                        root.openSongInspectorRequested();
                    }
                }
            }
        }
    }

    Component {
        id: generalPage

        ColumnLayout {
            spacing: 10

            PreferenceRow {
                prefId: "checkUpdatesAtStart"
                title: qsTr("Check for updates at start")
                scope: root.scopeApp
                valueText: root.updateCheck.checkAtStart ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Asks GitHub once after launch whether a newer Ghostnote build is available.")
                isDefault: root.updateCheck.checkAtStart === true
                onResetRequested: root.updateCheck.checkAtStart = true

                SegmentedControl {
                    objectName: "prefControl-checkUpdatesAtStart"
                    labels: [qsTr("Off"), qsTr("On")]
                    currentIndex: root.updateCheck.checkAtStart ? 1 : 0
                    onActivated: index => root.updateCheck.checkAtStart = (index === 1)
                }
            }

            CategoryNote {
                text: qsTr("Language and startup window preferences will be organised here.")
            }
        }
    }

    Component {
        id: appearancePage

        ColumnLayout {
            readonly property var appearances: [
                { id: "system", label: qsTr("Like the system") },
                { id: "light", label: qsTr("Light") },
                { id: "dark", label: qsTr("Dark") }
            ]
            readonly property var scalePercents: [90, 100, 110, 120]
            readonly property var pageChoices: {
                const list = [{ id: "", name: qsTr("As the theme") }];
                for (const page of Themes.pages)
                    list.push(page);
                return list;
            }

            function labelForId(list, id: string, fallback: string): string {
                const found = list.find(entry => entry.id === id);
                return found ? (found.name ?? found.label ?? fallback) : fallback;
            }

            spacing: 10

            PreferenceRow {
                prefId: "appearance"
                title: qsTr("Window appearance")
                scope: root.scopeWindow
                valueText: labelForId(appearances, Themes.appearance, qsTr("Like the system"))
                helpText: qsTr("Chooses whether the window follows the system colour scheme or stays light or dark.")
                isDefault: Themes.appearance === "system"
                onResetRequested: Themes.appearance = "system"

                Picker {
                    objectName: "prefControl-appearance"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: appearances.map(entry => entry.label)
                    currentIndex: Math.max(0, appearances.findIndex(entry => entry.id === Themes.appearance))
                    Accessible.name: qsTr("Window appearance")
                    onActivated: index => Themes.appearance = appearances[index].id
                }
            }

            PreferenceRow {
                prefId: "lightTheme"
                title: qsTr("Light theme")
                scope: root.scopeWindow
                valueText: labelForId(Themes.lightThemes, Themes.lightTheme, Themes.lightTheme)
                helpText: qsTr("Selects the colour theme used whenever the window is in light appearance.")
                isDefault: Themes.lightTheme === root.defaultLightTheme
                onResetRequested: Themes.lightTheme = root.defaultLightTheme

                Picker {
                    objectName: "prefControl-lightTheme"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: Themes.lightThemes.map(entry => entry.name)
                    currentIndex: Math.max(0, Themes.lightThemes.findIndex(entry => entry.id === Themes.lightTheme))
                    Accessible.name: qsTr("Light theme")
                    onActivated: index => Themes.lightTheme = Themes.lightThemes[index].id
                }
            }

            PreferenceRow {
                prefId: "darkTheme"
                title: qsTr("Dark theme")
                scope: root.scopeWindow
                valueText: labelForId(Themes.darkThemes, Themes.darkTheme, Themes.darkTheme)
                helpText: qsTr("Selects the colour theme used whenever the window is in dark appearance.")
                isDefault: Themes.darkTheme === root.defaultDarkTheme
                onResetRequested: Themes.darkTheme = root.defaultDarkTheme

                Picker {
                    objectName: "prefControl-darkTheme"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: Themes.darkThemes.map(entry => entry.name)
                    currentIndex: Math.max(0, Themes.darkThemes.findIndex(entry => entry.id === Themes.darkTheme))
                    Accessible.name: qsTr("Dark theme")
                    onActivated: index => Themes.darkTheme = Themes.darkThemes[index].id
                }
            }

            PreferenceRow {
                prefId: "lightThemePage"
                title: qsTr("Page in light themes")
                scope: root.scopeWindow
                valueText: labelForId(pageChoices, Themes.lightThemePage, qsTr("As the theme"))
                helpText: qsTr("Overrides the score paper style whenever a light theme is active.")
                isDefault: Themes.lightThemePage.length === 0
                onResetRequested: Themes.lightThemePage = ""

                Picker {
                    objectName: "prefControl-lightThemePage"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: pageChoices.map(entry => entry.name)
                    currentIndex: Math.max(0, pageChoices.findIndex(entry => entry.id === Themes.lightThemePage))
                    Accessible.name: qsTr("Page in light themes")
                    onActivated: index => Themes.lightThemePage = pageChoices[index].id
                }
            }

            PreferenceRow {
                prefId: "darkThemePage"
                title: qsTr("Page in dark themes")
                scope: root.scopeWindow
                valueText: labelForId(pageChoices, Themes.darkThemePage, qsTr("As the theme"))
                helpText: qsTr("Overrides the score paper style whenever a dark theme is active.")
                isDefault: Themes.darkThemePage.length === 0
                onResetRequested: Themes.darkThemePage = ""

                Picker {
                    objectName: "prefControl-darkThemePage"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: pageChoices.map(entry => entry.name)
                    currentIndex: Math.max(0, pageChoices.findIndex(entry => entry.id === Themes.darkThemePage))
                    Accessible.name: qsTr("Page in dark themes")
                    onActivated: index => Themes.darkThemePage = pageChoices[index].id
                }
            }

            PreferenceRow {
                prefId: "interfaceScale"
                title: qsTr("Interface size")
                scope: root.scopeWindow
                valueText: root.windowSettings.interfaceScale + " %"
                helpText: qsTr("Scales shared controls, icons, and text independently of score zoom.")
                isDefault: root.windowSettings.interfaceScale === 100
                onResetRequested: root.windowSettings.interfaceScale = 100

                SegmentedControl {
                    objectName: "prefControl-interfaceScale"
                    labels: scalePercents.map(value => value + " %")
                    currentIndex: Math.max(0, scalePercents.indexOf(root.windowSettings.interfaceScale))
                    onActivated: index => root.windowSettings.interfaceScale = scalePercents[index]
                }
            }

            PreferenceRow {
                prefId: "mixerDial"
                title: qsTr("Mixer pan control")
                scope: root.scopeApp
                valueText: MixerStyle.dials[MixerStyle.dial] ?? ""
                helpText: qsTr("Chooses the dial style used for track pan controls in the mixer.")
                isDefault: MixerStyle.dial === 0
                onResetRequested: MixerStyle.dial = 0

                SegmentedControl {
                    objectName: "prefControl-mixerDial"
                    labels: MixerStyle.dials
                    currentIndex: MixerStyle.dial
                    onActivated: index => MixerStyle.dial = index
                }
            }

            PreferenceRow {
                prefId: "mixerMeter"
                title: qsTr("Mixer level meter")
                scope: root.scopeApp
                valueText: MixerStyle.meters[MixerStyle.meter] ?? ""
                helpText: qsTr("Chooses whether mixer track meters draw continuous bars or luminous dots.")
                isDefault: MixerStyle.meter === 0
                onResetRequested: MixerStyle.meter = 0

                SegmentedControl {
                    objectName: "prefControl-mixerMeter"
                    labels: MixerStyle.meters
                    currentIndex: MixerStyle.meter
                    onActivated: index => MixerStyle.meter = index
                }
            }

            PreferenceRow {
                prefId: "mixerStereo"
                title: qsTr("Mixer meter channels")
                scope: root.scopeApp
                valueText: MixerStyle.channels[MixerStyle.stereo ? 1 : 0] ?? ""
                helpText: qsTr("Displays either a combined mono level or separate left and right meter bars.")
                isDefault: !MixerStyle.stereo
                onResetRequested: MixerStyle.stereo = false

                SegmentedControl {
                    objectName: "prefControl-mixerStereo"
                    labels: MixerStyle.channels
                    currentIndex: MixerStyle.stereo ? 1 : 0
                    onActivated: index => MixerStyle.stereo = (index === 1)
                }
            }
        }
    }

    Component {
        id: editorPage

        ColumnLayout {
            readonly property var secondDigitChoices: [
                { value: 700, label: qsTr("Within 0.7 seconds") },
                { value: 1500, label: qsTr("Within 1.5 seconds") },
                { value: 0, label: qsTr("Until another key") }
            ]
            readonly property var keyPresets: KeyMap.presets()

            spacing: 10

            PreferenceRow {
                prefId: "secondDigit"
                title: qsTr("Second digit of a fret")
                scope: root.scopeWindow
                valueText: {
                    const found = secondDigitChoices.find(c => c.value === root.windowSettings.secondDigit);
                    return found ? found.label : qsTr("Within 0.7 seconds");
                }
                helpText: qsTr("Sets how long typing waits for a second digit before finishing a fret number.")
                isDefault: root.windowSettings.secondDigit === 700
                onResetRequested: root.windowSettings.secondDigit = 700

                Picker {
                    objectName: "prefControl-secondDigit"
                    Layout.preferredWidth: Theme.scaled(220)
                    takesFocus: false
                    model: secondDigitChoices.map(choice => choice.label)
                    currentIndex: Math.max(0, secondDigitChoices.findIndex(
                                               choice => choice.value === root.windowSettings.secondDigit))
                    Accessible.name: qsTr("Second digit of a fret")
                    onActivated: index => root.windowSettings.secondDigit = secondDigitChoices[index].value
                }
            }

            PreferenceRow {
                prefId: "keyPreset"
                title: qsTr("Keyboard shortcut preset")
                scope: root.scopeApp
                valueText: KeyMap.presetLabel(KeyMap.preset)
                helpText: qsTr("Selects the default key set for non-typing window commands.")
                isDefault: KeyMap.preset === "ghostnote"
                onResetRequested: KeyMap.preset = "ghostnote"

                Picker {
                    objectName: "prefControl-keyPreset"
                    Layout.preferredWidth: Theme.scaled(180)
                    takesFocus: false
                    model: keyPresets.map(id => KeyMap.presetLabel(id))
                    currentIndex: Math.max(0, keyPresets.indexOf(KeyMap.preset))
                    Accessible.name: qsTr("Keyboard shortcut preset")
                    onActivated: index => KeyMap.preset = keyPresets[index]
                }
                TextButton {
                    objectName: "prefAction-openKeys"
                    text: qsTr("Keys…")
                    Accessible.name: qsTr("Configure individual keyboard shortcuts")
                    onClicked: root.openKeysRequested()
                }
            }

            CategoryNote {
                text: qsTr("Note entry, rest handling, and measure extension preferences will expand here.")
            }
        }
    }

    Component {
        id: scorePage

        ColumnLayout {
            spacing: 10

            PreferenceRow {
                prefId: "continuous"
                title: qsTr("Score layout mode")
                scope: root.scopeWindow
                valueText: root.windowSettings.continuous ? qsTr("Continuous view") : qsTr("Page view")
                helpText: qsTr("Displays the open score either as separate pages or as one continuous vertical scroll.")
                isDefault: !root.windowSettings.continuous
                onResetRequested: root.windowSettings.continuous = false

                SegmentedControl {
                    objectName: "prefControl-continuous"
                    labels: [qsTr("Page view"), qsTr("Continuous view")]
                    currentIndex: root.windowSettings.continuous ? 1 : 0
                    onActivated: index => root.windowSettings.continuous = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "dimInactiveVoices"
                title: qsTr("Inactive voice dimming")
                scope: root.scopeWindow
                valueText: root.windowSettings.dimInactiveVoices ? qsTr("Dim inactive voices")
                                                                : qsTr("Show all voices")
                helpText: qsTr("Softens notes in voices other than the caret's voice on the score and piano roll.")
                isDefault: root.windowSettings.dimInactiveVoices === true
                onResetRequested: root.windowSettings.dimInactiveVoices = true

                SegmentedControl {
                    objectName: "prefControl-dimInactiveVoices"
                    labels: [qsTr("Dimmed"), qsTr("Show all")]
                    currentIndex: root.windowSettings.dimInactiveVoices ? 0 : 1
                    onActivated: index => root.windowSettings.dimInactiveVoices = (index === 0)
                }
            }

            PreferenceRow {
                prefId: "layoutMarks"
                title: qsTr("Show layout adjustments")
                scope: root.scopeWindow
                valueText: root.windowSettings.layoutMarks ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Draws adjustment indicators and drag handles over modified beats, measures, and breaks.")
                isDefault: !root.windowSettings.layoutMarks
                onResetRequested: root.windowSettings.layoutMarks = false

                SegmentedControl {
                    objectName: "prefControl-layoutMarks"
                    labels: [qsTr("Off"), qsTr("On")]
                    currentIndex: root.windowSettings.layoutMarks ? 1 : 0
                    onActivated: index => root.windowSettings.layoutMarks = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "lowerPanelFullWidth"
                title: qsTr("Lower panel width")
                scope: root.scopeWindow
                valueText: root.windowSettings.lowerPanelFullWidth ? qsTr("Full window")
                                                                  : qsTr("Score width")
                helpText: qsTr("Extends the lower panel across the entire window width beneath the side panels.")
                isDefault: !root.windowSettings.lowerPanelFullWidth
                onResetRequested: root.windowSettings.lowerPanelFullWidth = false

                SegmentedControl {
                    objectName: "prefControl-lowerPanelFullWidth"
                    labels: [qsTr("Score width"), qsTr("Full window")]
                    currentIndex: root.windowSettings.lowerPanelFullWidth ? 1 : 0
                    onActivated: index => root.windowSettings.lowerPanelFullWidth = (index === 1)
                }
            }
        }
    }

    Component {
        id: playbackPage

        ColumnLayout {
            spacing: 10

            PreferenceRow {
                prefId: "metronome"
                title: qsTr("Metronome")
                scope: root.scopeWindow
                valueText: (root.document && root.document.metronome) ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Plays a steady metronome click along with the open song during playback.")
                isDefault: !root.document || !root.document.metronome
                onResetRequested: {
                    if (root.document)
                        root.document.metronome = false;
                }

                SegmentedControl {
                    objectName: "prefControl-metronome"
                    enabled: root.document !== null
                    labels: [qsTr("Off"), qsTr("On")]
                    currentIndex: (root.document && root.document.metronome) ? 1 : 0
                    onActivated: index => {
                        if (root.document)
                            root.document.metronome = (index === 1);
                    }
                }
            }

            PreferenceRow {
                prefId: "countIn"
                title: qsTr("Count-in")
                scope: root.scopeWindow
                valueText: root.playback.countIn ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Plays one measure of metronome clicks before playback begins.")
                isDefault: !root.playback.countIn
                onResetRequested: root.playback.countIn = false

                SegmentedControl {
                    objectName: "prefControl-countIn"
                    labels: [qsTr("Off"), qsTr("On")]
                    currentIndex: root.playback.countIn ? 1 : 0
                    onActivated: index => root.playback.countIn = (index === 1)
                }
            }

            PreferenceRow {
                prefId: "followPlayback"
                title: qsTr("Follow playback")
                scope: root.scopeWindow
                valueText: (root.view && root.view.followCursor) ? qsTr("On") : qsTr("Off")
                helpText: qsTr("Scrolls the score automatically so the playing system stays in view.")
                isDefault: !root.view || !root.view.followCursor
                onResetRequested: {
                    if (root.view)
                        root.view.followCursor = false;
                }

                SegmentedControl {
                    objectName: "prefControl-followPlayback"
                    enabled: root.view !== null
                    labels: [qsTr("Off"), qsTr("On")]
                    currentIndex: (root.view && root.view.followCursor) ? 1 : 0
                    onActivated: index => {
                        if (root.view)
                            root.view.followCursor = (index === 1);
                    }
                }
            }
        }
    }

    Component {
        id: audioPage

        ColumnLayout {
            readonly property var outputChoices: {
                const choices = [{ type: "", name: "", label: qsTr("System default") }];
                for (const dev of root.playback.outputDevices) {
                    choices.push({
                        type: dev.type,
                        name: dev.name,
                        label: dev.type + " / " + dev.name
                    });
                }
                if (root.playback.outputDeviceName.length > 0) {
                    const exists = choices.some(c => c.type === root.playback.outputDeviceType
                                                     && c.name === root.playback.outputDeviceName);
                    if (!exists) {
                        choices.push({
                            type: root.playback.outputDeviceType,
                            name: root.playback.outputDeviceName,
                            label: root.playback.outputDeviceType + " / " + root.playback.outputDeviceName
                        });
                    }
                }
                return choices;
            }
            readonly property int outputChoiceIndex: Math.max(0, outputChoices.findIndex(
                c => c.type === root.playback.outputDeviceType && c.name === root.playback.outputDeviceName))

            spacing: 10

            PreferenceRow {
                prefId: "outputDevice"
                title: qsTr("Audio output device")
                scope: root.scopeApp
                valueText: root.playback.outputDeviceName.length > 0
                           ? root.playback.outputDeviceType + " / " + root.playback.outputDeviceName
                           : qsTr("System default")
                helpText: qsTr("Selects the audio output device used for playback and test tones.")
                isDefault: root.playback.outputDeviceName.length === 0
                onResetRequested: root.playback.setOutputDevice("", "")

                Picker {
                    objectName: "prefControl-outputDevice"
                    Layout.preferredWidth: Theme.scaled(220)
                    takesFocus: false
                    model: outputChoices.map(choice => choice.label)
                    currentIndex: outputChoiceIndex
                    Accessible.name: qsTr("Audio output device")
                    onActivated: index => root.playback.setOutputDevice(outputChoices[index].type,
                                                                        outputChoices[index].name)
                }
                TextButton {
                    objectName: "prefAction-refreshDevices"
                    text: root.playback.listingOutputDevices ? qsTr("Searching…") : qsTr("Refresh")
                    enabled: !root.playback.listingOutputDevices
                    Accessible.name: qsTr("Refresh audio output devices")
                    onClicked: root.playback.listOutputDevices()
                }
            }

            PreferenceRow {
                prefId: "soundFont"
                title: qsTr("SoundFont")
                scope: root.scopeApp
                valueText: root.playback.loadingSoundFont
                           ? qsTr("Opening…")
                           : root.playback.soundFontName.length > 0
                             ? root.playback.soundFontName
                             : qsTr("Built-in synthesizer")
                helpText: qsTr("Chooses the SoundFont bank used to render melodic and drum tracks.")
                isDefault: root.playback.soundFont === root.playback.includedSoundFont
                onResetRequested: {
                    if (root.playback.includedSoundFont.length > 0)
                        root.playback.setSoundFont(root.playback.includedSoundFont);
                    else
                        root.playback.useBuiltinSound();
                }

                TextButton {
                    objectName: "prefControl-soundFont"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose SoundFont")
                    onClicked: root.chooseSoundFontRequested()
                }
            }

            PreferenceRow {
                prefId: "guitarSfz"
                title: qsTr("Guitar SFZ instrument")
                scope: root.scopeApp
                valueText: root.playback.guitarSfzName.length > 0
                           ? root.playback.guitarSfzName
                           : qsTr("None")
                helpText: qsTr("Overrides guitar tracks with a dedicated SFZ sample instrument.")
                isDefault: root.playback.guitarSfz.length === 0
                onResetRequested: root.playback.clearSfz("guitars")

                TextButton {
                    objectName: "prefControl-guitarSfz"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose guitar SFZ instrument")
                    onClicked: root.chooseGuitarSfzRequested()
                }
            }

            PreferenceRow {
                prefId: "bassSfz"
                title: qsTr("Bass SFZ instrument")
                scope: root.scopeApp
                valueText: root.playback.bassSfzName.length > 0
                           ? root.playback.bassSfzName
                           : qsTr("None")
                helpText: qsTr("Overrides bass tracks with a dedicated SFZ sample instrument.")
                isDefault: root.playback.bassSfz.length === 0
                onResetRequested: root.playback.clearSfz("basses")

                TextButton {
                    objectName: "prefControl-bassSfz"
                    text: qsTr("Choose…")
                    enabled: !root.playback.loadingSoundFont
                    Accessible.name: qsTr("Choose bass SFZ instrument")
                    onClicked: root.chooseBassSfzRequested()
                }
            }
        }
    }

    Component {
        id: filesPage

        ColumnLayout {
            readonly property var formats: [
                { name: "wav16", label: qsTr("WAV, 16 bits") },
                { name: "wav24", label: qsTr("WAV, 24 bits") },
                { name: "wav32f", label: qsTr("WAV, 32-bit floats") },
                { name: "flac16", label: qsTr("FLAC, 16 bits") },
                { name: "flac24", label: qsTr("FLAC, 24 bits") },
                { name: "mp3", label: qsTr("MP3") },
                { name: "ogg", label: qsTr("Ogg Vorbis") }
            ]

            spacing: 10

            PreferenceRow {
                prefId: "audioFormat"
                title: qsTr("Default audio export format")
                scope: root.scopeApp
                valueText: {
                    const found = formats.find(f => f.name === root.playback.audioFormat);
                    return found ? found.label : root.playback.audioFormat;
                }
                helpText: qsTr("Sets the audio file format used by one-click export and preselected in the export dialog.")
                isDefault: root.playback.audioFormat === "wav16"
                onResetRequested: root.playback.audioFormat = "wav16"

                Picker {
                    objectName: "prefControl-audioFormat"
                    Layout.preferredWidth: Theme.scaled(200)
                    takesFocus: false
                    model: formats.map(entry => entry.label)
                    currentIndex: Math.max(0, formats.findIndex(entry => entry.name === root.playback.audioFormat))
                    Accessible.name: qsTr("Default audio export format")
                    onActivated: index => root.playback.audioFormat = formats[index].name
                }
            }

            CategoryNote {
                visible: root.documentSet !== null && root.documentSet.recoveryFolder.length > 0
                text: root.documentSet ? qsTr("Recovery folder: %1").arg(root.documentSet.recoveryFolder) : ""
            }
            CategoryNote {
                text: qsTr("Autosave and backup retention preferences will be organised here.")
            }
        }
    }

    Component {
        id: advancedPage

        ColumnLayout {
            spacing: 10

            CategoryNote {
                text: qsTr("Performance and diagnostics preferences will be organised here.")
            }
        }
    }
}
