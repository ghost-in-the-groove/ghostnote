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
            summary: qsTr("Metronome, count-in, and score following during playback.")
        },
        {
            id: "audio",
            label: qsTr("Audio"),
            summary: qsTr("Output device and instrument sound sources.")
        },
        {
            id: "files",
            label: qsTr("Files"),
            summary: qsTr("Audio export defaults and unsaved song recovery.")
        },
        {
            id: "advanced",
            label: qsTr("Advanced"),
            summary: qsTr("Diagnostics and performance settings.")
        }
    ]

    function sectionTitle(sectionId: string): string {
        switch (sectionId) {
        case "mixerStyle":
            return qsTr("Mixer style");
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
            prefId: "continuous",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Score layout mode"),
            description: qsTr("Displays the open score either as separate pages or as one continuous vertical scroll."),
            keywords: "scroll continuous page layout view mode score desplazamiento continuo página pagina vista maquetación maquetacion partitura"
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
            prefId: "followPlayback",
            categoryId: "playback",
            sectionId: "",
            title: qsTr("Follow playback"),
            description: qsTr("Scrolls the score automatically so the playing system stays in view."),
            keywords: "follow scroll cursor auto-scroll playback seguimiento desplazamiento reproducir reproducción reproduccion"
        },
        {
            prefId: "outputDevice",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Audio output device"),
            description: qsTr("Selects the audio output device used for playback and test tones."),
            keywords: "audio output device speakers headphones driver soundcard dispositivo salida audio altavoces auriculares"
        },
        {
            prefId: "soundFont",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("SoundFont"),
            description: qsTr("Chooses the SoundFont bank used to render melodic and drum tracks."),
            keywords: "soundfont sf2 synth synthesizer midi sound fuente sonido sintetizador"
        },
        {
            prefId: "guitarSfz",
            categoryId: "audio",
            sectionId: "",
            title: qsTr("Guitar SFZ instrument"),
            description: qsTr("Overrides guitar tracks with a dedicated SFZ sample instrument."),
            keywords: "sfz sample instrument guitar sound muestra guitarra sonido"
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
