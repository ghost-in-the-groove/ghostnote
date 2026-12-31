# Changelog

What changed in each version of Ghostnote, the newest first. Versions are
major.minor.patch; while the major version is 0 they are previews, and a file
saved by one may not open in an older one. `python scripts/ghostnote.py release
prepare X.Y.Z` turns Unreleased into a version's section
([docs/releasing.md](docs/releasing.md)).

## Unreleased

The first preview: a tablature and score editor that opens, plays, edits and
writes songs.

### Interface

- The rig comes with captures of real gear: 26 of guitar amplifiers, 3 for bass and 5 of
  pedals, and 13 measured cabinets beside the seven designed ones. Choose them in the rig's
  catalogue, under Ghostnote Captures and Cabinets; an amplifier takes the place of the
  rig's. Who made each is in the third-party notices.
- Loop (Ctrl+L and its button) repeats what is selected: notes, beats, measures or a
  section, which a click in the Song panel selects. It marked A where playback was. With
  nothing selected it still marks A and then B. The band over the score covers just what
  is repeated.
- Writing notes with the mouse is an option, off at first: Settings ▸ Editor ▸ Write notes
  with the mouse. Clicks mark and select, on the score and in the piano roll.
- The numbers of the tablature are in the middle of their string and of the caret's box.
- The dynamics of the symbols panel are drawn at one size, as they are on the score, and
  the box round the symbol a note has is about square.
- The name of the caret's voice, V1, is off at first, as its colour says it already. It
  covered stems. Settings ▸ Score ▸ View has it.
- Play loops what is selected, measures, beats or notes, without marking an A-B loop. It
  starts where the selection does, and lets go of it once nothing is selected.
- A drag that starts between a staff and its tablature selects the beats it goes over, as
  one inside them does. It drew a box.
- A note written far from the chord's others is no longer called a stretch when its beat is
  marked as tapping, which has both hands. One no hand reaches says that tapping would.
- A song opened from the desktop while Ghostnote runs opens in its window, in a tab.
- Typing in a filter without accents finds every command, effect, rig, sound and drum:
  some boxes asked for the accent.
- With no song open, View ▸ Panels no longer ticks panels that cannot be shown.
- Settings ▸ Score ▸ Strokes of the playing style shows them: its switch did nothing.
- A block opened from the rig's quick view or pedalboard has the theme's colours.
- The measure's popup draws the sixty-fourth of a tempo counted in them, not a quarter.
- A swipe over the rig's cards that is not quite straight scrolls them by all of it.
- The menus, made again. There are nine, by what a command changes: File, Edit, View, Note,
  Measure, Track, Layout, Sound and Help. Beside the list, a drawing shows what the row
  under the pointer does: for what writes music, your own measures as they would be left.
  A row that cannot run says why. Themes, panels, zoom, speed and the like are chosen in
  place, with the menu open.
- The Song panel, made again. The title and artist on a card; the initial tempo, time
  signature and key as music writes them, each a click from its card; and the structure of
  the song, a row for each section with its measures and what changes there. Click a
  section to go to it, double click or press F2 to rename it, or repeat it as a loop from
  its menu. Folded, each part says in a line what is in it.
- Writing on the staff shows the string and the fret before the note is written, on the
  string nearest your hand. Pick another with its number, a click on the tablature or
  Ctrl and Up or Down. What cannot be played is not written and says why in a few words.
- The caret goes on to the next beat after each note, and Shift adds to the chord you just
  wrote. Low notes no longer send it to the tablature.
- No more notes moved by accident: only a note you chose first is dragged, and it goes to
  the line or the string you point at. What a drag or a deletion did is told beside the
  note, with Undo.
- Chords are easier to pick from: what a click will take lights up, the stem takes the
  whole chord, a drag down takes some strings, and small chords open a list.
- Settings ▸ Editor ▸ Help while writing: Guided, Discreet or Free, with every part
  adjustable below.
- Dragging a barline or a selection is smooth: the barline stays under the pointer, holds
  a little at 100 % and at the width of the measure before it, and only its line moves
  until you let go. Near an edge the score scrolls faster the closer you are.
- Measures are wider, so that the numbers of a fast run no longer read as one. Settings ▸
  Score ▸ Width of the measures changes it for every song, drawn beside it as you choose,
  and Layout ▸ Layout settings… for one song alone.
- A measure with one voice that is short of beats shows only its shade, and says what is
  missing when you point at it.
- New icons for the Song, Track, tuner and chat panels, and those at the edge of the window
  light a piece while their panel is open, as the lower panel's do.
- Closed, the lower panel leaves its tabs under the score, and the rail at the right no
  longer repeats them.
- The pan of each track is a larger dial, over both lines of its row in the lower panel's
  Tracks tab, with its number under it, and in Tracks in view. The button to a track's
  effects is gone from the rows: the Effects tab, the table and the track's panel have them.
- The lower panel's menu is four rows: a window of its own, the whole width, the full
  height and its settings. Dragging does the rest: a tab moves it, its edge sizes it. A
  rail button's menu is as short, and View ▸ Panels still has every place.
- View has an icon of its own, the same in every tab. In Tracks it has the height of the
  rows, drawn, and the volume changes; where the master goes is a right click on it, or
  in Settings.
- The lower panel spans the window and marks its open tab with a line, unless Settings says
  otherwise.
- The tuner's scale shows from the first time it opens, and while there is no note it says
  "Play a note" where the note goes.
- New icons for the note effects, the tracks in view, the lyrics, adding a track,
  quantizing, keeping measures together and more options. The count-in's button says how
  many clicks sound before the song.
- The track over the score is a chip in its colour, with arrows to the one before and
  after that stay where they are. Its list says what each track is and which are not
  heard.
- The four ways to see the score, pages or one strip, down or across, are four drawings
  on the status bar, a click each.
- Every search keeps up with your typing: Settings, the keys, the symbols, the effects and
  their presets, the console's channels, the percussion, the sounds and the rig. A letter
  changes only the rows that differ, about twice as fast in most of them.
- The track's panel, made again: its sound, how it is played, its strings and its effects
  one under another, with nothing hidden behind another window. Each string is tuned with
  the arrows beside it, and trying a tuning is one undo step.
- A plucked track has a playing style: pick on the beat, alternate or down, fingers,
  hybrid, slap, three fingers, clawhammer or thumb. It decides the strokes the score does
  not write, and an eye shows them, faint, over the notes.
- The vibrato of a guitar or a bass comes in once the note is there, or its bend is up, and
  opens little by little. It began with the note, over the bend. The piano roll and the MIDI
  export show and write the same.
- Repeated notes vary: a sampled instrument goes round its takes and changes each a
  little. A switch in the track's panel turns it off.
- Tracks in view, a new panel at the left: an eye for each track says whether the score
  shows it, beside its notation and tablature, volume, pan, mute and solo. An eye drawn
  down opens or closes several, and Alt leaves one alone. It gets smaller to a strip of
  eyes, and its rows go down to one line when there are many tracks.
- The Tracks tab, made again. The tracks share the panel's height out, a narrow mix
  shrinks before it hides anything, the master is in the corner beside the ruler and
  says how many tracks are muted or in solo, with a click to take them all back.
- The timeline of the tracks shows the stretches each one plays, how loud, and its
  volume where it changes; zoomed in, it has a map of the whole song.
- The table of the tracks writes out sound, tuning, capo and effects, and stays readable
  in a narrow panel.
- The measure you are in, the caret, what you select and what sounds each have a colour
  of their own, so that one is not taken for another. Settings ▸ Score changes any of
  them and its opacity, apart for the dark page and the light one, and offers two other
  looks for the caret: its string filled in, or everything else dimmed.
- Drag inside a staff to select the beats you go over, as text is selected, across
  measures and lines. Drag from outside it, or with Shift, to draw a box round notes.
- Write on the staff as on the tablature: click where the note goes and press Enter,
  click again or type its letter. Up from the first string goes to the staff, and Escape
  comes back. Notes by click is gone: there is no mode to turn on.
- The number of a measure is small and stands over its barline. It no longer lights or
  selects: double-click a measure to select it.
- The notes that sound are filled with the colour of the playback bar, with the fret
  number readable on it.
- A barline you can drag lights up, with a grip, a mark where it was and its width.
- One scroll bar in the whole window: a thin line that grows as you come near. The
  pointer says what each place does: text inside a staff, a hand on what is pressed or
  taken, arrows on what is made wider.
- The lower panel has a new header. The tabs, the track, the tools and the panel's buttons
  stand in the same place on every tab, and in a narrow panel they get shorter instead of
  going out of sight.
- The lower panel folds to its tabs, and a click on any of them opens it there. It also
  has named heights, up to the whole window.
- In Settings, the lower panel's tabs can be folders, pills or lines, and its fold button
  a panel, a grip, a round arrow or none.
- A tab dragged along the others changes their order; dragged to an edge of the window, it
  shows where the panel will dock.
- The instrument tab draws the instrument the track has: guitar, bass, ukulele and banjo,
  violin and fretless bass, piano, marimba, xylophone, vibraphone, flute, saxophone,
  clarinet, trumpet with its valves, and the range of a voice. What sounds is lit in
  violet and what comes next in green.
- A press on the instrument plays the note with the track's own sound, and writes it only
  with Edit on. A piano has its three pedals.
- View changes how each instrument looks, on its own: style, wood, frets or keys and
  labels. It also marks the chord or the scale, and names the notes Do, Re, Mi, as letters,
  as degrees or by their MIDI number.
- The percussion pads are larger, in the order of the kit, and the pattern beside them
  shows four measures at once when they fit.
- Dragging the edge of the symbols panel is smooth: only the symbols in sight follow it,
  and the rest settle when it stops. With the piano roll under the score it is too: its
  notes and lanes are not drawn again at each step.
- The Tracks and Effects tabs come back at once: they are kept while the song stays, and
  neither works nor paints while it is hidden.
- The Effects panel, made again. The console and one track are two ways to look at the
  same thing, and both work at any height, down to a line of 48 px. The buses and the
  master are always in sight, with many tracks too.
- In the Effects panel's Track view, the chosen effect has its drawing and its controls
  open in the chain itself. "N more" shows all of them over the panel.
  Beside it, each track has its instrument, its name and a fader of its colour with its
  level in it; the output is the channel's column of the console.
- A track without effects offers chains made for its instrument, or the effects most used
  on it, a click each. Four chains more come with Ghostnote: for an acoustic guitar, a
  bass, drums and a voice.
- The console's faders stand, with their scale, in a panel of middle height too.
- A compressor and a limiter draw what they do to an example until something plays, and
  an attack's knob spends its travel on the short times.
- The inspector shows an effect's main controls first and the rest in pages, and opening
  it no longer changes the width of the channels. A double click on a channel opens it.
- Every effect has a drawing, drives, modulations, wah, gate and volume included, with a
  handle to turn it.
- Panels and dialogs open at once. What has not been opened yet is prepared while you are
  not using the program, and closing the lower panel or the chat no longer throws away
  what they hold. What is opened before that takes half as long or less, and going from
  one tab of the lower panel, or one category of Settings, to another finds it as it was.
- Dragging the edge of any panel is smooth with any other panel open.
- Removing, adding back or moving a track no longer makes every channel of the console
  again.
- Opening a song or going to another tab no longer holds the window while the Effects
  panel makes its channels or the Tracks tab its rows: they come a few at a time. Panels
  that are closed no longer slow down a change of song. Each song shows the console or one
  track as it was left, and the automation under the console lists the effects of the song
  shown.
- Effects are added from a list in groups that says what each does and finds them by other
  words than their name.
- "Hear without effects" plays the song with none of them, to compare, and changes
  nothing in it.
- The piano roll of a guitar, a bass, a banjo or a ukulele shows the string and the fret
  of each note, how it joins the next one, the position of the hand, palm mutes, let
  ring and strums, with rows by keys or by strings; bends are drawn over their notes and
  dragged by their points. The pick button takes it all away.
- The piano roll says the sections and chords as they play, each repeat in its place,
  writes a new note with a click where a preview shows it, selects several with a drag,
  and has a strip for the grid, triplets, the voice and what is done to the notes
  selected. A digit typed on a selected note is its fret, as in the score.
- In the piano roll Ctrl+C, Ctrl+X and Ctrl+V are for the notes selected: they are pasted
  right after those copied, at the caret, or where the menu was opened.
- Every lane of the piano roll folds to a thin line that still reads, and so do its keys
  and its ruler. The score folds to a line of tablature over the notes, and the piano
  roll to a map of the song. Ctrl+Shift and the wheel change the height of the rows.
- The piano roll stays smooth in a song of many tracks: the notes of the others are not
  drawn again as the pointer moves, an edit does not time the whole song to look for its
  chords, and with all of it in view what has no room is not worked out.
- A line under the piano roll says what the mouse and the keys do on what is under the
  pointer, and a guide goes through it a step at a time.
- Settings shows what each option does: the one you point at is drawn and explained at
  the right, and a value you point at is drawn as it would be before you choose it. A
  gear on the command bar opens it.
- The search of Settings finds an option by what it is for, in Spanish or English, with
  a letter wrong, and offers the value you name ("sepia"). What you have changed is
  together under Changed, and Reset everything puts it all back.
- The options of the mixer, the timeline, the tuner and the score's symbols are in
  Settings too, and there are new ones: the language, what the program starts with,
  less motion, hearing each note as you write it, the volume of the click, a count-in
  of two measures and the size of the sound's buffer.
- Save is offered as soon as you type in one of the song's fields: with the song saved,
  a title typed and not confirmed left it greyed out and its key did nothing.
- Saving a song for the first time, or with another name, leaves the keyboard in the
  field you were writing in: what you typed next wrote notes in the score.
- Add track is a new window. Pick from families with their drawings, search by any name in
  English or Spanish, by tuning ("drop d") or among every General MIDI sound, and see the
  track as the score will show it, and hear it, before it is added. Set the abbreviation,
  capo, strings, each open string and one or two staves there too. Add several tracks
  without closing it, and take back those just added.
- 27 more instruments, among them the jazz and twelve-string guitars, harpsichord,
  accordion, marimba, harp, oboe, bassoon, soprano and baritone saxophones, harmonica and
  cornet. Any other General MIDI sound, such as a sitar, can be a track too.
- A button on the command bar opens Add track.
- A volume, a pan or a level typed in place gives the keyboard back with its ring, so
  that Space opens it again instead of playing the song, and a band of the equaliser
  taken out with Delete leaves the keyboard on the curve.
- Back in a field you left with Tab or a click, Undo takes back the change in the song,
  not the text alone, which left the song with the other name; and Redo goes where the
  last Undo went.
- What is typed in a field and not confirmed goes into the song before you save it,
  close it, close the window or use the key of any command: a new title was left out of
  the file saved, and was lost without a question as the window closed.
- In Keys and other long lists, Tab pressed as the list opens goes to its first row and
  not to one out of sight.
- A button gets its ring back when the menu or card it opened with the keys closes, and
  Space opens it again instead of starting playback.
- After Enter in a field of the Song panel, Undo takes the change back from the song and
  no longer only from the field's text.
- What is wrong with a tuning typed in Add track scrolls into view.
- The question before a recovery copy is discarded comes whole into view.
- A symbol taken off with the keyboard leaves it in the field that finds symbols, in
  sight.
- The key signature's picker has room for the keys of flats, whose count was cut.
- Space, Enter and Down open the menu Tab reached on the menu bar; Space started
  playback instead.
- The percussion tab's pads keep the usual pieces at hand once a stroke is written, with
  any other the track has.
