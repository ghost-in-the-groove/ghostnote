// SPDX-License-Identifier: AGPL-3.0-or-later
// What each option of Settings is worth (ADR-0490): where it is kept, how it is
// read and written, what it is at first, whether it can be changed now and what
// there is to choose. The window's rows, its previews and its search go by the
// option's id alone (PreferencesCatalog), so an option is wired up here, once.
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    required property WindowState windowSettings
    required property Updates updateCheck
    required property AudioController playback
    property ScoreView view: null
    property ScoreDocument document: null
    property DocumentSet documentSet: null
    /// The tuner, the lanes of the lower panel and the song string of the
    /// window, for the options that are theirs; none where there is no window.
    property TunerController tuner: null
    property LowerLanes lanes: null
    property SongString timeline: null
    /// The menus' commands, by id.
    property var commandItems: []

    /// A file has to be chosen: "soundFont", "guitarSfz" or "bassSfz".
    signal fileRequested(string prefId)

    readonly property bool hasSong: document !== null && document.pageCount > 0
    readonly property string needsSong: qsTr("Open or start a song to change this.")
    /// Behind the words found by the search.
    readonly property string markColour: String(Qt.tint(Theme.bar, Qt.alpha(Theme.solo, 0.38)))
    readonly property SymbolPreferences symbols: SymbolPreferences {
        state: root.windowSettings
    }
    /// Its symbols by their name, worked out once for each change of them.
    readonly property var symbolsByName: {
        const byName = {};
        for (const symbol of symbols.symbols)
            byName[symbol.id] = symbol;
        return byName;
    }

    /// What each help while writing on the staff sets (ADR-0503); any other mix
    /// is the reader's own.
    readonly property var writingHelp: ({
            guided: { writingPreview: true, writingKeys: true, writingNotices: "all", noteDrag: "chosen", takenString: "avoid" },
            discreet: { writingPreview: true, writingKeys: false, writingNotices: "important", noteDrag: "chosen", takenString: "avoid" },
            free: { writingPreview: false, writingKeys: false, writingNotices: "none", noteDrag: "any", takenString: "replace" }
        })

    // One of the window's own (preferences.hpp), by its key.
    function own(key: string): var {
        return {
            read: () => windowSettings[key],
            write: value => windowSettings[key] = value,
            standard: windowSettings.preference(key).default
        };
    }

    function mixer(property: string, standard: var): var {
        return {
            read: () => MixerStyle[property],
            write: value => MixerStyle[property] = value,
            standard: standard
        };
    }

    function bank(prefId: string, included: string, kept: var, use: var, none: string, clear: var): var {
        return {
            read: () => kept().length === 0 ? none : kept() === playback[included] ? "included" : "file",
            write: value => {
                if (value === "file")
                    root.fileRequested(prefId);
                else if (value === "included")
                    use(playback[included]);
                else
                    clear();
            },
            standard: none,
            why: () => playback.loadingSoundFont ? qsTr("Opening the sounds…") : ""
        };
    }

    // The colour and strength of a mark over the score, on the kind of page the
    // window shows (ADR-0491): "coral", "coral@40", or "" as it came.
    function mark(id: string): var {
        return {
            read: () => ScoreMarks.chosen(windowSettings.scoreMarks, id, Theme.pageDark)
                        ? markText(Theme.marks[id].id, Theme.marks[id]) : "",
            write: value => windowSettings.scoreMarks = marksWith(id, value, Theme.pageDark),
            standard: ""
        };
    }
    /// The colour `id` with the strength the reader gave `look`, if any.
    function markText(id: string, look: var): string {
        return look.ownStrength ? id + "@" + look.strength : id === look.first ? "" : id;
    }
    /// Every mark's choice, with `value` for one of them.
    function marksWith(id: string, value: string, dark: bool): string {
        const [colour, strength] = value.split("@");
        let all = ScoreMarks.without(windowSettings.scoreMarks, id, dark);
        if (colour)
            all = ScoreMarks.withColour(all, id, dark, colour);
        return strength ? ScoreMarks.withStrength(all, id, dark, Number(strength)) : all;
    }
    function setMarkStrength(id: string, strength: int) {
        windowSettings.scoreMarks = ScoreMarks.withStrength(windowSettings.scoreMarks, id, Theme.pageDark, strength);
    }
    /// Whether the option does anything with the others as they are.
    function applies(prefId: string): bool {
        return prefId !== "markMeasure" || windowSettings.caretLook !== "dim";
    }

    function song(source: var): var {
        source.why = () => hasSong ? "" : needsSong;
        return source;
    }

    readonly property var table: ({
        "language": own("language"),
        "startWith": own("startWith"),
        "checkUpdatesAtStart": {
            read: () => updateCheck.checkAtStart,
            write: value => updateCheck.checkAtStart = value,
            standard: true
        },
        "appearance": {
            read: () => Themes.appearance,
            write: value => Themes.appearance = value,
            standard: "system"
        },
        // Choosing a theme shows it: the window turns light or dark with it.
        "lightTheme": {
            read: () => Themes.lightTheme,
            write: value => Themes.choose(value),
            standard: Themes.lightThemes[0].id,
            restore: () => Themes.lightTheme = Themes.lightThemes[0].id
        },
        "darkTheme": {
            read: () => Themes.darkTheme,
            write: value => Themes.choose(value),
            standard: Themes.darkThemes[0].id,
            restore: () => Themes.darkTheme = Themes.darkThemes[0].id
        },
        "themePalette": {
            read: () => Themes.palette,
            write: value => Themes.palette = value,
            standard: ""
        },
        "lightThemePage": {
            read: () => Themes.lightThemePage,
            write: value => Themes.lightThemePage = value,
            standard: ""
        },
        "darkThemePage": {
            read: () => Themes.darkThemePage,
            write: value => Themes.darkThemePage = value,
            standard: ""
        },
        "interfaceScale": own("interfaceScale"),
        "reduceMotion": own("reduceMotion"),
        "rowDensity": {
            read: () => Theme.compactSettings,
            write: value => Theme.compactSettings = value,
            standard: false
        },
        "caretLook": own("caretLook"),
        "markMeasure": mark("measure"),
        "markCaret": mark("caret"),
        "markSelection": mark("selection"),
        "markPlayback": mark("playback"),
        "secondDigit": own("secondDigit"),
        "insertMode": song({
            read: () => document?.insertMode ?? false,
            write: value => document.insertMode = value,
            standard: false
        }),
        "hearOnEntry": own("hearOnEntry"),
        "writingHelp": {
            read: () => Object.keys(writingHelp)
                .find(mode => Object.keys(writingHelp[mode]).every(key => windowSettings[key] === writingHelp[mode][key])) ?? "",
            write: mode => Object.assign(windowSettings, writingHelp[mode]),
            standard: "guided"
        },
        "writingPreview": own("writingPreview"),
        "writingKeys": own("writingKeys"),
        "writingNotices": own("writingNotices"),
        "noteDrag": own("noteDrag"),
        "stringProposal": own("stringProposal"),
        "takenString": own("takenString"),
        "overChord": own("overChord"),
        "staffDigits": own("staffDigits"),
        "writingAdvance": own("writingAdvance"),
        "extendOnWriteAdvance": own("extendOnWriteAdvance"),
        "fillOnWriteAdvance": own("fillOnWriteAdvance"),
        "showVoiceGaps": own("showVoiceGaps"),
        "keyPreset": {
            read: () => KeyMap.preset,
            write: value => KeyMap.preset = value,
            standard: KeyMap.presets()[0]
        },
        "scoreStyle": own("scoreStyle"),
        "staffStroke": own("staffStroke"),
        "symbols": {
            read: () => symbols.palette,
            write: value => symbols.usePalette(value),
            standard: "notes"
        },
        "measureWidth": own("measureWidth"),
        "continuous": own("continuous"),
        "horizontalReading": own("horizontalReading"),
        "scoreView": {
            read: () => {
                if (!hasSong || document.mixedViews)
                    return "";
                switch (document.view) {
                case ScoreDocument.Standard:
                    return "standard";
                case ScoreDocument.Tablature:
                    return "tab";
                }
                return "both";
            },
            write: value => document.view = value === "standard" ? ScoreDocument.Standard
                          : value === "tab" ? ScoreDocument.Tablature : ScoreDocument.Both,
            standard: "both",
            why: () => !hasSong ? needsSong
                     : document.hasTablature ? "" : qsTr("No track of this song has strings to write tablature on.")
        },
        "dimInactiveVoices": own("dimInactiveVoices"),
        "zoomFit": {
            read: () => view ? view.fit : windowSettings.zoomFit,
            write: value => {
                if (!view)
                    windowSettings.zoomFit = value;
                else if (!hasSong)
                    view.fit = value;
                else if (value === "width")
                    view.fitWidth();
                else
                    view.fitPage();
            },
            standard: "page"
        },
        "scoreZoom": song({
            read: () => Math.round((view?.zoom ?? 1) * 100),
            write: value => {
                view.fit = "";
                view.setZoom(value / 100);
            }
        }),
        "noteTechniques": own("noteTechniques"),
        "layoutMarks": own("layoutMarks"),
        "lowerTabStyle": own("lowerTabStyle"),
        "lowerFoldButton": own("lowerFoldButton"),
        "lowerPanelFullWidth": own("lowerPanelFullWidth"),
        "masterPosition": own("masterPosition"),
        "leftHanded": {
            read: () => /(^|;)left=1(;|$)/.test(lanes?.instrumentOptions ?? ""),
            write: value => {
                const kept = lanes.instrumentOptions.split(";").filter(part => part.length > 0 && !part.startsWith("left="));
                lanes.instrumentOptions = (value ? [...kept, "left=1"] : kept).join(";");
            },
            standard: false
        },
        "mixerMeter": mixer("meter", 0),
        "mixerStereo": mixer("stereo", true),
        "mixerHandle": mixer("handleStyle", 0),
        "mixerFilled": Object.assign(mixer("filled", true), {
            why: () => MixerStyle.handleStyle < 2 ? "" : qsTr("Only the “Line” and “Fader” controls have a finish.")
        }),
        "mixerStrength": Object.assign(mixer("strength", 100), {
            why: () => MixerStyle.handleStyle < 2 && MixerStyle.filled ? ""
                     : qsTr("Only the “Line” and “Fader” controls with a filled finish can be seen through.")
        }),
        "mixerDial": mixer("dial", 0),
        "panSensitivity": mixer("sensitivity", 1),
        "panSnap": mixer("snap", true),
        "panValue": mixer("showPanValue", true),
        "panTicks": mixer("ticks", false),
        "timelineMode": {
            read: () => timeline?.mode ?? 0,
            write: value => timeline.mode = value,
            standard: 0
        },
        "timelineLabels": {
            read: () => timeline?.labelStyle ?? 1,
            write: value => {
                timeline.labels = value > 0;
                timeline.numbers = value === 2;
            },
            standard: 1
        },
        "timelineCompact": {
            read: () => timeline?.compact ?? true,
            write: value => timeline.compact = value,
            standard: true
        },
        "timelinePlayed": {
            read: () => timeline?.highlight ?? true,
            write: value => timeline.highlight = value,
            standard: true
        },
        "a4": {
            read: () => tuner?.a4 ?? 440,
            write: value => tuner.a4 = value,
            standard: 440
        },
        "metronome": song({
            read: () => document?.metronome ?? false,
            write: value => document.metronome = value,
            standard: false
        }),
        "metronomeVolume": own("metronomeVolume"),
        "countIn": {
            read: () => playback.countInMeasures,
            write: value => playback.countInMeasures = value,
            standard: 0
        },
        "playbackSpeed": song({
            read: () => document?.speed ?? 100,
            write: value => document.speed = value,
            standard: 100
        }),
        "followPlayback": {
            read: () => view?.followCursor ?? true,
            write: value => view.followCursor = value,
            standard: true,
            why: () => view ? "" : needsSong
        },
        "outputDevice": {
            read: () => playback.outputDeviceName.length === 0 ? ""
                      : playback.outputDeviceType + "\n" + playback.outputDeviceName,
            write: value => {
                const at = value.indexOf("\n");
                playback.setOutputDevice(value.slice(0, Math.max(0, at)), value.slice(at + 1));
            },
            standard: ""
        },
        "bufferSize": {
            read: () => playback.bufferFrames,
            write: value => playback.bufferFrames = value,
            standard: 0
        },
        "soundFont": Object.assign(bank("soundFont", "includedSoundFont", () => playback.soundFont,
                                        file => playback.setSoundFont(file), "builtin",
                                        () => playback.clearSoundFont()), {
            standard: playback.includedSoundFont.length > 0 ? "included" : "builtin"
        }),
        "guitarSfz": bank("guitarSfz", "includedGuitarSfz", () => playback.guitarSfz,
                          file => playback.setSfz("guitars", file), "none", () => playback.clearSfz("guitars")),
        "bassSfz": bank("bassSfz", "", () => playback.bassSfz, () => {}, "none", () => playback.clearSfz("basses")),
        "autoGp": {
            read: () => playback.autoGp,
            write: value => playback.autoGp = value,
            standard: false
        },
        "audioFormat": {
            read: () => playback.audioFormat,
            write: value => playback.audioFormat = value,
            standard: "wav16"
        }
    })

    /// Where the option is kept: an entry of the table, or a symbol's drawing.
    function source(prefId: string): var {
        if (!prefId.startsWith("symbol-"))
            return table[prefId] ?? null;
        const id = prefId.slice(7);
        const symbol = () => symbolsByName[id];
        return {
            read: () => symbol().drawing,
            write: value => symbols.setDrawing(id, value),
            standard: symbol().drawings[0]?.id ?? "",
            // Its colour is one more thing to put back, unless the palette gave it.
            changed: () => symbols.palette === "" && symbol().colour !== "notes",
            restore: () => {
                if (symbols.palette === "")
                    symbols.reset(id);
                else if (symbol().drawings.length > 0)
                    symbols.setDrawing(id, symbol().drawings[0].id);
            }
        };
    }

    function read(prefId: string): var {
        return source(prefId)?.read();
    }

    /// Changes it; nothing happens to one that cannot be changed now.
    function write(prefId: string, value: var) {
        const kept = source(prefId);
        if (kept && value !== kept.read() && why(prefId).length === 0)
            kept.write(value);
    }

    /// What it is at first; undefined for an option that keeps nothing.
    function standard(prefId: string): var {
        return source(prefId)?.standard;
    }

    function changed(prefId: string): bool {
        const kept = source(prefId);
        if (!kept || kept.standard === undefined || why(prefId).length > 0)
            return false;
        return kept.read() !== kept.standard || kept.changed?.() === true;
    }

    function reset(prefId: string) {
        const kept = source(prefId);
        if (kept?.restore)
            kept.restore();
        else if (kept && kept.standard !== undefined)
            write(prefId, kept.standard);
    }

    /// The ids of the options that are not as they were at first.
    readonly property var changes: PreferencesCatalog.entries.filter(entry => changed(entry.prefId)).map(entry => entry.prefId)

    function resetAll() {
        for (const prefId of changes.slice())
            reset(prefId);
    }

    /// Why it cannot be changed now; empty when it can.
    function why(prefId: string): string {
        return table[prefId]?.why?.() ?? "";
    }

    function themeName(id: string): string {
        return [...Themes.lightThemes, ...Themes.darkThemes].find(theme => theme.id === id)?.name ?? "";
    }

    /// What there is to choose: {value, name, about}, with `icon` where it has
    /// one, `samples` (colours) for a palette, and `paper`, `ink` and `staff`
    /// for a paper: plain text, so that two lists alike compare alike.
    function choices(entry: var): var {
        const listed = (list, extra) => list.map(item => Object.assign({
                value: item.id,
                name: item.name,
                about: entry.abouts?.[item.id] ?? item.about ?? ""
            }, extra ? extra(item) : {}));
        switch (entry.prefId) {
        case "lightTheme":
            return listed(Themes.lightThemes);
        case "darkTheme":
            return listed(Themes.darkThemes);
        case "themePalette":
            return listed(Themes.palettes, palette => ({
                about: qsTr("Changes the accent and the backgrounds of %1.").arg(themeName(Themes.current)),
                samples: palette.samples.map(colour => String(colour))
            }));
        case "lightThemePage":
        case "darkThemePage": {
            const theme = entry.prefId === "darkThemePage" ? Themes.darkTheme : Themes.lightTheme;
            return listed([{ id: "", name: qsTr("Theme's own") }, ...Themes.pages], page => {
                const look = Themes.look(theme, "", page.id).page;
                return { paper: String(look.paper), ink: String(look.ink), staff: String(look.staff) };
            });
        }
        case "keyPreset":
            return KeyMap.presets().map(id => ({ value: id, name: KeyMap.presetLabel(id), about: entry.abouts[id] ?? "" }));
        case "symbols":
            return listed(symbols.palettes, palette => ({ samples: palette.colours, own: palette.own }));
        case "outputDevice":
            return devices(entry);
        case "soundFont":
            return banks(entry, playback.includedSoundFont, playback.soundFontName);
        case "guitarSfz":
            return banks(entry, playback.includedGuitarSfz, playback.guitarSfzName);
        case "bassSfz":
            return banks(entry, "", playback.bassSfzName);
        }
        return entry.symbol ? listed(symbolsByName[entry.symbol].drawings) : entry.choices ?? [];
    }

    // The bank that comes with the program only where it did; a file of the
    // reader's own by its name.
    function banks(entry: var, included: string, name: string): var {
        const chosen = read(entry.prefId) === "file";
        const list = entry.choices.filter(choice => choice.value !== "included" || included.length > 0);
        return chosen ? list.map(choice => choice.value === "file" ? Object.assign({}, choice, { name: name }) : choice)
                      : list;
    }

    /// The device chosen is not among those connected.
    readonly property bool deviceMissing: playback.outputDeviceName.length > 0 && playback.outputDevices.length > 0
        && !playback.listingOutputDevices
        && !playback.outputDevices.some(device => device.type === playback.outputDeviceType
                                                  && device.name === playback.outputDeviceName)

    function devices(entry: var): var {
        const list = playback.outputDevices.map(device => ({
            value: device.type + "\n" + device.name,
            name: device.name,
            about: device.type + ". " + entry.device
        }));
        const chosen = read(entry.prefId);
        if (chosen.length > 0 && !list.some(device => device.value === chosen))
            list.push({
                value: chosen,
                name: deviceMissing ? qsTr("%1 (not connected)").arg(playback.outputDeviceName) : playback.outputDeviceName,
                about: playback.outputDeviceType + ". " + entry.device
            });
        return [...entry.choices, ...list];
    }

    function choice(entry: var, value: var): var {
        return choices(entry).find(one => one.value === value) ?? null;
    }

    /// The value in words: "On", "Sepia", "110 %".
    function label(entry: var, value: var): string {
        if (value === undefined)
            return "";
        if (entry.kind === "switch")
            return value ? PreferencesCatalog.onName : PreferencesCatalog.offName;
        if (entry.unit)
            return value + entry.unit;
        if (entry.kind === "mark") {
            // The value of the option shown before, a number, comes here once.
            const [id, strength] = String(value).split("@");
            const name = id.length === 0 ? qsTr("As it came")
                : ScoreMarks.swatches(Theme.pageDark, Themes.page).find(tone => tone.id === id)?.name ?? id;
            return strength ? name + " · " + strength + " %" : name;
        }
        return choice(entry, value)?.name
               ?? (entry.prefId === "symbols" ? qsTr("Your own mix")
                   : entry.prefId === "scoreView" && document?.mixedViews ? qsTr("Each track its own")
                   : entry.prefId === "zoomFit" ? qsTr("Free")
                   : entry.prefId === "writingHelp" ? qsTr("Your own way") : String(value));
    }

    /// What choosing it does, in a sentence.
    function about(entry: var, value: var): string {
        return entry.kind === "switch" ? (value ? entry.on : entry.off) : choice(entry, value)?.about ?? "";
    }

    function commandItem(command: string): var {
        return Array.from(commandItems ?? []).find(item => item?.command === command) ?? null;
    }

    /// What the option says now besides its explanation, or "".
    function notice(prefId: string): string {
        const blocked = why(prefId);
        if (blocked.length > 0)
            return blocked;
        switch (prefId) {
        case "markMeasure":
        case "markCaret":
        case "markSelection":
        case "markPlayback":
            return Theme.marks[PreferencesCatalog.entryById(prefId).mark].warning;
        case "outputDevice":
            return deviceMissing ? qsTr("“%1” is not connected: choose another output or plug it in again.").arg(playback.outputDeviceName)
                                 : playback.errorMessage;
        case "bufferSize":
            return playback.deviceDescription.length > 0 ? qsTr("Your device is giving: %1.").arg(playback.deviceDescription)
                                                         : qsTr("What your device really gives shows here once something plays.");
        case "soundFont":
            return playback.errorMessage;
        case "crashRecovery":
            return (documentSet?.recoveryFolder ?? "").length > 0 ? ""
                : qsTr("It is off now: the program was started without a folder for the copies.");
        case "buildUpdates":
            return updateCheck.status === "failed" ? updateCheck.error : "";
        case "layoutCache":
            return hasSong ? qsTr("The open song has %1 and %2.").arg(qsTr("%n page(s)", "", document.pageCount))
                                                                 .arg(qsTr("%n measure(s)", "", document.measureCount)) : "";
        case "diagnosticPaths":
            return [documentSet?.recoveryFolder ?? "", settingsPlace].filter(place => place.length > 0).join("\n");
        }
        return "";
    }

    readonly property string settingsPlace: windowSettings.settingsFile.length > 0 ? windowSettings.settingsFile
                                                                                   : qsTr("The system's settings")
    readonly property string versionText: {
        const version = updateCheck.version.length > 0 ? updateCheck.version : Qt.application.version;
        switch (updateCheck.status) {
        case "checking":
            return qsTr("%1 · Checking…").arg(version);
        case "up-to-date":
            return qsTr("%1 · Up to date").arg(version);
        case "new-release":
            return qsTr("%1 · %2 available").arg(version).arg(updateCheck.newVersion);
        case "new-on-main":
            return qsTr("%1 · %n update(s) on main", "", updateCheck.changes).arg(version);
        case "unknown-build":
            return qsTr("%1 · Local build").arg(version);
        case "failed":
            return qsTr("%1 · Check failed").arg(version);
        }
        return version;
    }
    /// The graphics interface the window is drawn with, by GraphicsInfo.api.
    property int graphicsApi: GraphicsInfo.Unknown
    readonly property string graphicsText: {
        const names = new Map([[GraphicsInfo.Direct3D11, "Direct3D 11"], [GraphicsInfo.Direct3D12, "Direct3D 12"],
                               [GraphicsInfo.Metal, "Metal"], [GraphicsInfo.OpenGL, "OpenGL"], [GraphicsInfo.Vulkan, "Vulkan"],
                               [GraphicsInfo.Software, "Software"], [GraphicsInfo.OpenVG, "OpenVG"], [GraphicsInfo.Null, "Null"]]);
        return (names.get(graphicsApi) ?? qsTr("Unknown")) + " · " + Qt.platform.os;
    }
    readonly property string engineText: playback.deviceDescription.length > 0 ? playback.deviceDescription
                                                                               : qsTr("Off until something plays")

    /// What an option that only tells says.
    function said(entry: var): string {
        switch (entry.prefId) {
        case "crashRecovery":
            return (documentSet?.recoveryFolder ?? "").length > 0 ? qsTr("On, every 5 s") : PreferencesCatalog.offName;
        case "audioEngine":
            return engineText;
        case "graphicsBackend":
            return graphicsText;
        case "buildUpdates":
            return versionText;
        }
        return entry.value ?? "";
    }

    /// All that helps with a fault, to paste in a report.
    function details(): string {
        return ["Ghostnote " + versionText, "Graphics: " + graphicsText, "Audio: " + engineText,
                "Buffer: " + playback.bufferFrames, "Sounds: " + (playback.soundFontName || "built-in"),
                "Interface: " + windowSettings.interfaceScale + " %, " + Themes.current,
                "Recovery: " + (documentSet?.recoveryFolder ?? ""), "Settings: " + settingsPlace].join("\n");
    }

    /// The words of the button of an action.
    function actText(entry: var): string {
        if (entry.prefId === "playbackLoop")
            return ActionLabels.loop(playback.loopMarked, playback.looping);
        if (entry.prefId === "buildUpdates" && updateCheck.status === "checking")
            return qsTr("Checking…");
        return entry.act ?? "";
    }

    function canAct(prefId: string): bool {
        switch (prefId) {
        case "panelLayout":
            return commandItem("view.resetPanels") !== null;
        case "midiPedal":
            return commandItem("sound.pedal") !== null;
        case "playbackLoop":
            return hasSong;
        case "marksReset":
            return windowSettings.scoreMarks.length > 0;
        case "crashRecovery":
            return (documentSet?.recoveryFolder ?? "").length > 0;
        case "buildUpdates":
            return updateCheck.status !== "checking";
        }
        return true;
    }
}
