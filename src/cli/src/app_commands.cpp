// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's commands and how ghostnote-cli reaches each (ADR-0233).
#include "app_commands.hpp"

#include <array>
#include <span>
#include <string_view>

namespace ghostnote::cli {

namespace {

// A command that steps do, and the ghostnote-cli command that does it besides.
constexpr AppCommand byStep(std::string_view id, std::string_view steps,
                            std::string_view command = {}) {
    return AppCommand{.id = id, .steps = steps, .window = {}, .command = command};
}

// A command of the window's own, and why.
constexpr AppCommand inWindow(std::string_view id, std::string_view why,
                              std::string_view command = {}) {
    return AppCommand{.id = id, .steps = {}, .window = why, .command = command};
}

constexpr std::array<std::string_view, 5> kReasons{"playing", "view", "files", "settings", "help"};

constexpr auto kCommands = std::to_array<AppCommand>({
    // ---- The menus, in their order (src/app/qml/Main.qml) ----
    inWindow("file.new", "files", "new"),
    inWindow("file.open", "files", "import"),
    inWindow("menu: File > Open recent > a song", "files", "import"),
    inWindow("menu: File > Open recent > Clear the list", "files"),
    inWindow("file.close", "files"),
    inWindow("file.save", "files", "edit --out"),
    inWindow("file.saveAs", "files", "edit --out"),
    inWindow("file.exportPdf", "files", "render --pdf"),
    inWindow("file.exportMusicXml", "files", "export"),
    inWindow("file.exportMidi", "files", "export"),
    inWindow("file.exportMidiStrings", "files", "export --string-channels"),
    inWindow("file.exportAudio", "files", "render-audio"),
    inWindow("file.exportAudioNow", "files", "render-audio"),
    inWindow("file.quit", "files"),
    byStep("edit.undo", "undo"),
    byStep("edit.redo", "redo"),
    byStep("edit.copy", "copy <m> <n> [track <t> [<count>]]"),
    byStep("edit.paste", "paste <m> [track <t>]"),
    byStep("edit.pasteAsNew", "paste <m> [track <t>] insert"),
    inWindow("edit.pasteTablature", "files", "import"),
    inWindow("edit.readingOptions", "files", "import"),
    inWindow("edit.selectAll", "view"),
    byStep("edit.insertMeasure", "insert-measures <at>"),
    byStep("edit.deleteMeasure", "remove-measures <at>"),
    byStep("edit.insertMode", "typing <insert|overwrite>"),
    byStep("edit.notesByClick", "pitch <C|D|E|F|G|A|B><octave> [add]"),
    inWindow("edit.secondDigitShort", "settings"),
    inWindow("edit.secondDigitLong", "settings"),
    inWindow("edit.secondDigitUntilKey", "settings"),
    byStep("edit.fillWithRests", "fill-rests <track> <first> [last]"),
    byStep("edit.chooseFrets", "fretting [measures <m> <n>] [tracks <t>...]", "fretting"),
    inWindow("edit.measureIssues", "view", "find --issues"),
    byStep("edit.swapVoices12", "swap-voices 1 2"),
    byStep("edit.clearVoice", "clear-voice"),
    byStep("edit.measure",
           "time <m> <N/D>, key <m> <key>, tempo-from <m> <bpm|none>, "
           "tempo-gradual <m> <on|off>, feel <m> <feel>, repeat <m> [start] [end <times>], "
           "ending <m> <time>..., sign <m> <sign>..., jump <m> <jump> [<then>], "
           "section <m> [name], clef <clef>, simile <1|2|none>, tuning <track> <notes> from <m>, "
           "insert-measures <at>, remove-measures <at>"),
    byStep("edit.chord", "chord <name|none>"),
    byStep("edit.text", "text <words|none>"),
    byStep("edit.lyrics", "lyrics <verse> <measure> <text>"),
    byStep("edit.mix", "mix-change <track> <m> <volume|pan> <value|none> [at <n/d>] [gradual]"),
    inWindow("edit.keys", "settings"),
    inWindow("view.notation", "view", "render --view standard"),
    inWindow("view.tablature", "view", "render --view tab"),
    inWindow("view.both", "view", "render --view both"),
    inWindow("view.page", "view", "render --layout page"),
    inWindow("view.continuous", "view", "render --layout scroll"),
    inWindow("view.themeSystem", "view"),
    inWindow("view.themeLight", "view"),
    inWindow("view.themeDark", "view"),
    inWindow("menu: View > Theme > Light theme > a theme", "view"),
    inWindow("menu: View > Theme > Dark theme > a theme", "view"),
    inWindow("menu: View > Theme > Page in light themes > As the theme", "view"),
    inWindow("menu: View > Theme > Page in light themes > a page", "view"),
    inWindow("menu: View > Theme > Page in dark themes > As the theme", "view"),
    inWindow("menu: View > Theme > Page in dark themes > a page", "view"),
    inWindow("view.zoomIn", "view"),
    inWindow("view.zoomOut", "view"),
    inWindow("view.fitWidth", "view"),
    inWindow("view.noteEffects", "view"),
    inWindow("view.songAndTracks", "view"),
    inWindow("view.allTracks", "view"),
    inWindow("view.dimInactiveVoices", "view"),
    inWindow("view.tuner", "view", "listen"),
    inWindow("view.tracks", "view"),
    inWindow("view.pianoRoll", "view", "sequence --notes"),
    inWindow("panel.zoomIn", "view"),
    inWindow("panel.zoomOut", "view"),
    inWindow("panel.wholeSong", "view"),
    inWindow("panel.lane*", "view"),
    inWindow("view.nextSong", "view"),
    inWindow("view.previousSong", "view"),
    byStep("layout.moreRoom", "room <spaces|none>"),
    byStep("layout.lessRoom", "room <spaces|none>"),
    byStep("layout.noRoom", "room none"),
    byStep("layout.looser", "measure-spacing <m> <percent 50..200|none> [track <t>]"),
    byStep("layout.tighter", "measure-spacing <m> <percent 50..200|none> [track <t>]"),
    byStep("layout.spacedAsOthers", "measure-spacing <m> none [track <t>]"),
    byStep("layout.systemBreak", "break <m> system [track <t>]"),
    byStep("layout.pageBreak", "break <m> page [track <t>]"),
    byStep("layout.keepWithBefore", "break <m> keep [track <t>]"),
    byStep("layout.breakAsItFalls", "break <m> auto [track <t>]"),
    byStep("layout.lockBreaks", "lock-breaks [<first> <last>] [track <t>]"),
    byStep("layout.unlockBreaks", "unlock-breaks [<first> <last>] [track <t>]"),
    byStep("layout.clearAdjustments",
           "reset-layout <first> <last> <room|spacing|breaks|all> [track <t>]"),
    inWindow("layout.showAdjustments", "view", "render --marks"),
    byStep("layout.settings", "layout-settings <setting> <value>"),
    inWindow("sound.play", "playing", "play"),
    inWindow("sound.stop", "playing"),
    inWindow("sound.loop", "playing", "play --loop"),
    inWindow("menu: Sound > Saved loops > a loop", "playing", "play --loop-named"),
    byStep("menu: Sound > Saved loops > Save the A-B loop", "loop <first> <last> <name>"),
    byStep("menu: Sound > Saved loops > Remove a saved loop > a loop", "unloop <name>"),
    inWindow("sound.follow", "view"),
    inWindow("sound.metronome", "playing", "play --metronome"),
    inWindow("sound.countIn", "playing", "play --count-in"),
    inWindow("sound.pedal", "settings", "pedal"),
    inWindow("sound.trainer", "playing", "trainer"),
    inWindow("sound.slower", "playing", "play --speed"),
    inWindow("sound.faster", "playing", "play --speed"),
    byStep("sound.removeChange", "mix-change <track> <m> program none"),
    inWindow("sound.soundFont", "playing", "play --soundfont"),
    inWindow("sound.includedSoundFont", "playing", "play"),
    inWindow("sound.guitarSfz", "playing", "play --sfz"),
    inWindow("sound.includedGuitar", "playing", "play"),
    inWindow("sound.bassSfz", "playing", "play --sfz"),
    inWindow("sound.builtinSynth", "playing", "play"),
    inWindow("menu: Sound > Output > System default", "playing", "play"),
    inWindow("menu: Sound > Output > Looking for devices", "playing", "devices"),
    inWindow("menu: Sound > Output > a device", "playing", "play --device"),
    inWindow("sound.testTone", "playing", "tone"),
    inWindow("help.findCommand", "help"),
    inWindow("help.keyboardGuide", "help"),
    inWindow("help.checkUpdates", "help", "update-check"),
    inWindow("help.checkUpdatesAtStart", "settings"),
    inWindow("help.about", "help", "version"),

    // ---- The command palette's own (src/app/qml/CommandPalette.qml) ----
    byStep("entry.value.*", "duration <d>"),
    byStep("entry.longer", "duration <d>"),
    byStep("entry.shorter", "duration <d>"),
    byStep("entry.dot", "duration <d>"),
    byStep("entry.tuplet.*", "duration <d>"),
    byStep("entry.tuplet.none", "duration <d>"),
    byStep("entry.voice.*", "voice <1-4>"),
    byStep("entry.rest", "insert-rest"),
    byStep("entry.delete", "delete"),
    byStep("entry.deleteBeat", "delete-beat"),
    byStep("entry.up", "shift 1"),
    byStep("entry.down", "shift -1"),
    byStep("entry.octaveUp", "shift 12"),
    byStep("entry.octaveDown", "shift -12"),
    byStep("entry.stringUp", "string up"),
    byStep("entry.stringDown", "string down"),
    byStep("entry.drum", "drum [key]"),
    byStep("effect.*", "effect <name>"),
    byStep("bend.form.*", "bend <none|bend|release|pre-bend|pre-release> [cents]"),
    byStep("bend.amount.*", "bend <none|bend|release|pre-bend|pre-release> [cents]"),
    byStep("whammy.form.*", "whammy <dive|dip|pre-dive|return|none> [cents]"),
    byStep("whammy.amount.*", "whammy <dive|dip|pre-dive|return|none> [cents]"),
    byStep("slide.in.*", "slide-in <from-below|from-above|none>"),
    byStep("slide.out.*", "slide-out <shift|legato|downwards|upwards|none>"),
    byStep("harmonic.*", "harmonic <kind>"),
    byStep("vibrato.slight", "vibrato slight"),
    byStep("vibrato.wide", "vibrato wide"),
    byStep("accent.accent", "accent accent"),
    byStep("accent.marcato", "accent marcato"),
    byStep("trill", "trill <on|semitones|none> [16|32|64]"),
    byStep("ornament.mordent", "ornament mordent"),
    byStep("ornament.upper", "ornament upper-mordent"),
    byStep("ornament.turn", "ornament turn"),
    byStep("ornament.inverted", "ornament inverted-turn"),
    byStep("grace", "grace <semitones> [duration] [on]"),
    byStep("fingering", "fingering <1|2|3|4|5|t|none>..."),
    byStep("pluck", "pluck <p|i|m|a|c|none>"),
    byStep("dynamic.*", "dynamic <ppp|pp|p|mp|mf|f|ff|fff>"),
    byStep("hairpin.crescendo", "hairpin crescendo"),
    byStep("hairpin.diminuendo", "hairpin diminuendo"),
    byStep("fermata.short", "fermata short"),
    byStep("fermata.normal", "fermata normal"),
    byStep("fermata.long", "fermata long"),
    byStep("ottava.up", "ottava <8va|15ma>"),
    byStep("ottava.down", "ottava <8vb|15mb>"),
    byStep("slur", "slur <on|none>"),
    byStep("pedal", "pedal <down|change|none>"),
    byStep("breath", "breath <comma|caesura|none>"),
    byStep("tremolo.8", "tremolo 8"),
    byStep("tremolo.16", "tremolo 16"),
    byStep("tremolo.32", "tremolo 32"),
    byStep("strum.down", "strum down"),
    byStep("strum.up", "strum up"),
    byStep("stroke.down", "pick down"),
    byStep("stroke.up", "pick up"),
    byStep("bass.*", "bass <tap|slap|pop|none>"),
    byStep("goto.first", "caret <track> 0 0"),
    byStep("goto.last", "caret <track> <m> 0"),
    byStep("goto.next", "next-measure"),
    byStep("goto.previous", "previous-measure"),
    byStep("goto.section.*", "caret <track> <m> 0"),
    inWindow("track.all", "view", "render --tracks all"),
    inWindow("track.*", "view", "render --track"),
    byStep("typed.measure", "caret <track> <m> 0"),
    byStep("typed.tempo", "tempo-from <m> <bpm|none>"),
    byStep("typed.time", "time <m> <N/D>"),
});

} // namespace

std::span<const AppCommand> appCommands() noexcept {
    return kCommands;
}

std::span<const std::string_view> windowReasons() noexcept {
    return kReasons;
}

} // namespace ghostnote::cli
