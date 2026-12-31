// SPDX-License-Identifier: AGPL-3.0-or-later
// What Settings holds, written once (ADR-0490): the categories, and an entry
// for each option with its words, its control and the words it is found by. The
// window draws its rows from here, its search reads it and so does the command
// palette. What an option is worth now is PreferenceValues.qml's, and what it
// looks like PreferencePreview.qml's.
//
// An entry has: `prefId`, `categoryId`, `section` (its heading), `title`,
// `description`, `keywords` (in both languages), `kind` ("switch", "segments",
// "pick", "tiles", "stepper", "slider", "mark", "info" or "action") and `scope` (what
// it applies to, scopeText()). A switch says what it does `on` and `off`; the
// others give `choices` ({value, name, about}), or `abouts` by value where the
// choices are listed elsewhere (themes, papers, drawings). Then `art` (the
// thumbnails of the tiles), `symbol` (whose drawing it is), `min`, `max`,
// `step` and `unit`, `value` (what an info says), `act` (the words of its
// button), `listen` (it can be heard), `tip`, `note`, `command` and `command2`
// (whose keys it tells), `mark` (the one of ScoreMarks it colours), `also` (where else it is) and `head` (it stands in the
// window's header, not in the list).
pragma Singleton
import QtQuick
import Ghostnote.App