- Ctrl+Z in the middle of a drag gives it back also when there is nothing to undo, so
  that Redo is not lost.
- A button that goes once pressed with the keys (Remove track, the chat's Remove
  context) leaves the keyboard in its panel: what is typed next no longer edits the
  song.
- The lower panel's own buttons (window, width, Close) stay in view in a narrow window,
  and the wheel moves the rows that only scroll sideways: its tools, the songs' tabs,
  the percussion chips.
- Tab in the symbol palette leaves the symbol it reaches clear of its group's heading
  and of the card at the foot, also when the card grows.
- In a window of middling width, a rig's snapshots take the free room beside its name
  instead of hiding the last ones.
- The thin scroll bars of the lower panel no longer cover the line under the chosen tab,
  nor the chips of the percussion tab and of folded automation.
- A lane of the piano roll hidden with the keys leaves the keyboard in the panel: what
  is typed next no longer edits the song.
- Pressing a measure's number starts playback there, as pressing the measure does.
- The arrows, Page Up and Page Down scroll the keyboard guide.
- A card keeps the keyboard when the button pressed in it goes, as Reset to 100 % of the
  written tempo map does: Escape closes it and typing no longer writes notes.
- Tab from the score scrolls to the "fill with rests" button it reaches.
- A dialog keeps the keyboard when the button pressed in it goes, as Restore and
  Reassign of Keys do: what is typed next no longer writes notes behind it.
- The caret's voice badge stands past the end of its band, no longer on the number of
  the string next to it.
- A barline being dragged goes with its measure, and its width is read beside it.
- Changing song after playing one opens the other where it was left, not at the place
  playback had in the first.
- In a narrow inspector the limiter's loudness and peaks are read whole, each under its
  name.
- A rig renamed while it is heard says its new name, and a template just saved is shown
  in the list.
- Long names of effect settings, channels and rigs can be read whole in the narrow
  inspector and the rig chooser.
- Pasting measures with a note no string can play says which note; pasting an effect
  into a shorter song leaves out the changes past its end.
- A track brought back by undo shows as it did: its view, its tablature rhythm and
  whether it was hidden.
- Escape gives back any drag, the points of a bend or whammy curve, a strum, the pan and
  the volumes included, and an undo in the middle of one no longer loses the redo.
- Tabbing no longer takes the keyboard out of sight in the panels, the console and the
  rig: the view scrolls to what has it.
- The texts of an effect's display no longer run over one another in the console's
  inspector, whose tools scroll with the wheel where they do not fit.
- The Menu key opens the menu of an insert, a fader, a pan or a meter beside it, and not
  at the pointer.
- Escape gives back a drag of the console's faders, pans and sends and of every handle
  of an effect's display.
- The keyboard stays in the Effects and Rig panels as their views, cards and inserts
  change, so that no key meant for them writes in the score.
- The list of notices says a measure's problem whole.
- Tab shows which lane of the lower panel has the keyboard, and the panel scrolls to it.
- The strings and frets written on the notes of the piano roll read whole at its lowest
  rows.
- The A and B of a loop stand beside the measure numbers and no longer over them.
- Choosing another track of a long song shows its page with the caret, and not another
  part of the score.
- The number of the chosen voice reads on the entry bar in the light and sepia themes
  too.
- An audio export shows its progress and its Stop button whichever song is in front, and
  a second one waits its turn to be asked for.
- The list of a picker stays inside the window at its sides, without the tip of its own
  name over it, and the lyrics, volume and symbol cards fit a narrow window.
- In Keys, a combination that belongs to another command can be reassigned from the
  keyboard.
- "Save template" stays in sight at the foot of its dialog, and the scroll bar of the
  mixer's appearance no longer lies over its options.
- Passing through a number such as a repeat's "4 times" or the playback speed's "100 %"
  with Tab, or clicking it and leaving, no longer changes it to the least it can be.
- Dialogs, cards and lists scroll to what the keyboard moves to, so that Tab never lands
  on something out of sight.
- A long list that opens under a still pointer goes on from the choice it had.
- The measure, text, chord, lyrics and symbol cards close with a click on the score.
- Tab goes on to the next control from the fields of several lines.
- Enter and Space press the button that has the keyboard, in the window, the panels and
  the dialogs.
- The key signature shows the right key after changing between major and minor, and the
  automation of the console goes on naming the setting being edited after its first
  point.
- A song left at its top comes back whole when a lower panel was opened meanwhile.
- Tips no longer cover the menus of the console and of an effect's header.
- Moving a console channel left or right steps over hidden channels.
- Effects can be dragged again in the mixing console, to reorder them or to another
  channel, with Ctrl to copy.
- A long preset name is cut inside its button instead of covering the header.
- In the free view, an amplifier left on its B setting stays marked B when you pick
  another block.
- The author of a cabinet's or capture's file can be seen and written again.
- "Save to my rigs…" is available as soon as the rig browser opens.
- The tip of a rig's name or snapshot no longer covers the menu it opens.
- With many snapshots, the one shown and the button that stores another stay in sight,
  and the wheel scrolls the row.
- The menu of one of your own rigs opens by its button, with Style and Gain closed until
  you point at them.
- The free view of the rig opens in about half the time.
- The notes beside a bend's curve and the note you drag on the score are named in the key
  of the measure: in B flat major a semitone over A is B♭, not A♯.
- "All tracks" among the tracks of the command palette shows them all; it did nothing.
- In the free view of the rig, Undo and Redo take back the pedals you moved before they
  reach the song.
- A recovery copy that cannot be read is told as damaged, to be discarded, instead of
  asking to check the folder.
- A rig's dial gives a drag up with Escape.
- A command or knob name too long to fit is shown whole when the pointer rests on it.
- The menu of a vibrato with the whammy bar offers slight and wide, instead of depths
  that did nothing.
- The tip of a copy of measures follows the pointer.
- Fixed an effect's view losing its knobs in a short lower panel, and the names cut
  under the small knobs.
- Fixed the rig's notices being unreadable in the light and sepia themes.
- Fixed an effect card's power button acting on another effect after one was removed or
  moved.
- Fixed a second percentage box appearing after typing a track's volume and pressing
  Enter.
- Fixed the scale names of the volume, pan, effect and dynamics lanes standing below
  their values.
- Fixed graph numbers, handles and texts of effect views not following changes to the
  effect.
- Made the numbers around effect graphs readable in every theme.
- Fixed the reverb's legend running over the meters in a narrow window in Spanish.
- Fixed the bar at the top staying a little too tall when a song opened just as the
  window changed its width.
- Fixed the text under the compressor's curve being cut in a small window.
- Fixed "Not timed yet" being cut on the rig's cards.
- Fixed knob names such as "Profundidad" being cut.
- Fixed Undo calling a rig snapshot "escena" in Spanish.
- Fixed the handles of the compressor, reverb and transient graphs showing English
  initials in Spanish.
- Fixed a screen reader hearing "Q Q" for an equaliser band.
- Fixed hovering a track's volume showing the help for resetting a peak instead of the
  volume's.
- Fixed the arrow that hides the lower panel covering a fret number and the piano roll's
  scroll bar.
- Fixed many effect and amplifier knob names showing in English in Spanish.
- Fixed "Ganancia automática" and other switch and knob names being cut in an effect's
  view.
- Fixed effect and pedal names cut short with no way to read them in the effect strip
  and the rig board.
- Arrange an amp, cabinet and pedals freely in the Rig tab. Turn the knobs on
  the blocks, click a cable to insert an effect and use DI to hear the instrument
  on its own. The catalog offers circuit presets, NAM file selection and the
  built-in cabinets.

- Select a mixer track to see its part at the current measure. Use R to open
  effects beside that track, Escape to fold them and the arrow keys to move
  between tracks. Double-click the pan field to centre it.

- Tune by ear with a reference tone, lock an open string or let the tuner
  follow the microphone. Right-click the meter, strings or headstock to
  change their appearance. Editing a target note leaves the score intact.

- With repeats, the song timeline numbers sections and loop handles as the score does, and an A-B loop
  that goes back over a repeat is saved with every measure it plays.
- Open Song and Track independently from View or their rail buttons. Song keeps Ctrl+I.

- Use the same mix controls in Track and Tracks. Open the selected track's effects from either panel.
- Read a score as one continuous page from its first line: the title, the artist and the authors
  share a line on screen. Printed pages keep their heading.
- Find any symbol in the panel at the left (/) by its name, its sign or what it does. Each is drawn
  as the score writes it, says what it does, and says why it cannot go on a note or what it
  would replace.
- Rest the pointer on a symbol of the panel to see its key: those of chords, text, lyrics,
  measures and line breaks too, as you chose them.
- See the symbols on cards, in a list or all at a glance, those of your instrument alone. Pin
  the ones you use, and close the panel down to a strip with them.
- Draw a bend or a whammy bar dive as a curve over the note.
- See a chord's strum or arpeggio beside its numbers. Drag how long it takes and whether it
  starts or ends on the beat.
- Read crowded marks one by one: none is written over another, the accents of two voices go
  outside the staff, and the notes of a chord hammered on together share one arc.
- Rest the pointer on a symbol to see it on the score, in colour, before putting it on.
- Listen to a symbol before putting it on, and to a bend or a strum as you draw it.
- Write fades and volume swells, sforzandos, rasgueados, golpes, pick scrapes, left-hand taps and
  vibratos with the bar; pizzicato and arco for bowed strings; buzz rolls, drags and the hand of
  each stroke for drums. Guitar Pro and MusicXML files bring theirs.
- Choose how each guitar symbol is drawn and its colour in Settings > Score > Symbols: pictures
  of each drawing, eight palettes and your own. Exported PDFs take the same.
- Right-click a guitar symbol, or press the menu key on its note, to change it on that note,
  take it off, or choose how every one of its kind looks.
- Click a guitar note to get its techniques in a bar beside it, and drag its bend, vibrato or
  palm mute to change how far they go. View > Techniques beside the note turns it off.
- See each note light up while it sounds.
- Read every measure's number in a row of its own over the system, and drag along it to select
  measures.
- See the note a bend reaches when a guitar shows standard notation alone.
- Read pages vertically or horizontally and choose the printed orientation in Layout settings.
- Find the written tempo map in Edit and distinguish playback speed and loop actions.
- Review import changes, retry audio input and choose Save as after a failed save.
- Click under the staff to write the low notes of a guitar down to drop D. A click
  stopped short of the open sixth string.
- The timeline and the piano roll no longer stay past the end of a shorter song, showing
  nothing until they were scrolled.
- A pan is written one way everywhere: 30 L.
- Settings opened for the first time shows all its choices at their full width.
- Escape in a field gives up what was half typed instead of writing it.
- Pasted lyric lines that did not fit stay when you look at another track.
- With several notes chosen, the symbols panel lights what all of them have. It lit what the
  first one had.
- The pictures in Settings no longer stay empty for seconds when it is opened just after a
  song.
- Changing only the transition or the beat unit in the tempo map keeps the tempo's decimals.
- The command palette lists every track when two have the same name.
- A number typed in a box, such as the tempo's, is kept when you click elsewhere, save or go
  to another song. It was lost.
- Rename the track, in the Track menu, takes the keyboard to the name also when the Track
  panel was closed. What was typed went into the score.
- With several tracks in sight, Mute, Solo and Remove in the Track menu act on the caret's
  track. They did nothing.
- The command palette takes a panel to the left, the right, the bottom or a window of its
  own again.
- With Guitar Pro's keys, Alt+T writes a text again instead of opening the Track menu, which
  is now Alt+K.
- The lyrics sheet offers how words are split in a narrow window too, and undoing pasted
  lyrics takes the lines that did not fit off it.
- The notice that offers to undo goes when you change to another song, and the count-in
  picker follows the song shown.
- A panel in a window of its own is empty while no song is open, as its edge is. What was
  typed there went nowhere.
- Resetting every setting also resets those that another setting kept from being changed.
- Left and Right go from the ends of a row of choices of a menu to the menu beside it.
- Over the ruler of the piano roll, and the line of tablature over it, a sideways wheel and
  Shift with the wheel scroll the time, as over the notes.
- The tab of the instrument keeps its width from one track to another, and goes back to it
  when the size of the interface changes.

### Command line

- `--sfz percussion=FILE` plays the percussion tracks through an SFZ drum kit.
- `meters`, `trainer` and `rigs` hear each instrument as loud as it plays;
  they measured it as it was recorded.
- `pitch E4 string 0` is refused, as any string the instrument does not have.
- `instruments` lists 27 more, and tells that `midi-0` to `midi-127` name any General MIDI
  sound: `add-track midi-104` adds a sitar.
- A harmonic written `hm=natural` or `hm=artificial`, without its fret, sounds as the
  harmonic step's instead of as a plain note.
- `sequence --events` and `render-audio --events` say the string of each event of a track
  that sounds one key on two strings at once.
- `move-voice` onto a voice that has notes fails with `refused: voice-taken`, in `edit`,
  in the tool server and in the chat, instead of answering that all went well.
- `render --issues` also finds rests, dots, signatures, repeats, endings, tempos,
  sections, names and numbers drawn over something else, as the status bar does.
- new refuses --measures, --time, --key and --tempo with --template instead of ignoring
  them.
- render, render-audio, render-tone, rig-save and preset-save no longer replace a file
  unless --force is given, and no command writes over the song it reads.
- `read` writes a tempo with the decimals it has, and `tempo` and `tempo-from` take
  them.
- `ghostnote-cli effects` numbers the measure of a send change from 0, like the rest of
  its lines.
- `render-audio` and `play` say when a track plays the nearest sound, or when its
  instrument or some of its samples did not open; `sfz` lists the plain, tap, slap and
  pop controls too.
- On pitched tracks, `write` and `find` read "d4" or "d5" as the note D, not as a drum
  key.
- `ghostnote-cli --json` no longer writes invalid JSON for files whose names are not
  UTF-8.
- An edit step with extra words (such as "remove-track 1 2") is now refused and names
  the word, instead of ignoring it.
- Command-line options and edit steps no longer accept "nan" or "inf" as numbers (they
  passed the range checks and gave silence or a frequency with no value).
- `edit --changes` and the chat answer a change of colour, sends, effects,
  rigs or a bus, which they answered as nothing, and name what changed in
  each track.
- `new`, `import`, `edit` and `mcp` refuse to save a song under another format's
  extension, such as `song.musicxml` or `song.mid`. They wrote a `.ghost` file with that
  name, which then failed to open.
- `rigs` writes an infinite ratio and a choice named in a snapshot or a lane as `inf` and
  the choice's name, not as null and 0; `preset-save` takes `track:0`, `delay-repeats`
  refuses a measure the song does not have, and `chord --shape` says which tunings there
  are.
- The recipe of `app-commands` that duplicates the last measure works past the second
  one.

### Chat

- Before the chat reads the file of an effect or chain preset, it asks, as for any other
  file.
- An edit that changes many measures always says what it was called and what it changed,
  however long the answer.
- Undoing a reply that edited notes and removed a track brings the track back as it was
  shown.
- Tab, Shift+Tab and Escape take the keyboard out of the message.
- Open Chat from the right rail to ask about a passage or edit the score
  in words. Choose a service and preview the context before sending.
  Mention a measure range with `@m12-16`, a track or a section.
- Review requests in the panel. Undo a turn while it is the latest edit.
  The score highlights changed measures until the next edit or Escape.
  Conversation history stays in the application's data folder.
- Share score tools with another local program from Chat settings, or run
  `ghostnote-cli mcp --in song.ghost` to work on a file in memory.

