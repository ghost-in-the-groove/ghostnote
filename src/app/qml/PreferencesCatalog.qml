// SPDX-License-Identifier: AGPL-3.0-or-later
// Static metadata index for application and window preferences (UX-13):
// categories, folded sections, labels, descriptions, synonyms, and bilingual
// terms used by PreferencesDialog and CommandPalette without instantiating
// hidden category pages.
pragma Singleton
import QtQuick

QtObject {
    id: root

    readonly property var categories: [
        {
            id: "general",
            label: qsTr("General"),
            summary: qsTr("Language, startup checks, and window state.")
        },
        {
            id: "appearance",
            label: qsTr("Appearance"),
            summary: qsTr("Default window colour scheme, themes, paper, interface size, and mixer style.")
        },
        {
            id: "editor",
            label: qsTr("Editor"),
            summary: qsTr("Note entry timing, modes, keyboard shortcuts, and mouse gestures.")
        },
        {
            id: "score",
            label: qsTr("Score"),
            summary: qsTr("View defaults, guides, lower panel width, and zoom.")
        },
        {
            id: "playback",
            label: qsTr("Playback"),
            summary: qsTr("Metronome, count-in, A–B loop, speed, score following, and MIDI pedal.")
        },
        {
            id: "audio",
            label: qsTr("Audio"),
            summary: qsTr("Output device, sample rate and buffer status, test tone, and sound sources.")
        },
        {
            id: "files",
            label: qsTr("Files"),
            summary: qsTr("Audio export defaults, crash-recovery autosave, and safe saving.")
        },
        {
            id: "advanced",
            label: qsTr("Advanced"),
            summary: qsTr("Layout memory, audio performance, graphics diagnostics, and build paths.")
        }
    ]

    function sectionTitle(sectionId: string): string {
        switch (sectionId) {
        case "mixerStyle":
            return qsTr("Mixer style");
        case "symbols":
            return qsTr("Symbols");
        case "mouseGestures":
            return qsTr("Mouse gestures");
        }
        return "";
    }

    readonly property var entries: [
        {
            prefId: "language",
            categoryId: "general",
            sectionId: "",
            title: qsTr("Interface language"),
            description: qsTr("Follows your system language (English or Spanish), or uses --language on launch."),
            keywords: "language locale translation english spanish idioma traducción traduccion inglés ingles español espanol"
        },
        {
            prefId: "checkUpdatesAtStart",
            categoryId: "general",
            sectionId: "",
            title: qsTr("Check for updates at start"),
            description: qsTr("Asks GitHub once after launch whether a newer Ghostnote build is available."),
            keywords: "updates startup launch github version check actualizaciones inicio arranque comprobar"
        },
        {
            prefId: "panelLayout",
            categoryId: "general",
            sectionId: "",
            title: qsTr("Window and panel layout"),
            description: qsTr("Saves window position, size, and docked panels automatically, with one-click reset."),
            keywords: "startup window geometry panels dock restore reset workspace inicio ventana paneles restaurar diseño diseno"
        },
        {
            prefId: "appearance",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Window appearance"),
            description: qsTr("Chooses whether the window follows the system colour scheme or stays light or dark."),
            keywords: "theme colour color scheme dark light system mode appearance tema apariencia esquema colores modo oscuro claro sistema"
        },
        {
            prefId: "themePalette",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Colour palette"),
            description: qsTr("Choose the colours used by the active theme."),
            keywords: "palette color colour theme paleta colores tema"
        },
        {
            prefId: "lightTheme",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Light theme"),
            description: qsTr("Selects the colour theme used whenever the window is in light appearance."),
            keywords: "theme colour color palette daylight light mode tema claro paleta colores"
        },
        {
            prefId: "darkTheme",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Dark theme"),
            description: qsTr("Selects the colour theme used whenever the window is in dark appearance."),
            keywords: "theme colour color palette midnight dark mode tema oscuro paleta colores"
        },
        {
            prefId: "lightThemePage",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Page in light themes"),
            description: qsTr("Sets the default score paper style whenever a light theme is active."),
            keywords: "paper background theme page light default tema papel página pagina fondo claro predeterminado"
        },
        {
            prefId: "darkThemePage",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Page in dark themes"),
            description: qsTr("Sets the default score paper style whenever a dark theme is active."),
            keywords: "paper background theme page dark default tema papel página pagina fondo oscuro predeterminado"
        },
        {
            prefId: "interfaceScale",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Interface size"),
            description: qsTr("Scales shared controls, icons, and text independently of score zoom."),
            keywords: "scale dpi zoom ui size font text motion animation interface tamaño tamano escala interfaz fuente texto animacion animación"
        },
        {
            prefId: "mixerDial",
            categoryId: "appearance",
            sectionId: "mixerStyle",
            title: qsTr("Mixer pan control"),
            description: qsTr("Chooses the dial style used for track pan controls in the mixer."),
            keywords: "mixer pan knob dial arc disc dots style mezclador panorama perilla dial estilo"
        },
        {
            prefId: "mixerMeter",
            categoryId: "appearance",
            sectionId: "mixerStyle",
            title: qsTr("Mixer level meter"),
            description: qsTr("Chooses whether mixer track meters draw continuous bars or luminous dots."),
            keywords: "mixer meter level bar dots style mezclador medidor nivel barras puntos estilo"
        },
        {
            prefId: "mixerStereo",
            categoryId: "appearance",
            sectionId: "mixerStyle",
            title: qsTr("Mixer meter channels"),
            description: qsTr("Displays either a combined mono level or separate left and right meter bars."),
            keywords: "mixer stereo mono channels left right meter style mezclador estéreo estereo mono canales estilo"
        },
        {
            prefId: "secondDigit",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Second digit of a fret"),
            description: qsTr("Sets how long typing waits for a second digit before finishing a fret number."),
            keywords: "fret entry typing timeout delay second digit tablature traste entrada tiempo espera segundo dígito digito tablatura"
        },
        {
            prefId: "insertMode",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Note entry mode"),
            description: qsTr("Inserts new beats before the caret instead of replacing existing beats in the open song."),
            keywords: "insert replace overwrite beat entry typing mode insertar reemplazar modo escritura compas compás"
        },
        {
            prefId: "notesByClick",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Notes by click"),
            description: qsTr("Places a notation note directly when clicking a staff instead of only moving the caret."),
            keywords: "notes by click mouse staff notation entry pencil chord shift notas clic ratón raton pentagrama"
        },
        {
            prefId: "extendOnWriteAdvance",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Extend song in Write"),
            description: qsTr("Press Right on the last beat of a complete song to add one measure."),
            keywords: "right write extend measure derecha ampliar compás"
        },
        {
            prefId: "showVoiceGaps",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Show voice gaps"),
            description: qsTr("Mark the remaining time of incomplete voices on the score."),
            keywords: "gap voice remaining hueco voz tiempo"
        },
        {
            prefId: "fillOnWriteAdvance",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Fill gaps in Write"),
            description: qsTr("Press Right in the empty slot after a beat to complete this voice with rests."),
            keywords: "fill gaps rests voice hueco voz silencio"
        },
        {
            prefId: "keyPreset",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Keyboard shortcut preset"),
            description: qsTr("Selects the default key set for non-typing window commands."),
            keywords: "shortcuts keys bindings keymap preset keyboard atajos teclado teclas"
        },
        {
            prefId: "keyboardShortcuts",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Keyboard shortcuts"),
            description: qsTr("Opens the Keys dialog to inspect, customise, or restore individual command shortcuts."),
            keywords: "shortcuts keys keybindings customise customize edit keys dialog atajos teclado teclas personalizar"
        },
        {
            prefId: "mouseGestures",
            categoryId: "editor",
            sectionId: "mouseGestures",
            title: qsTr("Mouse gestures"),
            description: qsTr("Lists pointer actions, scopes, and modifier conflicts across the score, lower panel, and timeline."),
            keywords: "mouse gesture gestures click right-click double-click drag wheel scroll zoom shift ctrl conflict score tablature piano roll dynamics mix timeline song string raton ratón gestos clic rueda arrastrar conflicto"
        },
        {
            prefId: "scoreStyle",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Engraving style"),
            description: qsTr("Changes clefs, key and time signatures, notes, rests and chord lettering without moving the music."),
            keywords: "score jazz handwritten engraving style font notation music Bravura Leland Finale Maestro Petaluma MuseJazz Broadway estilo manuscrito escritura fuente partitura clave notas compás armadura"
        },
        {
            prefId: "staffStroke",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Staff lines"),
            description: qsTr("Follow the engraving style or use straight lines of a fixed weight."),
            keywords: "staff stroke thin heavy line thickness pentagrama grosor fino grueso lineas líneas trazo"
        },
        {
            prefId: "symbols",
            categoryId: "score",
            sectionId: "symbols",
            title: qsTr("Symbols"),
            description: qsTr("How vibratos, bends, palm mutes and other guitar symbols are drawn, and their colours, one by one or by palette."),
            keywords: "symbols colour color palette drawing vibrato bend whammy hammer-on pull-off slide tie trill mordent palm mute let ring harmonic accent staccato pick stroke símbolos simbolos colores paleta dibujo palanca ligado trino mordente armónico acento púa rasgueo"
        },
        {
            prefId: "continuous",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Score layout mode"),
            description: qsTr("Show separate pages or one continuous sheet."),
            keywords: "scroll continuous page layout view mode score desplazamiento continuo página pagina vista maquetación maquetacion partitura"
        },
        {
            prefId: "horizontalReading",
            categoryId: "score",
            sectionId: "",
            title: qsTranslate("ScoreOrientationMenu", "Reading direction"),
            description: qsTranslate("ScoreOrientationMenu", "Scroll direction on screen; printed pages stay unchanged"),
            keywords: "vertical horizontal reading direction orientación lectura desplazamiento"
        },
        {
            prefId: "scoreView",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Track display"),
            description: qsTr("Switches every track in the open song between notation, tablature, or both."),
            keywords: "notation tablature both standard view track display staff notacion notación tablatura ambas vista pistas"
        },
        {
            prefId: "dimInactiveVoices",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Inactive voice dimming"),
            description: qsTr("Softens notes in voices other than the caret's voice on the score and piano roll."),
            keywords: "voices dim soften inactive layer piano roll guide gap voces atenuar inactivas guia guía"
        },
        {
            prefId: "lowerPanelFullWidth",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Lower panel width"),
            description: qsTr("Extends the lower panel across the entire window width beneath the side panels."),
            keywords: "lower panel width piano roll mixer fretboard rig panel inferior ancho"
        },
        {
            prefId: "layoutMarks",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Show layout adjustments"),
            description: qsTr("Draws adjustment indicators and drag handles over modified beats, measures, and breaks."),
            keywords: "layout marks handles adjustments spacing breaks indicators guides maquetación maquetacion ajustes indicadores saltos guias guías"
        },
        {
            prefId: "noteTechniques",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Techniques beside the note"),
            description: qsTr("Shows a bar of techniques, and points to drag on its symbols, at the guitar note you click."),
            keywords: "techniques bar note handles drag bend vibrato palm mute toolbar técnicas tecnicas barra nota tiradores arrastrar"
        },
        {
            prefId: "zoomFit",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Score zoom fit"),
            description: qsTr("Keeps newly opened and resized scores fitted to the page or full page width."),
            keywords: "zoom fit page width reading scale default score ajustar página pagina ancho escala partitura"
        },
        {
            prefId: "scoreZoom",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Current score zoom"),
            description: qsTr("Adjusts the open score magnification between 25 % and 400 %."),
            keywords: "zoom magnification percent level in out partitura aumento porcentaje"
        },
        {
            prefId: "metronome",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("Metronome"),
            description: qsTr("Plays a steady metronome click along with the open song during playback."),
            keywords: "click beat tempo pulse tick metronome metrónomo metronomo pulso clic"
        },
        {
            prefId: "countIn",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("Count-in"),
            description: qsTr("Plays one measure of metronome clicks before playback begins."),
            keywords: "count-in pre-roll lead-in metronome click clicks cuenta previa entrada metrónomo metronomo clic"
        },
        {
            prefId: "playbackLoop",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("A–B loop"),
            description: qsTr("Loops playback between marked A and B positions in the open song; saved loops and Speed trainer live in the Sound menu."),
            keywords: "loop a-b repeat section practice trainer bucle repetir sección seccion práctica practica"
        },
        {
            prefId: "playbackSpeed",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("Playback speed"),
            description: qsTr("Scales playback tempo between 25 % and 200 % for the open song without changing its saved tempo."),
            keywords: "speed tempo slow fast practice percent velocidad lento rápido rapido porcentaje"
        },
        {
            prefId: "followPlayback",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("Follow playback"),
            description: qsTr("Scrolls the score automatically so the playing system stays in view."),
            keywords: "follow scroll cursor auto-scroll playback seguimiento desplazamiento reproducir reproducción reproduccion"
        },
        {
            prefId: "midiPedal",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("MIDI pedal"),
            description: qsTr("Opens the MIDI pedal dialog to bind foot switches to playback, page turns, and rig macros."),
            keywords: "midi pedal foot switch controller macro learn dialog pedal pie controlador"
        },
        {
            prefId: "outputDevice",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Audio output device"),
            description: qsTr("Selects the audio output device used for playback and test tones, and checks whether it is available."),
            keywords: "audio output device speakers headphones driver soundcard missing recover test tone dispositivo salida audio altavoces auriculares faltante tono prueba"
        },
        {
            prefId: "deviceFormat",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Sample rate and buffer size"),
            description: qsTr("Reports the active sample rate and buffer size chosen by your audio output device and driver."),
            keywords: "sample rate buffer size latency hz samples device audio driver frecuencia muestreo búfer bufer latencia muestras"
        },
        {
            prefId: "soundFont",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("SoundFont"),
            description: qsTr("Chooses the SoundFont bank used to render melodic and drum tracks."),
            keywords: "soundfont sf2 sf3 synth synthesizer builtin included midi sound fuente sonido sintetizador incluido"
        },
        {
            prefId: "guitarSfz",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Guitar SFZ instrument"),
            description: qsTr("Overrides guitar tracks with a dedicated SFZ sample instrument."),
            keywords: "sfz sample instrument guitar included sound muestra guitarra incluida sonido"
        },
        {
            prefId: "bassSfz",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Bass SFZ instrument"),
            description: qsTr("Overrides bass tracks with a dedicated SFZ sample instrument."),
            keywords: "sfz sample instrument bass sound muestra bajo sonido"
        },
        {
            prefId: "audioFormat",
            categoryId: "files",
            sectionId: "",
            title: qsTr("Default audio export format"),
            description: qsTr("Sets the audio file format used by one-click export and preselected in the export dialog."),
            keywords: "export audio wav flac mp3 ogg format formato exportación exportacion"
        },
        {
            prefId: "crashRecovery",
            categoryId: "files",
            sectionId: "",
            title: qsTr("Crash-recovery autosave"),
            description: qsTr("Writes a separate crash-recovery copy 5 seconds after unsaved changes without overwriting saved files or deleting recovery files on reset."),
            keywords: "autosave recovery crash restore folder unsaved backup autoguardado recuperación recuperacion carpeta sin guardar"
        },
        {
            prefId: "atomicSaving",
            categoryId: "files",
            sectionId: "",
            title: qsTr("Safe saving and backups"),
            description: qsTr("Saves .ghost songs atomically via a temporary file without creating separate .bak copies or overwriting files on a timer."),
            keywords: "backup backups save atomic temporary .bak overwrite copy copia seguridad copias guardado atómico atomico"
        },
        {
            prefId: "layoutCache",
            categoryId: "advanced",
            sectionId: "",
            title: qsTr("Layout cache and memory"),
            description: qsTr("Keeps up to 6 recent track and page views within a 128 MB geometry budget for incremental re-layout."),
            keywords: "performance memory cache layout incremental views budget mb rendimiento memoria caché cache maquetación maquetacion"
        },
        {
            prefId: "audioEngine",
            categoryId: "advanced",
            sectionId: "",
            title: qsTr("Audio engine and rig timing"),
            description: qsTr("Runs song preparation and rig cost measurement on background workers while keeping the audio callback lock-free."),
            keywords: "performance audio thread lock-free worker rig timing latency rendimiento hilo audio trabajador latencia"
        },
        {
            prefId: "graphicsBackend",
            categoryId: "advanced",
            sectionId: "",
            title: qsTr("Graphics and platform"),
            description: qsTr("Shows the active Qt Quick graphics API and platform plugin; changing the backend requires a restart."),
            keywords: "diagnostics graphics backend renderer rhi opengl vulkan direct3d metal software platform restart diagnóstico diagnostico gráficos graficos motor reinicio"
        },
        {
            prefId: "buildUpdates",
            categoryId: "advanced",
            sectionId: "",
            title: qsTr("Build and update diagnostics"),
            description: qsTr("Shows this build's version and update-check status, and runs a GitHub version check."),
            keywords: "diagnostics version build updates github check status diagnóstico diagnostico versión version compilación compilacion actualizaciones"
        },
        {
            prefId: "diagnosticPaths",
            categoryId: "advanced",
            sectionId: "",
            title: qsTr("Recovery and settings paths"),
            description: qsTr("Shows the active crash-recovery folder and settings storage; changing launch paths requires a restart."),
            keywords: "diagnostics path folder recovery settings ini restart launch flags diagnóstico diagnostico ruta carpeta configuración configuracion reinicio"
        }
    ]

    function categoryById(categoryId: string): var {
        return categories.find(entry => entry.id === categoryId) ?? null;
    }

    function entryById(prefId: string): var {
        return entries.find(entry => entry.prefId === prefId) ?? null;
    }

    function categoryPath(prefId: string): string {
        const item = entryById(prefId);
        if (!item)
            return "";
        const category = categoryById(item.categoryId);
        const categoryLabel = category ? category.label : item.categoryId;
        if (item.sectionId && item.sectionId.length > 0) {
            const section = sectionTitle(item.sectionId);
            if (section.length > 0)
                return categoryLabel + " › " + section;
        }
        return categoryLabel;
    }
}
