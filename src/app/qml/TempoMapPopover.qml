// SPDX-License-Identifier: AGPL-3.0-or-later
// The written tempo map opened from the transport BPM readout (SE-22):
// distinguishes written tempo, practice speed and effective playback BPM, draws
// the song's written tempo curve and lists every point in an accessible table.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Sheet {
    id: root

    required property ScoreDocument document
    required property AudioController playback
    required property int currentMeasure

    /// Moves both the caret and playback to the start of 0-based `measureIndex`.
    function jumpToMeasure(measureIndex: int) {
        if (!document || measureIndex < 0 || measureIndex >= document.measureCount)
            return;
        document.caretToMeasure(measureIndex);
        const seconds = document.measureStart(measureIndex);
        if (playback && seconds >= 0)
            playback.seek(seconds);
    }

    width: Math.min(460, (parent ? parent.width : 460) - 16)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    TempoMapModel {
        id: tempoModel

        objectName: "tempoMapModel"
        document: root.document
        active: root.opened
        currentMeasure: root.currentMeasure
    }

    contentItem: ColumnLayout {
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Written tempo map")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
                elide: Text.ElideRight
            }
            IconButton {
                objectName: "tempoMapClose"
                implicitWidth: Theme.toolSmall
                implicitHeight: Theme.toolSmall
                padding: 6
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }

        // Written tempo, practice speed and effective playback rate at the current position.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                objectName: "tempoMapWritten"
                Layout.fillWidth: true
                implicitHeight: writtenColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Written tempo: %1, %2 beats per minute")
                                 .arg(tempoModel.currentBeatLabel)
                                 .arg(tempoModel.currentWrittenBpmText)

                ColumnLayout {
                    id: writtenColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Written")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        spacing: 4

                        MusicSymbol {
                            symbol: tempoModel.currentBeatSymbol
                            size: 16
                            color: Theme.ink
                        }
                        Label {
                            text: "= " + tempoModel.currentWrittenBpmText + " BPM"
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            font.features: {
                                "tnum": 1
                            }
                            font.weight: Font.DemiBold
                            color: Theme.ink
                        }
                    }
                }
            }

            Rectangle {
                objectName: "tempoMapSpeed"
                Layout.fillWidth: true
                implicitHeight: speedColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Practice speed: %1 percent").arg(tempoModel.practiceSpeed)

                ColumnLayout {
                    id: speedColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Practice speed")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    Label {
                        text: qsTr("%1 %").arg(tempoModel.practiceSpeed)
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                }
            }

            Rectangle {
                objectName: "tempoMapEffective"
                Layout.fillWidth: true
                implicitHeight: effectiveColumn.implicitHeight + 12
                radius: Theme.radiusSmall
                color: Theme.bar
                border.color: Theme.line
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Effective playback tempo: %1 beats per minute")
                                 .arg(tempoModel.currentEffectiveBpmText)

                ColumnLayout {
                    id: effectiveColumn

                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 2

                    Label {
                        text: qsTr("Playback")
                        font.pixelSize: Theme.fontCaption
                        color: Theme.inkSoft
                        elide: Text.ElideRight
                    }
                    Label {
                        text: qsTr("%1 BPM").arg(tempoModel.currentEffectiveBpmText)
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: Font.DemiBold
                        color: tempoModel.practiceSpeed === 100 ? Theme.ink : Theme.accentInk
                    }
                }
            }
        }

        // Whole-song written tempo graph; clicking jumps to the measure under the pointer.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 128
            radius: Theme.radiusSmall
            color: Theme.bar
            border.color: Theme.line

            TempoMapGraph {
                id: graph

                objectName: "tempoMapGraph"
                anchors.fill: parent
                model: tempoModel
                lineColor: Theme.accentInk
                areaColor: Theme.accentWash
                gridColor: Theme.line
                cursorColor: Theme.playbackInk
                textColor: Theme.inkSoft
                activePointColor: Theme.accent
                surfaceColor: Theme.surface
                borderColor: Theme.line
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Written tempo map graph, %n measures", "",
                                      tempoModel.measureCount)

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }
                TapHandler {
                    onTapped: eventPoint => {
                        const targetMeasure = graph.measureAtX(eventPoint.position.x);
                        if (targetMeasure >= 0)
                            root.jumpToMeasure(targetMeasure);
                    }
                }
            }
        }

        // Column headers for the accessible tempo-point table.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            spacing: 8

            Label {
                Layout.preferredWidth: 74
                text: qsTr("Measure")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.preferredWidth: 44
                text: qsTr("Beat")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Written BPM")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
            Label {
                Layout.preferredWidth: 96
                horizontalAlignment: Text.AlignRight
                text: qsTr("Transition")
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
            }
        }

        ListView {
            id: table

            objectName: "tempoMapTable"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.max(tempoModel.count, 1) * 32, 192)
            clip: true
            model: tempoModel
            keyNavigationEnabled: true
            activeFocusOnTab: true
            ScrollBar.vertical: Scroll {}

            delegate: AbstractButton {
                id: rowButton

                required property int index
                required property int measureIndex
                required property string positionLabel
                required property string beatSymbol
                required property string beatLabel
                required property string writtenBpmText
                required property string transitionLabel
                required property int playCount
                required property bool isCurrent

                width: ListView.view.width
                implicitHeight: 32
                padding: 0
                leftPadding: 10
                rightPadding: 10
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                onClicked: root.jumpToMeasure(measureIndex)
                Accessible.role: Accessible.Button
                Accessible.name: isCurrent
                                 ? qsTr("Measure %1, %2, %3 BPM, %4, current")
                                   .arg(positionLabel)
                                   .arg(beatLabel)
                                   .arg(writtenBpmText)
                                   .arg(transitionLabel)
                                 : qsTr("Measure %1, %2, %3 BPM, %4")
                                   .arg(positionLabel)
                                   .arg(beatLabel)
                                   .arg(writtenBpmText)
                                   .arg(transitionLabel)

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }

                background: Rectangle {
                    radius: Theme.radiusSmall
                    color: rowButton.isCurrent
                           ? Theme.accentWash
                           : rowButton.down ? Theme.pressed
                                            : rowButton.hovered ? Theme.hover : "transparent"
                    border.width: rowButton.visualFocus ? 1 : 0
                    border.color: Theme.accentInk

                    Rectangle {
                        visible: rowButton.isCurrent
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        width: 3
                        radius: 1.5
                        color: Theme.accent
                    }
                }

                contentItem: RowLayout {
                    spacing: 8

                    RowLayout {
                        Layout.preferredWidth: 74
                        spacing: 4

                        Label {
                            text: rowButton.positionLabel
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontSmall
                            font.features: {
                                "tnum": 1
                            }
                            font.weight: rowButton.isCurrent ? Font.DemiBold : Font.Normal
                            color: Theme.ink
                            elide: Text.ElideRight
                        }
                        Label {
                            visible: rowButton.playCount > 1
                            text: "×" + rowButton.playCount
                            textFormat: Text.PlainText
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                    }

                    Item {
                        Layout.preferredWidth: 44
                        implicitHeight: 20

                        MusicSymbol {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            symbol: rowButton.beatSymbol
                            size: 16
                            color: Theme.ink
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: rowButton.writtenBpmText + " BPM"
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        font.features: {
                            "tnum": 1
                        }
                        font.weight: rowButton.isCurrent ? Font.DemiBold : Font.Normal
                        color: Theme.ink
                        elide: Text.ElideRight
                    }

                    Label {
                        Layout.preferredWidth: 96
                        horizontalAlignment: Text.AlignRight
                        text: rowButton.transitionLabel
                        textFormat: Text.PlainText
                        font.pixelSize: Theme.fontSmall
                        color: rowButton.isCurrent ? Theme.accentInk : Theme.inkSoft
                        elide: Text.ElideRight
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: tempoModel.hasRepeats
            text: qsTr("Written measures shown once; playback follows repeats.")
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            wrapMode: Text.WordWrap
        }
    }
}