### Files

- A MIDI performance recorded without a click is written on the beat it was played on,
  with its own tempo, and no longer as a shower of short rests, dots and triplets.
- On Linux and macOS in a language that writes decimals with a comma, the knobs of a Guitar
  Pro file's amps and pedals, and the tempos of a MusicXML file, keep their decimals.
- A shaker, a surdo and the other small percussion come back from a MIDI file as
  themselves, and read right from Guitar Pro 3 to 5. Exporting to MIDI says what it leaves
  out of a drum kit.
- A text tab's "x 4" and "4 times" after a bar line repeat the passage, as "x4" does; a
  half-open hi-hat stays one through a MusicXML file.
- A piano on one staff comes back from MusicXML as a keyboard, with its pedal and
  fingerings.
- A guitar or bass written in the alto or tenor clef keeps its octave through MusicXML;
  it came back drawn an octave lower.
- The Spanish window says in Spanish what an import or an export lost.
- A MIDI file with a channel for each string keeps the changes of volume, pan, reverb
  and sound made before a string first sounds, instead of starting the song with them.
- The question before removing or replacing a template shows its buttons whole.
- Exporting a wah mark on a hi-hat to MusicXML no longer opens or closes the hi-hat; the
  mark is dropped and said so.
- Importing MusicXML says when quarter tones are rounded to semitones.
- Empty measures at the end of a MIDI file that Ghostnote wrote are kept on import.
- The sustain pedal of a MusicXML or MIDI file comes up where the file lifts it, not at
  the end of the longest note under it; the import says when it had to move it and that
  is heard. MusicXML also keeps a pedal held in a second voice.
- A unison on two strings keeps its length through a MIDI file.
- The two crashes of a Guitar Pro 6 song are each written as the one they sound; they
  changed places in the kit's lanes and through MusicXML. Its two highest toms sound as
  in Guitar Pro.
- A MIDI file with very many overlapping notes of one key opens in time that grows with
  its size, and long runs of measure repeats export faster.
- Text tablature indented with tabs or with no-break spaces is read as with spaces.
- A string of a text tablature written with capital marks, or with a repeat count or
  words after its last bar line, is no longer dropped as text.
- A text tablature's bend target in brackets, 7b(9), is read.
- SVG and PDF files are written whole or not at all.
- MusicXML import reads the open, half-open and closed marks of a hi-hat.
- MusicXML keeps the hand that strikes and pizzicato and arco on any instrument, and
  says when velocities relative to the dynamics are written as fixed ones.
- MusicXML keeps the short names of the tracks. Exporting to it or to MIDI says that
  track icons, colours and the attached recording are left out; MIDI also says that
  short names and stickings are.
- Text tablature: "| x4" and "|x4" after the last bar line now repeat the passage four
  times.
- Adding a track or measures past what a song can hold (128 tracks; 100,000 measures;
  500,000 over all its staves) is refused when you do it, and a song that could not be
  opened again is no longer written over one that can.
- Exporting to MusicXML or MIDI now says that the guitar rig was left out.
- A note with both vibrato and a trill keeps the vibrato when a MusicXML file is opened.
- MusicXML export writes a drum stroke where the score draws it: a rimshot or a
  half-open hi-hat keeps its diamond, and a splash, china, conga or cowbell tip is no
  longer put on the middle line. A drum note with no key reads back through the same
  table.
- The cowbell tips are drawn, and clicked, where their cowbell is; a closed or pedal
  hi-hat now stops a ringing open one on the built-in sounds, and a new open hi-hat
  does on a SoundFont.
- A file whose drum name is cut inside an accented letter imports into a song
  that saves, and an instrument name repaired on import keeps the short name.
- MusicXML export puts a triplet of mixed values (eighth, eighth, sixteenth,
  sixteenth) under one bracket, as the score does, instead of a second bracket
  over a lone sixteenth.
- Personal tunings or a chord library whose file cannot be read are no longer
  saved over with an empty list: you are told, and the next change you save
  keeps the damaged file beside the new one as `<name>.unreadable`.
- Personal tunings, chords and song templates follow the same rules: an entry
  that cannot be read is left out and named while the others load, and the
  file is kept aside before the next save; a template file or rig index that
  cannot be read is kept aside too rather than written over. Their files are
  read with a size limit and written to the disk before they replace the old
  ones, and carry `formatVersion`. A copy is called "(Copy)" everywhere.
- `ghostnote-cli templates --library FOLDER` lists the personal song templates
  of a folder as the app keeps them, instead of the built-in ones, and names
  the files it could not take; `new --template ID --library FOLDER` creates a
  song from one of them.
- `ghostnote-cli chord --library FILE` lists a chord library file as the app
  keeps it: its personal chords, favourite built-ins and the entries it could
  not take, with `--json`.
- A save waits up to two seconds, on Windows, for a file that something else
  holds open for a moment (a virus scanner, an indexer, a sync client) instead
  of failing with "Access is denied"; a read-only file or a folder that may
  not be written still fails at once, and the old file is left whole.
- Opens Guitar Pro 3, 4, 5, 6 (`.gpx`) and 7-8 (`.gp`) files, MusicXML
  (`.musicxml`, `.xml`, `.mxl`), MIDI and its own `.ghost` files, and says
  what an import approximated or left out. Every format's tempo changes are
  read by one rule: a tempo outside 10 to 999 bpm is brought to the nearest
  one and said, where Guitar Pro and MusicXML dropped it and MIDI said
  nothing.
- Reads text tablature (`.txt`), as most tabs on the web are written: the
  staves among the prose, their tuning and capo, bar lines and repeats,
  hammer-ons, pull-offs, bends, slides, vibrato, dead notes, harmonics, palm
  mutes and tapping, chord names, and the rhythm from a rhythm line or
  guessed from the spacing, saying what it guessed. Lyrics under the staves,
  triplets shown by the spacing, the time signature a rhythm line adds up to,
  pre-bends written `(7)b9`, hammer-ons, slides and bends written against a
  bar line, and a guitar and a bass typed as one run of lines are read too.
  Edit ▸ Paste tablature opens text tablature copied from anywhere as a song
  of its own, and the Open dialog lists text tablature on a line of its own.
  Reading options, beside what was guessed, set the tuning, the time
  signature and the columns a beat takes, and read the song again as one
  undo step; `ghostnote-cli import` takes them too.
- Saves `.ghost` files and exports MusicXML, MIDI and PDF, saying what a format
  leaves out. A save never leaves half a file, even when two windows or two
  command lines save the same file at once: they take turns. The MusicXML
  export says when it leaves out effects and sends, as the MIDI export does.
- Exports MIDI as it sounds, for a DAW (File ▸ Export as MIDI, as it sounds…;
  `ghostnote-cli export --as-it-sounds`): the notes playback plays, with let
  ring, staccato and tenuto in their lengths, tremolo picking, trills,
  mordents, turns and strums as the notes they make, accents, ghost notes,
  hairpins and each note's own velocity in the velocities, and each note's own
  played start and length. The export as written, the one that reads back as
  the score, is unchanged. With a channel a string (File ▸ Export as MIDI, as
  it sounds, a channel a string…; `--as-it-sounds --string-channels`) each
  string's bends, slides, vibrato and whammy bar are its channel's pitch bend,
  with a range as wide as the song needs, and a hammer-on, a pull-off or a
  legato slide has no new attack. Palm mutes, dead notes, harmonics, tapping,
  slap and pop are written as the keyswitches and controllers of the SFZ
  library a track plays through (`--sfz`; in the app, the instruments chosen),
  each before its note and the notes after it back to plain, or, for a track
  with no such library, as General MIDI's muted guitar, guitar harmonics and
  slap bass programs; what neither carries is in the warnings, counted.
- Reads and writes per-note velocities in MIDI (`ADR-0045`), MusicXML
  (`<note dynamics="...">`), and the CLI compact notation (`/vel=`, `ADR-0231`),
  and reads per-note `Velocity` from Guitar Pro 7-8 files (`ADR-0277`).
- Reads and writes per-note played start offsets and sounding lengths in MIDI
  (`ADR-0374`) and MusicXML (`<note attack="..." release="...">`), keeping
  written notation on the snapped grid while preserving micro-timing and lengths
  on both single-channel and per-string tracks.
- Keeps a copy of unsaved changes and offers it back after a crash.
- A save, an export, a sound or an audio device that fails unexpectedly says
  so and leaves the app ready to try again, instead of waiting for ever.
- A file that cannot be read says why in the same words whatever its format,
  and a name in any alphabet no longer breaks the message on Windows.
- SFZ instruments, recordings, audio exports and music fonts named in any
  alphabet load and save on Windows too, and a failure names them as they
  are.
- Fixed the strums of `.gp3` and `.gp4` files, which came in upside down.
- MusicXML: a transposition written after the first note no longer moves the notes before
  it; the notes of a chord written over two staves stay with their chord; let-ring ties
  are read; seven-string, eight-string and baritone guitars no longer come in with a
  bass clef.
- MusicXML exports join hammer-ons, pull-offs and slides to the grace notes beside them,
  and write the octave lines of every voice.
- A text tablature that names another tuning, such as "D Standard" or "Drop Db", is read
  in it or says that it was not, instead of being read as E standard in silence.
- A MIDI file whose programs and volumes are in a track of their own plays with them, and
  makes no empty tracks for them.
- Exporting two drum tracks with different kits, volumes or pans to MIDI says that they
  share one channel.
- An SVG of a song whose title holds a control character opens in other programs.
- A song template keeps the cabinets that come with Ghostnote, the icon and the short name
  of each track, and saves also when its first measure loses a tempo change.
- A new preset is never saved over one whose name differs only in the case of a letter,
  accented ones included.
- Strums and arpeggios of Guitar Pro 6 to 8 files last as long as in the same song from
  Guitar Pro 5.
- MIDI files whose notes end a little early keep their quintuplets, septuplets and 64ths.
- MusicXML with notation and tablature keeps the string and fret of grace notes, and the
  marks written only on the tablature.
- In a MIDI file with a channel a string, a grace note no longer dives with its beat's
  whammy bar.
- A template keeps how a track is played: its playing style and its varied notes.
- A Guitar Pro backing track runs on through the repeats, with its pins for each time a
  measure is played and those inside a measure. The import attaches the recording the file
  links to, not another of its name, and says when the backing track's solo is lost.
- Exporting MIDI puts the lyrics of a measure that is too full on their beats.
- The notes of a MIDI guitar or bass have strings and frets, so that the tablature that
  shows them can edit them. A part with notes under the usual tuning, such as a drop D's or
  a seven-string's, is read in one that holds them; they were missing from its tablature.

### Notation

- A rest that every voice of a staff has at once is written once, in the middle: hands and
  feet of a drum part no longer show it twice.
- With all the voices shown, View ▸ A colour for each voice can be turned off: everything
  is then in the ink of the notes, as on paper.
- A tie that continues no note, as after a measure left short, is drawn as it is played: a
  note struck, with its fret number and no arc. One that continues what a measure repeat
  plays shows its arc on the staff too.
- Laying out the score is faster, most of all on processors with many cores.
- On standard notation the caret's frame reaches the notes written over and under the
  staff.
- A fermata, a trill or a turn stands clear of a slur that goes on into the next
  measure.
- A breath mark or a caesura comes after the notes and dots of every voice, and a slide
  starts after a dot another voice moved.
- The small note a bend goes to keeps clear of the notes, dots and parentheses of
  another voice.
- The dots, parentheses, fingerings and grace notes of one voice keep off the notes of
  another that starts with it.
- A line's measure number goes over a palm mute, a jump or any other mark that starts
  where it does.
- The parentheses of a ghost note go outside the note beside it, and a drum's crosses no
  longer run into the round noteheads next to them.
- Notes of two voices whose stems point the same way (the first and the third, or the
  second and the fourth) stand beside one another instead of one over the other, and the
  accidentals of three voices keep apart.
- With several notes chosen, the symbols panel offers every symbol that one of them can
  have.
- A section's name wider than a short system is no longer cut while the page holds it.
- A long list of endings over a short measure is written "1.–5." instead of running into
  its bracket's end.
- A trill on a long note is no longer reported as a layout problem, a note stands clear
  of the one above when its sharp is in the chord too, a section name wider than the
  page is cut with an ellipsis, and the hand that strikes a drum is drawn as soon as it
  is set.
- A golpe on a rest is drawn.
- Two voices playing F and F sharp together show both notes, each with its accidental.
- The rest of one voice no longer lands on the notes of another.
- Eighths are beamed in 3/8, 5/8, 7/8 and similar meters: 3/8 together, the odd ones
  with a group of three among groups of two.
- The open hi-hat has an "o" over its note; the muted triangle, cuica and surdo a "+".
- Long titles and credits are written smaller or on several lines instead of running off
  the page or over each other.
- In a narrow ending the repeat count goes above the bracket instead of over the ending
  numbers.
- A hairpin over a single short note no longer runs over the next dynamic.
- The two signs of a double segno or coda always stand at the same height.
- The bracket of a tuplet of one note no longer covers its number.
- Vibrato, P.M., let ring and the other marks dim with the notes of their voice.
- The key and time signatures of a system line up over all its staves.
- Standard notation, tablature or both, chosen for each track in its panel
  or for every track in the View menu, on pages or as one continuous view,
  for fretted instruments in any tuning and capo, drums on a percussion staff,
  and single-staff instruments, up to four voices per staff.
- Tablature shown alone writes accents, staccato, tenuto, marcato and breath
  marks. A tied note has its tie, and only a ghost note is in parentheses.
- Tablature draws the vibrato on its string, bends that rise as far as the
  string is bent, a solid bar over palm mutes and a line that opens over notes
  that ring. Marks that do not meet share a height, so staves sit closer.
- A mordent or a turn on tablature names the frets it goes to. With standard
  notation over it, tablature writes just the frets of trills, mordents and turns.
- Personal tuning preset library (`personal_tuning.hpp`), versioned atomic JSON
  storage (`personal_tuning_io.hpp`) and app model (`PersonalTuningsModel`)
  keeping built-ins read-only behind editable copies, open strings separate
  from capo, replacement confirmation, persistence and Add-track lookup.
- Time and key signatures, clefs, tempo changes and gradual tempos, triplet
  feel, repeats, alternate endings, signs and jumps, sections, measure repeats.
- Right-click the song timeline to choose Waveform, Dynamics, Sections or
  Measures and switch compact display on or off.
- Reorder and hide groups of entry tools. The dynamic selector shows the
  level in the current voice and changes that voice alone.
- Click the tempo readout to resize and zoom the written tempo map. Add points
  directly on the graph, drag to edit, seek on the measure ruler and use the
  point list for precise BPM, beat unit and gradual transitions. The main
  playback button and Space work while the map is open.
- Single-voice rest completion (`voice_gap_fill.hpp`, `VoiceGapFillModel`) on
  gap markers and opt-in Write advance, previewing added rests and optional
  trailing-measure append as one undo step without altering other voices or
  plain navigation.
- Effects of strings (bends, slides, hammer-ons and pull-offs, palm mutes,
  harmonics, vibrato, whammy bar, tapping, slap and pop), articulations,
  dynamics and hairpins, slurs, ties, grace notes, fermatas, trills, mordents
  and turns, octave lines, the sustain pedal, breath marks, fingerings, chord
  symbols with diagrams, texts and lyrics.
- End-of-song Write extension (`song_extend.hpp`, `SongExtendModel`) with opt-in
  advance preference, provisional "Add measure" target, single-measure
  continuation inheriting meter/key/tempo without repeats or section labels,
  and guards for held keys, Select mode, playback, empty bars and dismissal.
