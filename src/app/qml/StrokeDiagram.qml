// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: diagram

    required property int piece
    required property int code
    required property bool electronic
    required property bool selected
    readonly property var paths: sketch(piece, code, electronic)
    readonly property color ink: selected ? Theme.ink : Theme.inkSoft

    // The outline describes the instrument. Fine strokes add hardware,
    // the accent shows movement and a solid dot marks contact.
    function dot(x: int, y: int): string {
        return "M" + (x - 2.45) + " " + y + "a2.45 2.45 0 1 0 4.9 0a2.45 2.45 0 1 0 -4.9 0";
    }
    function stick(x: int, y: int): string {
        return "M" + (x + 4) + " " + (y - 3) + "l" + Math.min(20, 66 - x) + " -" + Math.min(y - 6, 14)
            + " M" + (x - 6) + " " + (y - 4) + "l-4 -2m8 -1 -1 -4";
    }
    function sketch(id: int, stroke: int, mesh: bool): var {
        let body = "";
        let detail = "";
        let action = "";
        let contact = "";
        if (stroke === 44) {
            body = "M10 40H62L65 43H9Z M13 37L47 20Q50 19 52 22L20 39H13Z "
                + "M52 39V13H57V39M49 13H60V9H49ZM54 9V4";
            detail = "M18 37L47 22M25 31l4 2m3-5 4 2m3-5 4 2 M57 28l6 12M48 19v-5M60 8v6 M12 44h7m37 0h8";
            action = "M26 5Q24 12 29 20M21 17l8 4 3-9";
        } else if (id === 42) {
            const gap = stroke === 46 ? 15 : stroke === 92 ? 8 : 2;
            const y = 31 - gap;
            body = "M10 " + y + "q12 -1 21 -5q2 -3 7 -3t7 3q8 4 21 5q-5 3 -28 3t-28 -3Z "
                + "M10 32Q18 34 38 34T66 32Q50 36 45 38Q38 44 31 38Q25 36 10 32Z";
            detail = "M38 " + (y - 8) + "v-5m-3 2h6m-7 2h8M38 " + (y + 3) + "V34M38 41V45M35 44H41 "
                + (stroke === 42 ? "" : "M19 " + y + "q17 2 37 0M22 35q16 4 30 1");
            action = "M55 " + (y - 6) + "l14 -7m-21 3 -2 -4m6 2 1 -5";
            contact = dot(52, y - 3);
        } else if ([30, 49, 51, 52, 55, 57, 59, 115, 116].includes(id)) {
            const china = id === 52;
            const splash = id === 55;
            body = china ? "M7 23Q12 29 25 25Q31 24 33 20Q38 17 43 20Q47 25 51 25Q63 29 69 23"
                      + "Q66 35 38 36Q10 35 7 23Z"
                : splash ? "M14 28Q24 27 32 22Q38 15 44 22Q50 26 62 28C59 35 18 35 14 28Z"
                : "M6 28Q22 26 30 21C34 15 42 15 46 21Q54 26 70 28C68 36 9 36 6 28Z";
            detail = "M38 34V44M34 43H42 M38 12v5m-3-3h6 M31 22q6 3 14 0 "
                + (china ? "M11 28Q22 35 38 32Q53 35 65 28M25 29Q36 31 51 29"
                    : "M17 28Q36 32 59 28M21 26l6-1m-4 6 7 1");
            if (stroke >= 94 && stroke <= 98 || stroke === 29 || stroke === 116) {
                action = "M72 18Q60 8 55 15L49 21Q48 25 53 24L60 20L65 23 "
                    + "M72 38Q68 42 61 41L54 37C50 33 55 31 58 33L63 35L66 33M59 13L55 11L48 16";
            } else if (stroke === 53 || stroke === 127) {
                action = "M44 13L61 3M32 11l-3-4m9 2V4";
                contact = dot(41, 17);
            } else if (stroke === 93) {
                action = "M66 26l7-17M59 22l-1-5M54 23l-4-4";
                contact = dot(64, 31);
            } else {
                action = stick(51, 24);
                contact = dot(51, 24);
            }
        } else if (id === 36 || id === 35 || id === 114) {
            body = mesh ? "M24 19a14 14 0 1 0 28 0a14 14 0 1 0 -28 0M29 30l-6 10h30l-6-10M21 43h34"
                : "M18 23a19 19 0 1 0 38 0a19 19 0 1 0 -38 0M21 34l-6 9h6m32-9 6 9h-6";
            detail = mesh ? "M27 19a11 11 0 1 0 22 0a11 11 0 1 0 -22 0M32 33v6m12-6v6"
                : "M21 23a16 16 0 1 0 32 0a16 16 0 1 0 -32 0 M22 11l3 2m26-2-3 2m-30 10h3m32 0h3";
            detail += "M34 36H42L45 45H31ZM35 40h6";
            action = id === 35 ? "M38 36L33 23M38 18l3-4m-9 2v-4m-4 8-3-2"
                : "M38 36L42 22M35 18l-3-4m9 1v-4m7 7 4-3";
            contact = id === 35 ? dot(33, 22) : dot(42, 21);
        } else if ([38, 40, 41, 43, 45, 47, 48, 50, 65, 66, 86].includes(id)) {
            const shallow = mesh || id === 40;
            body = "M13 21C13 10 61 10 61 21C61 32 13 32 13 21Z "
                + (shallow ? "M13 21V27C14 38 60 38 61 27V21M33 35v5h8v-5"
                    : "M13 21V35C15 46 60 46 61 35V21");
            detail = "M17 21C17 14 57 14 57 21C57 28 17 28 17 21Z M14 25C18 35 57 35 60 25";
            if (!shallow)
                detail += "M20 30v7m1-7v7m15-4v7m2-7v7m15-10v7m1-7v7M26 38l4 1m13 0 5-1";
            if (stroke === 31 || stroke === 37) {
                action = "M16 20L57 29M16 20l5-2 37 9M9 15l-4-4m11 1V7m-8 14H4";
                contact = dot(14, 20);
            } else if (stroke === 91) {
                action = "M25 20L66 27M55 17l-2-5m7 6 3-5m1 9 5-2";
                contact = dot(26, 20) + dot(58, 26);
            } else if (stroke === 87) {
                action = "M31 16l12 9m-12 0 12-9";
            } else {
                action = stick(38, 21);
                contact = dot(38, 21);
            }
        } else if ([56, 67, 68, 99, 102].includes(id)) {
            const high = [102, 103, 67].includes(stroke);
            const low = [99, 100, 68].includes(stroke);
            const x = high ? 22 : low ? 8 : 15;
            body = "M" + x + " 22L43 11Q54 11 57 17L61 30L" + (x + 16) + " 41Q" + (x + 14)
                + " 29 " + x + " 22Z M" + x + " 22q4 17 16 19M45 10q0-9 7-5l5 8";
            detail = "M" + (x + 4) + " 25q3 10 9 12q-2-7-9-12ZM" + (x + 11) + " 26L54 16M50 30l7-2";
            const tip = [100, 101, 103].includes(stroke);
            const cx = tip ? x + 12 : 39;
            const cy = tip ? 29 : 19;
            action = stick(cx, cy);
            contact = dot(cx, cy);
        } else if (id === 54) {
            body = "M12 20C12 8 64 8 64 20C64 32 12 32 12 20Z M12 20V32C12 44 64 44 64 32V20";
            detail = "M16 21Q37 11 60 21M16 25Q15 20 24 20 M17 28h9m-8 4h7m8 0h10m-9 4h8m8-8h9m-8 4h7"
                + "M21 27v7M38 31v7M54 27v7";
            if (stroke === 112)
                action = "M7 14Q1 23 7 34M69 14Q75 23 69 34M3 16l4-3 1 5M68 29l1 5 4-3";
            else if (stroke === 111)
                action = "M53 8Q39 1 22 7M26 2l-5 5 7 2";
            else if (stroke === 113)
                action = "M29 12L27 5M35 10L34 3M41 10V3M47 11l1-6";
            else {
                action = stick(48, 19);
                contact = dot(48, 19);
            }
        } else if ([60, 61, 63, 64, 78, 79].includes(id)) {
            const tall = id === 63 || id === 64 || id === 78 || id === 79;
            body = tall ? "M23 13C23 5 53 5 53 13C53 21 23 21 23 13ZM23 13Q19 27 29 42Q37 46 47 42Q56 28 53 13"
                : "M18 19C18 8 58 8 58 19C58 29 18 29 18 19ZM18 19L24 39Q38 46 52 39L58 19";
            detail = tall ? "M22 17Q38 26 54 17M26 19v8m23-8v8M28 39q9 4 20 0M30 33l2 4"
                : "M19 23Q38 35 57 23M25 26v8m25-8v8M24 36Q39 42 52 36M37 29v7";
            if ([62, 78, 104, 106, 109].includes(stroke))
                action = tall ? "M32 9l12 9m-12 0 12-9" : "M32 14l12 10m-12 0 12-10";
            else if ([105, 107, 108, 110].includes(stroke))
                action = "M31 3l4 10m3-11 2 10m5-9v9m6-6-1 7M16 6l4 4m-10 5 7 1M60 11l5-3";
            else {
                action = "M12 12l5 3m-7 6h6M61 14l4-3m-4 9 6-1";
                contact = dot(38, tall ? 13 : 19);
            }
        } else if (id === 81) {
            body = "M40 11l-2-4Q36 4 34 8L16 38Q15 41 19 41H57Q61 41 59 37L44 14";
            detail = "M35 6l-3-4M22 37h30M20 35l12-20";
            if (stroke === 80)
                action = "M18 17l11 11M18 28l11-11";
            else {
                action = "M36 35L50 29M56 26l13-10M58 31l6 1M54 20l2-5";
                contact = dot(54, 29);
            }
        } else if ([69, 70, 82, 119].includes(id)) {
            const maraca = id === 70 || id === 119;
            body = maraca ? "M17 37L32 23C28 8 50 2 57 9C66 18 54 34 39 29L23 43Q18 45 17 37Z"
                : "M15 28L42 8Q53 6 59 20L31 41Q19 40 15 28Z";
            detail = maraca ? "M37 12Q49 15 54 27M33 18Q44 21 48 29M32 24l6 5M19 38l4 3"
                : "M20 25q9 1 15 13M39 10q8 2 15 13M19 29q3 7 10 9M28 27l14-10M33 31l13-10";
            action = [117, 118, 120, 122].includes(stroke) ? "M43 39h21m-5-5 6 5-6 5M50 34h4"
                : "M30 11H9m6-5-6 5 6 5M19 16h6";
        } else if (id === 75) {
            body = "M14 13l47 22-3 5-47-21ZM14 38l16-13m9-7L58 5l4 5-18 12M19 42l17-14Z";
            detail = "M16 17l34 16M41 20l16-11M18 38l11-9";
            action = "M35 14V8m-7 9-5-6m17 20 2 6";
        } else {
            body = "M10 24v1M17 18v12M24 10v28M31 15v18M45 15v18M52 10v28M59 18v12M66 24v1";
            action = "M38 5V43";
        }
        return [body, detail, action, contact];
    }

    Shape {
        width: 76
        height: 48
        anchors.centerIn: parent
        scale: Math.max(0, Math.min(diagram.width / 76, diagram.height / 48))
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: diagram.ink
            fillColor: Qt.alpha(strokeColor, 0.095)
            strokeWidth: 1.65
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: diagram.paths[0] }
        }
        ShapePath {
            strokeColor: Qt.alpha(diagram.ink, 0.78)
            fillColor: "transparent"
            strokeWidth: 1.25
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: diagram.paths[1] }
        }
        ShapePath {
            strokeColor: Theme.accentInk
            fillColor: "transparent"
            strokeWidth: 2.15
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: diagram.paths[2] }
        }
        ShapePath {
            strokeWidth: -1
            fillColor: Theme.accentInk
            PathSvg { path: diagram.paths[3] }
        }
    }
}
