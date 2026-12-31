// SPDX-License-Identifier: AGPL-3.0-or-later
// What each row of the menus of the bar draws and says when it is pointed at
// (ADR-0502): the song's own measures as the command would leave them where it
// writes music, a drawing of MenuArt where it does not. Read by MenuPane, for
// the row pointed at alone.
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    required property ScoreDocument score
    required property AudioController playback
    required property ScoreView view
    required property PanelLayout layout
    required property var lower
    required property LowerLanes lanes
    required property EffectChainEditor chain
    required property RigEditor rig
    required property DocumentSet songs
    required property RecentScores recentScores
    required property AppMenuBar bar
    required property bool hasScore
    required property bool atCaret
    /// The format audio is exported in, in words.
    required property string formatName

    readonly property MenuArt art: MenuArt {}
    readonly property int here: Math.max(0, score.caretMeasure)
    /// The caret's measure as the song counts it.
    readonly property int number: here + 1
    readonly property string title: hasScore ? score.title : qsTr("No song")
    /// Five notes that every drawing of the piano roll starts from; the third is
    /// the one chosen.
    readonly property var notes: [[0, 3, 2], [2, 2, 2], [4, 1, 2], [10, 4, 2], [12, 5, 2]]
    /// How early or late a hand plays each of them.
    readonly property var drift: [0.2, -0.15, 0.3, 0.1, -0.2]

    /// {svg or measures, title, detail} for `row` of `menu`, or for the menu itself.
    function of(row: var, menu: AppMenu): var {
        // A tile stands for an item, but for a row drawn as a whole; a row that
        // opens a menu, for that menu.
        const item = row?.rows?.length > 0 && !row.scene ? row.rows[row.at] : row;
        const inner = !item ? menu : item.subMenu;
        const key = inner ? inner.objectName : item.scene || item.command || item.objectName;
        const name = (inner ? inner.title.replace("&", "") : item.text ?? "").replace(/…$/, "");
        const scene = scenes[key];
        const [drawing, title, detail] = scene ? scene(item, row) : other(item, inner, name);
        const told = { title: title || name, detail: detail ?? "" };
        if (typeof drawing === "string") {
            told.svg = drawing;
        } else if (atCaret) {
            told.measures = drawing;
            told.document = score;
        } else { // no measure to show
            told.svg = art.sign(Icons.measure, "", art.soft);
        }
        return told;
    }
    /// A sound of a track, by family and program, and what has no drawing.
    function other(item: var, inner: var, name: string): var {
        const now = inner ? inner.previewTitle : item.menu?.resultTitle ? item.menu.previewTitle : "";
        if (now)
            return [art.swap(now, name), name, inner ? inner.previewDetail : item.previewDetail];
        return [art.sign(item?.iconPath || Icons.window, "", art.soft), name, ""];
    }

    // ---- The song's own measures ------------------------------------------------

    /// Measures from `first` on, one for each of `marks`, after `steps`
    /// (MeasurePeek).
    function peek(first: int, marks: var, steps = [], view = ""): var {
        return { first: first, count: marks.length, marks: marks, steps: steps, view: view };
    }
    /// The caret's measure and the next, if the song goes on.
    function near(mark: string, steps = [], view = ""): var {
        return peek(here, here + 1 < score.measureCount ? [mark, ""] : [mark], steps, view);
    }
    function one(steps = [], view = "", mark = "here"): var {
        return peek(here, [mark], steps, view);
    }
    function chosenMeasures(): var {
        return score.hasSelection ? [score.selectionFirst, score.selectionLast] : [here, here];
    }
    function span(first: int, last: int): string {
        return first === last ? qsTr("Measure %1").arg(first + 1) : qsTr("Measures %1 to %2").arg(first + 1).arg(last + 1);
    }

    // ---- The window ----------------------------------------------------------------

    function placeOf(name: string): string {
        const entry = layout.panel(name);
        return entry.detached ? "window" : entry.place;
    }
    function open(also = ""): var {
        return layout.names.filter(name => layout.panel(name).open || name === also).map(name => ({ name: name, place: placeOf(name) }));
    }
    function frame(lit = "", o = {}): string {
        return art.app(title, o.shown ?? open(lit), lit, Object.assign({
            wide: lower.fullWidth, folded: lower.tucked, tall: lower.overScore
        }, o));
    }
    function panel(name: string): var {
        const where = { left: qsTr("At the left of the score."), right: qsTr("At the right of the score."),
                        bottom: qsTr("Under the score."), window: qsTr("In a window of its own.") };
        return [frame(name), PanelNames.title(name), where[placeOf(name)]];
    }
    function under(title: string, detail: string): var {
        return [frame("lower", { shown: open().filter(each => each.place !== "bottom") }), title, detail];
    }
    function themed(theme: string, page: string): string {
        return frame("", { look: Themes.look(theme, Themes.paletteChoices[theme] ?? "", page) });
    }
    function themeName(id: string): string {
        return [...Themes.lightThemes, ...Themes.darkThemes].find(theme => theme.id === id)?.name ?? "";
    }
    function pageNow(dark: bool): string {
        return dark ? Themes.darkThemePage : Themes.lightThemePage;
    }

    // ---- The piano roll --------------------------------------------------------------

    function rollWith(...lit): string {
        return art.roll(notes.map((note, i) => lit.includes(i) ? [...note, "lit"] : note));
    }
    function moved(x: int, y: int, w: int, words = ""): string {
        return art.roll([notes[0], notes[1], [...notes[2], "gone"], [x, y, w, "lit"], notes[3], notes[4]], words);
    }
    function drifted(on: bool, length = 0): string {
        return art.roll([...notes.map(note => [...note, "gone"]),
                         ...notes.map(([x, y, w], i) => [x + (on ? drift[i] : 0), y, w - length, on ? "lit" : ""])]);
    }
    function velocities(change: var): string {
        const was = [0.6, 0.5, 0.8, 0.55, 0.7];
        return art.roll(notes.map((note, i) => i === 2 ? [...note, "lit"] : note), "",
                        notes.map(([x], i) => [x, was[i], Math.max(0.05, Math.min(1, change(was[i])))]));
    }

    // ---- Tracks, effects and blocks -------------------------------------------------

    function trackRows(change = {}): var {
        return score.tracks.map((track, i) => Object.assign({ name: track.name, colour: Theme.trackHue(i), mute: track.mute, solo: track.solo },
                                                            i === bar.trackIndex ? change : {}));
    }
    function tracks(change = {}, gone = false): string {
        return art.tracks(trackRows(change), bar.trackIndex, gone);
    }
    /// The names of the effects or blocks of `editor`.
    function namesOf(editor: EffectEditor): var {
        const names = [];
        for (let row = 0; row < editor.count; ++row)
            names.push(editor.data(editor.index(row, 0), EffectEditor.NameRole));
        return names;
    }
    /// Those of `editor`, with the one chosen moved `by` places.
    function reordered(editor: EffectEditor, by: int): string {
        const names = namesOf(editor), from = editor.current;
        if (from < 0)
            return art.chain(names);
        const to = Math.max(0, Math.min(names.length - 1, from + by));
        names.splice(to, 0, names.splice(from, 1)[0]);
        return art.chain(names, to);
    }
    function added(editor: EffectEditor, name: string): string {
        const names = namesOf(editor);
        const at = editor === rig && rig.current >= 0 ? rig.current + 1 : names.length;
        names.splice(at, 0, name);
        return art.chain(names, at);
    }

    // ---- The song from end to end ------------------------------------------------------

    function line(at: int, loop = null, note = ""): string {
        const played = score.playedMeasures;
        return art.timeline(score.measureCount, score.sectionMarks.map(mark => ({
            measure: played.writtenMeasureOf(played.playedMeasureAt(mark.seconds)), name: mark.name
        })), at, loop, note);
    }
    function loopNow(): var {
        if (!playback.looping)
            return playback.loopMarked ? [here, here, true] : null;
        const written = score.playedMeasures.writtenMeasuresIn(playback.loopFrom, playback.loopTo);
        return written.length === 2 ? written : null;
    }
    function minutes(seconds: real): string {
        return Math.floor(seconds / 60) + ":" + String(Math.floor(seconds % 60)).padStart(2, "0");
    }
    function fileName(extension: string): string {
        return score.exportFile(extension).toString().split("/").pop();
    }
    function dialog(title: string, rows: var): string {
        return art.dialog(title, rows.map((row, i) => [row[0], row[1] ?? "", i === 0]));
    }

    /// By a menu's objectName, an item's `scene`, its command or its objectName.
    readonly property var scenes: ({
        // ---- File
        "fileMenu": () => hasScore ? [art.song(title, score.artist), title,
                                      score.modified ? qsTr("With changes not saved.") : [qsTr("%n track(s)", "", score.trackNames.length), qsTr("%n measure(s)", "", score.measureCount), minutes(score.duration)].join(", ") + "."]
                                   : [art.sign(Icons.open), qsTr("No song open"), qsTr("Start a new one or open a file.")],
        "file.new": () => [art.song(qsTr("Untitled"), "", 2), qsTr("A new song"), qsTr("Empty, with one guitar. The songs open stay in their tabs.")],
        "file.newFromTemplate": () => [art.art(art.sheet(48, 22, 74, 96, { n: 3 }) + art.sheet(168, 22, 74, 96, { n: 3 }) + art.sheet(104, 10, 80, 114, { title: qsTr("Template"), n: 4 })),
                                       qsTr("Choose a template"), qsTr("It starts with the tracks, tunings and sounds of one of yours.")],
        "file.open": () => [art.art(art.icon(Icons.open, 28, 32, 66, art.accentInk) + ["Ghostnote", "Guitar Pro", "MusicXML", "MIDI", qsTr("Text tablature")].map((name, i) => art.text(130, 30 + i * 21, name, 12)).join("")),
                            qsTr("Open a song"), qsTr("What a format cannot bring is told as it opens.")],
        "recentMenu": () => [art.art(recentScores.scores.slice(0, 5).map((song, i) => art.text(144, 28 + i * 22, art.cut(song.name, 34), 12, i ? art.soft : art.ink, art.mid)).join("")),
                             qsTr("The last songs"), qsTr("The newest first.")],
        "recent": item => [art.song(item.text), item.text, item.modelData.format + " · " + item.modelData.folder],
        "recent.clear": () => [art.art(recentScores.scores.slice(0, 5).map((song, i) => art.text(144, 28 + i * 22, art.cut(song.name, 34), 12, art.soft, art.mid + ' text-decoration="line-through"')).join("")),
                               "", qsTr("It forgets these songs. Their files stay where they are.")],
        "file.save": () => [art.file(".ghost", [title, qsTr("In its place")], title, score.artist), "", qsTr("In the same file.")],
        "file.saveAs": () => [art.file(".ghost", [qsTr("Another name"), qsTr("or another folder")], title, score.artist), qsTr("Save a copy"), qsTr("You go on working in the new file.")],
        "file.saveAsTemplate": () => [dialog(qsTr("Save as a template"), [[qsTr("Name"), title], [qsTr("Tracks"), score.trackNames.length], [qsTr("Tunings and sounds"), qsTr("Yes")]]),
                                      qsTr("A template of yours"), qsTr("It will be under New from template.")],
        "exportMenu": () => [art.file("PDF", ["MusicXML", "MIDI", "WAV…"], title, score.artist), "", qsTr("The score, MIDI or audio.")],
        "file.exportPdf": () => [art.file("PDF", [qsTr("Black on white")], title, score.artist), fileName("pdf"), qsTr("The pages as they show, ready to print.")],
        "file.exportMusicXml": () => [art.file("XML", ["MuseScore, Dorico,", "Sibelius, Finale"], title, score.artist), fileName("musicxml"), qsTr("To go on in another score editor.")],
        "exportMidiRow": () => [art.file("MID", [bar.midiSounds ? qsTr("As it sounds") : qsTr("As it is written"), bar.midiStrings ? qsTr("A channel a string") : qsTr("A channel a track")], title, score.artist),
                                fileName("mid"), qsTr("With the two choices below.")],
        "midiSoundsRow": item => [drifted(item.chosen, item.chosen ? 0.4 : 0), item.chosen ? qsTr("As it sounds") : qsTr("As it is written"), qsTr("With the time and the strength Ghostnote plays each note with.")],
        "midiStringsRow": item => [art.art([0, 1, 2, 3, 4, 5].map(i => art.path(`M20 ${22 + i * 17}H190`, item.chosen ? art.accentInk : art.soft, 1 + i * 0.3)
                                                                       + art.text(210, 26 + i * 17, qsTr("Channel %1").arg(item.chosen ? i + 1 : 1), 11, item.chosen ? art.accentInk : art.ink)).join("")),
                                   item.chosen ? qsTr("A channel a string") : qsTr("A channel a track"), qsTr("Each string with its own bends, as a MIDI guitar plays.")],
        "file.exportAudioNow": () => [art.wave(minutes(score.duration)), fileName(playback.audioFormat.replace(/^(wav|flac).*/, "$1")), qsTr("At once, with the settings used last.")],
        "file.exportAudio": () => [dialog(qsTr("Export as audio"), [[qsTr("Format"), formatName], [qsTr("Range"), qsTr("The whole song")], [qsTr("Sample rate"), "48 kHz"]]),
                                   qsTr("Choose before exporting"), qsTr("Format, range and quality.")],
        "view.nextSong": () => tab(1),
        "view.previousSong": () => tab(-1),
        "file.close": () => [art.songs(songNames(), songs.currentIndex, songs.currentIndex), qsTr("Close %1").arg(title), qsTr("With changes, it asks first.")],
        "file.quit": () => [art.art(art.icon(Icons.window, 104, 24, 80, art.soft) + art.path("M130 50l28 28M158 50l-28 28", art.warning, 3)), qsTr("Quit Ghostnote"), qsTr("With changes, it asks first.")],

        // ---- Edit
        "editMenu": () => {
            const [first, last] = chosenMeasures();
            return [peek(first, last > first ? ["selected", "selected"] : ["here"]), span(first, last),
                    score.hasSelection ? qsTr("Selected.") : qsTr("With nothing selected, copying takes the caret's measure.")];
        },
        "edit.undo": () => [art.sign(Icons.undo, score.undoName), score.undoName, qsTr("Takes the last change back.")],
        "edit.redo": () => [art.sign(Icons.redo, score.redoName), score.redoName, qsTr("Makes again what was undone.")],
        "edit.copy": () => {
            const [first, last] = chosenMeasures();
            return [peek(first, last > first ? ["selected", "selected"] : ["selected"]), span(first, last), qsTr("Copied whole, with their symbols.")];
        },
        "edit.paste": () => [near("new", ["paste-over"]), qsTr("What was copied, in measure %1").arg(number), qsTr("It takes the place of what is there.")],
        "edit.pasteAsNew": () => [peek(here, ["new", ""], ["paste-new"]), qsTr("New measures before %1").arg(number), qsTr("What follows moves on.")],
        "edit.pasteTablature": () => [art.art(["e|--------0---|", "B|------1---3-|", "G|----0-------|", "D|--2---------|"].map((words, i) =>
                                                  art.text(18, 44 + i * 15, words, 10.5, art.soft, 'font-family="Consolas, monospace" xml:space="preserve"')).join("")
                                              + art.path("M134 62h18M146 56l6 6-6 6", art.accentInk, 1.8) + art.sheet(170, 26, 92, 76, { from: 14, n: 3, gap: 20 })),
                                      qsTr("From text to notes"), qsTr("It reads the text tablature you copied from a page.")],
        "edit.readingOptions": () => [dialog(qsTr("How to read it"), [[qsTr("Tuning"), "E A D G B E"], [qsTr("Each note is"), "1/8"], [qsTr("Time signature"), "4/4"]]),
                                      qsTr("Put the reading right"), qsTr("For a text that was read wrong.")],
        "edit.selectAll": () => [peek(here, here + 1 < score.measureCount ? ["selected", "selected"] : ["selected"]), span(0, Math.max(0, score.measureCount - 1)), qsTr("The whole track.")],
        "edit.insertMode": item => [art.art(art.box(24, 40, 240, 40, art.paper, art.line, 3) + art.staves(24, 56, 240, 1, 0)
                                            + [0, 1, 2, 3].map(i => {
                                                const pushed = item.chosen && i > 1, x = 52 + i * 44 + (pushed ? 30 : 0);
                                                return art.dot(x, 60, 7, art.paper, i === 1 ? art.paperAccent : art.paperInk) + art.text(x, 64, i === 1 ? "3" : "0", 10, i === 1 ? art.paperAccent : art.paperInk, art.mid);
                                            }).join("") + (item.chosen ? art.path("M108 96h48M150 90l6 6-6 6", art.accentInk, 1.8) : "")),
                                    item.chosen ? qsTr("Insert") : qsTr("Replace"), item.chosen ? qsTr("What you write goes in before and pushes the rest on.") : qsTr("What you write takes the place of what was there.")],
        "hearDragItem": item => [art.onOff(Icons.sound, item.chosen), item.chosen ? qsTr("They sound as you drag") : qsTr("In silence"), qsTr("You hear the pitch as you move a note.")],
        "edit.keys": () => [dialog(qsTr("Keys"), [[qsTr("Insert a measure"), KeyMap.labels["edit.insertMeasure"]], [PanelNames.title("piano-roll"), KeyMap.labels["view.pianoRoll"]], [qsTr("Metronome"), KeyMap.labels["sound.metronome"]]]),
                            qsTr("Change the keys"), qsTr("One by one, or all to those of another editor.")],
        "edit.preferences": () => [art.sign(Icons.gear), "", qsTr("The gear at the right of the bar opens it too.")],

        // ---- View
        "viewMenu": () => [frame(), qsTr("What shows now"), qsTr("Zoom at %1 %").arg(Math.round(view.zoom * 100))],
        "view.notation": () => [one([], "standard", ""), qsTr("All in notation"), qsTr("Each track may go its own way in Tracks in view.")],
        "view.tablature": () => [one([], "tab", ""), qsTr("All in tablature"), qsTr("Each track may go its own way in Tracks in view.")],
        "view.both": () => [one([], "both", ""), qsTr("Notation and tablature"), qsTr("Each track may go its own way in Tracks in view.")],
        "flow": (item, row) => {
            const page = (x, y, w, h, n) => art.box(x, y, w, h, art.paper, art.line, 2) + art.staves(x + 8, y + 9, w - 16, n, 19);
            const go = d => art.path(d, art.accentInk, 2);
            return [art.art([page(92, 6, 104, 78, 4) + page(92, 92, 104, 78, 2) + go("M232 40v52M225 85l7 7 7-7"),
                             page(16, 12, 78, 92, 4) + page(104, 12, 78, 92, 4) + page(192, 12, 78, 92, 0) + go("M118 120h52M163 113l7 7-7 7"),
                             page(92, -8, 104, 150, 7) + go("M232 40v52M225 85l7 7 7-7"),
                             art.box(-4, 36, 296, 44, art.paper, art.line, 0) + art.staves(0, 54, 288, 1, 0) + [56, 120, 184, 248].map(x => art.path(`M${x} 54v8`, art.paperInk, 1)).join("") + go("M118 104h52M163 97l7 7-7 7")][row.at]),
                    [qsTr("Pages downwards"), qsTr("Pages side by side"), qsTr("One page without end"), qsTr("One line without end")][row.at],
                    row.at < 2 ? qsTr("Sheets as on paper.") : qsTr("One strip, with no page breaks.")];
        },
        "zoom": () => {
            const size = Math.max(0.4, Math.min(2.4, view.zoom / 1.3));
            return [art.art(`<g transform="translate(82 14) scale(${size.toFixed(2)}) translate(-82 -14)">` + art.sheet(82, 8, 124, 170, { title: title, by: score.artist, n: 6, size: 11 }) + '</g>'),
                    Math.round(view.zoom * 100) + " %", qsTr("Only the score. The size of the interface is in Appearance.")];
        },
        "view.fitWidth": () => [art.art(art.box(24, 14, 240, 112, "none", art.line, 4) + art.sheet(34, 20, 220, 106, { title: title, n: 3, size: 12 }) + art.path("M38 118h212M44 112l-6 6 6 6M244 112l6 6-6 6", art.accentInk, 1.8)),
                                qsTr("The page, from side to side"), ""],
        "view.allTracks": item => [art.art(art.sheet(74, 6, 140, 122, { title: title, n: 0 }) + score.tracks.slice(0, 6).map((track, i) => item.chosen || i === bar.trackIndex
                                              ? art.staves(94, 30 + (item.chosen ? i : 0) * 15, 110, 1, 0) + art.box(84, 30 + (item.chosen ? i : 0) * 15, 3, 8, "" + Theme.trackHue(i), "", 1) : "").join("")),
                                   item.chosen ? qsTr("Every track together") : qsTr("Only the caret's track"), qsTr("As the score of a band.")],
        "view.allVoices": item => [art.art(art.box(24, 30, 240, 72, art.paper, art.line, 3) + art.staves(24, 62, 240, 1, 0)
                                           + [0, 1, 2, 3].map(i => art.dot(60 + i * 56, 60 - i % 2 * 2, 3.6, "" + Theme.pageInk) + art.path(`M${63.4 + i * 56} ${60 - i % 2 * 2}v-20`, art.paperInk, 1.2)).join("")
                                           + [0, 1].map(i => art.dot(60 + i * 112, 72, 3.6, item.chosen ? art.paperAccent : art.paperStaff) + art.path(`M${56.6 + i * 112} 72v20`, item.chosen ? art.paperAccent : art.paperStaff, 1.2)).join("")),
                                   item.chosen ? qsTr("Every voice, each in its colour") : qsTr("The voice you write in"), qsTr("The others show pale while this is off.")],
        "view.voiceColours": item => [art.art(art.box(24, 30, 240, 72, art.paper, art.line, 3) + art.staves(24, 62, 240, 1, 0)
                                              + [0, 1, 2, 3].map(i => art.dot(60 + i * 56, 60 - i % 2 * 2, 3.6, "" + Theme.pageInk) + art.path(`M${63.4 + i * 56} ${60 - i % 2 * 2}v-20`, art.paperInk, 1.2)).join("")
                                              + [0, 1].map(i => art.dot(60 + i * 112, 72, 3.6, item.chosen ? "" + Theme.voiceHue(2, true) : "" + Theme.pageInk) + art.path(`M${56.6 + i * 112} 72v20`, item.chosen ? "" + Theme.voiceHue(2, true) : art.paperInk, 1.2)).join("")),
                                      item.chosen ? qsTr("Every voice, each in its colour") : qsTr("Every voice in the ink of the notes"), qsTr("As a printed score, while this is off.")],
        "view.noteTechniques": item => [art.art(art.box(24, 22, 240, 48, art.paper, art.line, 3) + art.staves(24, 42, 240, 1, 0) + art.dot(144, 46, 4, art.paperAccent)
                                                + (item.chosen ? art.box(84, 80, 120, 28, art.surface, art.line, 6) + ["P.M.", "~", "H/P", "↗"].map((sign, i) => art.text(101 + i * 29, 98, sign, 11, art.ink, art.mid)).join("") : "")),
                                        item.chosen ? qsTr("The most used, at hand") : qsTr("Hidden"), qsTr("The strip under the caret's note.")],
        "view.noteEffects": () => panel("note-effects"),
        "view.sight": () => panel("sight"),
        "view.songAndTracks": () => panel("song"),
        "view.track": () => panel("track"),
        "view.chat": () => panel("chat"),
        "view.tuner": () => panel("tuner"),
        "view.tracks": () => panel("tracks"),
        "view.pianoRoll": () => panel("piano-roll"),
        "view.instrument": () => panel("instrument"),
        "view.rig": () => panel("rig"),
        "view.effects": () => panel("effects"),
        "panelsMenu": () => [frame(open()[0]?.name ?? "song"), qsTr("Where each panel goes"), qsTr("They can be dragged there too.")],
        "place": item => {
            const where = item.places[item.at];
            return [frame(item.panel, { shown: [...open().filter(each => each.name !== item.panel), { name: item.panel, place: where }] }), item.text, item.titles[item.at]];
        },
        "view.resetPanels": () => [frame("", { shown: [{ name: "note-effects", place: "left" }, { name: "song", place: "right" }, { name: "piano-roll", place: "bottom" }] }), qsTr("Where Ghostnote puts them"), qsTr("Every panel, back to its first place.")],
        "lowerPanelMenu": () => under("", qsTr("How much room it takes and the lanes the piano roll shows.")),
        "view.lowerPanelFold": () => under(lower.tucked ? qsTr("Folded") : qsTr("Open"), qsTr("A click on a tab opens it again.")),
        "view.lowerPanelFullHeight": () => under(lower.overScore ? qsTr("At full height") : qsTr("Under the score"), qsTr("It covers the score while you use it.")),
        "view.lowerPanelScoreWidth": () => [frame("lower", { wide: false, shown: [{ name: "song", place: "right" }] }), "", qsTr("Between the panels of the sides.")],
        "view.lowerPanelFullWidth": () => [frame("lower", { wide: true, shown: [{ name: "song", place: "right" }] }), "", qsTr("Under the panels of the sides.")],
        "roll.zoom": () => [art.roll(notes.map(([x, y, w]) => [x * 1.3, y, w * 1.3])), qsTr("Zoom of the piano roll"), qsTr("More measures, or more detail.")],
        "panel.wholeSong": () => [art.roll(Array.from({ length: 30 }, (_, i) => [i * 0.52, [3, 2, 1, 4, 5, 2][i % 6], 0.5, "lit"])), span(0, Math.max(0, score.measureCount - 1)), qsTr("From side to side.")],
        "lane": item => [art.art(laneNames().map((lane, i, all) => {
                             const on = lane.shown, lit = lane.name === item.text, high = Math.min(24, 120 / all.length);
                             return art.box(20, 6 + i * high, 248, high - 3, !on ? "none" : lit ? art.wash : art.hover, lit ? art.accentInk : art.line, 3, on ? "" : 'stroke-dasharray="3 3"')
                                    + art.text(30, 6 + (i + 0.5) * high + 2, art.cut(lane.name, 36), Math.min(10.5, high * 0.6), on ? art.ink : art.soft);
                         }).join("")), item.chosen ? qsTr("%1: shown").arg(item.text) : qsTr("%1: hidden").arg(item.text), qsTr("What is written in the lane is kept.")],
        "appearanceMenu": () => [frame(), themeName(Themes.current), qsTr("Theme, page and size.")],
        "view.themeSystem": () => [themed(Themes.systemDark ? Themes.darkTheme : Themes.lightTheme, pageNow(Themes.systemDark)), "", qsTr("It changes when the computer does.")],
        "view.themeLight": () => [themed(Themes.lightTheme, pageNow(false)), "", qsTr("With the theme %1.").arg(themeName(Themes.lightTheme))],
        "view.themeDark": () => [themed(Themes.darkTheme, pageNow(true)), "", qsTr("With the theme %1.").arg(themeName(Themes.darkTheme))],
        "look.light": item => [themed(item.row.id, Themes.lightThemePage), "", qsTr("For when the window is light.")],
        "look.dark": item => [themed(item.row.id, Themes.darkThemePage), "", qsTr("For when the window is dark.")],
        "look.page": item => [themed(Themes.current, item.row.id), "", qsTr("Printed or exported it is always black on white.")],
        "look.size": item => {
            const size = item.row.id / 100;
            return [art.art(art.box(30, 8, 228, 116, art.surface, art.line, 6) + [bar.menuAt(0), bar.menuAt(1), bar.menuAt(2)].map((menu, i) => art.text(44 + i * 62 * size, 34, menu.title.replace("&", ""), 13 * size)).join("")
                            + art.path("M30 48h228", art.line, 1) + [qsTr("Insert a measure"), qsTr("Delete the measure")].map((name, i) => art.text(44, 48 + (24 + i * 28) * size, name, 13 * size)).join("")),
                    "", qsTr("Menus, buttons and letters. The score has a zoom of its own.")];
        },
        "view.mixerAppearance": () => [art.sign(Icons.effectSliders), "", qsTr("How the faders and the knobs are drawn.")],

        // ---- Note
        "noteMenu": () => [one(), span(here, here), qsTr("Beat and note at the caret.")],
        "view.findSymbol": () => [art.pads([["P.M."], [qsTr("Vibrato"), true], [qsTr("Bend")], ["H/P"], [qsTr("Slide")], [qsTr("Whammy")], [qsTr("Staccato")], [qsTr("Accent")], [qsTr("Harmonic")]]), qsTr("Every symbol"), qsTr("Write a part of its name.")],
        "edit.symbol": () => [dialog(qsTr("Bend"), [[qsTr("Pitch"), "1"], [qsTr("Shape"), "↗ →"]]), qsTr("Change the symbol"), qsTr("Pitch, shape and length of the one it has.")],
        "edit.chord": () => [one(["chord C#m7"]), qsTr("A chord over this beat"), qsTr("With the positions that fall best under the hand.")],
        "edit.text": () => [one(["text " + qsTr("calm")]), qsTr("A written direction"), qsTr("Over the staff, at this beat.")],
        "edit.lyrics": () => [one([], "standard"), qsTr("The sheet of the words"), qsTr("A syllable for each note, under the staff.")],
        "edit.mix": () => [art.art(art.path("M14 92H112V46H274", art.accentInk, 2.4) + art.dot(112, 46, 6, art.accent) + art.path("M112 12v106", art.soft, 1, 'stroke-dasharray="3 3"')
                                   + art.text(20, 84, "80 %", 11, art.soft) + art.text(124, 38, "100 %", 12, art.accentInk, art.bold) + art.text(120, 116, span(here, here), 10)),
                           qsTr("A change from this beat on"), qsTr("It lasts until the track's next change.")],
        "edit.chooseFrets": () => {
            const [first, last] = chosenMeasures();
            return [peek(first, last > first ? ["new", "new"] : ["new"], [`fretting measures ${first} ${last - first + 1} tracks ${score.caretTrack}`], "tab"),
                    qsTr("The same notes, without jumps"), qsTr("It looks for the frets that move the hand least.")];
        },
        "edit.swapVoices12": () => [one(["swap-voices 1 2"], "standard"), qsTr("Voice 1 ↔ Voice 2"), qsTr("In measure %1: the upper goes under.").arg(number)],
        "edit.clearVoice": () => [one(["clear-voice"]), qsTr("Without voice %1").arg(score.caretVoice), qsTr("Its notes go and leave a rest. The other voices stay.")],
        "rollSelectMenu": () => [rollWith(2), qsTr("From note to note"), qsTr("From the keyboard, without the mouse.")],
        "roll.previousNote": () => [rollWith(1), "", qsTr("Back in time.")],
        "roll.nextNote": () => [rollWith(3), "", qsTr("On in time.")],
        "roll.higherNote": () => [rollWith(2), "", qsTr("The one above.")],
        "roll.lowerNote": () => [rollWith(0), "", qsTr("The one below.")],
        "roll.extendPrevious": () => [rollWith(1, 2), "", qsTr("It adds the one before.")],
        "roll.extendNext": () => [rollWith(2, 3), "", qsTr("It adds the one after.")],
        "rollMoveMenu": () => [moved(4, 0, 2), qsTr("Move the note"), qsTr("In time, in pitch or to another string.")],
        "roll.moveEarlier": () => [moved(3, 1, 2), "", qsTr("One step of the grid.")],
        "roll.moveLater": () => [moved(5, 1, 2), "", qsTr("One step of the grid.")],
        "roll.shorten": () => [moved(4, 1, 1), "", qsTr("One step of the grid.")],
        "roll.lengthen": () => [moved(4, 1, 3), "", qsTr("One step of the grid.")],
        "roll.transposeUp": () => transposed(0, "pitchUp"),
        "roll.transposeDown": () => transposed(2, "pitchDown"),
        "roll.stringUp": () => [one(["string up"], "tab"), "", qsTr("The same pitch on the string above.")],
        "roll.stringDown": () => [one(["string down"], "tab"), "", qsTr("The same pitch on the string below.")],
        "roll.delete": () => [art.roll(notes.map((note, i) => i === 2 ? [...note, "gone"] : note)), "", qsTr("It leaves a rest in its place.")],
        "rollVelocityMenu": () => [velocities(v => v + 0.12), qsTr("How hard each note is played"), qsTr("In the bars below: grey, as it was.")],
        "roll.velocityUp": () => [velocities(v => v + 0.1), "", qsTr("All of them go up by the same.")],
        "roll.velocityDown": () => [velocities(v => v - 0.1), "", qsTr("All of them go down by the same.")],
        "roll.scaleVelocitiesUp": () => [velocities(v => v * 1.18), "", qsTr("The loud go up more than the soft.")],
        "roll.scaleVelocitiesDown": () => [velocities(v => v * 0.82), "", qsTr("The loud go down more than the soft.")],
        "roll.resetVelocity": () => [velocities(() => 0.72), qsTr("Back to the dynamics"), qsTr("As loud as the score says.")],
        "rollTimingMenu": () => [drifted(true, 0.2), qsTr("The time played"), qsTr("Other than the written: the score does not change.")],
        "roll.togglePlayedMode": item => [drifted(item.chosen), item.chosen ? qsTr("You drag how it sounds") : qsTr("You drag what is written"), qsTr("Dashed, what the score says.")],
        "roll.quantize": () => [art.roll(notes.map(note => [...note, "lit"])), "", qsTr("Each note, to its line of the grid.")],
        "roll.humanize": () => [drifted(true), "", qsTr("A little early or late, as a person plays.")],
        "roll.resetTiming": () => [art.roll(notes), qsTr("Back to the written"), qsTr("It sounds just as it is written.")],

        // ---- Measure
        "measureMenu": () => [one(), qsTr("Measure %1 of %2").arg(number).arg(score.measureCount),
                              [score.caretSection, score.caretTimeNumerator + "/" + score.caretTimeDenominator, score.caretKeyName].filter(words => !!words).join(", ") + "."],
        "edit.measure": () => [dialog(span(here, here), [[qsTr("Time signature"), score.caretTimeNumerator + "/" + score.caretTimeDenominator], [qsTr("Key"), score.caretKeyName], [qsTr("Barlines and repeats")], [qsTr("Tempo")]]),
                               qsTr("Properties of measure %1").arg(number), qsTr("Time, key, barlines and repeats.")],
        "nameSectionItem": () => {
            const [first, last] = chosenMeasures();
            return [line(first, [first, last]), qsTr("Give a part a name"), qsTr("It shows over the score and in the song's outline.")];
        },
        "edit.tempoMap": () => [art.art(art.path("M14 78H118L176 40H274", art.accentInk, 2.4) + art.dot(14, 78, 5, art.accent) + art.dot(118, 78, 5, art.accent) + art.dot(176, 40, 5, art.accent) + art.text(20, 98, Math.round(score.tempo), 12)),
                                qsTr("The tempo of the whole song"), qsTr("Each change of tempo, in its measure.")],
        "edit.insertMeasure": () => [peek(here, ["new", ""], [`insert-measures ${here} 1`]), qsTr("A new measure before %1").arg(number), qsTr("Empty, in every track. %1 becomes %2.").arg(number).arg(number + 1)],
        "duplicateLastItem": () => {
            const last = Math.max(0, score.measureCount - 1);
            return [peek(last, ["", "new"], ["append-measures 1", `copy ${last} 1`, `paste ${last + 1}`]), qsTr("Another as %1").arg(last + 1), qsTr("At the end of the song. It asks how many times.")];
        },
        "repeatSelectionItem": () => {
            const [first, last] = chosenMeasures();
            return [peek(last, ["selected", "new"], [`copy ${first} ${last - first + 1}`, `paste ${last + 1} insert`]), qsTr("The selection, again"), qsTr("It asks how many times.")];
        },
        "edit.deleteMeasure": () => {
            const [first, last] = chosenMeasures();
            return [peek(first, last > first ? ["gone", "gone"] : first + 1 < score.measureCount ? ["gone", ""] : ["gone"]), span(first, last), qsTr("Deleted in every track. What follows moves back.")];
        },
        "edit.fillWithRests": () => {
            const [first, last] = chosenMeasures();
            return [peek(first, last > first ? ["here", "here"] : ["here"], [`fill-rests ${score.caretTrack} ${first} ${last}`]), qsTr("The gaps, with rests"), qsTr("Until the measure adds up in this voice.")];
        },
        "edit.measureIssues": () => [dialog(qsTr("Measures that do not add up"), [[qsTr("Measure %1").arg(12), "− 1/8"], [qsTr("Measure %1").arg(19), "+ 1/4"]]), qsTr("The list of them"), qsTr("What each lacks or has too much of. A click goes to it.")],

        // ---- Track
        "trackMenu": () => hasScore ? [tracks(), bar.track.name, qsTr("Track %1 of %2.").arg(bar.trackIndex + 1).arg(score.trackNames.length) + (bar.track.sound ? " " + bar.track.sound + "." : "")]
                                    : [art.sign(Icons.timeline, "", art.soft), qsTr("No track"), ""],
        "edit.addTrack": () => [art.tracks([...trackRows(), { name: qsTr("New track"), colour: Theme.accent }], score.trackNames.length), qsTr("One track more"), qsTr("Its instrument, tuning and sound, before it is made.")],
        "renameTrackItem": () => [tracks({ name: bar.track.name + "|" }), qsTr("Another name"), qsTr("It shows in the panels and in the score.")],
        "muteTrackItem": item => [tracks(), item.chosen ? qsTr("Silenced") : qsTr("It sounds"), qsTr("The others stay as they are.")],
        "soloTrackItem": item => [tracks(), item.chosen ? qsTr("It sounds alone") : qsTr("It sounds with the others"), qsTr("It silences those that are not in solo.")],
        "removeTrackItem": () => [tracks({}, true), qsTr("Without %1").arg(bar.track.name), qsTr("With all its notes. It can be undone.")],
        "sound.removeChange": () => [art.swap(score.caretMix.program?.name ?? qsTr("Another sound"), bar.track.sound ?? ""), qsTr("It sounds as before again"), qsTr("From measure %1.").arg(number)],
        "effectsMenu": () => [art.chain(namesOf(chain), chain.current), qsTr("The chain shown in Effects"), namesOf(chain).join(", ") || qsTr("No effects yet.")],
        "effects.trackChain": () => chainOf(qsTr("Those of the track"), "track"),
        "effects.reverbChain": () => chainOf(qsTr("Those of the reverb bus"), "reverb"),
        "effects.delayChain": () => chainOf(qsTr("Those of the delay bus"), "delay"),
        "effects.masterChain": () => chainOf(qsTr("Those of the master"), "master"),
        "effects.bypass": () => [art.chain(namesOf(chain), chain.current, { off: chain.currentBypassed ? chain.current : -1 }), chain.currentBypassed ? qsTr("Bypassed") : qsTr("Active"), qsTr("To compare with it and without it.")],
        "effects.moveEarlier": () => [reordered(chain, -1), qsTr("Position %1").arg(Math.max(1, chain.current)), qsTr("Before the one at its left.")],
        "effects.moveLater": () => [reordered(chain, 1), qsTr("Position %1").arg(chain.current + 2), qsTr("After the one at its right.")],
        "effects.remove": () => [art.chain(namesOf(chain), chain.current, { gone: chain.current }), qsTr("Without %1").arg(chain.currentName), qsTr("It can be undone.")],
        "addEffectMenu": () => [added(chain, "?"), qsTr("One more at the end"), qsTr("%1 effects, with what each one does.").arg(chain.kinds.length)],
        "effect": item => [art.effect(item.modelData.kind, item.text) || added(chain, item.text), "", item.modelData.about],
        "rigMenu": () => rig.hasRig ? [art.chain(namesOf(rig), rig.current), rig.rigName, namesOf(rig).join(", ")] : [art.sign(Icons.tabs["rig"], "", art.soft), qsTr("No rig yet"), qsTr("Pedals, amplifier and cabinet for this track.")],
        "rig.choose": () => [art.pads(rig.builtins.map(each => [each.title, each.title === rig.rigName])), qsTr("The library of rigs"), qsTr("Ghostnote's and yours.")],
        "rig.saveMine": () => [dialog(qsTr("Save the rig"), [[qsTr("Name"), rig.rigName], [qsTr("Blocks"), rig.count]]), qsTr("Among your rigs"), qsTr("To use it in other songs.")],
        "loadRigMenu": () => [art.pads(rig.builtins.map(each => [each.title, each.title === rig.rigName])), qsTr("%1 rigs ready").arg(rig.builtins.length), ""],
        "rig.load": item => [art.pads(rig.builtins.map(each => [each.title, each.name === item.modelData.name])), "", item.modelData.description],
        "rig.board": () => [frame("rig"), qsTr("The board, in the Rig panel"), qsTr("The pedals as they are, with their cables.")],
        "rig.bypass": () => [art.chain(namesOf(rig), rig.current, { off: rig.currentBypassed ? rig.current : -1 }), rig.currentBypassed ? qsTr("Bypassed") : qsTr("Active"), qsTr("To compare with it and without it.")],
        "addBlockMenu": () => [added(rig, "?"), qsTr("One more, after the one chosen"), qsTr("By families.")],
        "rig.add": item => [art.effect(item.modelData.kind, item.text) || added(rig, item.text), "", chain.kinds.find(kind => kind.kind === item.modelData.kind)?.about ?? qsTr("After the block chosen.")],
        "rig.moveEarlier": () => [reordered(rig, -1), "", qsTr("Before the one at its left.")],
        "rig.moveLater": () => [reordered(rig, 1), "", qsTr("After the one at its right.")],
        "connectMenu": () => [art.chain(namesOf(rig), rig.current), qsTr("Take its sound to another block"), ""],
        "rig.connect": item => [art.chain(namesOf(rig), item.modelData.row), rig.currentName + " → " + item.text, qsTr("With a new cable.")],
        "rig.addPath": () => [art.art(art.path("M10 66H78M78 66Q92 66 92 40H196Q210 40 210 66M78 66Q92 66 92 94H196Q210 94 210 66H278", art.soft, 1.6) + art.box(112, 22, 72, 34, art.surface, art.line, 6) + art.text(148, 43, art.cut(rig.currentName, 12), 10, art.ink, art.mid)
                                      + art.box(112, 77, 72, 34, art.wash, art.accentInk, 6) + art.text(148, 98, qsTr("Empty"), 10.5, art.accentInk, art.mid)), qsTr("Two paths side by side"), qsTr("To mix two amplifiers, for one.")],
        "rig.remove": () => [art.chain(namesOf(rig), rig.current, { gone: rig.current }), qsTr("Without %1").arg(rig.currentName), qsTr("It can be undone.")],
        "rig.layOut": () => [art.pads(namesOf(rig).map((name, i) => [name, i === rig.current])), qsTr("The pedals, in a row"), qsTr("They move only in the drawing: it sounds the same.")],
        "rig.clearClips": () => [art.art([0, 1, 2, 3].map(i => art.dot(60 + i * 56, 62, 13, art.hover, art.line)).join("")), qsTr("Lights off"), qsTr("Those that say a level was too high. They light again if it is.")],
        "rig.snapshotStore": () => [art.pads(rig.snapshots.map((each, i) => [each.name || i + 1, i === rig.snapshot])), rig.snapshotName, qsTr("The knobs as they are now.")],
        "rig.snapshotBack": () => [art.swap(qsTr("Of this snapshot"), qsTr("Of the rig"), Icons.restore), "", qsTr("The knob touched last, only in this snapshot.")],
        "rig.snapshotGive": () => [art.swap(qsTr("Only here"), qsTr("In the whole rig"), Icons.restore), "", qsTr("The other snapshots take the value too.")],

        // ---- Layout
        "layoutMenu": () => [near("here"), span(here, here), score.caretRoom !== 0 || score.caretSpacing !== 100 || score.caretBreak !== ScoreDocument.Auto ? qsTr("Adjusted by hand.") : qsTr("Not adjusted by hand.")],
        "layout.room": () => [one(), score.caretRoom === 0 ? qsTr("The usual room") : score.caretRoom > 0 ? qsTr("%1 spaces more").arg(score.caretRoom / 4) : qsTr("%1 spaces less").arg(-score.caretRoom / 4), qsTr("Before the caret's beat.")],
        "layout.width": () => [near("here"), score.caretSpacing > 100 ? qsTr("Looser") : score.caretSpacing < 100 ? qsTr("Tighter") : qsTr("As the others"), qsTr("Measure %1 beside those of its line.").arg(number)],
        "layout.breakAsItFalls": () => [art.pages([[4, 4, 3]], 3), qsTr("Where it falls"), qsTr("Ghostnote shares the measures out.")],
        "layout.systemBreak": () => [art.pages([[2, 4, 4]], 3), qsTr("A new system"), qsTr("Measure %1 starts a line.").arg(number)],
        "layout.pageBreak": () => [art.pages([[2], [4, 4, 4]], 3), qsTr("A new page"), qsTr("Measure %1 starts a page.").arg(number)],
        "layout.keepWithBefore": () => [art.pages([[4, 4, 3]], 3), qsTr("With the one before"), qsTr("Both always on the same line.")],
        "layout.lockBreaks": () => [art.pages([[4, 4, 4]], 0, "shut"), qsTr("Each line, as it is now"), qsTr("The music may change: the measures stay in their line.")],
        "layout.unlockBreaks": () => [art.pages([[4, 4, 4]], 0, "open"), qsTr("The lines share themselves out"), qsTr("It takes the locked breaks away.")],
        "layout.showAdjustments": item => [art.art(art.sheet(54, 14, 180, 104, { from: 34, n: 2, gap: 34 }) + (item.chosen ? [[90, 36, "↔"], [168, 70, "↵"]].map(([x, y, sign]) => art.box(x, y, 18, 14, art.paperAccent, "", 3) + art.text(x + 9, y + 11, sign, 11, art.paper, art.mid)).join("") : "")),
                                           item.chosen ? qsTr("Marks in sight") : qsTr("Marks hidden"), qsTr("A sign where something was adjusted by hand. They are not printed.")],
        "layout.clearAdjustments": () => [art.swap(qsTr("Adjusted by hand"), qsTr("Shared out by itself"), Icons.restore), "", qsTr("In the selection or in the whole song. It asks first.")],
        "headingMenu": () => [art.heading(score.credits), title, qsTr("What is written at the top of the first page.")],
        "heading": item => [art.heading(score.credits, item.line), score.credits[item.line] || qsTr("Empty"), qsTr("It is written on the page itself.")],
        "layout.settings": () => [dialog(qsTr("Layout settings"), [[qsTr("Paper"), "A4"], [qsTr("Margins"), "15 mm"], [qsTr("Spacing"), "100 %"]]), qsTr("Paper, margins and distances"), qsTr("For the whole song.")],

        // ---- Sound
        "soundMenu": () => [hasScore ? line(here, loopNow(), minutes(playback.position) + " / " + minutes(score.duration)) : art.sign(Icons.sound, "", art.soft), qsTr("Playback"), playback.looping ? qsTr("With the A–B loop on.") : ""],
        "sound.play": () => [line(here, loopNow()), playback.playingSong ? qsTr("Pause") : qsTr("From measure %1").arg(number), qsTr("The same key pauses and goes on.")],
        "sound.stop": () => [line(0, null, "0:00"), qsTr("To measure 1"), ""],
        "sound.speed": () => [art.art(art.text(144, 66, score.speed + " %", 34, art.ink, art.mid + " " + art.bold) + art.text(144, 92, qsTr("%1 beats a minute, written at %2").arg(Math.round(score.tempo * score.speed / 100)).arg(Math.round(score.tempo)), 12, art.soft, art.mid)
                                      + art.box(44, 110, 200, 4, art.line, "", 2) + art.dot(44 + 200 * (score.speed - 25) / 175, 112, 6, art.accent)),
                              score.speed === 100 ? qsTr("At its tempo") : score.speed < 100 ? qsTr("Slower") : qsTr("Faster"), qsTr("Only to listen: the written tempo does not change.")],
        "sound.follow": item => [art.art(art.sheet(80, item.chosen ? -14 : 4, 128, 160, { n: 6, gap: 24, from: 28 }) + art.path("M150 62v14", art.beat, 2.4) + art.box(56, 8, 176, 116, "none", item.chosen ? art.accentInk : art.line, 6, 'stroke-width="1.6"')),
                                 item.chosen ? qsTr("The page goes with the music") : qsTr("The page stays where it is"), item.chosen ? qsTr("It scrolls by itself as it plays.") : qsTr("You may look elsewhere as it plays.")],
        "sound.metronome": item => [art.strokes(score.caretTimeNumerator, item.chosen ? qsTr("It sounds with the song") : qsTr("Silent")), item.chosen ? qsTr("Metronome on") : qsTr("Metronome off"), qsTr("A stroke for each beat, the first the loudest.")],
        "sound.countIn": item => [art.strokes(score.caretTimeNumerator, item.chosen ? qsTr("And then it starts") : qsTr("It starts at once"), item.chosen), item.chosen ? qsTr("A measure of strokes first") : qsTr("Without a count"), qsTr("Time to put the hands in place.")],
        "sound.trainer": item => [art.art([60, 65, 70, 75, 80, 85, 90, 95, 100].map((v, i) => art.box(22 + i * 27.5, 104 - v * 0.8, 22, v * 0.8, !item.chosen ? art.hover : i === 8 ? art.accent : art.wash, "", 3)).join("")
                                                  + art.text(24, 122, qsTr("Slower"), 10.5, art.soft) + art.text(264, 122, qsTr("At its tempo"), 10.5, art.soft, art.end)),
                                  item.chosen ? qsTr("A little faster each time") : qsTr("Without the trainer"), qsTr("The speed goes up at each turn of the loop.")],
        "sound.pedal": () => [dialog(qsTr("MIDI pedal"), [[qsTr("Play or pause"), qsTr("Learn")], [qsTr("Next page"), qsTr("Learn")], [qsTr("Previous page"), qsTr("Learn")]]), qsTr("With the foot"), qsTr("Press it and it learns: play, stop or turn the page.")],
        "sound.loop": () => playback.loopsSelection
                            ? [line(chosenMeasures()[0], chosenMeasures()), qsTr("The selection, without end"), score.hasSelection ? span(...chosenMeasures()) : ""]
                            : [line(here, playback.looping ? null : [playback.loopMarked ? Math.max(0, here - 2) : here, here, !playback.loopMarked]),
                             playback.looping ? qsTr("Without the loop") : playback.loopMarked ? qsTr("The loop, closed") : qsTr("First A, then B"), qsTr("With something selected, it loops that at once.")],
        "loopsMenu": () => [line(here, score.loops[0] ? [score.loops[0].first, score.loops[0].last] : null), qsTr("%1 in this song").arg(score.loops.length), qsTr("They go in its file.")],
        "loop": item => [line(item.modelData.first, [item.modelData.first, item.modelData.last]), item.modelData.name, qsTr("It sounds at once. Delete takes it off the list.")],
        "saveLoopItem": () => [line(here, loopNow() ?? chosenMeasures()), qsTr("With a name"), qsTr("It offers the name of the section it starts in.")],
        "soundbankMenu": () => [art.art(art.icon(Icons.sound, 24, 40, 50, art.accentInk) + [[qsTr("All"), playback.soundFontName], [qsTr("Guitars"), playback.guitarSfzName], [qsTr("Basses"), playback.bassSfzName], [qsTr("Drums"), playback.drumSfzName]].map(([who, what], i) =>
                                            art.text(92, 32 + i * 24, who, 11, art.soft) + art.text(148, 32 + i * 24, art.cut(what || (i ? qsTr("The SoundFont's") : qsTr("The synthesizer")), 22), 11.5)).join("")),
                                qsTr("Where the sounds come from"), qsTr("In Settings › Audio too.")],
        "sound.soundFont": () => [art.swap(playback.soundFontName || qsTr("The synthesizer"), qsTr("A .sf2 or .sf3 file of yours")), qsTr("Another SoundFont"), qsTr("It changes the sound of every track.")],
        "sound.includedSoundFont": () => [art.swap(playback.soundFontName || qsTr("The synthesizer"), "MuseScore General"), "MuseScore General", qsTr("The one that comes with Ghostnote.")],
        "sound.builtinSynth": () => [art.wave(qsTr("A simple sound")), qsTr("Without files"), qsTr("Light, for a computer with little room.")],
        "sound.guitarSfz": () => [art.swap(playback.guitarSfzName || qsTr("The SoundFont's"), qsTr("A .sfz file of yours")), qsTr("Another guitar"), qsTr("With its own picks, slurs and harmonics.")],
        "sound.includedGuitar": () => [art.swap(playback.guitarSfzName || qsTr("The SoundFont's"), qsTr("Ghostnote's guitar")), qsTr("Ghostnote's guitar"), ""],
        "sound.bassSfz": () => [art.swap(playback.bassSfzName || qsTr("The SoundFont's"), qsTr("A .sfz file of yours")), qsTr("Another bass"), ""],
        "sound.drumSfz": () => [art.swap(playback.drumSfzName || qsTr("The SoundFont's"), qsTr("A .sfz file of yours")), qsTr("Another drum kit"), ""],
        "outputMenu": () => [art.sign(Icons.sound, playback.outputDeviceName || qsTr("The system's")), qsTr("Where it sounds"), qsTr("In Settings › Audio too.")],
        "output": item => [art.sign(Icons.sound, item.text, item.chosen ? art.accentInk : art.soft), "", item.chosen ? qsTr("In use now.") : ""],
        "sound.testTone": () => [art.art(art.path(Array.from({ length: 121 }, (_, i) => `${i ? "L" : "M"}${24 + i * 2} ${(56 - 30 * Math.sin(i / 120 * Math.PI * 8)).toFixed(1)}`).join(""), art.accentInk, 2.2) + art.text(144, 116, "A, 440 Hz", 11.5, art.ink, art.mid)),
                                 qsTr("Try the output"), qsTr("If you hear it, the sound reaches you.")],

        // ---- Help
        "helpMenu": () => [art.art(art.text(144, 62, KeyMap.labels["help.findCommand"] ?? "", 26, art.accentInk, art.mid + " " + art.bold) + art.text(144, 90, qsTr("finds any command by its name"), 12, art.ink, art.mid)), qsTr("Not finding it?"), qsTr("Look for what you want to do in your own words.")],
        "help.findCommand": () => [dialog(qsTr("loop"), [[qsTr("Loop selection"), KeyMap.labels["sound.loop"]], [qsTr("Saved loops")]]), qsTr("Every command"), qsTr("It says the menu each one is in, too.")],
        "help.keyboardGuide": () => [art.art([..."QWERTY"].map((key, i) => art.box(36 + i * 37, 18, 32, 30, i === 4 ? art.wash : art.hover, i === 4 ? art.accentInk : art.line, 5) + art.text(52 + i * 37, 38, key, 13, i === 4 ? art.accentInk : art.ink, art.mid)).join("")
                                             + [..."ASDFG"].map((key, i) => art.box(48 + i * 37, 53, 32, 30, art.hover, art.line, 5) + art.text(64 + i * 37, 73, key, 13, art.ink, art.mid)).join("")), qsTr("The keys of the score"), qsTr("Move, write and play without the mouse.")],
        "chatMenu": () => [frame("chat"), qsTr("The chat"), qsTr("Ask, or have the song changed.")],
        "chat.new": () => [frame("chat"), "", qsTr("It starts again. This one stays in the history.")],
        "chat.history": () => [frame("chat"), "", qsTr("The chats before this one.")],
        "chat.context": () => [frame("chat"), "", qsTr("The measures or tracks it looks at.")],
        "chat.send": () => [frame("chat"), "", qsTr("What you have written.")],
        "chat.stop": () => [frame("chat"), "", qsTr("It cuts the answer short.")],
        "chat.undo": () => [frame("chat"), "", qsTr("All those of its last answer, at once.")],
        "chat.settings": () => [frame("chat"), "", qsTr("How it connects and what it may do.")],
        "help.checkUpdates": () => [art.sign(Icons.restore, qsTr("Is there a new version?")), qsTr("Ask now"), qsTr("It only tells: it downloads nothing.")],
        "help.checkUpdatesAtStart": item => [art.onOff(Icons.window, item.chosen), item.chosen ? qsTr("It asks as it opens") : qsTr("It never asks"), qsTr("It tells only when there is a new version.")],
        "help.about": () => [art.sign(Icons.help, "Ghostnote"), "Ghostnote", qsTr("Its version, its licence and the projects it uses.")]
    })

    function songNames(): var {
        const names = [];
        for (let at = 0; at < songs.count; ++at)
            names.push(songs.at(at).title);
        return names;
    }
    function tab(by: int): var {
        const names = songNames();
        const next = (songs.currentIndex + by + names.length) % Math.max(1, names.length);
        return [art.songs(names, next), names[next] ?? "", by > 0 ? qsTr("The tab at the right.") : qsTr("The tab at the left.")];
    }
    function transposed(row: int, to: string): var {
        const note = score.selectedNotePreview();
        return [moved(4, row, 2, note[to] ? note.pitch + " → " + note[to] : ""), "", qsTr("A semitone.")];
    }
    function chainOf(title: string, which: string): var {
        return [chain.chain === which ? art.chain(namesOf(chain), chain.current) : art.sign(Icons.tabs["effects"]), title, qsTr("The Effects panel opens on that chain.")];
    }
    function laneNames(): var {
        const list = [];
        for (let row = 0; row < lanes.rowCount(); ++row) {
            list.push({ name: lanes.data(lanes.index(row, 0), LowerLanes.NameRole), shown: lanes.data(lanes.index(row, 0), LowerLanes.ShownRole) });
        }
        return list;
    }
}