- `SongTemplate` in core (`song_template.hpp`, `ADR-0439`), separating
  versioned template metadata and view hints (ensemble, score setup, structure,
  optional sound and music) from document identity and dangling references.
- Eleven built-in song templates (`song_templates.hpp`, `SongTemplateChooser`,
  `ghostnote-cli templates` and `new --template`) covering blank score, solo
  and classical guitar, guitar and voice, bass, piano, guitar duo, rock band,
  metal band, jazz trio and string quartet with ensemble and section previews.
- Chord description and harmony vocabulary in core (`chord_description.hpp`),
  describing root spelling, quality, sevenths, added tones, extensions,
  alterations, omissions, doubled tones, slash bass and inversions with
  required vs optional tones, while keeping unparsed chord names verbatim in
  `.ghost` files, plus target-measure instrument resolution
  (`chord_instrument.hpp`, `ghostnote-cli chord --song`).
- Chord name finder, structured chord builder and explorer session
  (`chord_builder.hpp`, `ChordExplorerModel`) supporting aliases, accidentals,
  spoken queries, explicit partial/unsupported/invalid-root diagnostics with
  suggestions, equivalent structured controls, constituent notes/intervals and
  free-text symbol preservation on unresolved queries.
- Chord fingering validation in core (`chord_fingering.hpp`) and
  `ghostnote-cli fingering`, proving finger/barre assignments, checking hand
  limits, recomputing sounding pitches and rejecting obstructed open strings
  and reserved strings.
- Batch measure insertion (`measure_batch.hpp`, `MeasureBatchModel`) with
  before/after placement, final-measure duplication and physical selection
  repeats across all tracks, tempo/tuning changes and shifted named loops in one
  undo step, rejecting overflow before allocation.
- Playable chord shape filter presets, neck clipping, pre-search validation
  and active-restriction summaries in core (`chord_filters.hpp`) and
  `ghostnote-cli chord-filters`.
- Individual open-string tuning editor (`open_string_editor.hpp`,
  `OpenStringEditorModel`) with numbered physical rows, note/accidental/octave
  and semitone controls, keyboard row navigation, string audition, staged
  Apply/Cancel, and all-or-nothing validated paste across lowest-first and
  highest-first string orders.
- Chord identification in core (`chord_identify.hpp`) and
  `ghostnote-cli chord --identify`, reading sounding notes, ties and
  passages while preserving bass and written spellings and flagging ambiguity
  plus missing, extra and doubled tones.
- Reverse chord search from fretboard shapes and keyboard keys in core
  (`chord_reverse.hpp`) and `ghostnote-cli chord --shape` / `--keys`,
  supporting tunings, capos, high frets, bass, silence and non-exact pitch
  sets while preserving the entered shape.
- Bounded, deduplicated chord-shape search (`chord_search.hpp`) and
  `ghostnote-cli chord --search`, pruning impossible subtrees by missing tones,
  bass, span and string count, assigning consistent fingerings, paging cleanly
  without repeats, and capping work (`maxVisitedNodes = 250000`), retained
  candidates (`maxRetainedCandidates = 2048`) and LRU cache memory (`4 MiB`).
- Ranked multi-position chord browser (`chord_browser.hpp`,
  `ChordPositionsModel`) showing fingered diagrams (string numbers, muted/open
  strings, fingers, barres, base fret, sounding notes, difficulty), paged
  results, synchronised staff/tablature/fretboard/keyboard previews, track-sound
  audition and obsolete-search cancellation.
- Playability and passage-movement ranking for valid chord shapes
  (`chord_rank.hpp`) and `ghostnote-cli chord --search --rank`, weighing span,
  fingers, barres, skipped strings, open strings, neck position and ADR-0196
  hand shifts from neighbouring shapes with deterministic tie-breaks and
  first-choice explanations.
- Explicit chord symbol and symbol-with-diagram insertion (`chord_insert.hpp`,
  `CaretEditor`) with preview, deliberate replacement of existing labels,
  preserved spellings, muted strings and base frets, leaving notes and audio
  events unchanged.
- Checked chord writing as sounding notes with optional symbols or diagrams
  (`chord_write.hpp`), enforcing measure capacity, voice and held-note
  string collisions and target revalidation across guitar, bass and pitched
  staves while preserving unrelated beat metadata.
- Strum and arpeggio performance modes in chord note writing (`chord_write.hpp`,
  `ChordPerformanceMode`), previewing note order, step values and total span
  and applying down/up strums or single-undo multi-note arpeggio patterns with
  duration, overflow and mid-pattern collision checks.
- Favourite chords and personal chord libraries across core (`chord_library.hpp`),
  versioned atomic JSON storage (`chord_library_io.hpp`) and the app model
  (`chord_library_model.hpp`), keeping starter presets read-only behind editable
  duplicates and distinguishing physical-shape preservation from sounding-harmony
  recall across tunings and instruments.
- Passage-to-section builder (`section_passage.hpp`, `SectionPassageModel`) that
  anchors section naming at the first selected measure, previews effective
  section bounds and interior section boundaries, asks before overwriting an
  existing section name, and shares canonical spans across navigation and views.
- Fixed a tie across a change of clef or an octave line, which was not drawn although the
  note was held.
- "let ring" is no longer written over itself when every other note rings.
- Slurs go round the numbers and brackets of tuplets.
- Under tablature, the dot of a dotted eighth stands clear of its flag, only the rests of
  the voice whose rhythm is shown are drawn, and a fermata over a measure of rests shows.
- A snapshot's name over the staff is right at once after an earlier rig change is
  edited.

### Playing

- The palm of the picking hand stops the open strings of a sampled guitar, and the chord they
  are in, all at once before a rest; a finger leaves a fretted note. Every note ended as if a
  finger left it.
- A palm mute can have only part of the palm on, 75, 50 or 25 %, or open or close little by
  little over the notes chosen. The score says how much, "P.M. 70 %", and controller 21
  carries it in MIDI files. It is heard in the sampled guitars that say what the palm takes
  from their strings.
- The samples of an instrument recorded at 16 bits take half the memory, and sound the same.
  One in stereo may be twice as large before it plays in the middle.
- Two instruments of one library, as a guitar with a pick and with the fingers, keep the
  samples they both play in memory once, and changing from one to the other is quick.
- An instrument of thousands of samples opens in about half the time.
- Sampled instruments take a fraction of the processor they took, and sound the same.
- Every instrument starts as loud as the next, whatever its SoundFont or library was
  recorded at: a distorted guitar no longer buries the drums and the bass, and the piano,
  the acoustic guitar and the small percussion are heard. The faders do what they did.
- The same note on two strings of a guitar or a bass sounds on both: each is struck,
  bent, joined and let go on its own, when one of them played for the two before.
- A note held over the end of a loop no longer changes how a sampled instrument plays
  the first notes of the next pass.
- A lane of the lower panel shows at once what was automated in the console while it was
  hidden.
- The console keeps its automation lane, side racks, hidden channels and channel order
  with the song, also after another tab, another song or a track that comes or goes.
- Writing automation again over a passage leaves nothing of the pass before in it, and
  letting go of a fader after the song stops no longer moves the whole track.
- A chain preset neither keeps nor replaces the fader of the Reverb and Delay returns.
- A/B, a chain switched off, the solos to recall and a rig's look stay with their track
  when another is added, moved or removed.
- Undoing the measures playback had stopped in leaves it at the last one there is, and
  the measure shown is one of the song's.
- Switching a chain back on after visiting another tab leaves the effects that were off
  still off.
- A return's fader keeps its level when effects are added after it, and the chain's FX
  button no longer turns that level off.
- The end of a song is no longer cut when a measure before a short last one holds too
  many notes.
- Choosing the same SFZ instrument again for the guitars and the basses keeps it in
  memory once.
- Exporting audio right after opening a song waits for its Guitar Pro sounds instead of
  using the built-in synthesizer.
- Switching between two songs with large Guitar Pro sounds no longer leaves the second
  one on other sounds.
- An undo or a redo while a knob, fader or handle is held gives the drag up instead of
  keeping it and losing the redo.
- Dragging a console fader, pan or send is one undo step even with keys pressed
  meanwhile, an undo during the drag drops it, and a double click goes to the default
  without an extra step.
- After typing a level under a console fader, the keyboard stays on that fader and undo
  works; a double click on the level selects the whole number.
- The free rig view keeps the pedals where you put them while its panel is closed, and
  the names under a pedal's knobs can be read and told apart.
- The tags of the factory presets are shown in the interface's language and found by
  either word.
- An SFZ instrument can have samples of its own for down strokes, up strokes and fingers:
  the score's are played, and where it writes none they go by turns. `amp_random`,
  `pitch_random` and `offset_random` are played, so two takes of a note differ.
- A new note on a string of a sampled guitar or bass ends what the string still sounds of
  the one before, also after a slide or a hammer-on, however slowly its library lets it go.
- An SFZ instrument can let a note go in two paces, fast and then slowly, with
  `ampeg_release_tail` and `ampeg_release_tail_time`, as a string does under the finger.
- The noise of the finger that leaves a string is not played under a ghost note on it.
- The whammy bar sounds more like one: it sets off and stops little by little, the string dies at its own
  pace and, with samples that say where their pickup resonates, its colour stays. Samples may add the
  string on the frets and the springs of the bridge.
- Smart articulations: the bar takes each string of a chord as far as it gives, and shakes a long chord or
  harmonic on a guitar whose part uses it.
- Hammer-ons and pull-offs with samples of their own go on in step with the note before.
- With `drag_follow`, an SFZ instrument's slide goes on as loud as its string is by then,
  fret after fret. One with slides into a note recorded with the fingers plays them.
- An SFZ instrument with the finger's own noise on each fret (`DragUp`, `DragDown` with
  `trigger=release`) slides to a note struck again on the string that rings, and in a slide
  to one that is not, each sample goes on in step with the wave of the one before.
- A slide off a note that an SFZ instrument has in one sample no longer rings on under the next
  note when that is on another string.
- An SFZ instrument recorded in stereo is heard in stereo, as a drum kit's drums where
  they stand. One too large for the memory with both sides plays in the middle, as before.
- An SFZ drum kit can play the drums: choose it in the Soundbank menu, in Settings or
  with `--drum-sfz`. Each stroke plays the kit's own sample for it, or its General MIDI key.
- An SFZ piano recorded with the sustain pedal down plays those samples under the pedal
  marks of the score. One without them sounds as before.
  The Track panel names the kit and offers Vary repeated notes, which shuffles the kit's
  takes so that none comes twice running.
- The piano roll of a drum track that plays an SFZ kit has a row for everything the kit
  has: the edge and the bell of a hi-hat, the bell of a crash. The score writes the stroke,
  and MIDI files keep the key both ways.
- Each hi-hat can say how far open it is. The piano roll draws it in a lane of its own,
  Hi-hat opening: drag one, or draw across several. The score's sign follows, closed,
  half-open or open, a kit recorded at several openings plays the nearest, and MIDI files
  keep it as controller 4, the one electronic kits send.
- A hi-hat can close or open while it rings, from its menu in that lane. A kit recorded at
  several openings goes from one to the next, and MIDI files keep the way.
- Doubled track, in the panel of a sampled one: two guitars that play the same part, one
  to each side, sound as two, for this one plays other takes. Without it they are one
  guitar in the middle.
- Stereo, in the panel of a track that has two sides, turns it to mono: a kit, a piano or a
  guitar through a stereo effect is then heard as one, where its pan puts it.
- A roll, a tremolo or a trill under a hairpin grows or fades stroke by stroke. All its
  strokes had the force of the first.
- A drum kit recorded with several groups of microphones keeps every cymbal ringing through
  a dense passage: an SFZ instrument has 128 voices a track, twice as many.
- Human touch, in the panel of a track, plays it as a person would. The beat weighs
  more, lines rise as they climb, a pick crosses the strings one by one, a pianist brings
  out the top note, a drummer's hands take turns and fills grow. No two notes come quite
  alike in time or force, and no two turns of a vibrato either, but a quick run is even.
  The strings of a chord are let go one after another, some notes cut dry and others left
  with care. A string hammered on and on fades until it is picked again, and the pick goes
  lighter inside a quick run.
  Accents and ghost notes stay what they are, and the velocities and times you set do not
  move. Off at first.
- Smart articulations, beside it, chooses what the score leaves open: a hi-hat struck on
  its edge on the beat and with the tip between, rimshots on loud backbeats, a slight
  vibrato on the long notes of a guitar. Off at first.
- An instrument chosen with the Track panel open is named there at once: it kept
  the one before.
- SFZ instruments play the slap, pop and tapping keyswitches they name, as the MIDI
  export already wrote.
- A note tapped with the left hand sounds as a tap with the instruments that record one.
- Fixed a track whose program changes between a stereo and a mono sound turning wholly
  mono.
- Fixed drums a Guitar Pro kit has no recording of being heard on the left instead of in
  the middle.
- Fixed a Guitar Pro bank opened as the sound bank taking the drums from the
  synthesizer.
- An SFZ instrument for the guitars, the basses or the drums reads the samples the song
  plays and leaves the rest on disk: it opens sooner and takes less memory. A note written
  while the song plays comes with its sound. Closing a song lets go the samples only it
  played.
- The status bar tells the sounds being read, and how far they have got, when they take
  long enough to be waited for. The song can be written meanwhile.
- The first Play of a song starts at once: its sounds are made ready while the song is
  looked at.
- A sampled drum kit recorded with several groups of microphones has a fader for each in
  the percussion panel, under Mix: more room, or the close ones alone. They are heard as they
  move, also while the song plays.
- A jump or a loop asked right after another speed or tempo lands on the measure asked
  for.
- An instrument chosen for the guitars and the basses is read once, and one replaced
  while it opens stops being read. The sampled instruments open together may take 2 GiB
  of memory.
- Fixed a mixing console fader, pan or send held while its strip comes to stand for
  another channel changing that channel.
- Double-clicking a console volume fader returns it to 0 dB, and linked tracks are heard
  moving together while one is dragged.
- Fixed Play and Space doing nothing after a song had ended, at many tempos.
- Fixed the measure readout, A-B loops and the count-in taking the measure before when
  playback stood at the start of one.
- Fixed notes sounding at the wrong time, or never stopping, when a measure held more
  than its time signature allows.
- Fixed the playback cursor and starting from a note being off in measures with a
  fermata, a tempo change inside or swing.
- Fixed triplets playing unevenly in measures with swing.
- Fixed playback starting from the first measure after switching back to a song.
- Fixed an extra wedge of shading over the tempo map's line.
- Fixed a fermata on a note past the end of its measure stretching the next measure in
  exported MIDI.
- The song line names the section that is playing on every pass of a repeat, and follows
  a renamed section at once.
- Plays through MuseScore General or any SoundFont, and guitars and basses
  through SFZ instruments, with bends, slides, legato, palm mutes, harmonics
  and strums; overdriven and distortion guitars keep their drive on a clean
  SFZ guitar. A SoundFont plays in stereo: a drum kit's drums and stereo
  samples keep their place.
- A mixer with volume, pan, mute and solo per track; a track's volume and pan
  changing during the song, drawn under it in the song panel and set, made
  gradual or taken away at the caret (Edit > Volume and pan here…).
- The sound of each track, any of the 128 General MIDI programs, changed in
  the song panel or in Sound > Track sound: a clean guitar made overdriven, a
  nylon guitar made a steel-string one.
