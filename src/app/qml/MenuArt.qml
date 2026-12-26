// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawings of the menus' previews (ADR-0502), as SVG on a canvas of
// 288 x 132 in the colours of the window: what MenuPreviews composes for each
// row. Drawn only for the row pointed at, by MenuPicture.
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    // Solid, for the drawings know nothing of what is under them.
    readonly property string ink: solid(Theme.ink)
    readonly property string soft: solid(Theme.inkSoft)
    readonly property string line: solid(Theme.line)
    readonly property string bar: solid(Theme.bar)
    readonly property string desk: solid(Theme.desk)
    readonly property string surface: solid(Theme.surface)
    readonly property string accent: solid(Theme.accent)
    readonly property string accentInk: solid(Theme.accentInk)
    readonly property string accentText: solid(Theme.accentText)
    readonly property string wash: solid(Theme.accentWash)
    readonly property string hover: solid(Theme.hover)
    readonly property string warning: solid(Theme.warning)
    readonly property string beat: solid(Theme.beatInk)
    readonly property string paper: solid(Theme.page)
    readonly property string paperInk: solid(Theme.pageInk)
    readonly property string paperStaff: solid(Theme.pageStaff)
    readonly property string paperAccent: solid(Theme.pageAccentInk)
    readonly property string mid: 'text-anchor="middle"'
    readonly property string end: 'text-anchor="end"'
    readonly property string bold: 'font-weight="600"'

    function solid(colour: color): string {
        return Qt.tint(Theme.bar, colour).toString();
    }
    /// `text` as it may stand in SVG: song and track names come from files.
    function plain(text: var): string {
        return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
    }
    /// `text` cut to `most` letters.
    function cut(text: string, most: int): string {
        return text.length > most ? text.slice(0, most - 1).replace(/\s+$/, "") + "…" : text;
    }

    function art(inner: string): string {
        return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 288 132"><g font-family="'
               + plain(Qt.application.font.family) + '">' + inner + '</g></svg>';
    }
    function box(x: real, y: real, w: real, h: real, fill = "none", stroke = "", r = 3, extra = ""): string {
        return `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${fill}"${stroke ? ` stroke="${stroke}"` : ""} ${extra}/>`;
    }
    function path(d: string, colour = ink, w = 1.6, extra = ""): string {
        return !d ? "" : `<path d="${d}" fill="none" stroke="${colour}" stroke-width="${w}" stroke-linecap="round" stroke-linejoin="round" ${extra}/>`;
    }
    function text(x: real, y: real, words: var, size = 11, colour = ink, extra = ""): string {
        return `<text x="${x}" y="${y}" font-size="${size}" fill="${colour}" ${extra}>${plain(words)}</text>`;
    }
    function dot(x: real, y: real, r: real, fill: string, stroke = ""): string {
        return `<circle cx="${x}" cy="${y}" r="${r}" fill="${fill}"${stroke ? ` stroke="${stroke}"` : ""}/>`;
    }
    /// An icon of Icons, by its path or as one of its `tabs`.
    function icon(what: var, x: real, y: real, size: real, colour = ink): string {
        const d = typeof what === "string" ? what : what.line + what.lit + (what.solid ?? "");
        return `<path d="${d}" transform="translate(${x} ${y}) scale(${size / 24})" fill="none" stroke="${colour}" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"/>`;
    }
    function staves(x: real, y: real, w: real, n: int, gap: real, colour = paperStaff): string {
        let d = "";
        for (let i = 0; i < n; ++i) {
            for (let l = 0; l < 5; ++l)
                d += `M${x} ${Math.round(y + i * gap) + l * 2 + 0.5}h${w}`;
        }
        // On whole pixels, or five lines so near are a band.
        return path(d, colour, 1);
    }

    /// An icon with a line under it, for what has no better drawing.
    function sign(what: var, words = "", colour = accentInk): string {
        return art(icon(what, 114, words ? 22 : 36, 60, colour) + text(144, 112, cut(words, 40), 12, ink, mid));
    }
    /// A sheet with its title: songs, files and templates.
    function sheet(x: real, y: real, w: real, h: real, o = {}): string {
        return box(x, y, w, h, paper, line, 2)
               + (o.title ? text(x + w / 2, y + 14, cut(o.title, Math.floor(w / (o.size ?? 8.5) * 1.8)), o.size ?? 8.5, paperInk, mid + " " + bold) : "")
               + (o.by ? text(x + w / 2, y + 23, cut(o.by, 30), 6, paperStaff, mid) : "")
               + staves(x + 7, y + (o.from ?? 30), w - 14, o.n ?? 3, o.gap ?? 17);
    }
    function song(title: string, by = "", n = 4): string {
        return art(sheet(94, 8, 100, 124, { title: title, by: by, n: n, gap: 20, from: 32 }));
    }
    /// The song on its way to a file of kind `ext`.
    function file(ext: string, lines: var, title: string, by = ""): string {
        return art(sheet(26, 14, 82, 104, { title: title, by: by, n: 4 }) + path("M118 66h22M133 59l7 7-7 7", accentInk, 2)
                   + box(152, 26, 108, 80, wash, "", 6) + text(206, 52, ext, 19, accentInk, mid + " " + bold)
                   + lines.map((words, i) => text(206, 72 + i * 14, cut(words, 20), 10, ink, mid)).join(""));
    }
    function wave(words: string): string {
        let d = "";
        for (let i = 0; i < 70; ++i) {
            const h = 4 + 26 * Math.abs(Math.sin(i * 0.37) * Math.sin(i * 0.11 + 0.5));
            d += `M${10 + i * 3.85} ${58 - h}v${h * 2}`;
        }
        return art(path(d, accentInk, 1.7) + text(144, 118, cut(words, 44), 11.5, ink, mid));
    }
    /// The songs open, as tabs, and the one shown; `gone` is closed.
    function songs(names: var, lit: int, gone = -1): string {
        const from = Math.max(0, Math.min(lit, names.length - 3));
        const shown = names.slice(from, from + 3);
        return art(shown.map((name, i) => {
            const x = 144 - shown.length * 45.5 + i * 91;
            const on = from + i === lit;
            return box(x, 24, 86, 26, on ? wash : hover, on ? accentInk : "", 5)
                   + text(x + 43, 41, cut(name, 15), 10, on ? accentInk : ink, mid)
                   + (from + i === gone ? path(`M${x + 12} 46L${x + 74} 28`, warning, 2) : "");
        }).join("") + sheet(90, 64, 108, 80, { title: names[lit] ?? "", n: 2, from: 26 }));
    }
    /// A window that opens, with some of its rows: [name, value, chosen].
    function dialog(title: string, rows: var, foot = ""): string {
        return art(box(34, 8, 220, 118, surface, line, 7) + text(46, 26, cut(title, 30), 11.5, ink, bold)
                   + path("M240 18l6 6M246 18l-6 6", soft, 1.3) + path("M34 35h220", line, 1)
                   + rows.map((row, i) => {
                       const y = 51 + i * 17;
                       return (row[2] ? box(41, y - 11.5, 206, 16, wash, "", 4) : "") + text(46, y, cut(row[0], 28), 10.5, row[2] ? accentInk : ink)
                              + text(242, y, cut(row[1] ?? "", 24), 10, row[2] ? accentInk : soft, end);
                   }).join("") + (foot ? text(46, 120, foot, 9.5, soft) : ""));
    }
    /// From one thing to another.
    function swap(from: string, to: string, what = Icons.sound): string {
        return art(icon(what, 128, 12, 32, accentInk) + text(144, 72, cut(from, 36), 12, soft, mid)
                   + path("M144 80v12M139 87l5 5 5-5", accentInk, 1.8) + text(144, 113, cut(to, 32), 14, ink, mid + " " + bold));
    }
    function onOff(what: var, on: bool): string {
        return art(icon(what, 48, 38, 54, on ? accentInk : soft) + box(166, 50, 58, 30, on ? accent : line, "", 15)
                   + dot(on ? 209 : 181, 65, 11, on ? accentText : surface));
    }

    /// The whole window with the panels `shown` ([{name, place}]) and the panel
    /// or the edge `lit` in colour, in the colours of `look` (Themes.look()).
    function app(title: string, shown: var, lit = "", o = {}): string {
        const look = o.look?.colours;
        const own = o.look?.page;
        const c = {
            night: look ? "" + look.night : solid(Theme.night), lilac: look ? "" + look.lilac : solid(Theme.lilac),
            desk: look ? "" + look.desk : desk, bar: look ? "" + look.bar : bar, line: look ? "" + look.line : line,
            accent: look ? "" + look.accentInk : accentInk,
            wash: look ? Qt.tint(look.bar, Qt.alpha(look.accentInk, 0.2)).toString() : wash,
            paper: own ? "" + own.paper : paper, ink: own ? "" + own.ink : paperInk, staff: own ? "" + own.staff : paperStaff
        };
        const x0 = 30, y0 = 5, w = 228, h = 122, px = 48;
        const at = side => shown.filter(panel => panel.place === side);
        const left = at("left").length > 0, right = at("right").length > 0, foot = at("bottom").length > 0 || lit === "lower";
        const l = x0 + 8 + (left ? px : 0), r = x0 + w - 8 - (right ? px : 0);
        const bh = !foot ? 0 : o.folded ? 9 : o.tall ? h - 21 : 40;
        const bottom = y0 + h - bh;
        const zone = (side, x, y, zw, zh) => {
            const on = at(side).find(panel => panel.name === lit) !== undefined || (side === "bottom" && lit === "lower");
            return box(x, y, zw, zh, on ? c.wash : c.bar, on ? c.accent : c.line, 0, on ? 'stroke-width="1.6"' : "")
                   + (on && zh > 20 && lit !== "lower" ? icon(Icons.tabs[PanelNames.kind(lit)], x + zw / 2 - 11, y + zh / 2 - 11, 22, c.accent) : "");
        };
        const pw = Math.min(92, r - l - 12), cx = (l + r) / 2;
        const systems = Math.max(0, Math.floor((h - 21 - bh - 26) / 15));
        let s = box(x0, y0, w, h, c.desk, c.line, 6)
                + `<path d="M${x0} ${y0 + 21}V${y0 + 6}q0-6 6-6h${w - 12}q6 0 6 6v15z" fill="${c.night}"/>` + dot(x0 + w / 2, y0 + 11, 4.4, c.lilac)
                + path(`M${x0 + 8} ${y0 + 7}h9M${x0 + 21} ${y0 + 7}h9M${x0 + 34} ${y0 + 7}h9`, c.lilac, 1.6, 'opacity="0.7"');
        if (h - 21 - bh > 8) {
            s += box(cx - pw / 2, y0 + 28, pw, h - 28 - bh, c.paper, "", 1) + text(cx, y0 + 40, cut(title, 18), 7, c.ink, mid + " " + bold)
                 + staves(cx - pw / 2 + 7, y0 + 47, pw - 14, Math.min(5, systems), 15, c.staff);
        }
        s += box(x0, y0 + 21, 8, h - 21, c.bar, "", 0) + box(x0 + w - 8, y0 + 21, 8, h - 21, c.bar, "", 0);
        const side = h - 21 - (o.wide ? bh : 0);
        if (left)
            s += zone("left", x0 + 8, y0 + 21, px, side);
        if (right)
            s += zone("right", r, y0 + 21, px, side);
        if (foot)
            s += zone("bottom", o.wide ? x0 : l, bottom, o.wide ? w : r - l, bh);
        if (at("window").some(panel => panel.name === lit)) {
            s += box(126, 44, 84, 56, c.bar, c.accent, 5, 'stroke-width="1.6"') + path("M126 55h84", c.line, 1)
                 + icon(Icons.tabs[PanelNames.kind(lit)], 158, 66, 22, c.accent);
        }
        return art(s + box(x0, y0, w, h, "none", c.line, 6));
    }
    /// Pages with their systems, as counts of measures; measure `lit` in colour
    /// and a lock by each system, shut or not.
    function pages(rows: var, lit = 0, lock = ""): string {
        let n = 1;
        const page = (x, list, w) => box(x, 6, w, 120, paper, line, 2) + list.map((count, i) => {
            const y = 20 + i * 29, sw = w - 24, cell = sw / Math.max(count, 4);
            let s = staves(x + 12, y, cell * count, 1, 0);
            for (let j = 0; j < count; ++j) {
                const cx = x + 12 + cell * j, no = n++, on = no === lit;
                s += (on ? box(cx, y - 3, cell, 14, paperAccent, "", 2, 'fill-opacity="0.28"') : "") + path(`M${cx + cell} ${y}v8`, paperInk, 0.9)
                     + text(cx + 2, y - 4, no, 6.5, on ? paperAccent : paperStaff, on ? bold : "");
                if (j === 0)
                    s += path(`M${cx} ${y}v8`, paperInk, 0.9);
            }
            if (lock)
                s += path(`M${x + w - 9} ${y + 3.4}h6v5h-6zM${x + w - 7.6} ${y + 3.4}v-1.8a1.6 1.6 0 0 1 3.2 0${lock === "open" ? "" : "v1.8"}`, paperAccent, 1);
            return s;
        }).join("");
        return art(rows.length > 1 ? page(20, rows[0], 118) + page(150, rows[1], 118) : page(68, rows[0], 152));
    }
    /// The song from end to end: its sections ([{measure, name}]), a loop from
    /// one measure to another and playback, of `count` measures.
    function timeline(count: int, sections: var, at: int, loop = null, note = ""): string {
        const x = measure => 14 + measure * 260 / Math.max(1, count);
        let s = loop ? box(x(loop[0]), 34, Math.max(3, x(loop[1] + 1) - x(loop[0])), 44, wash, accentInk, 4) : "";
        let d = "";
        for (let i = 0; i < 86; ++i) {
            const h = 4 + 9 * Math.abs(Math.sin(i * 0.9) * Math.cos(i * 0.23));
            d += `M${16 + i * 3} ${60 - h}v${h * 2}`;
        }
        s += path(d, soft, 1.3);
        let last = -40;
        for (const section of sections) {
            const left = x(section.measure);
            s += path(`M${left} 40v40`, line, 1);
            if (left - last > 34) {
                s += text(left + 3, 92, cut(section.name, 9), 9, soft);
                last = left;
            }
        }
        if (loop)
            s += text(x(loop[0]), 29, "A", 11, accentInk, mid + " " + bold) + (loop[2] ? "" : text(x(loop[1] + 1), 29, "B", 11, accentInk, mid + " " + bold));
        const now = x(at);
        return art(s + path(`M${now} 34v48`, beat, 2) + `<path d="M${now - 5} 28h10l-5 7z" fill="${beat}"/>` + (note ? text(144, 118, note, 11.5, ink, mid) : ""));
    }
    /// The strokes of a measure, the first the strongest.
    function strokes(count: int, note: string, bars = false): string {
        const n = Math.max(1, Math.min(8, count)), step = Math.min(61, 232 / n), from = 144 - (n - 1) * step / 2;
        let s = "";
        for (let i = 0; i < n; ++i) {
            const r = Math.min(i ? 13 : 19, step / 2 - 2);
            s += dot(from + i * step, 54, r, i ? wash : accent) + text(from + i * step, 58.5, i + 1, 13, i ? accentInk : accentText, mid + " " + bold);
        }
        return art(s + text(144, 108, note, 11.5, ink, mid) + (bars ? path("M272 42v24M277 42v24", ink, 1.6) : ""));
    }
    /// Boxes in a row on a cable: effects or blocks, `lit` in colour, `off`
    /// passed by, `gone` struck out. Long chains show what is round `lit`.
    function chain(names: var, lit = -1, o = {}): string {
        const from = Math.max(0, Math.min(lit - 2, names.length - 4));
        const shown = names.slice(from, from + 4);
        const n = Math.max(1, shown.length), w = Math.min(66, 264 / n - 8), x0 = 144 - (n * (w + 8) - 8) / 2;
        return art(path("M6 54H282", soft, 1.6) + shown.map((name, i) => {
            const x = x0 + i * (w + 8), k = from + i, on = k === lit;
            return box(x, 32, w, 44, on ? wash : surface, on ? accentInk : line, 6, on ? 'stroke-width="1.6"' : "")
                   + text(x + w / 2, 58, cut(name, 11), Math.min(10.5, w / Math.min(11, Math.max(4, name.length)) * 1.6), o.off === k ? soft : on ? accentInk : ink, mid)
                   + (o.off === k ? path(`M${x - 5} 54V84H${x + w + 5}V54`, accentInk, 1.6, 'stroke-dasharray="3 3"') : "")
                   + (o.gone === k ? path(`M${x + 8} 70L${x + w - 8} 38`, warning, 2.2) : "");
        }).join("") + (o.note ? text(144, 108, cut(o.note, 44), 11.5, ink, mid) : ""));
    }
    /// Keys in three columns: [name, chosen].
    function pads(list: var): string {
        return art(list.slice(0, 9).map((pad, i) => {
            const x = 20 + (i % 3) * 84, y = 16 + Math.floor(i / 3) * 36;
            return box(x, y, 80, 30, pad[1] ? wash : hover, pad[1] ? accentInk : "", 6) + text(x + 40, y + 19, cut(pad[0], 14), 10, pad[1] ? accentInk : ink, mid);
        }).join(""));
    }
    /// Bars of notes over their grid: [time, pitch, length, "lit" | "gone"],
    /// with their velocities as they were and are ([time, was, now]).
    function roll(notes: var, note = "", velocities = null): string {
        let s = "";
        for (let i = 0; i < 6; ++i)
            s += box(8, 6 + i * 16, 272, 16, i % 2 ? hover : "none", "", 0);
        for (let i = 0; i <= 4; ++i)
            s += path(`M${8 + i * 68} 6v96`, line, i % 4 ? 0.6 : 1.2);
        s += notes.map(([x, y, w, kind]) => kind === "gone"
                       ? box(8 + x * 17, 8 + y * 16, w * 17 - 2, 12, "none", soft, 3, 'stroke-dasharray="3 2.4"')
                       : box(8 + x * 17, 8 + y * 16, w * 17 - 2, 12, kind === "lit" ? accent : beat, kind === "lit" ? accentInk : "", 3,
                             kind === "lit" ? "" : 'opacity="0.6"')).join("");
        if (velocities) {
            s += velocities.map(([x, was, now]) => path(`M${14 + x * 17} 128v${-was * 22}`, soft, 3)
                                + path(`M${20 + x * 17} 128v${-now * 22}`, accentInk, 4)).join("");
        } else if (note) {
            s += text(144, 122, note, 11.5, ink, mid);
        }
        return art(s);
    }
    /// The tracks: [{name, colour, mute, solo}], `lit` of them the caret's;
    /// `gone` struck out.
    function tracks(list: var, lit: int, gone = false): string {
        const from = Math.max(0, Math.min(lit - 1, list.length - 4));
        const shown = list.slice(from, from + 4);
        const step = shown.length > 3 ? 30 : 38, h = step - 5;
        const solo = list.some(track => track.solo);
        return art(shown.map((track, i) => {
            const y = 8 + i * step, on = from + i === lit;
            const quiet = track.mute || (solo && !track.solo) || (gone && on);
            const key = (letter, x, lights, colour) => box(x, y + h / 2 - 8, 20, 16, lights ? colour : surface, line, 4)
                                                       + text(x + 10, y + h / 2 + 4, letter, 10, lights ? "#1a1408" : soft, mid + " " + bold);
            return `<g opacity="${quiet ? 0.5 : 1}">` + box(14, y, 260, h, on ? wash : hover, "", 5) + box(14, y, 4, h, "" + track.colour, "", 2)
                   + text(28, y + h / 2 + 4, cut(track.name, 26), 11, on ? accentInk : ink) + key("M", 214, track.mute, solid(Theme.danger))
                   + key("S", 240, track.solo, solid(Theme.solo)) + "</g>" + (gone && on ? path(`M26 ${y + h - 6}L200 ${y + 6}`, warning, 2.2) : "");
        }).join(""));
    }
    /// The first page's heading, one line of it (core::Credit) in colour.
    function heading(credits: var, lit = -1): string {
        const colour = line => lit < 0 || lit === line ? paperInk : paperStaff;
        const spots = { 0: [92, 14, 104, 24], 1: [104, 38, 80, 12], 2: [112, 50, 64, 13], 4: [36, 64, 84, 13], 5: [168, 64, 84, 13] };
        const spot = spots[lit];
        const say = (line, x, y, size, extra) => credits[line] ? text(x, y, cut(credits[line], line === 0 ? 24 : 22), size, colour(line), extra) : "";
        return art(box(24, 6, 240, 140, paper, line, 2) + (spot ? box(spot[0], spot[1], spot[2], spot[3], paperAccent, "", 2, 'fill-opacity="0.22"') : "")
                   + say(0, 144, 32, 17, mid) + say(1, 144, 47, 8.5, mid) + say(2, 144, 60, 10, mid) + say(4, 40, 73, 8, "") + say(5, 248, 73, 8, end)
                   + staves(40, 88, 208, 2, 26));
    }

    /// What an effect does, as a curve over the sound it is given, by kind.
    function effect(kind: string, name: string): string {
        const turn = Math.PI * 2;
        const bell = (x, c, w) => Math.exp(-(((x - c) / w) ** 2));
        const sine = x => Math.sin(x * turn * 2) * 0.62;
        const held = (v, most) => Math.max(-most, Math.min(most, v));
        const drawn = {
            "eq": [x => 0.55 * bell(x, 0.22, 0.12) - 0.5 * bell(x, 0.55, 0.1) + 0.4 * bell(x, 0.85, 0.12), () => 0],
            "wah": [x => 1.3 * bell(x, 0.45, 0.07) - 0.4, x => 1.3 * bell(x, 0.72, 0.07) - 0.4],
            "compressor": [x => x < 0.5 ? 2 * x - 1 : (x - 0.5) * 0.5, x => 2 * x - 1],
            "limiter": [x => held(2 * x - 1, 0.3), x => 2 * x - 1],
            "multiband": [x => [-0.1, 0.35, 0.1][Math.min(2, Math.floor(x * 3))], x => [0.4, 0.5, 0.55][Math.min(2, Math.floor(x * 3))]],
            "transient-shaper": [x => 1.5 * Math.exp(-((x * 2 % 1) * 9)) - 0.5, x => 0.8 * Math.exp(-((x * 2 % 1) * 5)) - 0.5],
            "saturation": [x => Math.tanh(2.4 * sine(x)) * 0.7, sine],
            "overdrive": [x => Math.tanh(1.5 * sine(x)) * 0.8, sine],
            "distortion": [x => held(sine(x) * 2.6, 0.55), sine],
            "fuzz": [x => sine(x) > 0.06 ? 0.6 : sine(x) < -0.12 ? -0.5 : 0, sine],
            "amp": [x => sine(x) > 0 ? Math.tanh(2 * sine(x)) * 0.75 : sine(x) * 0.8, sine],
            "chorus": [x => Math.sin(x * turn * 2 + 0.5) * 0.5, x => Math.sin(x * turn * 2.12) * 0.56],
            "flanger": [x => 0.55 - 1.1 * Math.abs(Math.cos(x * 16)) ** 9, () => 0.55],
            "phaser": [x => 0.5 - 0.95 * bell(x, 0.25, 0.06) - 0.95 * bell(x, 0.6, 0.06), () => 0.5],
            "tremolo": [x => Math.sin(x * turn * 18) * (0.42 + 0.36 * Math.sin(x * turn * 3)), x => 0.42 + 0.36 * Math.sin(x * turn * 3)],
            "rotary": [x => Math.sin(x * turn * 14 + 2 * Math.sin(x * turn * 2)) * (0.4 + 0.3 * Math.sin(x * turn * 2)), x => 0.7 * Math.sin(x * turn * 2)],
            "reverb": [x => Math.sin(x * 190) * Math.exp(-x * 3.4) * 0.9, x => Math.exp(-x * 3.4) * 0.9],
            "delay": [x => (x * 5 % 1) < 0.16 ? 1.5 * Math.exp(-x * 2.4) - 0.6 : -0.6, () => -0.6],
            "volume": [x => Math.sin(x * turn * 16) * x * 0.85, x => x * 0.85],
            "utility": [x => -sine(x), sine]
        }[kind];
        if (!drawn)
            return "";
        const curve = f => {
            let d = "";
            for (let i = 0; i <= 120; ++i)
                d += `${i ? "L" : "M"}${(24 + i * 2).toFixed(1)} ${(60 - 40 * f(i / 120)).toFixed(1)}`;
            return d;
        };
        return art(path("M24 60h240", line, 1) + path(curve(drawn[1]), soft, 1.3) + path(curve(drawn[0]), accentInk, 2.2)
                   + text(144, 124, name, 11.5, ink, mid));
    }
}
