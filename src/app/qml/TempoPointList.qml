// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    required property TempoMapModel map
    signal jump(int measure)
    signal edited(var result)
    property bool expanded: false
    spacing: 3

    function inspect(index: int) {
        expanded = true;
        Qt.callLater(() => {
            table.positionViewAtIndex(Math.max(0, index), ListView.Contain);
            const row = table.itemAtIndex(index);
            if (row)
                row.editBpm();
        });
    }

    RowLayout {
        Layout.fillWidth: true
        Chip {
            objectName: "tempoMapShowList"
            text: root.expanded ? qsTr("Hide list") : qsTr("Show list")
            onClicked: {
                root.expanded = !root.expanded;
                if (root.expanded)
                    Qt.callLater(() => table.positionViewAtIndex(Math.max(0, root.map.activePointIndex), ListView.Contain));
            }
        }
        Item { Layout.fillWidth: true }
        Label {
            text: qsTr("%n point(s)", "", root.map.count)
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
    }

    RowLayout {
        visible: root.expanded
        Layout.fillWidth: true
        Layout.rightMargin: 36
        Repeater {
            model: [qsTr("Measure"), qsTr("Beat unit"), qsTr("BPM"), qsTr("Transition")]
            PlainLabel {
                required property string modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 100
                Layout.minimumWidth: 0
                text: modelData
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                elide: Text.ElideRight
            }
        }
    }

    ListView {
        id: table

        objectName: "tempoMapTable"
        visible: root.expanded
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(root.map.count, 5) * (Theme.control + 8)
        Layout.minimumHeight: Theme.control + 8
        clip: true
        model: visible ? root.map : null
        ScrollBar.vertical: Scroll {}
        delegate: Rectangle {
            id: row

            required property int index
            required property int measureIndex
            required property int measureNumber
            required property string positionLabel
            required property int beatDenominator
            required property bool beatDotted
            required property string writtenBpmText
            required property bool gradual
            required property bool canRemove
            required property bool isCurrent
            required property int playCount

            width: ListView.view.width
            height: Theme.control + 8
            radius: Theme.radiusSmall
            color: isCurrent ? Theme.accentWash : "transparent"

            function editBpm() {
                bpm.forceActiveFocus();
                bpm.selectAll();
            }
            function change(value: string, unit: int, dotted: bool, ramp: bool) {
                root.edited(root.map.updatePoint(index, String(measureNumber), value, unit, dotted, ramp, false));
            }

            RowLayout {
                anchors.fill: parent
                anchors.rightMargin: 6
                Chip {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    Layout.minimumWidth: 0
                    text: row.positionLabel
                    tip: qsTr("Go to measure %1 · Played %n time(s)", "", row.playCount).arg(row.measureNumber)
                    onClicked: root.jump(row.measureIndex)
                }
                Picker {
                    objectName: "tempoMapBeatPicker"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    Layout.minimumWidth: 0
                    model: root.map.beatUnitOptions
                    textRole: "label"
                    currentIndex: root.map.beatUnitOptionIndex(row.beatDenominator, row.beatDotted)
                    Accessible.name: qsTr("Beat unit")
                    onActivated: index => {
                        const unit = model[index];
                        row.change(row.writtenBpmText, unit.denominator, unit.dotted, row.gradual);
                    }
                }
                Field {
                    id: bpm

                    objectName: "tempoMapBpmField"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    Layout.minimumWidth: 0
                    horizontalAlignment: TextInput.AlignHCenter
                    text: row.writtenBpmText
                    Accessible.name: qsTr("Written BPM")
                    Keys.onEscapePressed: {
                        text = Qt.binding(() => row.writtenBpmText);
                        table.forceActiveFocus();
                    }
                    writesOnLeaving: true
                    onEditingFinished: {
                        if (row.index >= 0 && text !== row.writtenBpmText) {
                            const value = text;
                            text = Qt.binding(() => row.writtenBpmText);
                            row.change(value, row.beatDenominator, row.beatDotted, row.gradual);
                        }
                    }
                }
                Picker {
                    objectName: "tempoMapTransition"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    Layout.minimumWidth: 0
                    model: [qsTr("Hold"), qsTr("Gradual")]
                    enabled: row.index + 1 < root.map.count
                    currentIndex: enabled && row.gradual ? 1 : 0
                    Accessible.name: qsTr("Transition")
                    onActivated: value => root.edited(root.map.setPointGradual(row.index, value === 1))
                }
                IconButton {
                    objectName: row.canRemove ? "tempoMapRemoveRow" : ""
                    Layout.preferredWidth: 26
                    enabled: row.canRemove
                    opacity: enabled ? 1 : 0
                    iconPath: Icons.trash
                    danger: true
                    tip: qsTr("Remove tempo point")
                    onClicked: root.edited(root.map.removePoint(row.index))
                }
            }
        }
    }
}
