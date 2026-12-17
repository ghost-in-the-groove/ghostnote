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
            summary: qsTr("Startup behaviour and application updates.")
        },
        {
            id: "appearance",
            label: qsTr("Appearance"),
            summary: qsTr("Window colour scheme, themes, paper, interface size, and mixer style.")
        },
        {
            id: "editor",
            label: qsTr("Editor"),
            summary: qsTr("Tablature entry timing and keyboard shortcuts.")
        },
        {
            id: "score",
            label: qsTr("Score"),
            summary: qsTr("Score scroll mode, voice dimming, and layout indicators.")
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
        }
        return "";
    }

    readonly property var entries: [
        {
            prefId: "checkUpdatesAtStart",
            categoryId: "general",
            sectionId: "",
            title: qsTr("Check for updates at start"),
            description: qsTr("Asks GitHub once after launch whether a newer Ghostnote build is available."),
            keywords: "updates startup launch github version check actualizaciones inicio arranque comprobar"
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
            description: qsTr("Overrides the score paper style whenever a light theme is active."),
            keywords: "paper background theme page light tema papel página pagina fondo claro"
        },
        {
            prefId: "darkThemePage",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Page in dark themes"),
            description: qsTr("Overrides the score paper style whenever a dark theme is active."),
            keywords: "paper background theme page dark tema papel página pagina fondo oscuro"
        },
        {
            prefId: "interfaceScale",
            categoryId: "appearance",
            sectionId: "",
            title: qsTr("Interface size"),
            description: qsTr("Scales shared controls, icons, and text independently of score zoom."),
            keywords: "scale dpi zoom ui size font text interface tamaño tamano escala interfaz fuente texto"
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
            prefId: "keyPreset",
            categoryId: "editor",
            sectionId: "",
            title: qsTr("Keyboard shortcut preset"),
            description: qsTr("Selects the default key set for non-typing window commands."),
            keywords: "shortcuts keys bindings keymap preset keyboard atajos teclado teclas"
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
            prefId: "dimInactiveVoices",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Inactive voice dimming"),
            description: qsTr("Softens notes in voices other than the caret's voice on the score and piano roll."),
            keywords: "voices dim soften inactive layer piano roll voces atenuar inactivas"
        },
        {
            prefId: "layoutMarks",
            categoryId: "score",
            sectionId: "",
            title: qsTr("Show layout adjustments"),
            description: qsTr("Draws adjustment indicators and drag handles over modified beats, measures, and breaks."),
            keywords: "layout marks handles adjustments spacing breaks indicators maquetación maquetacion ajustes indicadores saltos"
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
