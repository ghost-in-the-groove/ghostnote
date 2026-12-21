// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Layouts
import Ghostnote.App

// Keep the service's real name beside the symbol. Configured servers are
// identified by their host, never by a user-supplied model name.
Loader {
    id: mark
    required property string service
    readonly property string host: service.split(" · ")[0].toLowerCase()
    Layout.preferredWidth: Theme.icon
    Layout.preferredHeight: Theme.icon
    readonly property string brand: {
        if (host === "codex" || host === "chatgpt" || host === "api.openai.com")
            return "openai";
        if (host === "claude code" || host === "claude" || host === "api.anthropic.com")
            return "anthropic";
        if (host === "gemini cli" || host === "gemini" || host === "generativelanguage.googleapis.com")
            return "gemini";
        return "";
    }
    sourceComponent: brand ? provider : ghost

    Component {
        id: ghost
        Item {
            PublisherLogo {
                anchors.centerIn: parent
                height: parent.height
                width: height * aspect
                color: Theme.accentInk
                Accessible.ignored: true
            }
        }
    }

    Component {
        id: provider
        Canvas {
            id: canvas
            readonly property color ink: Theme.ink
            Connections {
                target: mark
                function onBrandChanged() { canvas.requestPaint(); }
            }
            onInkChanged: requestPaint()
            onPaint: {
                const c = getContext("2d");
                c.reset();
                c.scale(width / 24, height / 24);
                c.translate(12, 12);
                c.lineCap = "round";
                c.lineJoin = "round";
                if (mark.brand === "openai") {
                    c.strokeStyle = ink;
                    c.lineWidth = 1.65;
                    for (let i = 0; i < 6; ++i) {
                        c.beginPath();
                        c.moveTo(-3.5, 2);
                        c.lineTo(-3.5, -5.3);
                        c.bezierCurveTo(-3.5, -11.9, 5, -12.6, 6.7, -7);
                        c.stroke();
                        c.rotate(Math.PI / 3);
                    }
                } else if (mark.brand === "anthropic") {
                    c.strokeStyle = "#d97757";
                    c.lineWidth = 2.25;
                    for (let i = 0; i < 12; ++i) {
                        c.beginPath();
                        c.moveTo(0, 0);
                        c.lineTo(i % 2 ? 1 : 0, i % 3 ? 10 : 9);
                        c.stroke();
                        c.rotate(Math.PI / 6);
                    }
                } else {
                    const g = c.createLinearGradient(-7, -8, 6, 8);
                    g.addColorStop(0, "#ea4335");
                    g.addColorStop(0.24, "#fbbc04");
                    g.addColorStop(0.48, "#34a853");
                    g.addColorStop(0.68, "#4285f4");
                    g.addColorStop(1, "#3876ef");
                    c.fillStyle = g;
                    c.beginPath();
                    c.moveTo(0, -12);
                    for (let i = 0; i < 4; ++i) {
                        c.quadraticCurveTo(2, -2, 12, 0);
                        c.rotate(Math.PI / 2);
                    }
                    c.fill();
                }
            }
        }
    }
}
