// SPDX-License-Identifier: AGPL-3.0-or-later
// Combined track volume fader with a live peak meter behind its stationary
// value thumb, a held peak marker and a clickable clip/reset badge.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Ghostnote.App

Item {
    id: root

    required property real stored
    required property MeterHub hub
    required property string point
    property bool active: true
    property bool example: false
    property bool stereo: point === "master" || MixerStyle.stereo
    property int design: point === "master" ? 0 : MixerStyle.meter
    property color tint: Theme.accent
    property real from: 0
    property real to: 1
    property real defaultValue: 0.8
    property real stepSize: 0.01
    property string tip
    property string popupObjectName: "trackVolumePopup"
    property string percentObjectName: "trackVolumePercent"
    property string percentAccessibleName: qsTr("Track volume (%)")
    property bool showReset: true
    property bool showValue: false
    /// In a list to be read and scrolled: only a drag moves it, from where it
    /// was; a click is clicked() and the wheel is the list's.
    property bool gentle: false
    /// How loud it sounds, from 0 to 1.
    readonly property alias glow: bars.glow
    property bool handleFilled: MixerStyle.filled
    property int handleStrength: MixerStyle.strength
    property int handleStyle: MixerStyle.handleStyle
    readonly property bool separate: handleStyle === 3
    readonly property bool customBars: design === 1 || design === 2
    readonly property bool numbers: showValue && !example && width >= 84
    readonly property real value: slider.value
    readonly property bool clipped: bars.peak >= 0
    readonly property string peakText: isFinite(bars.peak) ? qsTr("%1 dBFS").arg(bars.peak.toFixed(1)) : "–"
    readonly property string levelText: isFinite(bars.level) ? qsTr("%1 dBFS").arg(bars.level.toFixed(1)) : "–"
    readonly property string volumeSummary: root.tip.length > 0
                                          ? root.tip
                                          : qsTr("Volume %1 %").arg(Math.round(slider.value * 100))
    readonly property string meterSummary: !bars.live && !isFinite(bars.peak)
                                         ? qsTr("silent")
                                         : (root.clipped
                                            ? qsTr("level %1, peak %2, clipped").arg(root.levelText).arg(root.peakText)
                                            : qsTr("level %1, peak %2").arg(root.levelText).arg(root.peakText))

    signal preview(real volume)
    signal commit(real volume)
    signal clicked()

    function clearPeak() {
        bars.clearPeak();
    }

    function cancelGesture() {
        clickTimer.stop();
        entry.close();
        if (drag.pressed) {
            drag.canceledByKey = true;
            drag.dragged = false;
        }
    }

    function openEntry() {
        clickTimer.stop();
        entry.open();
    }

    /// Under it for the keyboard (`under`), at the pointer for the mouse.
    function openMenu(under = false) {
        if (root.example)
            return;
        const opened = menu.createObject(root, { dial: false });
        if (under)
            opened.popup(root, 0, root.height);
        else
            opened.popup();
    }

    function commitStep(next: real) {
        const clamped = Math.max(root.from, Math.min(root.to, next));
        if (clamped !== slider.value) {
            root.preview(clamped);
            root.commit(clamped);
        }
    }

    function resetToDefault() {
        const target = Math.max(root.from, Math.min(root.to, root.defaultValue));
        drag.shown = target;
        root.preview(target);
        root.commit(target);
    }

    implicitWidth: 120
    implicitHeight: 26

    onActiveFocusChanged: {
        if (activeFocus && !slider.activeFocus && !readout.activeFocus && !reset.activeFocus)
            slider.forceActiveFocus(Qt.TabFocusReason);
    }
    Keys.onReturnPressed: event => {
        if (!readout.activeFocus && !reset.activeFocus) {
            event.accepted = true;
            root.openEntry();
        }
    }
    Keys.onEnterPressed: event => {
        if (!readout.activeFocus && !reset.activeFocus) {
            event.accepted = true;
            root.openEntry();
        }
    }
    Keys.onPressed: event => {
        if (!readout.activeFocus && !reset.activeFocus && event.key === Qt.Key_F2) {
            event.accepted = true;
            root.openEntry();
        } else if (!root.example && event.key === Qt.Key_Menu) {
            event.accepted = true;
            root.openMenu(true);
        }
    }

    Component {
        id: menu
        MixerMenu {}
    }

    HeldDrag {
        held: drag.pressed && !drag.canceledByKey
        onEscaped: drag.cancelDrag()
    }

    Timer {
        id: clickTimer

        interval: 220
        repeat: false
        onTriggered: {
            if (root.visible && root.enabled && !drag.pressed)
                entry.open();
        }
    }

    T.Slider {
        id: slider

        objectName: "trackMeterFaderSlider"
        x: 0
        y: 0
        width: Math.max(0, root.width - (root.numbers ? 48 : 0))
        height: root.height
        from: root.from
        to: root.to
        stepSize: root.stepSize
        value: drag.pressed && !drag.canceledByKey ? drag.shown : root.stored
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.ignored: root.example && !root.enabled
        opacity: root.enabled || root.example ? 1.0 : 0.38
        Accessible.name: qsTr("%1, %2").arg(root.volumeSummary).arg(root.meterSummary)

        // Keyboard steps commit one step at a time (ADR-0235).
        onMoved: {
            root.preview(value);
            if (!pressed)
                root.commit(value);
        }
        onPressedChanged: {
            if (!pressed)
                root.commit(value);
        }
        Keys.onReturnPressed: event => {
            event.accepted = true;
            root.openEntry();
        }
        Keys.onEnterPressed: event => {
            event.accepted = true;
            root.openEntry();
        }
        Keys.onPressed: event => {
            if (event.key === Qt.Key_F2) {
                event.accepted = true;
                root.openEntry();
            } else if (event.key === Qt.Key_Up) {
                event.accepted = true;
                root.commitStep(slider.value + root.stepSize);
            } else if (event.key === Qt.Key_Down) {
                event.accepted = true;
                root.commitStep(slider.value - root.stepSize);
            } else if (event.key === Qt.Key_PageUp) {
                event.accepted = true;
                root.commitStep(slider.value + root.stepSize * 10);
            } else if (event.key === Qt.Key_PageDown) {
                event.accepted = true;
                root.commitStep(slider.value - root.stepSize * 10);
            } else if (!root.example && event.key === Qt.Key_Menu) {
                event.accepted = true;
                root.openMenu(true);
            }
        }

        TapHandler {
            enabled: !root.example && !root.gentle
            acceptedButtons: Qt.RightButton
            onTapped: root.openMenu()
        }

        ToolTip.visible: !entry.visible && (drag.pressed || slider.hovered || slider.visualFocus)
        ToolTip.delay: drag.pressed ? 0 : Theme.tipDelay
        ToolTip.text: root.volumeSummary + "\n" + root.meterSummary

        background: Item {
            x: slider.leftPadding
            y: slider.topPadding
            width: slider.availableWidth
            height: slider.availableHeight

            Rectangle {
                id: frame

                x: 0
                y: Math.round(parent.height * (root.separate ? 0.75 : 0.5) - height / 2)
                width: parent.width
                height: root.separate ? (root.stereo ? 10 : 6)
                                      : root.customBars ? 18 : (root.stereo ? 14 : 8)
                radius: 3
                color: root.customBars ? Theme.night : "transparent"
                border.width: slider.visualFocus ? 1 : 0
                border.color: root.tint

                TrackPeak {
                    id: bars

                    objectName: "trackMeterFaderPeak"
                    x: 2
                    y: dots ? 1 : 0
                    width: Math.max(0, parent.width - 4)
                    height: parent.height - 2 * y
                    stereo: root.stereo
                    dots: root.customBars
                    opacity: dots ? 0 : 1
                    Component.onCompleted: {
                        if (root.example)
                            preview();
                    }
                    hub: root.hub
                    point: root.point
                    active: root.active
                    track: Theme.faint
                    colour: root.design === 0 ? root.tint : Theme.success
                    warning: root.design === 0 ? root.tint : Theme.solo
                    hot: root.design === 0 ? root.tint : Theme.danger
                    marker: root.clipped ? Theme.dangerInk : root.customBars ? Theme.pearl : Theme.ink
                }

                Loader {
                    active: bars.dots
                    x: bars.x
                    y: bars.y
                    width: bars.width
                    height: bars.height
                    sourceComponent: Item {
                        Repeater {
                            model: root.stereo ? 2 : 1
                            delegate: Item {
                                id: strip

                                required property int index
                                width: parent.width
                                height: root.stereo ? parent.height / 2 : parent.height
                                y: index * height
                                readonly property real level: !root.stereo ? Math.max(bars.leftLevel, bars.rightLevel)
                                                                         : index ? bars.rightLevel : bars.leftLevel
                                readonly property real peak: !root.stereo ? Math.max(bars.heldLeft, bars.heldRight)
                                                                        : index ? bars.heldRight : bars.heldLeft
                                readonly property int count: Math.max(4, Math.floor(width / 6))
                                Loader {
                                    anchors.fill: parent
                                    active: root.design === 2
                                    sourceComponent: Item {
                                        height: strip.height
                                        clip: true
                                        Item {
                                            width: Math.max(0, Math.min(1, (strip.level + 60) / 66)) * strip.width
                                            height: strip.height - 1
                                            clip: true
                                            Rectangle {
                                                width: strip.width
                                                height: parent.height
                                                gradient: Gradient {
                                                    orientation: Gradient.Horizontal
                                                    GradientStop { position: 0; color: bars.colour }
                                                    GradientStop { position: 0.7; color: bars.colour }
                                                    GradientStop { position: 0.87; color: bars.warning }
                                                    GradientStop { position: 1; color: bars.hot }
                                                }
                                            }
                                        }
                                        Rectangle {
                                            visible: isFinite(strip.peak)
                                            x: visible ? Math.max(0, Math.min(1, (strip.peak + 60) / 66)) * (strip.width - 2) : 0
                                            width: 2
                                            height: strip.height - 1
                                            color: bars.marker
                                        }
                                    }
                                }
                                Repeater {
                                    model: root.design === 1 ? strip.count : 0
                                    Rectangle {
                                        required property int index
                                        readonly property real db: -60 + 66 * (index + 0.5) / strip.count
                                        width: root.stereo ? 4 : 5
                                        height: Math.max(2, strip.height - 2)
                                        radius: 0.5
                                        y: (parent.height - height) / 2
                                        x: index * (parent.width - width) / (strip.count - 1)
                                        color: index === Math.min(strip.count - 1, Math.floor((strip.peak + 60) * strip.count / 66))
                                               ? bars.marker : db > strip.level ? bars.track
                                               : db >= 0 ? bars.hot : db >= -6 ? bars.warning : bars.colour
                                    }
                                }
                            }
                        }
                    }
                }

            }
            Rectangle {
                visible: root.separate
                y: Math.round(parent.height / 4 - height / 2)
                width: parent.width
                height: 4
                color: Theme.faint
                radius: 2
                Rectangle {
                    width: thumb.x + thumb.width / 2
                    height: parent.height
                    radius: 2
                    color: root.tint
                }
            }
        }

        handle: Item {
            id: thumb

            objectName: "trackMeterFaderThumb"
            visible: root.handleStyle >= 0
            readonly property bool graphite: root.handleStyle === 1
            readonly property bool marks: root.handleStyle === 2
            readonly property real gap: Math.min(height - 8, frame.height)
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight * (root.separate ? 0.25 : 0.5) - height / 2
            width: root.separate || root.handleStyle === 0 ? 6 : 10
            height: root.separate ? 14 : Math.min(28, Math.max(14, slider.height))
            opacity: !root.separate && !marks && root.handleFilled ? root.handleStrength / 100 : 1

            component Grip: Rectangle {
                width: thumb.width
                radius: thumb.graphite ? 3 : 2
                color: root.separate ? root.tint : Theme.ink
                border.color: thumb.graphite ? Theme.pearl : Theme.surface
                border.width: 1
                gradient: thumb.graphite ? graphiteGradient : null
                Gradient {
                    id: graphiteGradient
                    GradientStop { position: 0; color: Theme.graphiteLight }
                    GradientStop { position: 0.6; color: Theme.graphite }
                    GradientStop { position: 1; color: Theme.graphiteLight }
                }
                Rectangle {
                    visible: thumb.graphite
                    anchors.centerIn: parent
                    width: 2
                    height: Math.max(2, parent.height - 4)
                    color: Theme.pearl
                }
            }

            Grip {
                visible: !thumb.marks
                height: root.separate || root.handleFilled ? parent.height : (parent.height - thumb.gap) / 2
            }
            Grip {
                visible: !root.separate && !thumb.marks && !root.handleFilled
                height: (parent.height - thumb.gap) / 2
                anchors.bottom: parent.bottom
                rotation: 180
            }
            Loader {
                active: thumb.marks
                anchors.fill: parent
                sourceComponent: Item {
                    Repeater {
                        model: 2
                        Icon {
                            required property int index
                            width: 12
                            height: 12
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: index ? (thumb.height + thumb.gap - height) / 2 + 2
                                     : (thumb.height - thumb.gap - height) / 2 - 2
                            solid: true
                            path: Icons.trackMarker
                            rotation: index ? 180 : 0
                            color: Theme.ink
                        }
                    }
                }
            }
        }

        MouseArea {
            id: drag

            property real shown: root.stored
            property real origin: root.stored
            property real start: 0
            property bool dragged: false
            property bool justReset: false
            property bool canceledByKey: false

            function cancelDrag() {
                canceledByKey = true;
                dragged = false;
                shown = origin;
                clickTimer.stop();
                root.preview(origin);
            }

            anchors.fill: parent
            cursorShape: Qt.SizeHorCursor
            preventStealing: root.gentle
            onWheel: wheel => {
                if (wheel.modifiers & Qt.ControlModifier || root.example || root.gentle) {
                    wheel.accepted = false;
                    return;
                }
                const step = wheel.modifiers & Qt.ShiftModifier ? 5 : 1;
                root.commitStep(root.value + Math.sign(wheel.angleDelta.y || wheel.angleDelta.x) * step / 100);
            }
            onPressed: mouse => {
                clickTimer.stop();
                if (!root.gentle)
                    slider.forceActiveFocus(Qt.MouseFocusReason);
                origin = root.stored;
                shown = origin;
                start = mouse.x;
                dragged = false;
                justReset = false;
                canceledByKey = false;
            }
            onPositionChanged: mouse => {
                if (!pressed || canceledByKey || (!dragged && Math.abs(mouse.x - start) < (root.gentle ? 4 : 2)))
                    return;
                dragged = true;
                const room = Math.max(1, width - slider.handle.width);
                const pos = root.gentle ? (origin - root.from) / (root.to - root.from) + (mouse.x - start) / room
                                        : (mouse.x - slider.handle.width / 2) / room;
                shown = slider.valueAt(Math.max(0, Math.min(1, pos)));
                root.preview(shown);
            }
            onDoubleClicked: {
                clickTimer.stop();
                entry.close();
                dragged = false;
                justReset = true;
                root.resetToDefault();
            }
            onReleased: {
                if (canceledByKey) {
                    canceledByKey = false;
                    return;
                }
                if (justReset) {
                    justReset = false;
                    return;
                }
                if (dragged)
                    root.commit(shown);
                else if (root.gentle)
                    root.clicked();
                else
                    clickTimer.restart();
            }
            onCanceled: {
                clickTimer.stop();
                dragged = false;
                shown = origin;
                if (!canceledByKey)
                    root.preview(origin);
            }
        }

        Popup {
            id: entry

            objectName: root.popupObjectName
            x: parent && parent.width >= width ? (parent.width - width) * slider.position : 0
            y: -height
            margins: 4
            padding: 2
            focus: true
            /// What the field was given: Enter on it unchanged writes nothing.
            property string given
            onOpened: {
                amount.text = given = Math.round(slider.value * 100).toString();
                amount.forceActiveFocus();
                amount.selectAll();
            }
            background: Rectangle {
                color: Theme.surface
                radius: Theme.radiusSmall
                border.color: root.tint
            }
            contentItem: Field {
                id: amount

                objectName: root.percentObjectName
                implicitWidth: Theme.scaled(72)
                implicitHeight: Theme.control + 8
                bottomPadding: 8
                Loader {
                    active: entry.visible
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 5
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width - 18
                    sourceComponent: LevelPreview {
                        objectName: "volumeLevelPreview"
                        field: amount
                        previous: root.stored
                        tint: root.tint
                    }
                }
                maximumLength: 3
                validator: IntValidator { bottom: 0; top: 100 }
                Accessible.name: root.percentAccessibleName
                onAccepted: {
                    const trimmed = text.trim();
                    if (trimmed.length > 0 && trimmed !== entry.given) {
                        const parsed = Number.fromLocaleString(Qt.locale(), trimmed);
                        if (isFinite(parsed))
                            root.commit(Math.max(root.from, Math.min(root.to, parsed / 100)));
                    }
                    entry.close();
                }
                Keys.onEscapePressed: entry.close()
                PlainLabel {
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: -4
                    text: "%"
                    color: Theme.inkSoft
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    MixValue {
        id: readout
        objectName: "trackVolumeReadout"
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        visible: root.numbers && !root.clipped
        width: 44
        height: 24
        value: root.value
        tint: root.tint
        onCommit: v => root.commitStep(v)
        onMenuRequested: byKey => root.openMenu(byKey)
    }

    AbstractButton {
        id: reset

        objectName: "trackMeterFaderReset"
        visible: root.showReset && !root.example
        enabled: root.clipped
        opacity: root.clipped ? 1 : 0
        Accessible.ignored: !root.clipped
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.numbers ? 44 : 16
        height: Math.max(20, root.height - 2)
        // With nothing clipped it shows nothing and leaves the pointer to the
        // volume's number under it.
        hoverEnabled: root.clipped
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: root.clipped
                         ? qsTr("Clipped at %1, reset peak").arg(root.peakText)
                         : qsTr("Reset peak %1").arg(root.peakText)
        ToolTip.visible: root.clipped && (hovered || visualFocus)
        ToolTip.text: qsTr("Level %1, peak %2").arg(root.levelText).arg(root.peakText) + "\n" + Accessible.name
        onClicked: root.clearPeak()

        HoverHandler {
            enabled: root.clipped
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: 3
            color: root.clipped ? Theme.danger : Theme.faint
            border.width: root.clipped ? 2 : (reset.visualFocus || reset.hovered ? 1 : 0)
            border.color: root.clipped ? Theme.dangerInk : (reset.visualFocus ? Theme.accentInk : Theme.ink)
        }
        contentItem: PlainLabel {
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: root.clipped && root.numbers ? "! +" + bars.peak.toFixed(1) : "!"
            color: root.clipped ? Theme.tintText : Theme.ink
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
    }
}
