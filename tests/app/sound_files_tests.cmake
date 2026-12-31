# SPDX-License-Identifier: AGPL-3.0-or-later
# The sound files' tests open the CLI tests' SoundFont and SFZ instrument, which
# those tests write first.
set_tests_properties("app.sound files: a SoundFont opens and a missing one fails without replacing it"
  PROPERTIES FIXTURES_REQUIRED cli_soundfont)
set_tests_properties("app.sound files: an SFZ instrument plays the basses and the others keep their sound"
  PROPERTIES FIXTURES_REQUIRED cli_sfz)
set_tests_properties("app.sound files: an instrument both parts choose again is still in memory once"
  PROPERTIES FIXTURES_REQUIRED cli_sfz)
set_tests_properties("app.Track panel: a drum track names the kit it plays, and offers its takes"
  PROPERTIES FIXTURES_REQUIRED cli_sfz)
set_tests_properties("app.Settings: the built-in General sound leaves the guitar and bass sounds"
  PROPERTIES FIXTURES_REQUIRED "cli_soundfont;cli_sfz")
