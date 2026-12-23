// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import QtCore as Core
import Ghostnote.App

Popup {
    id: root

    required property TunerController tuner
    property string instrumentIcon
    property int dial: 0
    property var headByCount: ({})
    property int head: Math.max(0, Math.min(5, headByCount[count] ?? 0))
    property bool neck: false
    property bool showHz: true
    property bool marks: true
    property bool wire: true
    property bool motion: true
    property bool strum: true
    property int speed: 30

    // Keep layouts independent for guitar, ukulele and extended tunings.
    // A track's notes and a manual lock are never saved as preferences.
    readonly property Loader preferences: Loader {
        active: root.tuner.remember
        sourceComponent: Core.Settings {
            category: "TunerAppearance"
            property var choices: ({})
        }
        onLoaded: {
            const saved = item.choices;
            root.dial = Math.max(0, Math.min(3, saved.dial ?? 0));
            root.headByCount = saved.headByCount ?? {};
            root.neck = saved.neck ?? false;
            root.showHz = saved.showHz ?? true;
            root.marks = saved.marks ?? true;
            root.wire = saved.wire ?? true;
            root.motion = saved.motion ?? true;
            root.strum = saved.strum ?? true;
            root.speed = Math.max(10, Math.min(100, saved.speed ?? 30));
        }
    }

    enum Page { General, Meter, Instrument, String, Notes }
    property int page: TunerSettings.General
    property int draftDial
    property int draftHead
    property bool draftNeck
    property bool draftHz
    property bool draftMarks
    property bool draftWire
    property bool draftMotion
    property bool draftStrum
    property int draftSpeed
    property int draftA4
    property bool invalid: false
    readonly property int count: tuner.stringNames.length
    readonly property bool meterPage: page === TunerSettings.Meter
    readonly property bool headPage: page === TunerSettings.Instrument
    readonly property bool notesPage: page === TunerSettings.Notes
    readonly property bool general: page === TunerSettings.General
    readonly property var labels: [qsTr("Tuner settings"), qsTr("Indicator"), qsTr("Headstock"),
                                   qsTr("String vibration"), qsTr("Edit notes")]
    readonly property var meters: [qsTr("Arc"), qsTr("Scale"), qsTr("Ring"), qsTr("Segments")]
    readonly property var models: [
        Math.ceil(count / 2) + " + " + Math.floor(count / 2),
        Math.min(count, Math.ceil(count / 2) + 1) + " + " + Math.max(0, Math.floor(count / 2) - 1),
        Math.max(0, Math.floor(count / 2) - 1) + " + " + Math.min(count, Math.ceil(count / 2) + 1),
        qsTr("In line"), qsTr("Reversed"), qsTr("Headless")
    ]

    function show(section: int, from: Item, px: real, py: real, stringIndex: int) {
        draftDial = dial;
        draftHead = head;
        draftNeck = neck;
        draftHz = showHz;
        draftMarks = marks;
        draftWire = wire;
        draftMotion = motion;
        draftStrum = strum;
        draftSpeed = speed;
        draftA4 = tuner.a4;
        invalid = false;
        page = section;
        const pos = from.mapToItem(parent, px, py);
        x = Math.round(pos.x - width * 0.62);
        y = Math.round(pos.y);
        open();
        if (notesPage && stringIndex >= 0)
            Qt.callLater(() => {
                const editor = editors.itemAt(stringIndex);
                if (editor) editor.focusNote();
            });
    }

    function apply() {
        if (notesPage) {
            let notes = [];
            for (let i = 0; i < count; ++i)
                notes.push(editors.itemAt(i).note.trim());
            if (!tuner.setStringNotes(notes)) {
                invalid = true;
                return;
            }
        }
        dial = draftDial;
        const layouts = Object.assign({}, headByCount);
        layouts[count] = draftHead;
        headByCount = layouts;
        neck = draftNeck;
        showHz = draftHz;
        marks = draftMarks;
        wire = draftWire;
        motion = draftMotion;
        strum = draftStrum;
        speed = draftSpeed;
        tuner.a4 = draftA4;
        if (preferences.item) {
            preferences.item.choices = {
                dial, headByCount, neck, showHz, marks, wire, motion, strum, speed
            };
        }
        close();
    }

    function resetPage() {
        if (meterPage || general) {
            draftDial = 0;
            draftHz = draftMarks = true;
            draftA4 = 440;
        }
        if (headPage || general) {
            draftHead = 0;
            draftNeck = false;
        }
        if (page === TunerSettings.String || general) {
            draftSpeed = 30;
            draftWire = draftMotion = draftStrum = true;
        }
        if (notesPage) {
            tuner.tuning = tuner.tuning;
            close();
        }
    }

    objectName: "tunerSettings"
    width: Math.min(Theme.scaled(348), Math.max(210, (Overlay.overlay?.width ?? 360) - 16))
    height: Math.min(sheet.implicitHeight + 2 * padding, Math.max(145, (Overlay.overlay?.height ?? 600) - 16))
    padding: 14
    margins: 8
    focus: true
    background: Rectangle {
        color: Theme.surface
        radius: Theme.radiusSheet
        border.color: Theme.gauge
    }
    onPageChanged: scroller.contentY = 0
    onCountChanged: if (visible) close()

    component Choice: TunerControls {
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.control
    }
    component Link: TextButton {
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.control + 4
    }

    contentItem: ColumnLayout {
        id: sheet
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            Icon {
                solid: root.headPage
                path: root.meterPage ? Icons.tuner : root.headPage ? root.instrumentIcon : Icons.gear
                color: Theme.accentInk
            }
            Label {
                Layout.fillWidth: true
                text: root.labels[root.page]
                color: Theme.ink
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            IconButton {
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }
        Flickable {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: options.implicitHeight
            Layout.minimumHeight: 0
            contentHeight: options.implicitHeight
            contentWidth: width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            ColumnLayout {
                id: options
                width: scroller.width - (scroller.contentHeight > scroller.height + 1 ? 10 : 0)
                spacing: 5
                Link {
                    visible: root.general
                    text: root.labels[TunerSettings.Meter]
                    iconPath: Icons.tuner
                    onClicked: root.page = TunerSettings.Meter
                }
                Link {
                    visible: root.general && root.count > 0
                    text: root.labels[TunerSettings.Instrument]
                    iconPath: root.instrumentIcon
                    onClicked: root.page = TunerSettings.Instrument
                }
                GridLayout {
                    visible: root.meterPage || root.headPage
                    Layout.fillWidth: true
                    columns: root.headPage ? 3 : 2
                    uniformCellWidths: true
                    rowSpacing: 7
                    columnSpacing: 7
                    Repeater {
                        model: root.visible ? root.meterPage ? 4 : root.headPage ? 6 : 0 : 0
                        AbstractButton {
                            id: tile
                            required property int index
                            readonly property bool selected: root.headPage ? root.draftHead === index && !root.draftNeck
                                                                          : root.draftDial === index
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.preferredHeight: Theme.scaled(root.headPage ? 97 : 77)
                            focusPolicy: Qt.TabFocus
                            hoverEnabled: true
                            text: (root.headPage ? root.models : root.meters)[index] ?? ""
                            Accessible.name: text
                            Accessible.role: Accessible.RadioButton
                            Accessible.checked: selected
                            onClicked: {
                                if (root.headPage) {
                                    root.draftHead = index;
                                    root.draftNeck = false;
                                } else root.draftDial = index;
                            }
                            background: Rectangle {
                                color: tile.selected ? Theme.accentWash : tile.hovered ? Theme.hover : Theme.bar
                                radius: Theme.radiusCard
                                border.color: tile.visualFocus || tile.selected ? Theme.accentInk : Theme.line
                            }
                            Loader {
                                anchors.fill: parent
                                anchors.margins: 5
                                anchors.bottomMargin: Theme.scaled(25)
                                sourceComponent: root.headPage ? headModel : dialModel
                                Component {
                                    id: headModel
                                    TunerHead {
                                        tuner: root.tuner
                                        preview: true
                                        design: tile.index
                                    }
                                }
                                Component {
                                    id: dialModel
                                    TunerDial { preview: true; style: tile.index }
                                }
                            }
                            Text {
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 5
                                width: parent.width
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: Theme.fontSmall
                                color: tile.selected ? Theme.accentInk : Theme.inkSoft
                                text: tile.text
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
                RowLayout {
                    visible: root.meterPage
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Reference A4")
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                    }
                    Stepper {
                        from: 400
                        to: 480
                        value: root.draftA4
                        Accessible.name: qsTr("Reference A4")
                        textFromValue: (value, locale) => qsTr("%1 Hz").arg(value)
                        valueFromText: (text, locale) => parseInt(text)
                        onValueModified: root.draftA4 = value
                    }
                }
                Choice {
                    visible: root.meterPage
                    text: qsTr("Show frequency")
                    checked: root.draftHz
                    onToggled: root.draftHz = checked
                }
                Choice {
                    visible: root.meterPage
                    text: qsTr("Reference marks")
                    checked: root.draftMarks
                    onToggled: root.draftMarks = checked
                }
                Choice {
                    visible: root.headPage
                    text: qsTr("Show fretboard")
                    checked: root.draftNeck
                    onToggled: root.draftNeck = checked
                }
                Link {
                    visible: (root.headPage || root.general) && root.count > 0
                    text: root.labels[TunerSettings.Notes]
                    onClicked: root.page = TunerSettings.Notes
                }
                Label {
                    visible: root.notesPage
                    Layout.fillWidth: true
                    text: root.invalid ? qsTr("Check each pitch, for example E2 or Bb3.")
                                       : qsTr("These notes only affect the tuner.")
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSmall
                    color: root.invalid ? Theme.dangerInk : Theme.inkSoft
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    visible: root.notesPage
                    Repeater {
                        id: editors
                        model: root.visible && root.notesPage ? root.count : 0
                        RowLayout {
                            id: editor
                            required property int index
                            property alias note: field.text
                            Layout.fillWidth: true
                            function focusNote() {
                                field.forceActiveFocus();
                                field.selectAll();
                            }
                            Label {
                                text: root.count - editor.index
                                color: Theme.inkSoft
                                font.pixelSize: Theme.fontSmall
                            }
                            Field {
                                id: field
                                Layout.fillWidth: true
                                Layout.preferredWidth: 70
                                text: root.tuner.stringNames[editor.index] ?? ""
                                Accessible.name: qsTr("String %1").arg(root.count - editor.index)
                                maximumLength: 6
                                onAccepted: root.apply()
                            }
                        }
                    }
                }
                Choice {
                    visible: root.general || root.page === TunerSettings.String
                    text: qsTr("Show horizontal string")
                    checked: root.draftWire
                    onToggled: root.draftWire = checked
                }
                Choice {
                    visible: root.general || root.page === TunerSettings.String || root.headPage
                    text: qsTr("Animate instrument strings")
                    checked: root.draftMotion
                    onToggled: root.draftMotion = checked
                }
                Choice {
                    visible: root.general || root.page === TunerSettings.String || root.headPage
                    text: qsTr("Strum by dragging")
                    checked: root.draftStrum
                    onToggled: root.draftStrum = checked
                }
                Label {
                    visible: root.general || root.page === TunerSettings.String
                    text: qsTr("Vibration speed · %1%").arg(root.draftSpeed)
                    font.pixelSize: Theme.fontBody
                    color: Theme.inkSoft
                }
                T.Slider {
                    id: rate
                    objectName: "tunerSpeed"
                    Layout.fillWidth: true
                    implicitHeight: Theme.control
                    horizontalPadding: 2
                    focusPolicy: Qt.TabFocus
                    hoverEnabled: true
                    visible: root.general || root.page === TunerSettings.String
                    from: 10
                    to: 100
                    stepSize: 5
                    value: root.draftSpeed
                    Accessible.name: qsTr("Vibration speed")
                    onMoved: root.draftSpeed = Math.round(value)
                    background: Rectangle {
                        x: rate.leftPadding + rate.handle.width / 2
                        y: (rate.height - height) / 2
                        width: rate.availableWidth - rate.handle.width
                        height: 4
                        radius: 2
                        color: Theme.gauge
                        Rectangle {
                            width: rate.visualPosition * parent.width
                            height: parent.height
                            radius: parent.radius
                            color: Theme.accent
                        }
                    }
                    handle: Rectangle {
                        x: rate.leftPadding + rate.visualPosition * (rate.availableWidth - width)
                        y: (rate.height - height) / 2
                        width: Theme.scaled(16)
                        height: width
                        radius: width / 2
                        color: rate.pressed ? Theme.accent : Theme.accentInk
                        border.color: rate.visualFocus ? Theme.ink : Theme.surface
                        border.width: 2
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        RowLayout {
            Layout.fillWidth: true
            spacing: 2
            IconButton {
                iconPath: Icons.undo
                tip: qsTr("Reset")
                onClicked: root.resetPage()
            }
            Item { Layout.fillWidth: true }
            TextButton { text: qsTr("Cancel"); onClicked: root.close() }
            TextButton { text: qsTr("Apply"); kind: "main"; onClicked: root.apply() }
        }
    }
}