- A track's sound can change during the song, a clean guitar for the verse
  and an overdriven one for the chorus: notes struck after the change play
  the new sound while those before ring on. Guitar Pro, MIDI and MusicXML
  files keep theirs. The score names the new sound where it starts; Sound >
  Sound from here sets one at the caret. Every format's volume, pan and sound
  changes are read by one rule: one on the first beat is the track's own, one
  that changes nothing is dropped, and a drum kit says only the sound changes
  it cannot play.
- Mixing effects, so far from `ghostnote-cli` and in saved songs: a chain of
  effects on each track before its fader, a reverb bus and a delay bus that
  every track sends to, and a chain on the master; the first effect is a
  utility (gain, polarity, mono, stereo width). Playback and exports play
  them alike, and an effect that changes nothing costs nothing.
- An edit while the song plays leaves the effects ringing: a reverb's tail
  or a delay's echoes on a track, on the reverb and delay buses or on the
  master go on instead of stopping, as in a guitar rig, whether the edit
  changes a note or adds, takes out or moves another effect; and the
  metronome's clicks already sounding past the master's chain go on.
- An equaliser of up to 24 bands, so far from `ghostnote-cli` and in saved
  songs: bells, low and high shelves, low and high cuts of 12 to 48 dB per
  octave and notches, whose curves keep to their analog shapes up to the top
  of the spectrum instead of narrowing there, moved while playing without
  clicks or zipper noise, with no latency; and a warmth from the saturation,
  off until asked, a little of it gentle, more of it driving the lows.
- Every parameter of an effect can change during the song, at once or
  gradually, as a track's volume and pan do: so far from `ghostnote-cli`
  and in saved songs. Playback and exports hear the changes alike, sample
  for sample.
- A compressor, so far from `ghostnote-cli` and in saved songs: threshold,
  ratio up to infinity (a limiter), attack, release, knee, range, a parallel
  mix and makeup with an estimate of the level it takes off; stereo link, a
  side-chain high-pass, a release that follows the music, and four
  characters of its own (clean, glue, punch, opto); hold, a lookahead and 2x
  oversampling when asked, their latency reported. It reports how much it
  takes off for the meters to come. A colour from the saturation, tube, tape,
  warm or clip, before or after it, its drive following the threshold so that
  raising the threshold trades compression for saturation; and its side
  chain heard on demand, as its detector hears it.
- A saturation, so far from `ghostnote-cli` and in saved songs: tube, tape,
  warm and clip; fuzz, the fuzz pedal's voice; fold, which folds the wave back
  on itself past full scale; and crush, which keeps fewer bits the more it is
  driven, from 16 down to 2; a drive up to 48 dB, which can follow the level
  (louder passages driven harder, or quieter ones); low and high cuts on what
  it bends, the dry left alone; up to three bands, each with its own drive
  and style, split where asked, each soloed or muted; the lows or the highs kept clean, tone,
  mix and output, the level matched by default. It runs at twice the rate
  (four times when asked, and in exports) with filters that keep the folded
  harmonics far down, and a mix of 0 leaves the sound untouched. Overdriven
  and distortion guitars play through the same core, with less aliasing.
- A reverb, so far from `ghostnote-cli` and in saved songs, for the reverb
  bus: room, hall and plate, its space and decay in seconds, a decay of its
  own for the lows and the highs, a pre-delay in milliseconds or in note
  values that follows the song's tempo, brightness, distance, width, low and
  high cuts, modulation and mix. Its tail falls as long as asked, band by
  band, with no ringing; it sleeps once its tail has died away.
- A delay, so far from `ghostnote-cli` and in saved songs, for the delay bus:
  its time in milliseconds or in note values (straight, dotted, triplet) that
  follow the song's tempo, feedback with a low and a high cut in the
  repeats, stereo or ping-pong, width and mix. A tempo change or a new time
  moves the echoes without a click, and they keep their pitch. Its repeats
  can go through a warm or tape character from the saturation, each driven
  once more than the last and never louder, wobble as a worn tape's do
  (wow), and a new time can glide as a tape's does, the echoes' pitch
  bending while it moves. Its echoes can duck while the track plays and
  come back as it stops.
- A transient shaper, so far from `ghostnote-cli` and in saved songs, for any
  track: the attack and the sustain of each sound raised or lowered by up to
  24 dB, from how fast its level rises and falls, so that it does the same
  at any level and needs no threshold. Its speed, how much its sides listen
  as one, an output gain, a mix and a clip at the output are set, and
  all of them can change during the song. It adds no latency, and a steady
  sound keeps its level. Its lows can be left alone below a frequency, only
  the sound above them shaped; its clip is the saturation's, cleaner, never
  beyond full scale, a few samples late while on.
- A limiter, so far from `ghostnote-cli` and in saved songs, for the end of
  the master: gain, a ceiling nothing passes, the peaks between the samples
  (the true peak) included, a release that slows after long limiting, and
  how much it takes off for the meters to come. It looks 5 ms ahead, so it
  never clips, and exports make up for that delay: the file starts with the
  song, the metronome on its beat. Exports with a master compressor's
  lookahead start on time too.
- The utility swaps left and right, and keeps the lows in mono below a
  frequency, so far from `ghostnote-cli` and in saved songs: above it the
  stereo image is untouched and the sum stays flat, and the frequency moves
  during the song without a click.
- Meters, so far from `ghostnote-cli meters`: the loudness (momentary,
  short-term and integrated, as exports measure it), the peak and true peak,
  the stereo correlation, a spectrum in third octaves and how much each
  compressor or limiter takes off, for the master, the reverb and delay
  buses and any track, read while the song plays. Playing costs nothing more
  while no meter reads.
- Multiband dynamics, so far from `ghostnote-cli` and in saved songs, for any
  track, bus or the master: the sound split in two or three bands that add
  up flat when nothing is compressed, each band with its threshold, ratio and
  gain, one attack and release, and one depth that sets how much all of them
  take off. The crossovers, the depth and even the number of bands change
  during the song without a click, and the meters give what each band takes
  off.
- MIDI's reverb send (controller 91) is each track's reverb send, read and
  written, and a song read with sends gets a reverb on the reverb bus. Guitar
  Pro 3 to 5's channel reverb is read the same way. A send moves during the
  song as the volume and pan do: a track's reverb or delay send can change at
  any place, suddenly or gradually, and MIDI's controller 91 moves and Guitar
  Pro's mix tables that move the reverb are kept, played, and written back to
  MIDI as controller 91. What the song cannot hold is told: the chorus,
  phaser and tremolo, Guitar Pro's master equalizer, compressor and reverb,
  and the effects MIDI cannot write.
- A metronome with count-in, an A-B loop, speeds from 25 to 200 %, and a tuner
  that listens to the microphone. The tuner shows at once: the microphone
  opens on a worker, which takes most of a second on some audio interfaces,
  while the panel says it is opening the input.
- `ghostnote-cli render-audio` exports a song as audio: WAV of 16 or 24 bits,
  dithered, or of 32-bit floats; the whole song, some measures or a saved
  loop; the mix or one file per track (stems). It writes the file as it
  renders, so a long song takes no more memory than a short one. Two
  exports to the same file at once never mix: each writes its own temporary
  file, and stopping one leaves the other whole. Stems normalised tell the
  mix's peak and loudness, the level they were scaled to, not the first
  track's. Every export reports its loudness (LUFS) and true peak (dBTP);
  normalised to a loudness, its gain stops where the true peak reaches -1
  dBTP, or the ceiling asked for (`--ceiling`).
- Playback and an exported file agree while a saturation's output or mix changes, and
  after a seek with an auto-wah. A mix that reached or left 0 let a burst through.
- A reverb, delay, chorus or flanger raised from 0 no longer gives back echoes of what
  played long before.
- Fixed the click as an equaliser's warmth, a compressor's colour or a transient shaper's
  clip is turned on while the song plays.
- A drum tried in the kit panel sounds as loud as in the song when the master fader is
  down.
- A folder that cannot be read no longer ends the search for sound libraries: the rest are
  found.
- Listen stops at the end of its passage when a loop is marked. It went round until it was
  stopped by hand.
- Play pressed while the audio device opens no longer starts another song, when you change
  to one meanwhile.
- Setting General sound back to the synthesizer keeps the guitar and bass instruments.
- Two notes in a row with grace notes no longer leave the first one sounding to the end of
  the song.
- A drive or a style that jumps in a saturation or a drive pedal no longer bursts far above
  both sounds, lowering a compressor's or a transient shaper's link no longer makes one
  side jump, and a multiband turned on or off while playing does not click.
- With the speed trainer on, holding an effect's compare button keeps it compared in the
  next pass.
- Removing the looped measures at the end of a song ends the loop.
- Fixed a crash when a rig's capture block with no file, or whose file is missing, is
  switched on or off while it sounds, by hand or in a snapshot.
- Fixed a click at a change between two rigs that delay the sound by different times.
- A recording exported with the song keeps the hit on the downbeat of a repeat.
- A looped passage no longer cuts its effects before the loop's end, nor starts with an echo
  of it.
- An export keeps the cabinet's ring after the notes of its first second.
- Pausing, stopping, the end of the song and the end of an exported range fade the backing
  recording out instead of clicking.
- A note played a little before its bar line (rushed, humanised or recorded so) is heard
  when playback, a loop or an exported range starts at its measure. It was silent. A range
  and a loop no longer end with the early first note of the measure after them.
- Exporting some measures of a track with a rig, a limiter or a saturation no longer ends
  with the first note of the next measure.
- Raising the speed or the tempo while a passage near the end repeats goes on playing it.
  Playback could stop.
- A sound with no pedal nor amp, as Guitar Pro files bring, plays as loud as the track
  without it. It played 6 to 9 dB louder.
- A drum track that gives its pieces levels of their own is as loud as the others with
  Guitar Pro's sounds. It played about 3 dB louder.
- While playing, the instrument lights a harmonic, and a note after a change of tuning, on
  the string and the fret where it is held. A bass is drawn as a bass with any sound.

### Editing

- A note written or moved in the piano roll takes the string the score would choose, near
  the hand and never one another voice is sounding on.
- A PDF draws the strokes of the playing style faint, as the screen and an SVG do.
- `chord --search --min-fret` looks up the neck past the preset's highest fret, and
  `chord` refuses `--tuning` and `--capo` where it would not have used them.
- A sideways wheel turns a rig's knob, and an effect's list, both ways.
- The rig's catalog draws each effect as the board does.
- The piano roll of a drum track lists the whole kit, so any piece can be written after
  the first; its button folds it to the sounds in use.
- Changing how loud or how long a tied note plays starts from what it plays, whichever
  part of it is selected, and many notes at once no longer make the window wait.
- The note menu names the note a semitone up or down as it will be written in the key.
- The fretboard and the keyboard light the notes of CMaj7, C69 and C5add9 as the chord
  explorer does, and `ma7`, `mi7` and `mi` are read in chord names.
- A song with a long run of measure repeats, or with very many saved loops, is laid out
  and edited in less time.
- Measures, notes and chords put inside a held note, or measures taken out of it, have
  the rest of the note struck, as loud, where it was left tied to nothing.
- Undoing a dot or a triplet takes it off the duration tools too, so that the next note
  is not written with it.
- Moving a voice onto one whose rests carry chord names, texts, lyrics or other marks is
  refused, as onto one with notes, instead of losing them.
- A rest put inside a held note has the rest of the note struck after it, where it was
  left tied to nothing.
- Moving a voice onto one that has notes of its own in the measure is refused, with what
  to do instead, and no longer erases them.
- Durations, dots, tuplets and deleting a beat now change every note chosen, not only
  the one at the caret.
- The bar beside a note opens the menu of its symbols when the symbol belongs to the
  beat, as a fade or a strum.
- A click on the handle of a vibrato or another symbol chooses the note under it.
- Moving notes by semitones no longer turns one drum into another.
- The page no longer jumps when a note is dragged or moved to another string or staff.
- Saving a preset under a name you already have asks before replacing it, so no two are
  called alike.
- Deleting a preset asks first.
- Undo and redo move between A and B with their values, and both settings stay while the
  song is open.
- Deleting the last note of a beat takes its strum, tremolo, breath and other marks of
  the note, and leaves those of the place.
- Changing the fret or pitch of a held note changes all of it, and deleting its first
  note hands the attack to the next one it was tied to, which was left tied to nothing.
- Transposing or retuning a held natural harmonic keeps the notes tied to it as one
  note.
- Choosing strings and frets never puts two notes of one chord on the same string when
  two voices cross.
- Moving a note no longer leaves a copy of its fermata, wah, pizzicato or line on each
  place it was at; a line over the notes on both sides stays whole.
- Writing, lengthening or moving a note over several rests keeps their pedal, hairpin,
  octave line, slur, fermata, wah and pizzicato marks.
- Making the chosen notes of a chord longer, with the keys or by dragging their edge,
  lengthens all of them and not only one.
- A clef pasted or written onto a guitar or bass keeps the instrument's octave.
- A rasgueado goes on downwards or upwards, and a whammy bar vibrato slight or wide.
- The menu of a symbol on the score changes every note chosen, says why a form cannot go
  on a note, and lists staccatissimo.
- Moving a note with a text onto a place with a text of its own keeps both.
- Choosing pizzicato or a buzz roll for an instrument that cannot play it says why
  instead of doing nothing.
- Escape cancels a drag on the strum graph.
- A tempo with a decimal, such as 97.5, is no longer rounded in the measure, symbol and
  song fields, and can be typed there.
- Pointing at a symbol with several notes chosen shows it on each note a click would put
  it on.
- Dragging a half-open hi-hat down a line makes it an open one.
- The command palette lists every symbol of the panel beside the score by its forms,
  says why one cannot go on the note, and replaces what clashes with it in one undo
  step.
- With several notes selected, every symbol, key, menu and command goes to all of them
  as one undo step: an effect of a note to each note, a mark of a beat (strum, stroke,
  fermata, dynamic, crescendo...) to each of their beats. It is taken off when all have
  it.
- + and - in the score make every selected note longer or shorter, each from its own
  length, as in the piano roll.
- A half-open hi-hat or a rimshot clicked behind the piano roll, or dragged on the
  staff, goes from its own lane.
- A note lengthened or moved over a barline has its breath, fermata and slide out at its
  end, not in the middle of the held note.
- Fixed a note lengthened up to a measure repeat going into it and taking its music
  away.
- Fixed a short note beside a long one being cut to a 64th.
- Fixed moving a tied note, or giving it another pitch, taking away the chord, the text
  and the lyrics of the beats it is tied to. Another pitch leaves the rhythm and
  everything else as it was; a note moved or lengthened over a rest with a chord symbol
  or a text keeps them in place.
- Fixed golpes, fades, stresses and the other new marks being lost when a note moves
  onto a chord.
- A drag of the mouse over the score chooses or moves notes in any direction, and never
  scrolls the page: the wheel, the middle button and a finger do.
- With several notes selected, the symbols panel is about them and not about the caret's
  note, and symbols of the beat go on every beat selected. Fixed an effect going only on
  the first of the drums selected in one beat.
- Dragging one of several selected notes in the score moves, or copies, all of them.
- With several notes selected in the score, Backspace deletes all of them and Ctrl+Up or
  Ctrl+Down moves all of them to another string, not just the caret's.
- A note moved near the end of the song or a measure repeat is refused, saying why,
  instead of shortened without a word.
- Escape cancels dragging the ends of the loop over the score. Copying measures by
  dragging says so when they are dropped over themselves.
- Typing another fret over a natural harmonic now moves the harmonic to it (it is
  removed when that fret has none).
