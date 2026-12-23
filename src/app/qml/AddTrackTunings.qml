// SPDX-License-Identifier: AGPL-3.0-or-later
// The tunings known for the strings of the track, and a line to write any other
// (ADR-0485).
import QtQuick
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property TrackDraft draft
    property string problem

    /// The strings were tuned.
    signal tuned

    function use(text: string) {
        problem = draft.tune(text);
        if (problem.length === 0) {
            close();
            tuned();
        }
    }

    function step(from: int, by: int) {
        const to = from + by;
        if (to === options.count)
            own.selectWhole();
        else
            options.itemAt(to)?.forceActiveFocus(Qt.TabFocusReason);
    }

    objectName: "addTrackTunings"
    y: parent ? parent.height + 4 : 0
    margins: 8
    padding: 6
    topPadding: 6
    width: Theme.scaled(350)
    focus: true

    onAboutToShow: {
        problem = "";
        own.text = draft.tuning;
    }
    onOpened: {
        const at = draft.tunings.findIndex(tuning => tuning.notes === draft.tuning);
        if (at >= 0)
            options.itemAt(at).forceActiveFocus(Qt.TabFocusReason);
        else
            own.selectWhole();
    }

    contentItem: ColumnLayout {
        spacing: 0

        Repeater {
            id: options

            model: root.draft.tunings

            delegate: AddTrackOption {
                required property var modelData
                required property int index

                Layout.fillWidth: true
                objectName: "addTrackTuning-" + modelData.id
                text: modelData.name
                detail: modelData.notes
                chosen: modelData.notes === root.draft.tuning
                onClicked: root.use(modelData.id)
                Keys.onUpPressed: root.step(index, -1)
                Keys.onDownPressed: root.step(index, 1)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 6
            implicitHeight: 1
            color: Theme.line
        }
        RowLayout {
            Layout.margins: 4
            Layout.topMargin: 8
            spacing: 6

            Field {
                id: own

                Layout.fillWidth: true
                objectName: "addTrackOwnTuning"
                Accessible.name: qsTr("Strings from low to high")
                onAccepted: root.use(text)
                Keys.onUpPressed: root.step(options.count, -1)
            }
            TextButton {
                objectName: "addTrackUseTuning"
                text: qsTr("Use", "tuning")
                onClicked: root.use(own.text)
                Keys.onReturnPressed: click()
            }
        }
        PlainLabel {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            objectName: "addTrackTuningProblem"
            visible: root.problem.length > 0
            text: root.problem
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontCaption
            color: Theme.warning
            Accessible.role: Accessible.AlertMessage
        }
    }
}