QtObject {
    id: root

    readonly property var categories: [
        { id: "general", label: qsTr("General"), icon: Icons.knob },
        { id: "appearance", label: qsTr("Appearance"), icon: Icons.eye },
        { id: "editor", label: qsTr("Editor"), icon: Icons.notesByClick },
        { id: "score", label: qsTr("Score"), icon: Icons.notation },
        { id: "panels", label: qsTr("Panels"), icon: Icons.panelBottom },
        { id: "playback", label: qsTr("Playback"), icon: Icons.play },
        { id: "audio", label: qsTr("Audio"), icon: Icons.sound },
        { id: "files", label: qsTr("Files"), icon: Icons.open },
        { id: "advanced", label: qsTr("Advanced"), icon: Icons.board }
    ]

    readonly property var entries: [
        {
            prefId: "language",
            categoryId: "general",
            section: qsTr("Language"),
            title: qsTr("Interface language"),
            description: qsTr("Changes the language of the menus, the buttons and the help. Your songs stay as they are: titles and lyrics are kept as you wrote them."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "system", name: qsTr("Like the system"), about: qsTr("Uses your computer's language when it is English or Spanish; English otherwise.") },
                { value: "es", name: "Español", about: "Menús, avisos y ayudas en español." },
                { value: "en", name: "English", about: "Menus, notices and help in English." }
            ],
            note: qsTr("Takes effect the next time Ghostnote opens."),
            keywords: "language locale translation english spanish idioma traducción traduccion inglés ingles español espanol"
        },
        {
            prefId: "startWith",
            categoryId: "general",
            section: qsTr("When Ghostnote opens"),
            title: qsTr("What opens"),
            description: qsTr("Decides what you see as soon as the program opens."),
            kind: "segments",
            scope: "app",
            choices: [
                { value: "welcome", name: qsTr("Welcome"), about: qsTr("Your recent songs and the buttons to start or open one.") },
                { value: "last", name: qsTr("Last song"), about: qsTr("Back to the song you had open, at the measure where you left it.") },
                { value: "new", name: qsTr("New song"), about: qsTr("An empty song with a guitar, ready to write in.") }
            ],
            tip: qsTr("If you have been on the same song for weeks, “Last song” saves you two clicks a day."),
            keywords: "start startup recent reopen session continue empty inicio arranque empezar recientes reabrir sesion sesión continuar"
        },
        {
            prefId: "checkUpdatesAtStart",
            categoryId: "general",
            section: qsTr("When Ghostnote opens"),
            title: qsTr("Check for updates"),
            description: qsTr("Checks whether there is a newer version. It only tells you: nothing is downloaded or installed."),
            kind: "switch",
            scope: "app",
            on: qsTr("Asks GitHub once as it opens and tells you when there is a newer version."),
            off: qsTr("Asks nothing. You can check whenever you like in Advanced."),
            keywords: "updates startup launch github version check internet connection actualizaciones inicio arranque comprobar novedades conexion conexión"
        },
        {
            prefId: "panelLayout",
            categoryId: "general",
            section: qsTr("Window"),
            title: qsTr("Window and panel layout"),
            description: qsTr("Where the window and the panels are is kept by itself as you close. This button puts them back where they were at first, for when they are in a mess or one is lost."),
            kind: "action",
            scope: "window",
            act: qsTr("Put every panel back"),
            keywords: "startup window geometry position panels dock restore reset workspace lost floating move inicio ventana posicion posición paneles restaurar perdido flotante mover recolocar diseño diseno"
        },
        {
            prefId: "appearance",
            categoryId: "appearance",
            section: qsTr("Theme"),
            title: qsTr("Light or dark"),
            description: qsTr("Decides when your light theme is used and when the dark one. Both are chosen right below."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "system", name: qsTr("Like the system"), about: qsTr("Changes with your computer: when it goes dark at night, so does Ghostnote.") },
                { value: "light", name: qsTr("Light"), about: qsTr("Always your light theme.") },
                { value: "dark", name: qsTr("Dark"), about: qsTr("Always your dark theme.") }
            ],
            keywords: "theme colour color scheme dark light system mode night brightness appearance tema apariencia esquema colores modo noche nocturno dia día oscuro claro sistema brillo vista cansada"
        },
        {
            prefId: "lightTheme",
            categoryId: "appearance",
            section: qsTr("Theme"),
            title: qsTr("Light theme"),
            description: qsTr("The colours of the window while it is light."),
            kind: "tiles",
            scope: "window",
            art: "landscape",
            abouts: {
                "ghostnote-light": qsTr("White and violet, the house's own."),
                "sepia": qsTr("Warm paper and brown ink: easier on the eyes in long sessions.")
            },
            keywords: "theme colour color palette daylight light mode white warm brown tema claro paleta colores blanco calido cálido marron marrón"
        },
        {
            prefId: "darkTheme",
            categoryId: "appearance",
            section: qsTr("Theme"),
            title: qsTr("Dark theme"),
            description: qsTr("The colours of the window while it is dark."),
            kind: "tiles",
            scope: "window",
            art: "landscape",
            abouts: {
                "ghostnote-dark": qsTr("Bluish grey and violet, the house's own."),
                "high-contrast": qsTr("White on black and marked edges: for low vision or a room full of light.")
            },
            keywords: "theme colour color palette midnight dark mode black accessibility contrast low vision stage tema oscuro paleta colores negro accesibilidad contraste baja vision visión escenario"
        },
        {
            prefId: "themePalette",
            categoryId: "appearance",
            section: qsTr("Theme"),
            title: qsTr("Palette of the theme in use"),
            description: qsTr("Changes the accent and the tone of the backgrounds within the theme. Each theme remembers its own palette."),
            kind: "tiles",
            scope: "window",
            art: "palette",
            keywords: "palette color colour accent theme blue green violet ocean jade coral ink clay olive burgundy glacier aurora neon cyan lime pink paleta colores acento tema azul verde violeta océano oceano tinta arcilla oliva burdeos glaciar neón cian lima rosa"
        },
        {
            prefId: "lightThemePage",
            categoryId: "appearance",
            section: qsTr("Paper of the score"),
            title: qsTr("Paper in light themes"),
            description: qsTr("The colour of the page on screen with the light theme. Printed or exported it is always black on white."),
            kind: "tiles",
            scope: "window",
            art: "paper",
            abouts: {
                "": qsTr("The paper the light theme comes with."),
                "white": qsTr("White paper and black ink, as if printed."),
                "cream": qsTr("Warm paper and brown ink."),
                "dark": qsTr("Light ink on dark paper."),
                "black": qsTr("White on nearly black.")
            },
            keywords: "paper background theme page sheet light default cream white tema papel página pagina hoja fondo claro predeterminado blanco crema"
        },
        {
            prefId: "darkThemePage",
            categoryId: "appearance",
            section: qsTr("Paper of the score"),
            title: qsTr("Paper in dark themes"),
            description: qsTr("The colour of the page on screen with the dark theme. Printed or exported it is always black on white."),
            kind: "tiles",
            scope: "window",
            art: "paper",
            abouts: {
                "": qsTr("The paper the dark theme comes with."),
                "white": qsTr("White paper under a veil that takes the glare off the dark background."),
                "cream": qsTr("Cream paper under the same veil."),
                "dark": qsTr("Light ink on dark paper."),
                "black": qsTr("White on nearly black.")
            },
            tip: qsTr("A dark window with a white page is the nearest thing to reading on paper at night."),
            keywords: "paper background theme page sheet dark default white black tema papel página pagina hoja fondo oscuro predeterminado blanco negro"
        },
        {
            prefId: "interfaceScale",
            categoryId: "appearance",
            section: qsTr("Interface"),
            title: qsTr("Interface size"),
            description: qsTr("Makes buttons, icons and letters larger or smaller. The score does not change: it has its own zoom."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: 90, name: "90 %", about: qsTr("Everything smaller: more of the score fits.") },
                { value: 100, name: "100 %", about: qsTr("The normal size.") },
                { value: 110, name: "110 %", about: qsTr("Buttons and letters somewhat larger.") },
                { value: 120, name: "120 %", about: qsTr("The largest: easy from afar or on very dense screens.") }
            ],
            keywords: "scale size text font large small dpi zoom ui buttons read escala tamaño tamano letra grande pequeña pequena texto fuente botones leer interfaz"
        },
        {
            prefId: "reduceMotion",
            categoryId: "appearance",
            section: qsTr("Interface"),
            title: qsTr("Reduce motion"),
            description: qsTr("Takes away the interface's animations. The playback cursor goes on moving."),
            kind: "switch",
            scope: "window",
            on: qsTr("Panels, menus and scrolling appear without sliding."),
            off: qsTr("Panels and menus slide open."),
            tip: qsTr("It helps if motion makes you dizzy or the computer is short of power."),
            keywords: "motion animations transitions dizzy accessibility fast slow animaciones transiciones mareo accesibilidad rapido rápido lento"
        },
        {
            prefId: "rowDensity",
            categoryId: "appearance",
            section: qsTr("Interface"),
            title: qsTr("Rows of Settings"),
            description: qsTr("How high the rows of this very window are."),
            kind: "segments",
            scope: "settings",
            head: true,
            choices: [
                { value: false, name: qsTr("Comfortable"), about: qsTr("High rows, easy to hit."), icon: "rowsRoomy" },
                { value: true, name: qsTr("Compact"), about: qsTr("Lower rows: you see more options at once."), icon: "rowsTight" }
            ],
            tip: qsTr("Always at hand, beside this window's search."),
            keywords: "density comfortable compact space rows densidad comoda cómoda compacta espacio filas"
        },
        {
            prefId: "secondDigit",
            categoryId: "editor",
            section: qsTr("Writing notes"),
            title: qsTr("Second digit of a fret"),
            description: qsTr("How long the program waits for the second number when you write a fret of two digits, like 12."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: 700, name: qsTr("0.7 s"), about: qsTr("Quick. After more than 0.7 s the second number counts as another fret.") },
                { value: 1500, name: qsTr("1.5 s"), about: qsTr("Calmer: you have a second and a half to finish the number.") },
                { value: 0, name: qsTr("No limit"), about: qsTr("Waits until you press another key.") }
            ],
            tip: qsTr("If typing 12 gives you a 2, make it longer."),
            keywords: "timeout timer fret number typing delay wait two digits teclear traste dígito digito dedo dos cifras tiempo espera retardo numero número"
        },
        {
            prefId: "insertMode",
            categoryId: "editor",
            section: qsTr("Writing notes"),
            title: qsTr("Writing over a note"),
            description: qsTr("What happens to the note that was already under the cursor."),
            kind: "segments",
            scope: "song",
            command: "edit.insertMode",
            choices: [
                { value: false, name: qsTr("Replace"), about: qsTr("What you write takes the place of what was there.") },
                { value: true, name: qsTr("Insert"), about: qsTr("What you write goes in before it and pushes the rest to the right.") }
            ],
            also: qsTr("The command bar"),
            keywords: "insert replace overwrite note entry mode push insertar reemplazar sobrescribir modo entrada empujar"
        },
        {
            prefId: "hearOnEntry",
            categoryId: "editor",
            section: qsTr("Writing notes"),
            title: qsTr("Hear what you write"),
            description: qsTr("Sounds the note or the chord as soon as you write it, to catch a mistake at once."),
            kind: "switch",
            scope: "window",
            on: qsTr("Every note sounds as you write it, with the sound of its track."),
            off: qsTr("You write in silence."),
            listen: qsTr("Listen"),
            keywords: "sound listen audition preview note typing ear sonar escuchar audicion audición previa nota teclear oido oído"
        },
        {
            prefId: "mouseWriting",
            categoryId: "editor",
            section: qsTr("Writing notes"),
            title: qsTr("Write notes with the mouse"),
            description: qsTr("Whether a click can write a note, on the staff and in the piano roll."),
            kind: "switch",
            scope: "window",
            on: qsTr("On the staff a click marks the note and a second one writes it. In the piano roll a click on a gap writes it."),
            off: qsTr("A click only chooses and moves the cursor. Notes are written with the keyboard, or from the menu of the piano roll."),
            keywords: "mouse click write enter notes staff piano roll pencil ratón raton clic escribir introducir notas pentagrama lápiz lapiz"
        },
        {
            prefId: "writingHelp",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Help while writing"),
            description: qsTr("How much the score shows and asks before a note is written on the staff. Each one sets at once what shows, what is said and how notes are dragged and replaced."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "guided", name: qsTr("Guided"), about: qsTr("Shows the number and the keys first, says everything worth a look, and only a note you chose can be dragged.") },
                { value: "discreet", name: qsTr("Discreet"), about: qsTr("The same without the keys, and it only speaks when a note cannot be written or notes would be lost.") },
                { value: "free", name: qsTr("Free"), about: qsTr("No preview, no notices and nothing held back: a taken string changes its note and any note can be dragged.") }
            ],
            keywords: "help guided discreet free mode beginner ayuda escribir modo guiado discreto libre avisos restricciones"
        },
        {
            prefId: "writingPreview",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Number on the tablature"),
            description: qsTr("With a note marked on the staff, shows the number and the string it would have before you write it."),
            kind: "switch",
            scope: "window",
            on: qsTr("The number shows in outline until you write the note."),
            off: qsTr("The number shows once written, or when you pick the string yourself."),
            keywords: "preview fret string number ghost previsualización previsualizacion número numero traste cuerda"
        },
        {
            prefId: "writingKeys",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Keys on the status bar"),
            description: qsTr("With a note marked and not written yet, shows the keys that do something with it."),
            kind: "switch",
            scope: "window",
            on: qsTr("The status bar shows Enter, the strings and the keys that go up the neck."),
            off: qsTr("The status bar only says the note."),
            keywords: "keys shortcuts hint status bar teclas atajos pista barra estado"
        },
        {
            prefId: "writingNotices",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Notices by the note"),
            description: qsTr("What the score tells you beside the note while you write."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "all", name: qsTr("All"), about: qsTr("Also stretches, very high frets and notes that change string.") },
                { value: "important", name: qsTr("Only what matters"), about: qsTr("Only when a note cannot be written or others would be lost.") },
                { value: "none", name: qsTr("None"), about: qsTr("Says nothing. What cannot be played on the strings is still not written.") }
            ],
            keywords: "notices warnings alerts messages avisos alertas mensajes advertencias"
        },
        {
            prefId: "noteDrag",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Dragging a note"),
            description: qsTr("Which notes a drag of the mouse moves. A drag from any other note selects."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "chosen", name: qsTr("Chosen first"), about: qsTr("A click chooses the note, and then a drag moves it: no note moves by accident.") },
                { value: "any", name: qsTr("Any note"), about: qsTr("Any note moves with the first drag.") },
                { value: "never", name: qsTr("None"), about: qsTr("A drag always selects. Notes move with the keyboard.") }
            ],
            keywords: "drag move note mouse accident arrastrar mover nota ratón raton accidente"
        },
        {
            prefId: "stringProposal",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("String proposed"),
            description: qsTr("The string a note written on the staff takes when you do not pick one."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "hand", name: qsTr("Near the hand"), about: qsTr("The one that moves the hand least from the notes around it.") },
                { value: "caret", name: qsTr("The cursor's"), about: qsTr("The string the cursor is on, or the nearest one that has the note.") }
            ],
            keywords: "string position hand fretting cuerda posición posicion mano digitación digitacion"
        },
        {
            prefId: "takenString",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("When the string is taken"),
            description: qsTr("What happens when the best string for a new note already has one."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "avoid", name: qsTr("Another string"), about: qsTr("The note goes to another free string within reach. Nothing written moves.") },
                { value: "regroup", name: qsTr("Make room"), about: qsTr("Notes of the chord move to other strings, as few as it takes, with the same sound.") },
                { value: "replace", name: qsTr("Change it"), about: qsTr("The new note takes the place of the one on that string.") }
            ],
            keywords: "string taken occupied chord regroup replace cuerda ocupada acorde recolocar sustituir"
        },
        {
            prefId: "overChord",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("Over a chord"),
            description: qsTr("What a new note does with those already on the beat. Shift always adds."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "point", name: qsTr("By how you write"), about: qsTr("A click or Enter joins the chord; a letter takes its place.") },
                { value: "replace", name: qsTr("Takes its place"), about: qsTr("The new note replaces what was there.") },
                { value: "join", name: qsTr("Joins it"), about: qsTr("The new note is added to the chord.") }
            ],
            keywords: "chord add replace join letter click acorde añadir anadir sustituir letra"
        },
        {
            prefId: "staffDigits",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("A number on the staff"),
            description: qsTr("What a digit does with a note marked on the staff."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "string", name: qsTr("Picks the string"), about: qsTr("From 1, the thinnest. 0 goes back to the one proposed.") },
                { value: "fret", name: qsTr("Types the fret"), about: qsTr("Writes that fret on the string of the note, as on the tablature.") }
            ],
            keywords: "digit number string fret número numero cifra cuerda traste"
        },
        {
            prefId: "writingAdvance",
            categoryId: "editor",
            section: qsTr("Writing on the staff"),
            title: qsTr("After writing a note"),
            description: qsTr("Where the cursor goes once a note is written on the staff."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: true, name: qsTr("Next beat"), about: qsTr("Goes on to the next beat, ready for another note. Shift goes back to add to the chord.") },
                { value: false, name: qsTr("Stays"), about: qsTr("The cursor stays on the note.") }
            ],
            keywords: "advance next beat cursor stay avanzar siguiente tiempo cursor quedarse"
        },
        {
            prefId: "extendOnWriteAdvance",
            categoryId: "editor",
            section: qsTr("At the end of a measure"),
            title: qsTr("Extend the song as you write"),
            description: qsTr("Adds a measure when you press → at the end of a complete song."),
            kind: "switch",
            scope: "window",
            on: qsTr("The → key on the last beat adds a measure and you go on writing."),
            off: qsTr("The → key stops at the last beat."),
            keywords: "measure bar new right end add extend advance compás compas nuevo derecha final añadir anadir ampliar avanzar"
        },
        {
            prefId: "fillOnWriteAdvance",
            categoryId: "editor",
            section: qsTr("At the end of a measure"),
            title: qsTr("Fill gaps as you write"),
            description: qsTr("Fills what the voice is short of with rests when you press → after its last beat."),
            kind: "switch",
            scope: "window",
            on: qsTr("The → key on the gap fills the rest of the measure with rests."),
            off: qsTr("The → key goes past it and the gap stays."),
            keywords: "rest fill empty incomplete measure bar silencio rellenar vacio vacío incompleto compás compas"
        },
        {
            prefId: "showVoiceGaps",
            categoryId: "editor",
            section: qsTr("At the end of a measure"),
            title: qsTr("Show voice gaps"),
            description: qsTr("Points out the measures that fall short, so that you see at a glance what is missing."),
            kind: "switch",
            scope: "window",
            on: qsTr("A shading marks the time that is missing."),
            off: qsTr("The measure shows no marks even if it does not add up."),
            keywords: "incomplete missing beat measure add up shading warning incompleto falta tiempo compás compas no suma sombreado aviso"
        },
        {
            prefId: "keyPreset",
            categoryId: "editor",
            section: qsTr("Keyboard and mouse"),
            title: qsTr("Shortcuts as in"),
            description: qsTr("Starts from the keys of the program you come from. What writes in the score (frets, durations) does not change."),
            kind: "pick",
            scope: "app",
            abouts: {
                "ghostnote": qsTr("The house's own shortcuts."),
                "guitar-pro": qsTr("Changes a few shortcuts to Guitar Pro's."),
                "musescore": qsTr("Changes a few shortcuts to MuseScore's."),
                "dorico": qsTr("Changes a few shortcuts to Dorico's.")
            },
            keywords: "shortcut keys preset guitar pro musescore dorico keymap atajos teclas teclado preajuste guitarpro"
        },
        {
            prefId: "keyboardShortcuts",
            categoryId: "editor",
            section: qsTr("Keyboard and mouse"),
            title: qsTr("Keyboard shortcuts"),
            description: qsTr("Opens the list of commands to see their keys, change them one by one or bring back the first ones. It tells you when a combination is taken."),
            kind: "action",
            scope: "app",
            act: qsTr("Change keys…"),
            keywords: "shortcut keys custom keybinding keybindings hotkeys atajos teclas personalizar combinación combinacion asignar"
        },
        {
            prefId: "mouseGestures",
            categoryId: "editor",
            section: qsTr("Keyboard and mouse"),
            title: qsTr("Mouse gestures"),
            description: qsTr("Goes through what the mouse does in each part of the window. It is a guide: nothing changes."),
            kind: "action",
            scope: "window",
            act: qsTr("Next gesture"),
            keywords: "mouse click wheel drag double right trackpad zoom scroll help gestures ratón raton clic rueda arrastrar doble derecho ayuda gestos"
        },
        {
            prefId: "scoreStyle",
            categoryId: "score",
            section: qsTr("Drawing"),
            title: qsTr("Engraving style"),
            description: qsTr("Changes the drawing of clefs, notes, rests and chords. The music does not move."),
            kind: "tiles",
            scope: "window",
            art: "face",
            choices: [
                { value: "Bravura", name: "Bravura", about: qsTr("Classic, with a firm line: that of a printed edition.") },
                { value: "Leland", name: "Leland", about: qsTr("Classic and light, MuseScore's.") },
                { value: "FinaleMaestro", name: "Finale Maestro", about: qsTr("A very thin line, Finale's as ever.") },
                { value: "Petaluma", name: "Petaluma", about: qsTr("By hand, in jazz style, with handwritten chords.") },
                { value: "MuseJazz", name: "MuseJazz", about: qsTr("A thick marker, like a Real Book.") },
                { value: "FinaleBroadway", name: "Broadway", about: qsTr("The pen of a Broadway copyist.") }
            ],
            keywords: "font typeface engraving jazz handwritten real book clef notes look fuente tipografía tipografia manuscrito clave notas aspecto grabado"
        },
        {
            prefId: "staffStroke",
            categoryId: "score",
            section: qsTr("Drawing"),
            title: qsTr("Staff lines"),
            description: qsTr("How thick the lines of the staff and the strings of the tablature are."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "auto", name: qsTr("As the style"), about: qsTr("As thick as each style asks for; those of the handwritten ones tremble a little.") },
                { value: "straight", name: qsTr("Regular"), about: qsTr("Straight, of middling thickness.") },
                { value: "fine", name: qsTr("Thin"), about: qsTr("Straight and thin: the notes stand out more.") },
                { value: "heavy", name: qsTr("Thick"), about: qsTr("Straight and thick: they show from afar.") }
            ],
            keywords: "thickness thin thick stroke strings tablature staff lines grosor finas gruesas trazo cuerdas tablatura líneas lineas pentagrama"
        },
        {
            prefId: "symbols",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Colour of the symbols"),
            description: qsTr("Gives colour to bends, vibratos, palm mutes and the rest to find them at a glance."),
            kind: "tiles",
            scope: "window",
            art: "symbols",
            keywords: "symbols colours colors palette technique colour blind blue red green amber símbolos simbolos colores paleta técnica tecnica daltonismo azul rojo verde ámbar ambar"
        },
        {
            prefId: "symbol-vibrato",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Vibrato"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "vibrato",
            abouts: {
                "string": qsTr("The wave follows the number."),
                "above": qsTr("The wave goes over the tablature.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura vibrato"
        },
        {
            prefId: "symbol-bend",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Bend"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "bend",
            abouts: {
                "height": qsTr("The arrow rises more the larger the bend."),
                "level": qsTr("Every arrow reaches the same height.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura bend stretch string estirar cuerda"
        },
        {
            prefId: "symbol-whammy",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Whammy bar"),
            description: qsTr("This symbol is drawn one way only. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "whammy",
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura whammy bar tremolo dive palanca trémolo tremolo"
        },
        {
            prefId: "symbol-legato",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Legato (h/p)"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "legato",
            abouts: {
                "letter": qsTr("An arc with its H or its P."),
                "arc": qsTr("The arc, without a letter.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura hammer pull slur legato ligadura ligado"
        },
        {
            prefId: "symbol-slide",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Slide"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "slide",
            abouts: {
                "straight": qsTr("The ways in and out are straight strokes."),
                "curved": qsTr("The ways in and out curve. Between two notes the line is always straight.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura slide glissando deslizar"
        },
        {
            prefId: "symbol-tie",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Tied note"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "tie",
            abouts: {
                "number": qsTr("Repeats the fret."),
                "arc": qsTr("Only the arc, without repeating the fret.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura tie tied held ligadura prolongada"
        },
        {
            prefId: "symbol-ornament",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Ornaments"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "ornament",
            abouts: {
                "fret": qsTr("Writes the frets of the ornament's notes."),
                "sign": qsTr("Only the sign, as in classical scores.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura trill mordent turn trino mordente grupeto adorno"
        },
        {
            prefId: "symbol-palm-mute",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Palm mute"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "palm-mute",
            abouts: {
                "bar": qsTr("A continuous bar."),
                "dashes": qsTr("A line of dashes."),
                "sleeve": qsTr("Goes round the muted notes.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura palm mute pm muted apagado"
        },
        {
            prefId: "symbol-let-ring",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Let ring"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "let-ring",
            abouts: {
                "line": qsTr("A line as far as it rings."),
                "arcs": qsTr("An arc on each note.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura let ring dejar sonar"
        },
        {
            prefId: "symbol-harmonic",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Harmonics"),
            description: qsTr("This symbol is drawn one way only. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "harmonic",
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura harmonic natural artificial pinch armónico armonico"
        },
        {
            prefId: "symbol-articulation",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Accents and staccato"),
            description: qsTr("This symbol is drawn one way only. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "articulation",
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura accent staccato tenuto acento picado"
        },
        {
            prefId: "symbol-stroke",
            categoryId: "score",
            section: qsTr("Guitar symbols"),
            title: qsTr("Pick and strum"),
            description: qsTr("How this symbol is drawn in the tablature. The dot of colour gives it one of its own."),
            kind: "tiles",
            scope: "window",
            art: "drawing",
            symbol: "stroke",
            abouts: {
                "signs": qsTr("The classical signs of the pick."),
                "arrows": qsTr("Arrows up and down.")
            },
            keywords: "symbol shape drawing tablature símbolo simbolo forma dibujo tablatura pick stroke strum arrow púa pua rasgueo flecha"
        },
        {
            prefId: "measureWidth",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Width of the measures"),
            description: qsTr("How much room the notes have. Wide measures are easier to read; narrow ones put more music on each line."),
            kind: "stepper",
            scope: "app",
            min: 70,
            max: 150,
            step: 5,
            unit: " %",
            tip: qsTr("A song can have a width of its own, in Layout settings."),
            keywords: "measure bar width wide narrow spacing density room notes compás compas anchura ancho estrecho separación separacion espaciado notas"
        },
        {
            prefId: "continuous",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Sheets"),
            description: qsTr("How the music is laid out on screen. Printed it is always in pages."),
            kind: "segments",
            scope: "window",
            command: "view.continuous",
            choices: [
                { value: false, name: qsTr("Pages"), about: qsTr("Separate pages, as they will be on paper.") },
                { value: true, name: qsTr("Continuous"), about: qsTr("One long page without breaks: more music and fewer margins.") }
            ],
            keywords: "page continuous scroll sheet mode view layout página pagina continua hoja modo vista maquetación maquetacion"
        },
        {
            prefId: "horizontalReading",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Reading direction"),
            description: qsTr("Which way the score goes on screen."),
            kind: "segments",
            scope: "window",
            command: "view.horizontalReading",
            choices: [
                { value: false, name: qsTr("Vertical"), about: qsTr("The pages go down.") },
                { value: true, name: qsTr("Horizontal"), about: qsTr("The pages go sideways, like a book.") }
            ],
            keywords: "vertical horizontal scroll book side direction desplazamiento libro lado dirección direccion"
        },
        {
            prefId: "scoreView",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Notation or tablature"),
            description: qsTr("What shows of each track. It changes them all at once; the track panel changes a single one."),
            kind: "segments",
            scope: "song",
            choices: [
                { value: "standard", name: qsTr("Notation"), about: qsTr("Only the staff.") },
                { value: "tab", name: qsTr("Tablature"), about: qsTr("Only the strings and the frets.") },
                { value: "both", name: qsTr("Both"), about: qsTr("The staff and the tablature below it.") }
            ],
            keywords: "tab staff score sheet strings view tracks standard notation tablature notación notacion pentagrama partitura solfeo cuerdas ver pistas tablatura"
        },
        {
            prefId: "dimInactiveVoices",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Dim the other voices"),
            description: qsTr("Makes the voice you are writing in stand out, on the score and on the piano roll."),
            kind: "switch",
            scope: "window",
            on: qsTr("The voice you write in is sharp and the others soft."),
            off: qsTr("Every voice looks the same."),
            keywords: "voice voices inactive grey polyphony layer dim voz voces inactivas gris polifonía polifonia capa atenuar"
        },
        {
            prefId: "voiceColours",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("A colour for each voice"),
            description: qsTr("How the voices look while they all show in full."),
            kind: "switch",
            scope: "window",
            command: "view.voiceColours",
            on: qsTr("Voices 2 to 4 have a colour of their own."),
            off: qsTr("Every voice in the ink of the notes, as a printed score."),
            keywords: "voice voices colour color white black ink polyphony drums voz voces colores blanco negro tinta polifonía polifonia batería bateria"
        },
        {
            prefId: "caretVoiceName",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Name of the voice on the cursor"),
            description: qsTr("Says over the cursor which voice you write in, where a measure has several."),
            kind: "switch",
            scope: "window",
            on: qsTr("V1 to V4 over the cursor. It can cover a stem."),
            off: qsTr("The colour of the cursor says it."),
            keywords: "voice name label badge v1 v2 cursor caret voz nombre etiqueta plica"
        },
        {
            prefId: "zoomFit",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Zoom as it opens"),
            description: qsTr("How the page is fitted as a song opens or the window changes size."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "page", name: qsTr("Whole page"), about: qsTr("You see the complete page.") },
                { value: "width", name: qsTr("Full width"), about: qsTr("The page takes the width: easier to read close up.") }
            ],
            keywords: "zoom fit page width ajustar ancho página pagina encajar"
        },
        {
            prefId: "scoreZoom",
            categoryId: "score",
            section: qsTr("View"),
            title: qsTr("Zoom now"),
            description: qsTr("Brings the open score nearer or takes it further, between 25 % and 400 %."),
            kind: "stepper",
            scope: "song",
            command: "view.zoomIn",
            command2: "view.zoomOut",
            min: 25,
            max: 400,
            step: 10,
            unit: " %",
            also: qsTr("The status bar"),
            keywords: "zoom magnify enlarge closer large small percentage aumentar ampliar acercar lupa grande pequeño pequeno porcentaje"
        },
        {
            prefId: "caretLook",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("Measure and caret"),
            description: qsTr("How the measure you are in and the place you write in stand out."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: "soft", name: qsTr("Soft shading"), about: qsTr("The measure in grey, and the caret over it with a frame on its string.") },
                { value: "filled", name: qsTr("String filled in"), about: qsTr("The same, with the caret's string filled in: it is found at a glance.") },
                { value: "dim", name: qsTr("The rest dimmed"), about: qsTr("The measure stays as it is and everything else fades.") }
            ],
            keywords: "caret cursor measure shade dim focus fill compás compas cursor sombreado atenuar relleno cuerda"
        },
        {
            prefId: "markMeasure",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("The measure you are in"),
            description: qsTr("A wash over the measure of the caret, or over the one that sounds."),
            kind: "mark",
            mark: "measure",
            scope: "window",
            note: qsTr("Kept apart for the dark page and the light one: this is for the page you see."),
            keywords: "measure shade current grey background colour opacity compás compas actual sombreado gris fondo color opacidad"
        },
        {
            prefId: "markCaret",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("Caret"),
            description: qsTr("The column where you write and the frame on its string."),
            kind: "mark",
            mark: "caret",
            scope: "window",
            note: qsTr("Kept apart for the dark page and the light one: this is for the page you see."),
            keywords: "caret cursor column frame violet colour opacity columna marco violeta color opacidad"
        },
        {
            prefId: "markSelection",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("What is selected"),
            description: qsTr("The beats, the measures and the notes you select."),
            kind: "mark",
            mark: "selection",
            scope: "window",
            note: qsTr("Kept apart for the dark page and the light one: this is for the page you see."),
            keywords: "selection selected range beats blue colour opacity selección seleccion seleccionado tiempos azul color opacidad"
        },
        {
            prefId: "markPlayback",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("Playback"),
            description: qsTr("The bar that follows the song and the notes that sound."),
            kind: "mark",
            mark: "playback",
            scope: "window",
            note: qsTr("Kept apart for the dark page and the light one: this is for the page you see."),
            keywords: "playback bar playing cursor turquoise colour opacity reproducción reproduccion barra suena turquesa color opacidad"
        },
        {
            prefId: "marksReset",
            categoryId: "score",
            section: qsTr("Marks over the score"),
            title: qsTr("Colours of the marks"),
            description: qsTr("Puts the four marks back in the colours and opacities they came in, on both pages."),
            kind: "action",
            scope: "window",
            act: qsTr("As they came"),
            keywords: "marks colours reset default factory marcas colores restablecer fábrica fabrica"
        },
        {
            prefId: "noteTechniques",
            categoryId: "score",
            section: qsTr("Aids over the score"),
            title: qsTr("Techniques beside the note"),
            description: qsTr("Puts bends, vibratos and slides one click away from the note."),
            kind: "switch",
            scope: "window",
            command: "view.noteTechniques",
            on: qsTr("Clicking a note shows a bar with its techniques and points to drag."),
            off: qsTr("Clicking a note only selects it."),
            keywords: "bar floating bend vibrato slide handles drag technique barra flotante tiradores arrastrar técnica tecnica"
        },
        {
            prefId: "playedStrokes",
            categoryId: "score",
            section: qsTr("Aids over the score"),
            title: qsTr("Strokes of the playing style"),
            description: qsTr("Shows, faint, the pick strokes and fingers each track's playing style decides."),
            kind: "switch",
            scope: "window",
            on: qsTr("Faint strokes and fingers over the notes that have none written. They are never printed."),
            off: qsTr("Only what is written on the notes."),
            keywords: "pick stroke down up finger fingering style plucking púa pua golpe dedos digitación digitacion estilo tocar"
        },
        {
            prefId: "layoutMarks",
            categoryId: "score",
            section: qsTr("Aids over the score"),
            title: qsTr("Layout adjustments"),
            description: qsTr("Shows where you have changed spaces and breaks, and lets you drag them."),
            kind: "switch",
            scope: "window",
            on: qsTr("Shows handles to move barlines and beats, and marks the breaks you put in."),
            off: qsTr("The page looks clean, as it will be on paper."),
            keywords: "space separate measures break system margin handle layout guides espacio separar compases salto sistema margen tirador maquetar guías guias"
        },
        {
            prefId: "lowerTabStyle",
            categoryId: "panels",
            section: qsTr("Lower panel"),
            title: qsTr("Style of the tabs"),
            description: qsTr("How the open tab is marked, at the bottom and in the panels you take to a side."),
            kind: "tiles",
            scope: "window",
            art: "lowerTabs",
            choices: [
                { value: "folder", name: qsTr("Folder"), about: qsTr("The open tab and what it shows are one piece.") },
                { value: "pill", name: qsTr("Pill"), about: qsTr("The open tab has a rounded ground.") },
                { value: "line", name: qsTr("Line"), about: qsTr("The open tab has a line under it.") }
            ],
            keywords: "tabs lower panel folder pill line style look pestañas pestanas carpeta píldora pildora línea linea estilo aspecto"
        },
        {
            prefId: "lowerFoldButton",
            categoryId: "panels",
            section: qsTr("Lower panel"),
            title: qsTr("Fold button"),
            description: qsTr("What you click to fold the lower panel and unfold it. Dragging its edge and clicking the open tab always do it."),
            kind: "tiles",
            scope: "window",
            art: "lowerFold",
            choices: [
                { value: "panel", name: qsTr("Panel"), about: qsTr("A drawing of the window with its panel, in the header.") },
                { value: "grip", name: qsTr("Grip"), about: qsTr("A tab on the edge, to click or drag.") },
                { value: "round", name: qsTr("Round"), about: qsTr("An arrow in a circle, in the header.") },
                { value: "none", name: qsTr("None", "button"), about: qsTr("No buttons: drag the edge or the header, or click the open tab.") }
            ],
            command: "view.lowerPanelFold",
            keywords: "fold unfold collapse button arrow lower panel grip plegar desplegar botón boton flecha tirador inferior"
        },
        {
            prefId: "lowerPanelFullWidth",
            categoryId: "panels",
            section: qsTr("Lower panel"),
            title: qsTr("Width"),
            description: qsTr("How much room the panel below takes, where the tracks, the piano roll and the mixer are."),
            kind: "segments",
            scope: "window",
            choices: [
                { value: false, name: qsTr("The score's"), about: qsTr("The side panels reach the bottom.") },
                { value: true, name: qsTr("The whole window"), about: qsTr("It goes under the side ones: more room for tracks and mix.") }
            ],
            keywords: "lower panel width piano roll mixer tracks window ancho inferior mezcla pistas ventana"
        },
        {
            prefId: "masterPosition",
            categoryId: "panels",
            section: qsTr("Lower panel"),
            title: qsTr("Master in Tracks"),
            description: qsTr("Where the overall volume is in the tracks panel."),
            kind: "pick",
            scope: "window",
            choices: [
                { value: "corner", name: qsTr("In the corner"), about: qsTr("Beside the ruler, over the mix: it takes no row.") },
                { value: "bottom", name: qsTr("Below the tracks"), about: qsTr("A fixed row at the end of the list.") },
                { value: "top", name: qsTr("Above the tracks"), about: qsTr("A fixed row at the start.") },
                { value: "header", name: qsTr("In the header"), about: qsTr("Within the panel's own bar, when it fits.") },
                { value: "button", name: qsTr("A button only"), about: qsTr("A button that opens it when you need it.") }
            ],
            also: qsTr("Tracks panel"),
            keywords: "master volume overall output position volumen general salida posición posicion"
        },
        {
            prefId: "leftHanded",
            categoryId: "panels",
            section: qsTr("Lower panel"),
            title: qsTr("Left-handed neck"),
            description: qsTr("Turns the neck of the Instrument panel round, to see it as you do when you play."),
            kind: "switch",
            scope: "window",
            on: qsTr("The nut is at the right."),
            off: qsTr("The nut is at the left."),
            also: qsTr("Instrument panel"),
            keywords: "left handed hand neck fretboard zurdo izquierda diestro mano mástil mastil diapasón diapason"
        },
        {
            prefId: "mixerMeter",
            categoryId: "panels",
            section: qsTr("Volume in the mixer"),
            title: qsTr("Level meter"),
            description: qsTr("How it shows how loud each track is. The sound does not change."),
            kind: "tiles",
            scope: "app",
            art: "meter",
            choices: [
                { value: 0, name: qsTr("Simple"), about: qsTr("A bar in the colour of the track.") },
                { value: 2, name: qsTr("Gradient"), about: qsTr("Goes from green to red as it rises.") },
                { value: 1, name: qsTr("LED"), about: qsTr("Separate lights, as on a desk.") },
                { value: 3, name: qsTr("Zones"), about: qsTr("Three stretches: fine, high and clipping.") }
            ],
            keywords: "mixer level bar led meter volume vu db mezclador nivel barra volumen vúmetro vumetro medidor"
        },
        {
            prefId: "mixerStereo",
            categoryId: "panels",
            section: qsTr("Volume in the mixer"),
            title: qsTr("Channels of the meter"),
            description: qsTr("A bar for the track or one for each ear. The sound does not change."),
            kind: "tiles",
            scope: "app",
            art: "meter",
            choices: [
                { value: false, name: qsTr("Mono"), about: qsTr("One bar with the louder channel.") },
                { value: true, name: qsTr("Stereo"), about: qsTr("Two bars: left above and right below.") }
            ],
            keywords: "mixer mono stereo left right channel meter mezclador estéreo estereo izquierda derecha canal medidor"
        },
        {
            prefId: "mixerHandle",
            categoryId: "panels",
            section: qsTr("Volume in the mixer"),
            title: qsTr("Volume control"),
            description: qsTr("The shape of the control you drag to turn a track up or down."),
            kind: "tiles",
            scope: "app",
            art: "meter",
            choices: [
                { value: 0, name: qsTr("Line"), about: qsTr("A stroke over the meter.") },
                { value: 1, name: qsTr("Fader"), about: qsTr("A dark handle, as on a desk.") },
                { value: 2, name: qsTr("Marks"), about: qsTr("Two arrows, above and below the meter.") },
                { value: 3, name: qsTr("Separate"), about: qsTr("The control goes above, on a line of its own, and the meter is left clear below.") }
            ],
            also: qsTr("Mixer panel"),
            keywords: "fader handle volume mixer slider tirador volumen mezclador mando"
        },
        {
            prefId: "mixerFilled",
            categoryId: "panels",
            section: qsTr("Volume in the mixer"),
            title: qsTr("Finish of the control"),
            description: qsTr("Whether the volume control covers the meter or lets it show."),
            kind: "tiles",
            scope: "app",
            art: "meter",
            choices: [
                { value: true, name: qsTr("Filled"), about: qsTr("A solid control, over the meter.") },
                { value: false, name: qsTr("Hollow"), about: qsTr("It opens in the middle and lets the meter show.") }
            ],
            tip: qsTr("Only for the “Line” and “Fader” controls."),
            also: qsTr("Mixer panel"),
            keywords: "filled hollow outline finish mixer volume fader relleno hueco contorno acabado mezclador volumen"
        },
        {
            prefId: "mixerStrength",
            categoryId: "panels",
            section: qsTr("Volume in the mixer"),
            title: qsTr("Opacity of the control"),
            description: qsTr("With less opacity the meter shows through the volume control."),
            kind: "slider",
            scope: "app",
            min: 30,
            max: 100,
            step: 5,
            unit: " %",
            tip: qsTr("Only for the “Line” and “Fader” controls with a filled finish."),
            also: qsTr("Mixer panel"),
            keywords: "opacity transparency strength mixer volume fader opacidad transparencia intensidad mezclador volumen"
        },
        {
            prefId: "mixerDial",
            categoryId: "panels",
            section: qsTr("Pan in the mixer"),
            title: qsTr("Shape of the control"),
            description: qsTr("The control that takes a track to the left or to the right."),
            kind: "tiles",
            scope: "app",
            art: "dial",
            choices: [
                { value: 0, name: qsTr("Arc"), about: qsTr("An arc that grows towards the side you choose.") },
                { value: 1, name: qsTr("Disc"), about: qsTr("A disc in the colour of the track.") },
                { value: 2, name: qsTr("Dots"), about: qsTr("A crown of dots.") },
                { value: 3, name: qsTr("Horizontal"), about: qsTr("A bar from left to right.") },
                { value: 4, name: qsTr("Minimal"), about: qsTr("Only the arc and the needle.") },
                { value: 5, name: qsTr("Studio"), about: qsTr("A dark knob, as in a rack.") }
            ],
            keywords: "mixer pan dial knob left right stereo balance mezclador panorama paneo perilla izquierda derecha estéreo estereo mando"
        },
        {
            prefId: "panSensitivity",
            categoryId: "panels",
            section: qsTr("Pan in the mixer"),
            title: qsTr("Sensitivity"),
            description: qsTr("How far the control turns as you drag. Try it on the sample."),
            kind: "segments",
            scope: "app",
            choices: [
                { value: 0, name: qsTr("Slow"), about: qsTr("You have to drag further: you are more precise.") },
                { value: 1, name: qsTr("Normal"), about: qsTr("The one it comes with.") },
                { value: 2, name: qsTr("Fast"), about: qsTr("A short gesture reaches the end.") }
            ],
            also: qsTr("Mixer panel"),
            keywords: "speed drag precision control pan velocidad arrastrar precisión precision mando paneo"
        },
        {
            prefId: "panSnap",
            categoryId: "panels",
            section: qsTr("Pan in the mixer"),
            title: qsTr("Snap to the centre"),
            description: qsTr("Makes it easy to come back to the centre. While Shift is held it does nothing."),
            kind: "switch",
            scope: "app",
            on: qsTr("Near the centre, the control stays at the exact centre."),
            off: qsTr("The control goes through the centre without stopping."),
            also: qsTr("Mixer panel"),
            keywords: "centre center magnet snap pan centro imán iman ajuste paneo"
        },
        {
            prefId: "panValue",
            categoryId: "panels",
            section: qsTr("Pan in the mixer"),
            title: qsTr("Show the value"),
            description: qsTr("Says in figures which side the track goes to."),
            kind: "switch",
            scope: "app",
            on: qsTr("Writes “35 L” or “C” beside the control."),
            off: qsTr("Only the control shows."),
            also: qsTr("Mixer panel"),
            keywords: "number figure value pan número numero cifra valor paneo"
        },
        {
            prefId: "panTicks",
            categoryId: "panels",
            section: qsTr("Pan in the mixer"),
            title: qsTr("Reference marks"),
            description: qsTr("Small strokes to compare where several tracks are."),
            kind: "switch",
            scope: "app",
            on: qsTr("Small marks round the control."),
            off: qsTr("No marks."),
            also: qsTr("Mixer panel"),
            keywords: "marks scale ticks pan marcas escala rayas paneo"
        },
        {
            prefId: "timelineMode",
            categoryId: "panels",
            section: qsTr("Timeline"),
            title: qsTr("What it draws"),
            description: qsTr("What you see in the bar that runs along the song, below the playback controls."),
            kind: "tiles",
            scope: "app",
            art: "timeline",
            choices: [
                { value: 0, name: qsTr("Wave"), about: qsTr("What sounds at each moment.") },
                { value: 1, name: qsTr("Dynamics"), about: qsTr("How loud or soft it is written.") },
                { value: 2, name: qsTr("Sections"), about: qsTr("A block for each verse, chorus…") },
                { value: 3, name: qsTr("Measures"), about: qsTr("A box for each measure.") }
            ],
            also: qsTr("Timeline options"),
            keywords: "timeline time line ruler wave waveform sections navigation línea linea temporal regla forma onda secciones navegación navegacion"
        },
        {
            prefId: "timelineLabels",
            categoryId: "panels",
            section: qsTr("Timeline"),
            title: qsTr("Section names"),
            description: qsTr("Whether the names of the sections are written over the bar."),
            kind: "segments",
            scope: "app",
            choices: [
                { value: 0, name: qsTr("Hidden"), about: qsTr("Only the drawing.") },
                { value: 1, name: qsTr("Name"), about: qsTr("“Chorus”.") },
                { value: 2, name: qsTr("No. and name"), about: qsTr("“2 Chorus”.") }
            ],
            also: qsTr("Timeline options"),
            keywords: "labels verse chorus title timeline etiquetas estrofa estribillo título titulo"
        },
        {
            prefId: "timelineCompact",
            categoryId: "panels",
            section: qsTr("Timeline"),
            title: qsTr("Low bar"),
            description: qsTr("How high the timeline is."),
            kind: "switch",
            scope: "app",
            on: qsTr("It takes little room and leaves more for the score."),
            off: qsTr("Higher: the drawing reads better."),
            also: qsTr("Timeline options"),
            keywords: "compact height timeline compacta altura alta"
        },
        {
            prefId: "timelinePlayed",
            categoryId: "panels",
            section: qsTr("Timeline"),
            title: qsTr("Highlight what has played"),
            description: qsTr("Shows at a glance how much of the song has gone by."),
            kind: "switch",
            scope: "app",
            on: qsTr("The part that has already sounded is in colour."),
            off: qsTr("The whole bar looks the same."),
            also: qsTr("Timeline options"),
            keywords: "progress played colour color timeline progreso reproducido"
        },
        {
            prefId: "a4",
            categoryId: "panels",
            section: qsTr("Tuner"),
            title: qsTr("Frequency of A"),
            description: qsTr("The reference note of the tuner. The other strings are worked out from it."),
            kind: "stepper",
            scope: "app",
            min: 400,
            max: 480,
            step: 1,
            unit: " Hz",
            tip: qsTr("Change it if you play with a piano or a record that is not at 440 Hz."),
            also: qsTr("Tuner panel"),
            listen: qsTr("Listen"),
            keywords: "tune tuning tuner 440 432 hz reference pitch fork afinar afinación afinacion la afinador referencia diapasón diapason"
        },
        {
            prefId: "metronome",
            categoryId: "playback",
            section: qsTr("Metronome"),
            title: qsTr("Metronome"),
            description: qsTr("Marks the pulse while you play along."),
            kind: "switch",
            scope: "song",
            command: "sound.metronome",
            on: qsTr("A click on each beat while the song plays; the first of each measure, higher."),
            off: qsTr("Only the music sounds."),
            also: qsTr("The command bar"),
            listen: qsTr("Listen"),
            keywords: "metronome click pulse tempo beat clic pulso claqueta metrónomo metronomo"
        },
        {
            prefId: "metronomeVolume",
            categoryId: "playback",
            section: qsTr("Metronome"),
            title: qsTr("Volume of the click"),
            description: qsTr("Turns the click up or down without touching the mix. It is that of the metronome and of the count-in."),
            kind: "slider",
            scope: "app",
            min: 0,
            max: 100,
            step: 5,
            unit: " %",
            tip: qsTr("Turn it up if the drums cover the click."),
            listen: qsTr("Listen"),
            keywords: "volume click loud soft metronome volumen clic fuerte bajo metrónomo metronomo claqueta"
        },
        {
            prefId: "countIn",
            categoryId: "playback",
            section: qsTr("Metronome"),
            title: qsTr("Count-in"),
            description: qsTr("Clicks before the music starts, to come in on time."),
            kind: "segments",
            scope: "session",
            command: "sound.countIn",
            choices: [
                { value: 0, name: qsTr("None"), about: qsTr("The song starts as you press Play.") },
                { value: 1, name: qsTr("1 measure"), about: qsTr("A measure of clicks and the music comes in.") },
                { value: 2, name: qsTr("2 measures"), about: qsTr("Two measures of clicks, to pick up the guitar.") }
            ],
            also: qsTr("The command bar"),
            listen: qsTr("Listen"),
            keywords: "count in entry before start pre-roll clicks cuenta previa claqueta entrada previo empezar contar"
        },
        {
            prefId: "playbackSpeed",
            categoryId: "playback",
            section: qsTr("Practice"),
            title: qsTr("Speed"),
            description: qsTr("Plays the song slower or faster, from 25 % to 200 %, without changing its pitch or the tempo it keeps."),
            kind: "stepper",
            scope: "song",
            command: "sound.slower",
            command2: "sound.faster",
            min: 25,
            max: 200,
            step: 5,
            unit: " %",
            also: qsTr("The command bar"),
            keywords: "speed tempo slow fast practice rehearse bpm percentage lento rápido rapido despacio practicar ensayar velocidad"
        },
        {
            prefId: "playbackLoop",
            categoryId: "playback",
            section: qsTr("Practice"),
            title: qsTr("A–B loop"),
            description: qsTr("Repeats a stretch without stopping: the notes, measures or section selected or, with nothing selected, from where you mark A to where you mark B. The loops with a name and the speed trainer are in the Sound menu."),
            kind: "action",
            scope: "session",
            command: "sound.loop",
            keywords: "loop repeat passage stretch section practice trainer bucle repetir trozo pasaje sección seccion practicar entrenador"
        },
        {
            prefId: "followPlayback",
            categoryId: "playback",
            section: qsTr("Following"),
            title: qsTr("Follow playback"),
            description: qsTr("Moves the page along with the music."),
            kind: "switch",
            scope: "session",
            command: "sound.follow",
            on: qsTr("The score scrolls by itself so that you always see what sounds."),
            off: qsTr("The score stays where you left it."),
            keywords: "follow scroll automatic cursor turn page seguir automático automatico pasar página pagina desplazar"
        },
        {
            prefId: "midiPedal",
            categoryId: "playback",
            section: qsTr("Following"),
            title: qsTr("MIDI pedal"),
            description: qsTr("Gives the buttons of a pedal to playing, turning the page or changing the rig's sounds, so as not to let go of the guitar."),
            kind: "action",
            scope: "app",
            act: qsTr("Set the pedal up…"),
            keywords: "midi pedal foot switch footswitch controller page pedalera pie pisar controlador página pagina"
        },
        {
            prefId: "outputDevice",
            categoryId: "audio",
            section: qsTr("Output"),
            title: qsTr("Where it sounds"),
            description: qsTr("The speakers or headphones Ghostnote sounds through."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "", name: qsTr("Like the system"), about: qsTr("The output you have chosen in your system, even when you change it.") }
            ],
            device: qsTr("Always through this one. If it is not connected, it tells you."),
            listen: qsTr("Test the sound"),
            keywords: "device speaker headphones output interface sound card no sound dispositivo altavoces auriculares cascos tarjeta sonido interfaz salida no suena no se oye"
        },
        {
            prefId: "bufferSize",
            categoryId: "audio",
            section: qsTr("Output"),
            title: qsTr("Audio response"),
            description: qsTr("How many samples the audio gets ready each time. Fewer samples, less delay; more samples, less risk of dropouts."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: 0, name: qsTr("Automatic"), about: qsTr("Whatever your device asks for.") },
                { value: 128, name: qsTr("Immediate (128)"), about: qsTr("The least delay. It may crackle on a computer short of power.") },
                { value: 256, name: qsTr("Quick (256)"), about: qsTr("A good balance to play along.") },
                { value: 512, name: qsTr("Balanced (512)"), about: qsTr("Steady on nearly any computer.") },
                { value: 1024, name: qsTr("Safe (1024)"), about: qsTr("The steadiest; you can already feel the delay as you play.") }
            ],
            keywords: "latency buffer size delay samples frequency hz crackle dropouts sample rate khz latencia búfer bufer retraso retardo muestras frecuencia chasquidos cortes petardeo"
        },
        {
            prefId: "soundFont",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("General sound"),
            description: qsTr("The bank of sounds every track without a better one plays with."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "included", name: "MuseScore General", about: qsTr("The bank that comes with Ghostnote: every instrument and the drums.") },
                { value: "builtin", name: qsTr("Simple synthesizer"), about: qsTr("Light and without files, but it sounds artificial.") },
                { value: "file", name: qsTr("Choose a file…"), about: qsTr("A SoundFont bank of yours (.sf2 or .sf3).") }
            ],
            keywords: "soundfont sf2 sf3 bank synthesizer instruments timbre quality midi banco sintetizador instrumentos calidad"
        },
        {
            prefId: "guitarSfz",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("Guitar sound"),
            description: qsTr("An instrument for the guitars alone, recorded string by string."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "included", name: qsTr("Included guitar"), about: qsTr("Samples of a real guitar that come with Ghostnote.") },
                { value: "none", name: qsTr("The general one"), about: qsTr("Guitars use the general sound.") },
                { value: "file", name: qsTr("Choose a file…"), about: qsTr("An instrument of yours (.sfz).") }
            ],
            keywords: "sfz guitar samples timbre realistic guitarra muestras realista"
        },
        {
            prefId: "bassSfz",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("Bass sound"),
            description: qsTr("An instrument for the basses alone."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "none", name: qsTr("The general one"), about: qsTr("Basses use the general sound.") },
                { value: "file", name: qsTr("Choose a file…"), about: qsTr("An instrument of yours (.sfz).") }
            ],
            keywords: "sfz bass samples timbre bajo muestras"
        },
        {
            prefId: "drumSfz",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("Drum sound"),
            description: qsTr("A kit for the drums alone."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "none", name: qsTr("The general one"), about: qsTr("Drums use the general sound.") },
                { value: "file", name: qsTr("Choose a file…"), about: qsTr("An instrument of yours (.sfz).") }
            ],
            keywords: "sfz drums kit percussion samples timbre batería percusión muestras"
        },
        {
            prefId: "autoGp",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("Look for Guitar Pro's sounds"),
            description: qsTr("As a Guitar Pro file opens, tries to make it sound as it did there. It only uses banks that play here."),
            kind: "switch",
            scope: "app",
            on: qsTr("Each imported track looks on your computer for the sound it had in Guitar Pro."),
            off: qsTr("Imported songs use the sounds above."),
            also: qsTr("Sound libraries"),
            keywords: "guitar pro rse bank import gp5 gpx assign banco importar asignar"
        },
        {
            prefId: "soundLibraries",
            categoryId: "audio",
            section: qsTr("Instruments"),
            title: qsTr("Sound folders"),
            description: qsTr("Looks for SoundFont and SFZ banks on your computer and adds folders of your own."),
            kind: "action",
            scope: "app",
            act: qsTr("Find libraries…"),
            keywords: "library libraries folder samples download add instruments soundfont sfz biblioteca librería libreria carpeta descargar añadir anadir instrumentos"
        },
        {
            prefId: "audioFormat",
            categoryId: "files",
            section: qsTr("Export"),
            title: qsTr("Audio format"),
            description: qsTr("The format quick export uses, and the one marked as you export."),
            kind: "pick",
            scope: "app",
            choices: [
                { value: "wav16", name: qsTr("WAV, 16 bits"), about: qsTr("Lossless and understood by everything. CD quality.") },
                { value: "wav24", name: qsTr("WAV, 24 bits"), about: qsTr("Lossless and with room to mix in another program.") },
                { value: "wav32f", name: qsTr("WAV, 32 bits"), about: qsTr("To go on editing: it never clips.") },
                { value: "flac16", name: qsTr("FLAC, 16 bits"), about: qsTr("The same as WAV 16, in nearly half the size.") },
                { value: "flac24", name: qsTr("FLAC, 24 bits"), about: qsTr("The same as WAV 24, in less room.") },
                { value: "mp3", name: "MP3", about: qsTr("Small, to send in a message. It loses some detail.") },
                { value: "ogg", name: "Ogg Vorbis", about: qsTr("Small and free. Not every phone opens it.") }
            ],
            keywords: "export save audio format mp3 wav flac ogg quality size share send exportar guardar formato calidad tamaño tamano compartir enviar"
        },
        {
            prefId: "crashRecovery",
            categoryId: "files",
            section: qsTr("Safety copies"),
            title: qsTr("Recovery if something fails"),
            description: qsTr("Keeps a separate copy 5 seconds after each change. If the program stops suddenly, it offers it to you as you open it again. It never touches your file."),
            kind: "info",
            scope: "app",
            act: qsTr("Open the folder"),
            keywords: "autosave recover crash copy lost close failure backup autoguardado copia perdida cierre fallo recuperar"
        },
        {
            prefId: "atomicSaving",
            categoryId: "files",
            section: qsTr("Safety copies"),
            title: qsTr("Safe saving"),
            description: qsTr("Saving first writes a temporary file and only puts it in place of yours when it is complete. If the power goes halfway, the earlier one is still whole."),
            kind: "info",
            scope: "app",
            value: qsTr("Always on"),
            keywords: "save safe backup copy temporary corrupt atomic guardar seguro copia temporal corrupto atómico atomico"
        },
        {
            prefId: "layoutCache",
            categoryId: "advanced",
            section: qsTr("Performance"),
            title: qsTr("Memory for views"),
            description: qsTr("Remembers the last six views so as not to work them out again as you change track. It empties itself."),
            kind: "info",
            scope: "app",
            value: qsTr("6 views · 128 MB"),
            keywords: "cache memory ram performance slow layout memoria rendimiento lento maquetación maquetacion caché"
        },
        {
            prefId: "audioEngine",
            categoryId: "advanced",
            section: qsTr("Performance"),
            title: qsTr("Audio engine"),
            description: qsTr("Gets the song ready apart, so that writing never cuts the sound. It turns on as you press Play."),
            kind: "info",
            scope: "app",
            keywords: "thread engine rig cpu dropouts performance hilo motor cortes rendimiento"
        },
        {
            prefId: "graphicsBackend",
            categoryId: "advanced",
            section: qsTr("Diagnostics"),
            title: qsTr("Graphics"),
            description: qsTr("What the window is drawn with. It only matters if the screen goes black or flickers."),
            kind: "info",
            scope: "app",
            keywords: "gpu opengl vulkan direct3d black screen flicker graphics card pantalla negra parpadeo gráfica grafica tarjeta"
        },
        {
            prefId: "buildUpdates",
            categoryId: "advanced",
            section: qsTr("Diagnostics"),
            title: qsTr("Version"),
            description: qsTr("The version you have. The button asks GitHub whether there is a newer one."),
            kind: "info",
            scope: "app",
            act: qsTr("Check for updates"),
            keywords: "version update build news versión actualizar compilación compilacion novedades"
        },
        {
            prefId: "diagnosticPaths",
            categoryId: "advanced",
            section: qsTr("Diagnostics"),
            title: qsTr("Program folders"),
            description: qsTr("Where Ghostnote keeps your settings and the recovery copies. “Copy details” gathers the version, the graphics and the audio to report a fault."),
            kind: "info",
            scope: "app",
            value: qsTr("Recovery and settings"),
            act: qsTr("Copy details"),
            keywords: "path folder ini settings where support error report bug ruta carpeta configuración configuracion donde guarda soporte informe"
        },
        {
            prefId: "resetAll",
            categoryId: "advanced",
            section: qsTr("Start afresh"),
            title: qsTr("Reset every setting"),
            description: qsTr("Puts every option back to what it was at first. It deletes no songs, no keys of your own and no recovery copies."),
            kind: "action",
            scope: "app",
            act: qsTr("Reset…"),
            keywords: "reset factory default delete values restore fábrica fabrica borrar valores predeterminados restaurar restablecer"
        }
    ]

    /// What is looked for here and is somewhere else.
    readonly property var elsewhere: [
        { title: qsTr("Volume and pan of a track"), place: qsTr("Tracks panel"), keywords: "volume track up down mix mute solo volumen pista subir bajar mezcla silenciar" },
        { title: qsTr("Tuning, strings and capo of a track"), place: qsTr("Track panel"), keywords: "tuning tune drop strings capo lower afinacion afinar cuerdas cejilla bajar tono" },
        { title: qsTr("Colour, name and icon of a track"), place: qsTr("Track panel"), keywords: "colour color track name icon pista nombre icono" },
        { title: qsTr("Paper size, margins and spacing"), place: qsTr("Layout ▸ Adjustments"), keywords: "paper a4 letter margins spacing size page print papel carta margenes separacion tamano hoja imprimir" },
        { title: qsTr("Tempo, metre and key"), place: qsTr("Command bar and Edit menu"), keywords: "tempo bpm time signature key speed song compas armadura tonalidad velocidad cancion" },
        { title: qsTr("Microphone and strings of the tuner"), place: qsTr("Tuner panel"), keywords: "microphone mic input tuner listen microfono micro entrada afinador escuchar" },
        { title: qsTr("Effects, equaliser and reverb"), place: qsTr("Effects panel"), keywords: "effects reverb eq equalizer compressor delay distortion amp efectos ecualizador compresor distorsion ampli" },
        { title: qsTr("Instructions and permissions of the chat"), place: qsTr("Chat ▸ Settings"), keywords: "chat assistant permissions instructions asistente permisos instrucciones" },
        { title: qsTr("Title, author and credits of the song"), place: qsTr("Song panel"), keywords: "title author composer credits lyrics titulo autor compositor creditos letra" }
    ]

    /// The part of a category whose rows fold: the symbols, one by one.
    readonly property string foldTitle: qsTr("Shape and colour of each symbol")
    readonly property string onName: qsTr("On")
    readonly property string offName: qsTr("Off")

    readonly property var byId: {
        const map = {};
        for (const entry of entries)
            map[entry.prefId] = entry;
        return map;
    }

    function entryById(prefId: string): var {
        return byId[prefId] ?? null;
    }

    function categoryById(id: string): var {
        return categories.find(category => category.id === id) ?? null;
    }

    function categoryPath(prefId: string): string {
        const entry = entryById(prefId);
        return entry ? categoryById(entry.categoryId).label + " › " + entry.section : "";
    }

    function scopeText(scope: string): string {
        switch (scope) {
        case "window":
            return qsTr("This window");
        case "app":
            return qsTr("The whole app");
        case "song":
            return qsTr("The open song");
        case "session":
            return qsTr("Until the window closes");
        }
        return qsTr("The Settings window");
    }
}