- H on a note with no earlier note on its string now says why instead of marking it
  silently.
- Select notes or switch to Write on the score. Shift-click adds to a
  chord. Escape dismisses a preview or returns to Select.
- Double-click a note to change its properties. Drag vertically to change
  its pitch or horizontally to move it. Ctrl-drag copies the note, with
  Shift for the whole chord. Drag measure numbers to select a passage.
- Loop the selection, resize a measure at its barline and zoom around
  the pointer. Double-click a heading to edit the printed lines.
- Click a voice badge to fill its gap with rests. In Preferences, choose
  whether Right can fill a gap or extend the song in Write. Preview the
  total before inserting measures or repeating a selection.
- Name a selected passage and see where the section ends before
  replacing an existing name.
- Write lyrics on a sheet of lines in the place of the score (Edit ▸ Lyrics,
  Ctrl+Shift+L): a row per phrase, each syllable under its note. Drag a
  syllable to its note, or choose Mark by ear and press Space on each one while
  the song plays. Paste a whole text and its lines go to the phrases. It takes
  the place of the lyrics popup.
- Lyrics are lines: a line ends where a line of text does, and the song,
  MusicXML and MIDI files keep it. `ghostnote-cli lyrics` lists the lines of a
  staff in the order they are sung, with the note of each syllable, and the
  `lyric` step of `edit` types, breaks, joins and moves them. Spanish words are
  split into syllables by themselves; syllables share a note, or are left
  over and counted, when a line has more of them than notes. Typing a verse from
  a measure on keeps what it sang before that measure.

- A chord name is read in one place: a name with a sharp and a flat at its root
  ("C#b7") or three accidentals is no chord for transposition, text tablature,
  MusicXML export and the chord browser alike, as it already was for the chord
  description, and sharp and flat signs (♯ ♭) are read the same way everywhere.
- Open the chord explorer from the chord symbol field in Edit. Build a chord
  by name, identify notes on a fretboard or keyboard, listen to positions,
  save favourites and insert a symbol with an optional diagram.
- `ghostnote-cli chord NAME --search --song FILE --beat N --voice N` finds the
  positions the chord explorer shows at that beat: it leaves out the strings
  other voices hold and spells from the key signature.

- Press R or Insert for a rest. The two entry modes show examples and the
  tuplet menu shows ratios with musical brackets. Hover over the striped
  end of an incomplete voice to see how much time remains.
- Find tunings by instrument and string count. Preview how many notes
  would change pitch or move on the fretboard before applying a change.

- Each track keeps a colour of its own, saved with the song: a track added
  takes one no other track has, and keeps it when it moves. Guitar Pro files
  give theirs when their tracks differ in colour, and `ghostnote-cli edit`
  changes one with `track-colour` (ADR-0419).
- Moving a note to another string from the tablature keeps its chord in
  string order, as the piano roll does; the two make every per-note edit
  (velocity, played timing, string) through the same code.
- Quantize and Humanize controls in the piano roll tool row (`Quantize` and
  `Humanize` split buttons with `Grid`, `Strength`, `Swing`, and `Amount`
  popups persisted across runs), `Edit ▸ Piano roll` menu items, context menu
  entries, and customizable shortcuts (`Ctrl+Shift+G` and `Ctrl+Shift+H`),
  quantizing played starts or adding bounded timing/velocity variation in one
  undo step without disturbing written notation (`ADR-0373`).
- Interactive played-timing display and editing in the piano roll notes lane:
  written notes shown as a thin line with end-ticks beside the played note bar,
  an always-visible `Written` / `Played` mode toggle remembered across runs,
  edge diamond markers on notes with custom start offsets or hand-set lengths,
  continuous Played-mode horizontal start-offset dragging (with 4 px written
  snap) and right-edge played-length dragging, 1/64th-note (`30`-tick)
  keyboard nudging across multi-note selections as single undo steps, and `Edit
  ▸ Piano roll ▸ Reset played timing to notation` (`ADR-0371`).
- Tracks now has a timeline beside the mix controls. Fold the controls to
  icons, compact the rows or switch to the table. Click a volume slider to
  enter a percentage and double-click a pan dial to centre it. Track and
  stereo master meters hold peaks until cleared.
  Choose a pan dial, a bar or dots and combined or stereo track levels
  independently in View > Mixer appearance or by right-clicking a control.
- Interactive dynamics lane in the lower panel showing velocity stalks,
  written dynamic marks, and hairpin wedges from the score: click a stalk to
  place the caret and update piano roll selection, drag stalks vertically for
  continuous per-note velocities (`1..127`) with a live numeric readout and
  diamond markers for custom velocities (shifting multi-note selections together
  as one undo step), draw a velocity line by dragging empty space or with
  `Shift`-drag (`Escape` cancels), scale or offset velocities from the context
  menu or customizable `Edit ▸ Piano roll` commands (`Edit ▸ Keys…`), press
  `Up`/`Down` to step dynamics, set dynamics or hairpins from the context menu
  directly into the score, or reset per-note velocities back to written dynamics
  from the context menu or `Edit ▸ Piano roll ▸ Reset velocities to dynamics`
  (`ADR-0301`, `ADR-0303`).
- Interactive volume and pan automation lanes in the lower panel: click to add
  points, drag to move them, press `G` or use the context menu for gradual
  ramps, remove points with `Delete`/`Backspace`, and jump straight from the
  song panel's mix strips (`ADR-0298`).
- Keyboard entry of frets, note names, drum hits, durations, tuplets and
  voices; every effect from the note effects palette or its key.
- Tracks, measures, signatures, tempos, tunings, repeats and sections edited
  from the song panel, the measure popup or where they are drawn; selection,
  copy, paste and transposition of measures; undo and redo. Adding or
  removing a track or measures, and undoing it, keeps the same track shown,
  the same tracks hidden, the caret in its measure and the piano roll's
  selection on the same notes.
- `ghostnote-cli edit` steps that change nothing leave no undo step, and
  `tempo <bpm> beat <d>` sets the tempo the first measure plays.
- The first measure's tempo can be gradual, and a tempo change keeps its beat
  unit and ramp unless told otherwise, however it is edited.
- Core piano roll note editing (`piano_roll.hpp`) and headless `ghostnote-cli edit`
  steps (`roll-add`, `roll-move`, `roll-length`, `roll-remove`, `shift-string`)
  for written-grid add/move/resize/remove with rest splitting, cross-barline
  ties, tuplet preservation, and fretted hand/string placement (`ADR-0196`).
- Interactive toolless piano roll editing in the lower panel (`NotesLaneView`):
  click an empty cell to add a note, drag bars to move in time/pitch or drag
  right edges to resize with zero-copy live previews, select multiple notes
  (`Shift` / `Ctrl`), navigate notes and nudge/transpose/shift strings/delete
  with keyboard shortcuts or `Edit ▸ Piano roll` (`ADR-0202`, `ADR-0302`), use
  the context menu, and bridge copy, paste, transpose, fretting, and note
  effects over the piano roll selection, each committed as one undo step.
- Per-note velocity overrides (`1..127`) and offsets (`-127..127`) in the score
  model (`NoteVelocity`), core editing (`setNoteVelocity()`,
  `setRollNoteVelocity()`), audio sequencing, the `.ghost` native format, and
  `ghostnote-cli edit` (`velocity`) / `sequence --notes` (`ADR-0303`).
- Per-note played start offsets (`-7680..+7680` ticks) and hand-set played
  lengths (`1..61440` ticks, overriding `staccato`, `staccatissimo`, `tenuto`,
  `breath`, and `letRing`) in the score model (`NoteTiming`), core editing
  (`setNoteTiming()`, `setRollNoteTiming()`), audio sequencing, the `.ghost`
  native format, compact notation (`off=`, `plen=`), and `ghostnote-cli edit`
  (`timing`) / `sequence --notes` (`ADR-0306`).
- Core batch quantize (`quantizePlayedStarts()`, supporting grid, strength, and
  swing) and deterministic seeded humanization (`humanizeRollNotes()`, timing
  scatter on attacks and velocity scatter across tied chains) in
  `piano_roll.hpp` without disturbing written notation (`ADR-0372`).
- A tie continues the same note by one rule everywhere (`ADR-0394`): moving a
  note to another string, setting a dynamic, checking the song, fretting and the
  MusicXML export now stop where playback strikes the note again (over a short
  measure or a measure rest), and a tie after a measure repeat is no longer
  reported as tied from nothing.
- A guitar rig can be replaced in place by another, one of Ghostnote's or one
  from a file, keeping its identifier so the rig changes of the song that name
  it stay (`rig-replace`); a track's rigs can be put in another order, the first
  being the sound from the start (`rig-order`). Ghostnote's own rigs carry a
  style and a gain tag, which `ghostnote-cli effects` lists.
- A song that lost a capture or an impulse response of its rig remembers which:
  the file stays in its block by name, author and licence, the sound goes past
  it, and the block's own switch is left as it was. Saving keeps it, and
  finding the file puts it back everywhere it is missed, in one undo step
  (`file-find`). `ghostnote-cli rigs --json` says what each capture and
  response is.
- The player's own rigs are `.ghostrig` files in a `rigs` folder, beside an
  index that holds each file's name, tags, size and date, so that listing them
  opens only a file that is new or changed; a damaged or missing index is
  built again, a file that cannot be read stays in the list with its reason,
  and two rigs of one name are both kept and told apart. A rig file may carry
  a style and a gain tag, which travel with it; favourites and recents are the
  player's own and live in the index. `ghostnote-cli rigs --library FOLDER`
  lists, filters and edits them.
- The Rig tab has a board, opened by "Edit rig" (a button in the tab, a door on
  the paths card of the strip, Sound > Rig > Edit rig): the rig's blocks as small
  cards, left to right, with the rig's input and output at the ends and the
  cables between them, one line for a mono signal and two for a stereo one, a
  small bar where two become one. A card shows its category's colour and icon,
  its name and its switch, and says when a file it plays is missing; the block
  chosen has its full view under the board, as under the strip, and which of
  the two faces is open is kept from one run to the next. The board is one stop
  of Tab: Left and Right follow the cables, Up and Down change path, Enter opens
  the block, Space turns it off and on and Delete takes it out; a screen reader
  hears a list in running order, "Overdrive, on, 2 of 6, from Gate, to Crunch
  amp". A board wider than its room scrolls and keeps the chosen block in sight.
  Sound > Rig > Lay out the board again forgets the places blocks were put in.
- The board is edited with the pointer, and each gesture is also a command.
  A bar of blocks at the bottom of the board has a tab for the blocks starred
  (kept with the player's settings) and one for each category, a search field
  over all of them, and folds away, remembering it; a block is dragged from it or
  added after the one chosen with Enter or a double click. A block always goes
  into a cable: while one is dragged the nearest cable lights and shows the place
  it would take, and dropped on a card it goes after it; the cable into the
  rig's output has its own edit (`block-insert TRACK RIG KIND output`). A card dragged to a free cell keeps it, the sound unchanged;
  dragged onto a cable it is taken out of its place and put there, its old
  neighbours joined (`block-move ... onto`); dragged onto the bar, which says
  "Drop to remove", it is taken out. A cable drawn from an output to a later
  block's input adds a path; a cable taken by its end moves to another input, or
  goes when dropped on nothing; a cable to an earlier block reorders the list
  when that is possible. What the song would refuse (a fifth path, a loop, a
  block left with no way in or out, a cell taken, an octaver away from the
  input) is told by the pointer before the drop, never in a dialog after, and
  Escape gives everything back; an undo or a change of rig during a drag
  gives it up. Each is one undo step. Sound > Rig has "Add a block after the
  selected one" (by category), "Connect the block to...", "Add a path beside the
  block", beside the commands that move and take blocks out, and all are in the
  command palette.
  The reasons a drop is refused are told in the player's language (each has a
  code in core, `RigRefusal`, and its words in the app, in English and Spanish).
  The cable into the rig's output can be taken by its end too: every block
  feeds the last one, so it shows why it can go nowhere. Several blocks are
  chosen together with Shift+click or Shift+arrows, and "Add a path beside the
  blocks chosen" wraps them all in a split and a mix. A drag that nears an edge
  scrolls the board, and a drag on its bare ground moves the view. In a short
  panel with a block's full view open the bar of blocks folds by itself, and a
  click on its button opens it anyway.
- The Rig tab has a browser of rigs, opened by the rig's name in the tab's top
  row, Sound > Rig > Choose a rig or the command palette: over the strip, not a
  dialog, so the score stays in view and playback goes on. Ghostnote's six rigs
  come first, then the player's own, searched and filtered by style, gain, cost
  (light under 2 % of a core, medium to 5 %, heavy above, from this machine's
  timings; a rig with a block not timed yet says so), favourites and recent.
  Moving through the list hears each rig on the track, Enter or a double click
  chooses it in one undo step that keeps the rig's identifier (Escape gives the
  song's rig back, as does every other way out), and with the song stopped Listen
  plays the caret's measure and the three after it. "Add as another rig", rename,
  tags, favourite and remove are in a row's menu; Save to my rigs, Open rig... and
  a `.ghostrig` dropped on the tab put rigs in and out of the player's own.
- A guitar rig can be heard on a track before it is chosen: the transport plays
  the song with that rig on the track while it plays, with the song unchanged
  and nothing to undo, and an edit made meanwhile is heard in it too. A request
  waits 120 ms for a newer one, so running down a list prepares one rig, and
  with the song stopped Listen plays the caret's measure and the three after it
  and stops. `render-audio --audition <track> builtin:<name>|<file>` renders the
  same, as the song after `rig-replace` renders.
- A rig's block and an effect of a chain are edited by the same rules
  (ADR-0464): several values set at once (`block-values`, a knob, a macro, a
  preset) are held to their parameters' ranges for a block as for an effect,
  where `block-values` refused them before; one value typed out of range is
  still refused, naming the range.
- `ghostnote-cli meters` listens inside a guitar rig: at its input after the
  trim and at its output (`--at 0:rig:1:in`, `0:rig:1:out`), and before and
  after a block on any of its paths (`0:rig:1:before:3`, `0:rig:1:after:3`);
  the output says how much each compressor, limiter and gate of the rig takes
  off. `rigs --clips` says which block went over full scale, not only that
  something did, and `rigs` says when the gain set into a rig reached its limit
  or the instrument is silent.

The rig's cost is on view: each block's card, on the board and in the strip,
says its share of one core, measured while the song plays and "about" while it
is stopped, and "Not timed yet" for a block this computer has not timed; the
status bar says the song's share and its dropouts while the song has a rig; a
block or the input that clipped lights until it is clicked, and the level
block says why it is greyed. A hidden Rig tab reads nothing.
- A duration or an effect, with its key or from the symbols panel, goes to every note of
  the measures selected. It changed the note at the caret alone, or nothing.
- Delete, transpose and paste over selected measures leave alone the tracks hidden by
  their eye. They changed them out of sight.
- A selection made backwards stays on its measures when one is inserted, and a box over
  beats stays on its beats as their lengths change. The next Delete took other music.
- An edit never leaves a note tied to nothing: transposing or retuning part of a song,
  writing over a measure, clearing a voice, pasting, and measure repeats now strike the
  note that was held from one that changed.
- Transposing measures of drums alone no longer changes the key of the song.
- Repeating a selection that changes tuning or clef writes both at the start of each copy,
  so that its frets go on playing the same notes.
- Taking a drum group out to its own track keeps the fermatas, hairpins and pedal marks
  written on rests.
