# Architecture Decision Records

One file per decision that constrains future work: `NNNN-short-title.md`,
numbered in order, never renumbered. Superseded ADRs stay, with a link to the
one that replaces them.

| ADR | Title | Status |
|---|---|---|
| [0001](0001-technology-stack.md) | Technology stack | Accepted |
| [0002](0002-juce-as-headless-audio-library.md) | JUCE as a headless audio library | Accepted |
| [0003](0003-headless-verification.md) | Headless verification | Accepted |
| [0004](0004-song-model.md) | Song model | Accepted |
| [0005](0005-undo-with-reversible-commands.md) | Undo with reversible commands | Accepted |
| [0006](0006-native-file-format.md) | Native file format | Accepted |
| [0007](0007-musicxml-import.md) | MusicXML import | Accepted |
| [0008](0008-musicxml-export.md) | MusicXML export | Accepted |
| [0009](0009-midi-import-and-export.md) | MIDI import and export | Accepted |
| [0010](0010-guitar-pro-import.md) | Guitar Pro import | Accepted |
| [0011](0011-notation-engine.md) | Notation engine | Accepted |
| [0012](0012-staff-layout.md) | Staff layout and the display list | Accepted |
| [0013](0013-tablature-and-systems.md) | Tablature layout and staves aligned in systems | Accepted |
| [0014](0014-line-breaking-and-pages.md) | Line breaking, justification and pages | Accepted |
| [0015](0015-score-view.md) | The score view: painting display lists in the app | Accepted |
| [0016](0016-repeats.md) | Repeats and alternate endings | Accepted |
| [0017](0017-sequencer.md) | The sequencer | Accepted |
| [0018](0018-built-in-synthesizer.md) | The built-in synthesizer and offline rendering | Accepted |
| [0019](0019-real-time-playback.md) | Real-time playback | Accepted |
| [0020](0020-track-mix.md) | The track mix | Accepted |
| [0021](0021-keyboard-entry.md) | Keyboard entry at a caret | Accepted |
| [0022](0022-articulations-in-playback.md) | Articulations in playback | Accepted |
| [0023](0023-pitch-articulations.md) | Bends, slides and legato in playback | Accepted |
| [0024](0024-practice-playback.md) | Practice playback: speed, metronome, count-in, loop | Accepted |
| [0025](0025-strums-and-tremolo-picking.md) | Strums and tremolo picking in playback | Accepted |
| [0026](0026-transposition.md) | Transposition | Accepted |
| [0027](0027-copy-and-paste.md) | Copying and pasting measures | Accepted |
| [0028](0028-pitch-detection.md) | Pitch detection for the tuner | Accepted |
| [0029](0029-microphone-input.md) | Microphone input for the tuner | Accepted |
| [0030](0030-translations.md) | Translations of the user interface | Accepted |
| [0031](0031-editing-in-the-app.md) | Editing the song in the app | Accepted |
| [0032](0032-keyboard-entry-in-the-app.md) | Keyboard entry in the app | Accepted |
| [0033](0033-editing-measures-at-the-caret.md) | Editing measures at the caret | Accepted |
| [0034](0034-note-names-at-the-caret.md) | Note names at the caret | Accepted |
| [0035](0035-drum-entry.md) | Drum entry | Accepted |
| [0036](0036-selecting-measures-in-the-app.md) | Selecting measures in the app | Accepted |
| [0037](0037-note-effects-at-the-caret.md) | Note effects at the caret | Accepted |
| [0038](0038-note-effects-in-the-app.md) | Note effects in the app | Accepted |
| [0039](0039-mixer-in-the-song-panel.md) | The mixer in the song panel | Accepted |
| [0040](0040-tuplet-numbers-and-brackets.md) | Tuplet numbers and brackets | Accepted |
| [0041](0041-rhythm-under-tablature.md) | Rhythm under tablature | Accepted |
| [0042](0042-tempo-marks.md) | Tempo marks | Accepted |
| [0043](0043-soundfont-playback.md) | SoundFont playback | Accepted |
| [0044](0044-dynamics-marks.md) | Dynamics marks | Accepted |
| [0045](0045-played-midi-velocities.md) | Played MIDI velocities | Accepted |
| [0046](0046-retuning.md) | Retuning a fretted staff | Accepted |
| [0047](0047-dynamics-at-the-caret.md) | Dynamics at the caret | Accepted |
| [0048](0048-packages.md) | Packages | Accepted |
| [0049](0049-signs-and-jumps.md) | Signs and jumps | Accepted |
| [0050](0050-tuplets-at-the-caret.md) | Tuplets at the caret | Accepted |
| [0051](0051-shared-measures.md) | Measures shared between copies of a song | Accepted |
| [0052](0052-incremental-relayout.md) | Incremental relayout | Accepted |
| [0053](0053-worker-pool.md) | A worker pool for parallel jobs | Accepted |
| [0054](0054-worker-results-from-the-event-loop.md) | Worker results arrive from the event loop | Accepted |
| [0055](0055-bend-forms.md) | Bends of any form at the caret | Accepted |
| [0056](0056-beat-effects-at-the-caret.md) | Beat effects at the caret | Accepted |
| [0057](0057-continuous-view.md) | Continuous view | Accepted |
| [0058](0058-kinds-of-note-effects.md) | Kinds of note effects at the caret | Accepted |
| [0059](0059-song-credits.md) | Song credits | Accepted |
| [0060](0060-whammy-bar-and-bass-techniques.md) | Whammy bar and bass techniques at the caret | Accepted |
| [0061](0061-whammy-bar-and-bass-marks.md) | Whammy bar and bass techniques in the score | Accepted; the labels' places superseded by 0190 |
| [0062](0062-sections.md) | Sections of a song | Accepted |
| [0063](0063-section-marks.md) | Section marks in the score | Accepted |
| [0064](0064-app-icon.md) | The app icon | Accepted |
| [0065](0065-installers.md) | Installers | Accepted |
| [0066](0066-sfz-sampler.md) | SFZ instruments through Ghostnote's own sampler | Accepted |
| [0067](0067-flac-decoder.md) | A FLAC decoder of Ghostnote's own | Accepted |
| [0068](0068-sfz-techniques.md) | Guitar techniques on a library's keyswitches and controllers | Accepted |
| [0069](0069-included-soundfont.md) | MuseScore General comes with the packages | Accepted |
| [0070](0070-sfz-legato.md) | Hammer-ons and pull-offs play a library's legato samples | Accepted |
| [0071](0071-recent-scores.md) | Recent scores | Accepted |
| [0072](0072-included-guitar-sfz.md) | A clean electric guitar SFZ comes with the packages | Accepted |
| [0073](0073-grand-staff.md) | A brace and the barlines join a grand staff | Accepted |
| [0074](0074-pdf-export.md) | PDF export written by Ghostnote | Accepted |
| [0075](0075-guitar-pro-keyboards-grand-staff.md) | Guitar Pro 3-5 keyboards on a grand staff | Accepted |
| [0076](0076-arpeggio-lines.md) | Strums of keyboards are arpeggio lines | Accepted |
| [0077](0077-techniques-of-strings.md) | Techniques of strings go on fretted staves only | Accepted |
| [0078](0078-hairpins.md) | Hairpins | Accepted |
| [0079](0079-grace-notes.md) | Grace notes | Accepted |
| [0080](0080-chord-symbols.md) | Chord symbols | Accepted |
| [0081](0081-beat-text.md) | Beat text | Accepted |
| [0082](0082-gradual-tempo-changes.md) | Gradual tempo changes | Accepted |
| [0083](0083-midi-export-play-order.md) | MIDI export writes the play order | Accepted |
| [0084](0084-lyrics.md) | Lyrics | Accepted |
| [0085](0085-fermatas.md) | Fermatas | Accepted |
| [0086](0086-slurs.md) | Slurs | Accepted |
| [0087](0087-clef-changes.md) | Clef changes | Accepted |
| [0088](0088-tenuto.md) | Tenuto and portato | Accepted |
| [0089](0089-octave-lines.md) | Octave lines | Accepted |
| [0090](0090-trills.md) | Trills | Accepted |
| [0091](0091-mordents-and-turns.md) | Mordents and turns | Accepted |
| [0092](0092-pedal-marks.md) | Pedal marks | Accepted |
| [0093](0093-fingerings.md) | Fingerings | Accepted |
| [0094](0094-staccatissimo.md) | Staccatissimo | Accepted |
| [0095](0095-breath-marks.md) | Breath marks and caesuras | Accepted |
| [0096](0096-split-beats-for-marks-between-beats.md) | Split beats for marks between beats | Accepted |
| [0097](0097-legato-slurs-on-the-standard-staff.md) | Legato slurs on the standard staff | Accepted |
| [0098](0098-slides-on-the-standard-staff.md) | Slides on the standard staff | Accepted |
| [0099](0099-ghost-notes-in-parentheses.md) | Ghost notes in parentheses | Accepted |
| [0100](0100-natural-harmonics-as-diamonds.md) | Natural harmonics as diamonds | Accepted |
| [0101](0101-tremolo-picking-on-the-stem.md) | Tremolo picking on the stem | Accepted; the tablature lane's slashes drawn on a stem by 0190 |
| [0102](0102-measure-repeats.md) | Measure repeats | Accepted |
| [0103](0103-double-barlines.md) | Double barlines | Accepted |
| [0104](0104-triplet-feel.md) | Triplet feel | Accepted |
| [0105](0105-sanitizers.md) | Sanitizers | Accepted |
| [0106](0106-recovery-copies.md) | Recovery copies | Accepted |
| [0107](0107-saving-on-workers.md) | Saving and PDF export on workers | Accepted |
| [0108](0108-window-layout.md) | The window: command bar, song string, tool row and status bar | Accepted |
| [0109](0109-note-effects-palette.md) | The note effects palette | Accepted |
| [0110](0110-job-lanes.md) | One running job and the newest request per flow | Accepted |
| [0111](0111-change-kinds.md) | Edits say what they change | Accepted |
| [0112](0112-preparing-the-player.md) | Preparing the player on a worker | Accepted; the first Play superseded by 0148 |
| [0113](0113-tablature-for-reading.md) | Tablature for reading: larger numbers, and the time signature only when it stands alone | Accepted |
| [0114](0114-dark-page.md) | The page in the dark theme | Accepted; its choice a page for each kind of theme since 0289 |
| [0120](0120-sounds-kept-by-source.md) | Sounds kept by their source when the bank changes | Accepted |
| [0121](0121-history-byte-budget.md) | The undo history is bounded by its size too | Accepted |
| [0122](0122-choosing-and-opening-the-output-device.md) | Choosing the output device and opening it on a worker | Accepted |
| [0123](0123-mark-and-effect-edits-in-core.md) | Measure marks and effects are edited through core | Accepted |
| [0126](0126-the-transport-plays-through-an-output-device.md) | The transport plays through an output device it is given | Accepted |
| [0127](0127-the-editing-session.md) | The editing session lives in core | Accepted |
| [0128](0128-the-caret-editor.md) | What is at the caret has a class of its own | Accepted |
| [0129](0129-the-model-keeps-its-value-types.md) | The model keeps its value types | Accepted |
| [0130](0130-symbols-are-edited-where-they-are-drawn.md) | Symbols are edited where they are drawn | Accepted; the double click superseded by 0178 |
| [0131](0131-the-scores-texts-follow-one-scale.md) | The score's texts follow one scale | Accepted |
| [0132](0132-the-caret-says-the-beat-and-the-string.md) | The caret says the beat and the string | Accepted |
| [0133](0133-bold-marks-and-the-page-across-the-view.md) | Bold marks, and the page across the view | Accepted |
| [0134](0134-ci-time.md) | Where CI's time goes | Accepted; Apple Silicon decided again in 0285 |
| [0135](0135-the-command-palette.md) | The command palette | Accepted |
| [0137](0137-the-window-remembers-its-state.md) | The window remembers its state | Accepted |
| [0138](0138-releases-are-drafted-from-a-tag.md) | Releases are drafted from a tag | Accepted |
| [0139](0139-a-song-from-a-newer-ghostnote-says-what-it-may-lose.md) | A song from a newer Ghostnote says what it may lose | Accepted |
| [0144](0144-release-build-flags.md) | The release build optimised as MSVC's own release | Accepted |
| [0145](0145-what-the-packages-leave-out.md) | What the packages leave out | Accepted |
| [0146](0146-tracks-share-a-soundfont.md) | Tracks share a SoundFont | Accepted |
| [0147](0147-song-json-is-written-as-it-is-walked.md) | song.json is written as it is walked | Accepted |
| [0148](0148-the-first-play-is-prepared-on-a-worker.md) | The first Play is prepared on a worker | Accepted |
| [0150](0150-layout-issues.md) | Layout issues | Accepted |
| [0151](0151-two-voices-on-one-staff.md) | Two voices on one staff | Accepted |
| [0152](0152-layout-adjustments.md) | Layout adjustments | Accepted |
| [0153](0153-layout-settings.md) | Layout settings | Accepted |
| [0160](0160-several-songs-open-at-once.md) | Several songs open at once | Accepted |
| [0170](0170-following-playback-and-the-caret-marks-where-it-starts.md) | Following playback, and the caret marks where it starts | Accepted |
| [0171](0171-staff-size-follows-the-staves-shown.md) | The staff size follows the staves shown | Accepted |
| [0172](0172-the-a-b-loop-on-the-score.md) | The A-B loop on the score | Accepted |
| [0173](0173-the-caret-frames-what-it-marks.md) | The caret frames what it marks, and the cursor hides while the score is worked on | Accepted; the lines over the page in the page's colours since 0289 |
| [0174](0174-the-staves-lines-are-dimmer-on-the-dark-page.md) | The staves' lines are dimmer on the dark page | Accepted; the lines' colour given by each page since 0289 |
| [0175](0175-a-view-shown-before-comes-back-as-it-was.md) | A view shown before comes back as it was | Accepted |
| [0176](0176-nothing-runs-past-the-right-margin.md) | Nothing runs past the right margin | Accepted |
| [0177](0177-guitar-pro-6-drums-by-kit-element.md) | Guitar Pro 6 drums by kit element | Accepted |
| [0178](0178-a-click-edits-a-symbol.md) | A click edits a symbol | Accepted |
| [0180](0180-edits-at-the-caret-say-why-they-are-refused.md) | Edits at the caret say why they are refused | Accepted |
| [0181](0181-the-smoke-test-checks-the-window.md) | The smoke test checks the window | Accepted |
| [0190](0190-palm-mute-tremolo-and-whammy-marks-read-at-a-glance.md) | Palm mute, tremolo and whammy-bar marks read at a glance | Accepted |
| [0191](0191-volume-and-pan-changing-during-the-song.md) | Volume and pan changing during the song | Accepted; shown and edited in the app by 0193 |
| [0192](0192-the-app-asks-github-for-a-newer-ghostnote.md) | The app asks GitHub for a newer Ghostnote | Accepted |
| [0193](0193-volume-and-pan-changes-seen-and-edited-in-the-app.md) | Volume and pan changes seen and edited in the app | Accepted |
| [0194](0194-guitar-pro-3-to-5-mix-transitions-as-gradual-changes.md) | Guitar Pro 3 to 5 mix transitions as gradual changes | Accepted |
| [0195](0195-a-speed-trainer-that-changes-the-speed-at-each-pass.md) | A speed trainer that changes the speed at each pass of the loop | Accepted |
| [0196](0196-strings-and-frets-chosen-so-the-hand-moves-little.md) | Strings and frets chosen so the hand moves little | Accepted |
| [0197](0197-named-loops-kept-with-the-song.md) | Named loops kept with the song | Accepted |
| [0198](0198-the-measure-after-a-jump-outlined-before-it-plays.md) | The measure after a jump outlined before it plays | Accepted |
| [0199](0199-a-midi-pedal-plays-pauses-and-turns-pages.md) | A MIDI pedal plays, pauses and turns pages | Accepted |
| [0200](0200-notes-put-where-a-click-on-the-staff-writes-them.md) | Notes put where a click on the staff writes them | Accepted |
| [0201](0201-tuning-changes-within-a-track.md) | Tuning changes within a track | Accepted |
| [0202](0202-keys-the-player-chooses.md) | Keys the player chooses | Accepted |
| [0203](0203-a-drive-for-overdriven-guitars-on-a-clean-library.md) | A drive for overdriven guitars on a clean library | Accepted |
| [0204](0204-keys-on-keyboards-that-are-not-american.md) | Keys on keyboards that are not American | Accepted |
| [0205](0205-a-keyboard-guide-in-the-app.md) | A keyboard guide in the app | Accepted |
| [0206](0206-a-tracks-sound-by-its-general-midi-program.md) | A track's sound, by its General MIDI program | Accepted |
| [0207](0207-the-soundfont-plays-in-stereo.md) | The SoundFont plays in stereo | Accepted |
| [0208](0208-a-tracks-sound-changing-during-the-song.md) | A track's sound changing during the song | Accepted |
| [0209](0209-text-tablature-import.md) | Text tablature import | Accepted |
| [0210](0210-export-as-audio-streamed-to-the-file.md) | Export as audio, streamed to the file | Accepted |
| [0211](0211-each-played-note-knows-where-it-is-written.md) | Each played note knows where it is written | Accepted |
| [0212](0212-amp-captures-light-by-default-full-on-request.md) | Amp captures: light by default, full on request | Accepted |
| [0213](0213-ghostnote-cli-cases-as-data.md) | The ghostnote-cli cases are data | Accepted |
| [0214](0214-the-app-measures-itself-when-a-check-asks.md) | The app measures itself when a check asks | Accepted |
| [0218](0218-the-edit-steps-declared-in-one-table.md) | The edit steps declared in one table | Accepted |
| [0222](0222-a-quiet-track-runs-no-sound.md) | A track kept quiet by mute or solo runs no sound | Accepted |
| [0226](0226-the-app-is-called-ghostnote.md) | The app is called Ghostnote | Accepted |
| [0227](0227-the-logo-with-engraved-parentheses.md) | The logo with engraved parentheses | Accepted |
| [0230](0230-failures-that-say-how-to-put-the-call-right.md) | Failures that say how to put the call right | Accepted |
| [0231](0231-measures-read-in-a-compact-notation.md) | Measures read in a compact notation, written back by a step | Accepted |
| [0232](0232-the-steps-help-by-sections-and-a-reply-with-what-changed.md) | The steps' help by sections, and a reply with what changed | Accepted |
| [0233](0233-every-app-command-reached-by-a-step-or-the-window.md) | Every command of the app reached by a step, or named as the window's | Accepted |
| [0234](0234-replies-cut-into-pages-and-held-to-their-bytes.md) | Replies cut into pages and held to their bytes | Accepted |
| [0235](0235-every-control-named-and-reached-by-the-tab-key.md) | Every control named and reached by the Tab key | Accepted |
| [0238](0238-every-export-on-the-export-queue.md) | Every export on the export queue | Accepted |
| [0239](0239-musicxml-files-read-part-by-part.md) | MusicXML files read part by part | Accepted |
| [0240](0240-the-soundfonts-voices-counted-its-settings-kept.md) | The SoundFont's voices counted, its settings kept | Accepted |
| [0242](0242-the-views-kept-laid-out-are-bounded-by-their-bytes.md) | The views kept laid out are bounded by their bytes | Accepted |
| [0243](0243-one-entry-lays-out-a-view-on-pages-or-strips.md) | One entry lays out a view on pages or strips | Accepted |
| [0244](0244-a-views-geometry-is-held-once-its-pages-shared.md) | A view's geometry is held once, its pages shared and told apart by address | Accepted |
| [0245](0245-strips-are-stacked-straight.md) | Strips are stacked straight, each from its own top | Accepted |
| [0246](0246-a-measured-start-is-a-persons-start.md) | A measured start is a person's start | Accepted |
| [0247](0247-what-the-welcome-pane-does-not-show-is-made-on-first-use.md) | What the welcome pane does not show is made on first use | Accepted |
| [0248](0248-a-page-is-painted-in-bands-loaded-near-the-view.md) | A page is painted in bands, loaded near the view | Accepted |
| [0250](0250-audio-exported-from-the-window-on-the-export-queue.md) | Audio exported from the window on the export queue | Accepted |
| [0251](0251-audio-files-encoded-and-decoded-through-libsndfile.md) | Audio files encoded and decoded through libsndfile | Accepted |
| [0252](0252-audio-export-one-click-for-the-song-the-rest-on-demand.md) | Audio export: one click for the song, the rest on demand | Accepted |
| [0253](0253-stems-rendered-side-by-side.md) | Stems rendered side by side | Accepted |
| [0254](0254-what-the-first-text-tab-reader-left.md) | What the first text tab reader left | Accepted |
| [0255](0255-tablature-pasted-into-the-app.md) | Tablature pasted into the app | Accepted |
| [0256](0256-reading-options-for-text-tablature.md) | Reading options for text tablature | Accepted |
| [0257](0257-a-midi-guitar-read-a-channel-a-string.md) | A MIDI guitar read a channel a string | Accepted |
| [0258](0258-midi-export-a-channel-a-string.md) | MIDI export a channel a string | Accepted |
| [0260](0260-test-sources-found-by-name-warnings-from-targets.md) | Test sources are found by their names, our sources' warnings from their targets | Accepted |
| [0261](0261-the-apps-command-line-read-in-one-module.md) | The app's command line is read in one module | Accepted |
| [0262](0262-reading-options-show-what-was-asked-last.md) | Reading options show what was asked last | Accepted |
| [0263](0263-values-read-from-words-once-measures-first-and-last.md) | Values read from words once, `--measures` first and last | Accepted |
| [0264](0264-readmes-held-to-what-the-code-declares.md) | READMEs held to what the code declares | Accepted |
| [0265](0265-the-lower-panel.md) | The lower panel | Accepted |
| [0275](0275-guitar-pro-6-to-8-whammy-bar.md) | The whammy bar of Guitar Pro 6 to 8 files | Accepted |
| [0276](0276-guitar-pro-7-and-8-fermatas.md) | The fermatas of Guitar Pro 7 and 8 files | Accepted |
| [0277](0277-what-guitar-pro-import-still-drops.md) | What Guitar Pro import still drops, and why | Accepted |
| [0278](0278-musicxml-transposition-changes.md) | MusicXML transposition changes | Accepted |
| [0279](0279-what-musicxml-import-still-drops.md) | What MusicXML import still drops, and why | Accepted |
| [0280](0280-workflows-pinned-scoped-and-audited.md) | Workflows pinned, scoped and audited | Accepted |
| [0281](0281-packages-attested-by-the-release-workflow.md) | Packages attested by the release workflow | Accepted |
| [0282](0282-documentation-only-pull-requests-build-nothing.md) | Documentation-only pull requests build nothing | Accepted |
| [0283](0283-midi-ranges-and-the-sample-rate-named-once.md) | MIDI ranges and the default sample rate named once | Accepted |
| [0284](0284-which-state-of-the-song-each-follower-holds.md) | Which state of the song each follower holds | Accepted |
| [0285](0285-macos-for-apple-silicon-tried-every-week.md) | macOS for Apple Silicon, tried every week until its runners take jobs | Accepted |
| [0286](0286-the-lower-panels-time-axis-in-one-module.md) | The lower panel's time axis in one module | Accepted |
| [0287](0287-one-track-engine-behind-playback-and-the-offline-render.md) | One track engine behind playback and the offline render | Accepted |
| [0288](0288-themes-each-light-or-dark-chosen-for-each-kind.md) | Themes, each light or dark, one chosen for each kind | Accepted |
| [0289](0289-the-page-the-themes-own-or-one-chosen-for-each-kind.md) | The page, the theme's own or one chosen for each kind | Accepted |
| [0290](0290-the-tuner-widens-with-the-window.md) | The tuner widens with the window | Accepted |
| [0291](0291-one-writer-at-a-time-for-a-file-being-saved.md) | One writer at a time for a file being saved | Accepted |
| [0292](0292-worker-job-failures-settle-their-lane.md) | Worker job failures settle their lane | Accepted |
| [0293](0293-unique-temporaries-for-each-audio-export.md) | Unique temporaries for each audio export | Accepted |
| [0294](0294-audio-commands-survive-an-older-callback.md) | Audio commands survive an older callback | Accepted |
| [0295](0295-every-worker-job-settles-its-caller.md) | Every worker job settles its caller | Accepted |
| [0296](0296-supported-systems.md) | Supported systems for Ghostnote 1.0 | Accepted |
| [0297](0297-a-tracks-mix-changes-asked-and-settled-in-core.md) | A track's mix changes asked and settled in core | Accepted |
| [0298](0298-volume-and-pan-lanes-in-the-lower-panel.md) | Volume and pan lanes in the lower panel | Accepted |
| [0300](0300-the-piano-roll-notes-lane.md) | The piano roll notes lane | Accepted |
| [0301](0301-velocity-from-the-score-in-the-dynamics-lane.md) | Velocity from the score in the dynamics lane | Accepted |
| [0302](0302-piano-roll-note-editing.md) | Interactive piano roll note editing | Accepted |
| [0303](0303-per-note-velocity.md) | Per-note velocity offset and override | Accepted |
| [0304](0304-output-device-session.md) | Output device session behind AudioController | Accepted |
| [0305](0305-document-set-close-coordination.md) | Tab close and quit coordination inside DocumentSet | Accepted |
| [0307](0307-segment-heap-for-the-windows-app.md) | Segment heap for the Windows app | Accepted |
| [0340](0340-mixing-effects-chains-buses-and-the-master.md) | Mixing effects: chains, buses and the master | Accepted |
| [0341](0341-the-equaliser-matched-filters-and-bands.md) | The equaliser: matched filters and bands | Accepted |
| [0342](0342-effect-parameters-changing-during-the-song.md) | Effect parameters changing during the song | Accepted |
| [0360](0360-every-reader-ends-in-one-finish.md) | Every reader ends in one finish | Accepted |
| [0367](0367-optional-checks-run-for-what-they-check.md) | Optional checks run only for the files they check | Accepted |

## Template

```markdown
# NNNN. Title

- Status: Proposed | Accepted | Superseded by NNNN
- Date: YYYY-MM-DD

## Context
What forces are at play.

## Decision
What we do.

## Consequences
What becomes easier, harder, or must be watched.
```