- Shorter and longer in the piano roll go through the same lengths as everywhere, dots and
  triplets kept.
- The chord explorer shows the positions of a chord however its symbol is written, such as
  CM7 or Amin.
- Tying a note that others are tied to keeps them all held as one note, and choosing
  strings and frets no longer breaks a tie over a measure repeat or into another tuning.
- A measure inserted, repeated or pasted inside an ending stays in it, and removing the last
  measure of a longer ending keeps its repeat.
- Removing the measure that changes the clef keeps that clef for the music after it.
- A natural harmonic moved to another string keeps its sound.
- Every chord made in the chord explorer has positions and can be inserted; a power chord's
  always have its fifth. On a measure that repeats another (%) it says why it cannot
  insert.
- The chord explorer finds the open shapes of chords on seven and eight strings.
- Choosing strings and frets leaves a held note off the string that a note under it needs.
- The chord explorer offers the usual shapes of the ukulele, the mandolin and the banjo,
  such as 2000 for Am and 0232 for G. It wanted the root lowest and left them out.
- A note named with its letter on the staff goes to the beat the caret is on, not to the
  one written last, and F on an F sharp writes F.
- On a drum staff the pointer names the piece it is on, and dragging a hit names the piece
  and shows the place it goes to. They told a pitch and a number.
- In the free view of a rig, a block pressed takes the keyboard, so Delete removes it, and
  undo after moving a block with the arrows puts it back instead of undoing in the song.
- An empty effects chain offers what suits the instrument the track has now.
- Piano music pasted on a guitar or a bass finds strings, and is edited there as any other.
  The tablature showed its frets, but nothing could be done with them.

### The app

- Changing to, or closing onto, a song with fewer tracks while the Effects panel shows a
  track of its own no longer closes the program.
- The recovery dialog scrolls when there are more copies than fit, and a long file name
  gives way to the copy's date.
- A name or text that is cut short shows whole in a tooltip when you point at it.
- Pressing a field, such as the Song panel's Artist, while a card of the score is open
  no longer sends what is typed next to the score.
- With a panel in a window of its own, typing no longer goes on into a field that was
  folded out of sight.
- A panel left in a window of its own opens there again the next time you start the
  program. It came back docked and closed.
- Starting with the last song goes back to the measure where you left it, at once. It
  opened at the first one, and your first key or click then jumped to the old place. The
  last song is the one you were seeing when you quit, also when other songs were closed
  on the way, and closing it before you quit no longer forgets it.
- Changing song in the middle of a drag in the piano roll or in the rig drops the drag.
  Letting go changed the song you had changed to.
- A control of an effect turned with the wheel or the keys right before changing song keeps
  its value. It went back.
- Escape and Undo also give up a drag of a slider or a block of the rig.
- With the tracks shown one at a time, a click on the faint eye of one that was in view
  brings them all back, where it closed the others for good; and the panel goes to the
  track you move to.
- Going to a track of another kind of instrument, from the guitar to the bass, no longer
  holds the window while its symbols are made again: those of each stay made.
- Going from the symbols to the tracks in view and back no longer holds the window: each
  panel was laid out again for the other's width.
- The lower panel follows a hand on its edge more smoothly: the tabs out of sight wait
  until it rests. Taken into a window, a tab shows its window at once.
- Delete with measures selected takes their notes out, of every track the score shows. It
  took one note at the caret, or none.
- With the program open twice, each keeps the settings, the keys and the recent files it
  changed. The one closed last put its own back over them.
- In a narrow window the Effects track picker, an effect's header, the compressor's
  level scale and the status bar no longer draw one thing over another: what does not
  fit is shortened or goes into a menu.
- A SoundFont or an SFZ instrument chosen before and no longer there is told at the
  start, instead of another sound just playing in its place.
- The names of the drums in the status bar and the piano roll are translated.
- Song templates name their key in the interface's language, keep the keyboard on the
  template copied, bring into view what they ask before removing one, and refuse the
  name a built-in is shown by.
- Fixed what is typed going into a field of a panel already closed, which could rename
  the track or the song, and the keyboard being lost after a dialog opened from a
  panel's own window.
- Settings say which SoundFont and which SFZ instruments are loaded.
- In Spanish, a file that cannot be opened and an edit that is refused say why in
  Spanish, and so do the names of the included song templates, of their tracks and
  sections, and of the built-in rigs' macros and snapshots.
- The sound told for a new track is that of its own instrument, not that of the guitars'
  SFZ instrument, and a track with a rig no longer shows the drive its rig replaces.
- Fixed the keyboard being lost after closing a dialog opened from a submenu, and after
  moving a fader of the percussion mixer.
- Track effects shows the chosen track's chain even when the console had pinned another
  track.
- A dialog opened from the command palette, or from the paper button of the status bar,
  now has the keyboard: Escape closes it and no key reaches the score behind it.
- With a panel in a window of its own, the keys of the commands (undo, save, play, find
  a command…) work again in both windows.
- An open list, such as the track picker's, now has the keyboard: arrows move in it,
  Enter chooses, Escape closes it, and no key edits the score behind it.
- Going from an open menu to the next keeps the keyboard in the menus: digits no longer
  write notes behind them and Escape closes the menu.
- Escape in an open list of the measure popup closes the list only, and the list no
  longer comes back by itself.
- The Keys dialog refuses Alt with the letter of a menu and says which menu has it, and
  shows a key you add at once.
- Quitting with several unsaved songs now asks about each of them after you discard one.
- Save and Save as now suggest the song's own name, not the name of the song saved last.
- New from template… and Save as template… open the song templates; New song (Ctrl+N)
  still makes a blank song at once.
- A number typed in Layout settings or Export as audio is now applied when you click OK
  without pressing Enter first.
- The track name in the toolbar no longer disappears when you point at the track picker
  or open it in a light theme.
- The About dialog is no longer a tiny box with its text spilling out.
- With the interface in another language than the system's, dialog buttons and key names
  no longer stay in the system's language.
- A menu that does not fit in the window now shows a scroll bar.
- Closing the chat pane no longer writes errors to the log.
- The Spanish question about clearing layout adjustments now agrees with what it lists.
- Opening the chord explorer, the chat history or other pop-ups no longer washes a dark
  theme out to light grey.
- The Kit button of a percussion track is readable in light themes and lines up with the
  other tools.
- The percussion mixer and map follow the application theme.
- The note name that follows the pointer in Write mode is readable over staff lines and
  rests.
- Page Down at the very top of the score now shows the next page at once.
- Equal measures no longer show as bands of thicker bars on the song line.
- The piano roll names the key in Spanish when the interface is in Spanish.
- The speed trainer's hint no longer shows an empty box before the shortcut.
- The message for a refused tuning or capo change is fully translated and names the
  buttons as shown.
- The speed panel no longer cuts its texts in Spanish.
- The tempo list's tooltip uses the singular for a measure played once.
- The simile and repeat buttons of the measure window are no longer flush left.
- The percussion extraction dialog uses the singular for one hit or measure.
- A chord removed from Favourites can be saved there again.
- The chord explorer and `chord --search` name each position's notes as the chord writes
  them (Eb in Cm, G# in E), whatever the key signature; the `--flats` option of `chord`
  is gone.
- A cabinet or a capture with no file to play no longer shows as changing the
  sound on its card in the Rig tab: with no file it passes the sound through.
- The piano roll aligns a piano keyboard with its note names. Octave lines,
  a hover guide and pitch labels in longer notes help locate notes. The end
  grip marks where to resize a note.

- The song panel's Track tab shows the track's effects at a glance: a small curve of its
  equalisers that are on, the gain its dynamics take off, and its sends to the reverb and the
  delay, each opening that effect in the Effects tab; a send is set there too, with a fader in
  a row at the top of a bus's strip.
- Every undo step name from core is declared once (`edit_names.hpp`), tuning preset names share one translation table between the document and the tuner (`translations.hpp`), and the app's translation tests verify complete coverage in `ghostnote_es.ts`.
- The window starts faster by drawing menu labels and icons on first use.
  Keyboard shortcuts and command search are available immediately.
- The toolbar starts with file actions. Clickable controls use a hand
  pointer and theme search marks only the active theme.
- The tuner shows its opening state while the panel loads. Closing it before
  the controls are ready cancels the microphone request. Its reading stage now
  scales with both width and height, pairs a directional offset arc with an
  explicit state pill (`In tune`, `Flat · Tune up`, `Sharp · Tune down`, or
  `Unsteady`), and places controls beside the dial in wide windows.
- Submenus keep their parent row in view and open on the side with room in short windows.
- The Tracks timeline stays fitted as a side panel opens or closes. Manual zoom still scrolls.
- The staves stay visible when you add, change or remove the title, artist
  or other credits above the score, resize the lower panel or add and remove
  page breaks.
- The command bar is laid out in two rows: a thin one with the menus, and under
  it the mark and the name with the file tools at the left, the transport in the
  middle of the window with the measure, time and tempo readings in one pill
  beside it, and the practice controls and the command palette's button at the
  right. The menus no longer share a row with the rest, so the bar has room in a
  narrow window; the song string still runs along its lower edge.
- The measure popup is laid out in one grid that never runs under its scroll bar, with a fixed header that names the measure and fixed insert and delete buttons; its parts are ordered by use, each folded one says in a line what it sets, and the signs and directions are two lists instead of seven buttons.
- A short voice's gap shows in the voice's colour, with its number, above or
  under the staff, strong for the caret's voice and faint for the others,
  instead of one amber band over every voice. Show all voices, four dots
  after the voice buttons, paints every voice in full and voices 2 to 4 in
  their colours.
- Every panel goes where the player works (ADR-0421): the note effects, the
  song panel, the tuner and each tab of the lower panel (tracks, piano roll,
  instrument, effects) dock at the left, the right or under the score, or
  show in a window of their own. A rail button's menu (right click) or View ▸
  Panels moves a panel, and a button dragged to another rail docks it there,
  or dropped elsewhere opens it in a window. Closed, a panel's window sends it
  back to its edge, hidden; Back in the main window, or its rail button, puts
  it back, shown. The rails show and hide each panel wherever it is, and the
  layout is kept with the window.
- The lower panel opens and closes from a chevron at the corner of the status
  bar, folds and unfolds with a double click on its top edge, and can span the
  whole window (View ▸ Lower panel across the whole window), the palette and the
  right dock ending at its top; the choice is kept.
- The song panel has two tabs, Song and Track: the song's own values, and the
  track under the caret alone (name, sound, tuning and capo, mix, its effects,
  adding and removing a track), which follows the caret and the track picker.
  The list of every track stays in the lower panel's Tracks tab.
- A click on a track's instrument tile, in the song panel's Track tab or
  the lower panel's Tracks tab, chooses its colour from six palettes, the song's other
  tracks' colours or a `#rrggbb` code. Every theme shows the song's colours,
  brought to what reads on its surfaces (ADR-0419).
- Every tool tip has one look in both themes (a raised surface with a hairline and a shadow, wrapping at a comfortable width), shows its keys as a keycap, and one delay of half a second for the app: while the pointer moves along a row of tools the next tip shows at once.
- One window with menus naming every command and its keys, a song panel, a
  docked tuner, a home with the recent scores, light and dark themes with a
  dark page, English and Spanish.
- Themes (View ▸ Theme): the window light or dark as the system is, or either
  whatever it is. Light themes are Ghost Daylight and Sepia (warm paper and
  brown ink). Dark themes are Ghost Midnight and High contrast (white on black
  with a yellow accent). The page is the theme's own, or White, Cream,
  Dark or Black chosen for the light themes and for the dark ones, and the
  caret, the cursor and the other marks over it take its colours. The choice
  is kept for the next start, and `--theme` shows a theme at start.
- A command palette (Ctrl+E, or the search field on the command bar) finds
  any command by a few letters of its name, in Spanish or English, shows its
  keys, goes to a measure by its number and sets a tempo or a time signature
  typed into it. Its field on the command bar shows its keys and is lit while
  it shows; the command Enter runs is marked, the keys that work in it and
  how many commands were found are at its foot, and it answers each key at
  once, searching only what the text before found.
- A keyboard guide (Help ▸ Keyboard guide…, F1): how a song is moved through,
  typed and played from the keys, with the keys the player chose.
- The window opens as it was closed: its place and size, its panels, its zoom,
  its page and its view.
- A lower panel under the score (View ▸ Piano roll, F3) on the song's time as
  it plays, repeats unrolled: a ruler of the measures and sections that moves
  playback on a click, zoomed and scrolled on its own, following playback
  without ever moving by itself otherwise, and lanes for the notes, the
  dynamics, the volume and the pan, each shown, hidden and resized. Its height
  and its lanes are kept from one run to the next, and in a short window it
  gives way to the score. Its lanes, fretboard and keyboard show the notes as
  they play: just after an edit, until its playback is ready, they no longer
  read a note's fret in the edited song, and at another practice speed the
  fretboard and the keyboard show the notes under the cursor.
- A piano roll notes lane in the lower panel showing the caret track's played
  bars (ties joined, staccato and let-ring written lengths marked, string and
  fret labels on fretted tracks, and note techniques: pitch lines for bends,
  slides, vibrato, and whammy bar; tremolo picking and trill strokes;
  hammer-on and pull-off joins; palm mute, dead note, and harmonic marks) over
  a key-spelled keyboard or active drum kit header with on-demand folding, faint
  ghost bars from other tracks, and two-way caret/selection sync with the
  score (`ADR-0300`).
- The amp's Bass, Treble and Master macros show their names, translated, on
  the effect card instead of the raw keys.
- An effect's lanes in the lower panel and its card in the Effects tab stay
  with the effect when it is moved or another before it is removed, through
  undo and redo and in a saved song, instead of passing to whatever effect
  takes its place. Lanes kept from an earlier run open on the effect they
  showed.
- An effect's full view, opened by "Open" on its card in the Effects tab:
  every value as a knob, in the groups of its kind, the expert ones folded
  and marked with a reset when they are not at their defaults, under a header
  with the effect's switch, its name and a reset to its defaults. A knob is
  dragged up and down, turned with the wheel or the arrows (Shift for the fine
  step), or double-clicked to type a value as its unit is written ("-6 dB",
  "2k", "A4", "1/8."); it is heard as it turns, and letting it go is one undo
  step. The window remembers from one run to the next which view was open.
  `ghostnote-cli edit` takes the same written values in `effect-set`, and
  `effect-reset` puts an effect's values back to their defaults.
- Each effect's card in the Effects tab shows its macros while the strip has
  room: up to four knobs (an equaliser's low, middle, high and air; a
  compressor's amount, speed, output and mix; and so on for every effect and
  the drive pedals), each moving several of its values together. Dragging one
  is heard as it turns, and letting it go is one undo step that a single undo
  takes back. A macro keeps no value of its own: it stands where the values
  it moves say, so the card follows the full view, the command line and undo.
  The full view shows the same macros first, and pointing at one lights the
  knobs it moves. `ghostnote-cli edit` has `effect-macro`, and `effects`
  lists the macros of each kind and where each stands in a song.
- Presets, A/B and the player's own defaults in a rig block's header: the same
  list, "Save" and "Save as" as a chain's effects, one "Apply preset" a
  choice (into the snapshot shown, if one is), A/B kept while the song is open
  and a preset of a kind that only a rig holds (cabinet, gate, octaver) allowed.
  "Make it my default" keeps a block's values as the player's own for its kind:
  a block of it added to a rig starts from them, in the same undo step.
- The player's own default for a kind of effect in a chain's effects too, and
  Reset goes back to it: "Make it my default" and "Forget my default" are in
  the presets list of every effect and block, an effect added starts from the
  player's own default in the same "Add effect", and Reset (every value or a
  section's) puts an effect back to it, in a chain and in a rig. In
  `ghostnote-cli edit`, `--presets DIR` gives the player's presets folder, so
  `effect-reset` and `block-reset` go back to it, and a step that ends with
  `factory` goes to the kind's own values.
- Presets in an effect's header: Ghostnote's own for each effect of the mix
  and a few whole chains, and the player's own, saved with tags ("Save",
  "Save as") as files in the settings folder. Moving through the list is
  heard at once without an undo step; choosing one sets every value as one
  step, and a chain preset replaces the chain as one step too. A/B beside them
  keeps a second setting of the effect while the song is open, one undo step
  a switch, with "Copy A to B". `ghostnote-cli presets` lists them,
  `preset-save` saves an effect or a chain, and `edit` applies one with
  `effect-preset` (a preset's name or a `.ghostpreset` file) and
  `chain-preset`.
- Meters at the end of the Effects tab's strip, for the chain shown and the
  master: the level with the true peak held, the momentary loudness and the
  stereo correlation on the same decibel scale as the effects' views, with
  the short-term loudness and the true peak in words. A compressor's, a
  limiter's or a multiband's card shows how much gain it takes off, band by
  band for the multiband. They read the sound only while they show and the
  song plays or a tail still sounds; paused and silent, they cost nothing.
- A Rig tab in the lower panel, beside Effects (View ▸ Rig, Sound ▸ Rig): the
  guitar rig of the caret's track as a strip of cards in a fixed order, Input,
  Pedals, Amp, Cabinet and After the amp, wherever each block stands in the
  rig, with the trim and a door to the Effects. A card turns its block off and
  on, is dragged to where it should stand, opens a menu and has "Open", which
  shows the block's full view under the strip; each is one undo step, and a
  knob is heard as it turns, and let go (Escape too) without a trace if it is
  given up. A stretch where the sound runs along several paths is one wider
  "paths" card with a small card for each block. "+" at the end of each
  section adds a block that belongs there. A track with no rig says so and
  offers the rigs that come with the program; one with several shows a chip
  for each in the tab's top row. A rig's equaliser has its curve and nodes as
  a chain's has, writing its bands as values; a band held alone is not heard
  in a rig yet. The Effects tab has a card, "Rig: Crunch", that opens the Rig
  tab, and the strip's last card opens the Effects.
- A MIDI pedal's values move a rig's macro: in Sound ▸ MIDI pedal…, each macro
  of the rig at the caret's track has a Learn that takes the next movement of a
  controller, a pitch bend or a pressure, a range (the macro's value at the
  pedal's heel and at its toe, inverted when the toe is lower) and a bar with
  its value. A movement is heard at once, as a macro turned on the screen is,
  and never written: no undo step and no mark of change. The macro stays where
  the pedal left it until the caret goes to another rig or track, another song
  opens, an audition starts, the input or its assignment goes, or the macro is
  turned by hand; with no rig, no macro in the slot or an audition on, the
  dialog says why nothing moves. One controller does one thing: learning it
  for a macro takes it from the action it pressed, and the other way round.
  The assignments are kept with the pedal's presses, in the settings of the
  machine. `ghostnote-cli pedal --macro 1="cc 74 ch 1 from 0 to 100"` tells
  the value each message gives.
- The Rig tab shows a rig's macros and snapshots. The macros are named knobs
  beside the strip and the Input section's trim is a knob too; each is heard
  while dragged, is one undo step at the end and lets go on Escape, when the
  view closes, when the rig changes and when the editor goes. A row above the
  strip says Rig or one snapshot: the caret chooses it by the change of rig in
  force there, and another one picked is heard in its place (a line says
  "Heard instead of ...", with "Use it from here", which writes the change at
  the caret, and "Back"). "+" stores the rig as it stands in the first free
  slot and shows it; a snapshot's menu renames, stores over and clears it, and
  "+" is greyed with the reason when the slots are full. With a snapshot shown,
  a knob turned or a switch pressed is written into that snapshot (one undo
  step) and takes a filled dot; its menu, and the command palette, have "Back to
  the rig's value" and "Give it to the whole rig". What a snapshot cannot hold
  changes the rig, and says "for the whole rig" beside the control. A value
  says what moves it: the number of the macro that drives it and the stretch it
  moves it over, a lane that changes it during the song, or the notes, wah or
  whammy bar it follows, in its accessible name too. A chip of the rig that
  sounds where a track has several carries a dot. In the command line,
  `snapshot-values` writes several values of a block into a snapshot as one
  step and `snapshot-reset` empties one, keeping its name.
- A knob turned in the Rig tab while a rig or a snapshot is heard in place of
  the song's is heard at once, as on the song's own rig, instead of when the
  drag pauses; it lets go without stepping back to the earlier value. A switch
  or a value that needs a reload is still heard by asking for the audition
  again.
- The Rig tab loads and shows the files of a capture's and a cabinet's block.
  A `.nam` or a `.wav` chosen from a dialog (a block's "Choose another...", the
  strip's "Capture from a file..." and "Cabinet from a response file...") or
  dropped on a block goes into it; dropped on the tab elsewhere it offers a new
  block in the amp's or the cabinet's place. The file is read, hashed, checked
  and described on one worker (a capture Ghostnote can play, or a WAV of a
  response that holds sound, at most 8 MiB), so that the window never waits for
  it; the edit is one undo step. A file that is damaged, too large, of the other
  kind or not there says why and changes nothing, and a second file replaces one
  that still waits. A capture's view gives its name, author, licence, the gear it
  was made of, its tone type, whether it plays Light only or Light and Full, and
  the size playing now with the reason; a cabinet's view gives each response's
  name, length, rate and channels, its frequency response and, for two, the
  mix; a designed cabinet says it is designed. No capture states a licence, so
  the player does, and until then it reads "Licence not stated". The name, the
  author and the licence can be edited, one step each. A file that is missing
  shows as "Missing: name" on the card and in the view, and the sound goes
  past it; "Find..." takes a file and gives it by its hash to every block that
  misses it in one step, and a file that is another one is named as different
  and used only if the player says so. In the command line, `file-about` says a
  file's name, author or licence.
- The browser of rigs shows its list in 8 ms with 200 rigs of the player's (it
  was 21 ms): the index the folder kept is shown at once and corrected after,
  and the cost of each rig comes from the app's own timings and from the keys of
  its blocks, kept in the folder beside the index, so that no rig file is opened
  to cost it twice and a new timing changes the costs at once.
- The app times the kinds of block a song's rigs use (a capture at both sizes,
  a cabinet, an amp, a reverb, a rotary speaker, a multiband, an oversampled
  compressor) on its own, once, so that an automatic capture plays its larger
  size where the song's rigs fit within half a core and a rig's cost can be
  told before it is chosen. It does so only when the song has a rig, nothing
  plays and nothing has been pressed for 30 seconds, one block at a time on a
  worker of its own, and gives a block up the moment playback starts. The
  timings are kept in the settings with the processor, its cores and the build
  they were taken on, read back at the next start, timed again for another
  sample rate, and forgotten on another machine; a settings entry that reads
  badly is ignored. Until a capture's cost is known it plays Light, as before,
  and the larger size is chosen the next time a song is prepared.
- An equaliser's full view shows its curve: the bands as nodes on it, the
  spectrum before and after it filled behind, and a piano along the bottom. A
  press on the curve adds a band where it falls (a cut at either end, a shelf
  when a cut is dragged away from its end, a bell elsewhere), drawn faintly
  under the pointer first; a node is dragged for its frequency and gain,
  turned with the wheel for its width, typed to as "2k" or "A4", and taken out
  with Delete, each one undo step, heard as it moves. Held with Alt or the
  right button, a band is heard alone, in playback only. Its auto gain keeps
  the level as the bands change it, an estimate from pink noise that playback
  and exports hear alike. `ghostnote-cli eq-curve` prints the curve, and
  `ghostnote-cli meters --at 0:before:3` meters what reaches an effect, and
  `:after:3` what leaves it. A band added takes the first free one past the
  four the equaliser's macros use.
- A compressor's full view shows what it does: the level in, the level out and
  the gain reduction scrolling past for the last eight seconds, and beside
  them its transfer curve with the live level on it as a dot. The threshold
  and the ratio are handles on the curve, dragged, turned with the wheel or
  moved with the arrows, heard as they move and one undo step when let go.
  The curve is the one the compressor runs, for every character, makeup and
  mix. `ghostnote-cli compressor-curve` prints it.
- A saturation's full view shows its transfer curve, the sample going in
  across and the sample coming out up, with the level of the sound on it, and
  beside it the harmonics a sine at that level comes out with, as bars named
  first to eighth. The curve is of one band, said above it, and chosen with
  chips when the sound is split in two or three. Its knee is a handle on the
  curve: dragged, turned with the wheel or moved with the arrows it sets the
  drive, heard as it moves and one undo step when let go, and Escape gives it
  back. The curve is made of the numbers the saturation runs, for every style,
  drive, mix and output. `ghostnote-cli saturation-curve` prints it and its
  harmonics.
- When a saturation splits the sound in two or three, its view shows the
  spectrum before and after it under the curve, with the bands as columns and
  the splits as handles dragged across it, as the multiband's crossovers are:
  heard as they move, one undo step when let go, the arrows and the wheel a
  semitone, Escape to give a drag back, and a double click or Return to type
  the frequency ("250", "2k", "A4"); a click in a column picks the band whose
  curve shows. The multiband's crossovers take a typed frequency too.
- A reverb's full view draws how long its tail lasts at each frequency, from
  20 Hz to 20 kHz, with handles for the decay, the lows' and the highs' share
  of it and the two crossovers, and beside it the tail falling over time for
  the lows, the middle and the highs, after the pre-delay. A delay's full view
  draws its repeats on the song's grid: each a bar at its time and level, the
  beats and sixteenths of the tempo at the caret behind them, the right side
  paler in ping-pong, and a tick where the cuts have taken the highs or the
  lows. Dragging the first repeat sideways sets the time (to the nearest note
  value when it follows the tempo), and the height of the second sets the
  feedback. The handles are heard as they move, one undo step when let go,
  Escape gives them back, and the wheel and the arrows move them. The numbers
  are the processors' own. `ghostnote-cli reverb-decay` and `delay-repeats`
  print them.
- A limiter's full view draws the level coming out and the gain reduction
  scrolling past the level before it, with the ceiling as a line across them
  that is dragged up and down, and beside them the momentary and integrated
  loudness and the true peak against the ceiling. A transient shaper's draws the
  level with its two followers, the stretches where its attack and its sustain act
  and the gain it asks for, and beside them its response with a dot where the
  followers stand and the attack and the sustain as handles on it. A utility's
  draws the stereo image with the width as its edge, where the correlation of the
  sides stands before and after it, and the frequency below which the lows are
  mono on a logarithmic axis, with gain, swap, phase and mono lit when they act.
  The handles are heard as they move, one undo step when let go, Escape gives
  them back, and the wheel and the arrows move them. The followers are the
  processor's own, run on the interface thread: nothing is added to the audio
  thread. `ghostnote-cli transient-curve` prints the shaper's response.
- A multiband's full view draws the spectrum of the sound before and after it
  split into its bands: the crossovers are vertical lines dragged across it, each
  band's gain is a handle on its column dragged up and down, and the gain
  reduction each band takes off hangs from that line as it plays, as the meters
  read it. A band picked, by a click, its chip or the arrows, shows its threshold,
  ratio and gain as knobs beside the display, with the depth. The handles are
  heard as they move, one undo step when let go, Escape gives them back, and the
  wheel and the arrows move them; the crossovers keep to their parameters' ranges
  and can meet at 1 kHz. In the Rig tab the views of a block now read the block's
  own sound and gain reduction.
- An effect's knob costs about half the time and memory it did to make, so
  the cards' macros and an effect's full view show sooner; an equaliser's
  full view opens in about two thirds of the time, its untouched sections
  making their reset buttons only once there is something to reset.
- A tool button with an icon is made in about half the time in a Debug build, so
  the effects strip and an equaliser's full view, which hold many, show sooner;
  it looks and works as before.
- `ghostnote-cli` does from a terminal what the app does, with JSON output.
  `ghostnote-cli sequence --notes` lists the notes as played with where each is
  written: its measure, beat, note and string.
- A `ghostnote-cli` call that fails says how to put it right: with `--json`
  as a JSON object too, naming the presets, tunings, keys or words allowed
  where it had another, and a step written wrong with its right form.
  `ghostnote-cli instruments`, `keys` and `font --glyphs` list the names the
  other commands take, beside `tunings`.
  `ghostnote-cli read` prints measures in a compact notation, as steps that
  `edit` writes back, and `ghostnote-cli find` the notes, techniques,
  sections and issues asked for, with where they are. A trill to a lower
  note reads back as it is printed (`tr=-2`).
  `ghostnote-cli edit --help` lists the steps by section, and
  `edit --changes` replies with what the steps changed instead of the song.
  `ghostnote-cli app-commands` says which steps do each of the app's
  commands, and which need the window. `read`, `find` and
  `edit --changes` reply in pages of 4 KB that say how much more there is
  and where it starts (`--from`); `--max-bytes` asks for up to 32 KB.
- Dialogs keep the same 20 px margin on every side, the buttons' row included; the voice buttons keep each digit on one line with its dot under it, and the show-or-hide eyes of a track are drawn as a pair in the family's style.
- Installers for Windows (MSI) and Linux (AppImage), a disk image for macOS,
  and portable archives, with MuseScore General and a guitar SFZ instrument.
- A number field opened and left as it was changes nothing. It wrote its rounded value
  into the song, and after an undo it lost the redo.
- What is typed in a field is written before what is pressed beside it. The name of a
  section or a tempo was lost by pressing an arrow or a bin.
- Fixed a crash when the last measure was deleted while its barline was dragged, and a
  spacing given to the wrong measure when an earlier one was deleted.
- Changing song forgets what was picked in the one before: a rig, an open block or effect,
  a string looked at alone, a rig file waiting to be accepted, lyrics with no place. They
  could change the other song.
- A rig, or a rig file waiting to be accepted, stays with its track when other tracks are
  removed.
- An effect added after another was removed no longer opens with the values, the preset or
  the bypass of the removed one.
- An undo while lyrics are marked by ear stops the song and gives back the metronome's
  count-in as it was.
- An effect's or a rig's knob turned with the wheel just before another track is chosen
  changes its own track, not the other.
- Undoing the switch of a whole effect chain remembers which effects were off on their
  own.
- An undo while a tempo point is dragged ends the drag. It went on with the next point.
- Ctrl+Enter in Add track keeps the capo being typed.
- Ctrl+Z works in a written field of a chat's card.
- Dragging a card of a rig's board opens its block, as pressing it does.
- A click on a marker of a recording that slips by a pixel no longer moves it.
- In a recording's markers, the arrows and Enter go on past a repeat.
- A click on a point of a volume, pan or effect lane that slips by a pixel no longer
  changes it, and a point dragged up or down keeps its beat.
- A lane folded because the panel has no room for it opens at the first click.
- A tempo change dragged up or down in the tempo map stays in its measure. Taken left of
  its middle it went to the measure before, and one that shared its measure with another
  could not stay.
- A click that slips by a pixel no longer changes the room or the spacing at a grip of the
  score, moves a loop made by beats, or goes past the start of the section clicked.
- In a low window the last macro of the MIDI pedal's list is in reach.
