# ghostnote: the Qt Quick desktop application. Qt draws, JUCE plays (ADR-0002);
# the app talks to audio only through ghostnote::audio_juce's plain C++ API.
qt_standard_project_setup(REQUIRES 6.12
  I18N_SOURCE_LANGUAGE en
  I18N_TRANSLATED_LANGUAGES es)

# Painting of display lists and the list models the views show, in a library
# of their own so that tests link them without the QML application.
add_library(ghostnote_app_view STATIC
  src/chat_keys.cpp
  src/chat_keys.hpp
  src/chat_server.cpp
  src/chat_server.hpp
  src/chord_explorer_model.cpp
  src/chord_explorer_model.hpp
  src/chord_library_model.cpp
  src/chord_library_model.hpp
  src/command_line.cpp
  src/command_search.cpp
  src/compressor_geometry.cpp
  src/console_layout.cpp
  src/track_layout.cpp
  src/saturation_geometry.cpp
  src/reverb_geometry.cpp
  src/delay_geometry.cpp
  src/transient_geometry.cpp
  src/multiband_geometry.cpp
  src/decibel_scale.cpp
  src/dynamics_lane.cpp
  src/effect_pages.cpp
  src/effect_shape.cpp
  src/effect_view.cpp
  src/eq_geometry.cpp
  src/failure_text.hpp
  src/failure_words.cpp
  src/general_midi.cpp
  src/included_sound.cpp
  src/instrument_catalogue.cpp
  src/instrument_catalogue.hpp
  src/instrument_choices.cpp
  src/instrument_choices.hpp
  src/instrument_view.cpp
  src/instrument_view.hpp
  src/key_map.cpp
  src/keyboard_guide.cpp
  src/knob_geometry.cpp
  src/layout_memories.cpp
  src/lower_panel.cpp
  src/lyric_row_geometry.cpp
  src/meter_bars.cpp
  src/mix_changes.cpp
  src/mix_lane.cpp
  src/notes_lane.cpp
  src/output_device_session.cpp
  src/page_bands.cpp
  src/panel_layout.cpp
  src/personal_tunings_model.cpp
  src/personal_tunings_model.hpp
  src/preferences.cpp
  src/preferences.hpp
  src/recent_scores.cpp
  src/recording_lane.cpp
  src/recovery_store.cpp
  src/rig_library.cpp
  src/rig_library.hpp
  src/rig_board_geometry.cpp
  src/rig_board_geometry.hpp
  src/rig_board_layout.cpp
  src/rig_board_layout.hpp
  src/rig_strip.cpp
  src/rig_strip.hpp
  src/roll_guide.cpp
  src/score_key_rules.cpp
  src/score_marks.cpp
  src/score_marks.hpp
  src/score_painter.cpp
  src/score_style.cpp
  src/score_style_settings.cpp
  src/score_style_settings.hpp
  src/song_states.cpp
  src/song_template_chooser.cpp
  src/song_template_chooser.hpp
  src/symbol_catalogue.cpp
  src/symbol_catalogue.hpp
  src/symbol_preferences.cpp
  src/symbol_preferences.hpp
  src/symbol_sample.cpp
  src/symbol_sample.hpp
  src/symbol_table.hpp
  src/tempo_map_model.cpp
  src/text_readings.cpp
  src/themes.cpp
  src/track_icons.cpp
  src/track_colours.cpp
  src/track_list.cpp
  src/translations.cpp
  src/translations.hpp
  src/updates.cpp
  src/window_state.cpp)
target_include_directories(ghostnote_app_view PUBLIC src)
# Qt Network asks GitHub whether a newer Ghostnote is out (ADR-0192).
target_link_libraries(ghostnote_app_view PUBLIC Qt6::Gui ghostnote::audio ghostnote::notation ghostnote::update ghostnote::chat PRIVATE ghostnote::io ghostnote::files Qt6::Concurrent Qt6::Network)
if(WIN32)
  target_link_libraries(ghostnote_app_view PRIVATE advapi32)
elseif(APPLE)
  target_link_libraries(ghostnote_app_view PRIVATE "-framework Security" "-framework CoreFoundation")
endif()
ghostnote_own_source_warnings(ghostnote_app_view)

# The app icon (ADR-0064), drawn from icons/ghostnote.svg (and icons/ghostnote-small.svg
# up to 24 pixels, ADR-0227) at build time by a tool of its own: PNG images for
# the window, an .ico file for the Windows executable and an .icns file for the
# macOS bundle. Linux desktops take the SVG itself.
add_library(ghostnote_app_icon STATIC src/app_icon.cpp)
target_include_directories(ghostnote_app_icon PUBLIC src)
target_link_libraries(ghostnote_app_icon PUBLIC Qt6::Gui Qt6::Svg)
ghostnote_source_warnings(src/app_icon.cpp)

add_executable(ghostnote_icon_files tools/icon_files.cpp)
set_target_properties(ghostnote_icon_files PROPERTIES OUTPUT_NAME ghostnote-icon-files)
target_link_libraries(ghostnote_icon_files PRIVATE ghostnote_app_icon)
ghostnote_source_warnings(tools/icon_files.cpp)

set(GHOSTNOTE_ICON_DIR "${CMAKE_CURRENT_BINARY_DIR}/icon")
set(_ghostnote_icon_pngs)
foreach(size IN ITEMS 16 24 32 48 64 128 256)
  list(APPEND _ghostnote_icon_pngs "${GHOSTNOTE_ICON_DIR}/ghostnote-${size}.png")
endforeach()
add_custom_command(
  OUTPUT ${_ghostnote_icon_pngs} "${GHOSTNOTE_ICON_DIR}/ghostnote.ico" "${GHOSTNOTE_ICON_DIR}/ghostnote.icns"
  # On Windows the tool finds the Qt libraries on PATH.
  COMMAND "${CMAKE_COMMAND}" -E env --modify "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    "$<TARGET_FILE:ghostnote_icon_files>" "${CMAKE_CURRENT_SOURCE_DIR}/icons/ghostnote.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/icons/ghostnote-small.svg" "${GHOSTNOTE_ICON_DIR}"
  DEPENDS ghostnote_icon_files icons/ghostnote.svg icons/ghostnote-small.svg
  COMMENT "Drawing the app icon"
  VERBATIM)

# The app's C++ types and its QML files: the QML module Ghostnote.App, built as
# a static library with a static plugin. The executable imports the plugin
# (main.cpp) and the app tests link the library, so each source is compiled
# once (ADR-0390).
qt_add_library(ghostnote_app_qml STATIC)

# The theme is one object shared by every QML file.
set_source_files_properties(qml/Theme.qml qml/MixerStyle.qml qml/Icons.qml qml/ActionLabels.qml qml/RigIcons.qml qml/PanelNames.qml qml/TrackIconNames.qml qml/BlockBarState.qml qml/PreferencesCatalog.qml
  PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(ghostnote_app_qml
  URI Ghostnote.App
  VERSION 1.0
  # Its qmldir in a folder of the URI's path, where Qt's tools look for it.
  OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Ghostnote/App"
  QML_FILES
    qml/Main.qml
    qml/MakeAhead.qml
    qml/Theme.qml
    qml/Icons.qml
    qml/CommandBar.qml
    qml/PanelRail.qml
    qml/ActionLabels.qml
    qml/PanelNames.qml
    qml/PanelMenu.qml
    qml/PanelFold.qml
    qml/PanelTab.qml
    qml/TabIcon.qml
    qml/MenuTiles.qml
    qml/MenuAct.qml
    qml/MenuStepper.qml
    qml/MenuPlace.qml
    qml/PanelAct.qml
    qml/MenuGroups.qml
    qml/MenuPane.qml
    qml/MenuArt.qml
    qml/MenuPreviews.qml
    qml/HeadTools.qml
    qml/HeadTool.qml
    qml/HeadChoice.qml
    qml/HeadSplit.qml
    qml/HeadTrack.qml
    qml/PanelWindow.qml
    qml/PanelLoader.qml
    qml/SongString.qml
    qml/TimelineOptions.qml
    qml/Readout.qml
    qml/StatusBar.qml
    qml/ChordLoupe.qml
    qml/StaffPlan.qml
    qml/StatusNotices.qml
    qml/UndoTip.qml
    qml/ScoreNoteTools.qml
    qml/ScoreOrientationMenu.qml
    qml/AppMenuBar.qml
    qml/AppMenu.qml
    qml/PreviewCard.qml
    qml/PreviewLowerPanel.qml
    qml/MeasureSample.qml
    qml/MeasureStrip.qml
    qml/StringPreview.qml
    qml/SwitchRow.qml
    qml/SwitchTrack.qml
    qml/LevelPreview.qml
    qml/NoteOptions.qml
    qml/PopupComboBox.qml
    qml/AppMenuItem.qml
    qml/AppMenuSeparator.qml
    qml/Picker.qml
    qml/Scroll.qml
    qml/SidewaysWheel.qml
    qml/Field.qml
    qml/Stepper.qml
    qml/StoredField.qml
    qml/FocusFollower.qml
    qml/FocusRing.qml
    qml/TempoStepper.qml
    qml/Fader.qml
    qml/Chip.qml
    qml/TextButton.qml
    qml/Sheet.qml
    qml/AppDialog.qml
    qml/PlacesDialog.qml
    qml/Elevation.qml
    qml/ToolTipStyle.qml
    qml/ScoreBarline.qml
    qml/MeasureBatchDialog.qml
    qml/SectionPassageDialog.qml
    qml/ScoreView.qml
    qml/EntryBar.qml
    qml/EntryGroup.qml
    qml/DynamicPicker.qml
    qml/EffectsPalette.qml
    qml/CurveEditor.qml
    qml/SpreadEditor.qml
    qml/PaletteCard.qml
    qml/PaletteDynamics.qml
    qml/PaletteForms.qml
    qml/PaletteIndex.qml
    qml/PaletteInfo.qml
    qml/PaletteKey.qml
    qml/PaletteListen.qml
    qml/PaletteLit.qml
    qml/PaletteNote.qml
    qml/PaletteOverview.qml
    qml/PalettePicture.qml
    qml/PalettePopup.qml
    qml/PaletteResults.qml
    qml/PaletteSection.qml
    qml/PaletteSign.qml
    qml/PaletteStrip.qml
    qml/CommandPalette.qml
    qml/CommandRow.qml
    qml/KeyCap.qml
    qml/MeasurePopup.qml
    qml/MixPopup.qml
    qml/GripCard.qml
    qml/RecoveryDialog.qml
    qml/ChordExplorer.qml
    qml/ChordBoard.qml
    qml/ChordKeys.qml
    qml/WordsPopup.qml
    qml/LyricSheetPane.qml
    qml/SignatureFields.qml
    qml/NoteTechniques.qml
    qml/SymbolMenu.qml
    qml/ColourSwatch.qml
    qml/SymbolSwatches.qml
    qml/SymbolTiles.qml
    qml/WelcomePane.qml
    qml/SegmentedControl.qml
    qml/IconButton.qml
    qml/IconTip.qml
    qml/Icon.qml
    qml/Logo.qml
    qml/PublisherLogo.qml
    qml/MusicSymbol.qml
    qml/ChatPane.qml
    qml/ChatMark.qml
    qml/ChatProposal.qml
    qml/ChatPicker.qml
    qml/ChatSettings.qml
    qml/ChatServices.qml
    qml/ChatThread.qml
    qml/ChatWelcome.qml
    qml/TunerPane.qml
    qml/TunerControls.qml
    qml/TunerDial.qml
    qml/TunerHead.qml
    qml/TunerNote.qml
    qml/TunerReference.qml
    qml/TunerSettings.qml
    qml/TunerStrings.qml
    qml/UpdatesDialog.qml
    qml/LayoutSettingsDialog.qml
    qml/SongPane.qml
    qml/SongDetails.qml
    qml/SongStart.qml
    qml/SongOutline.qml
    qml/PlayingStyleFields.qml
    qml/TuningFields.qml
    qml/RetuneDialog.qml
    qml/TuningPicker.qml
    qml/PracticeControls.qml
    qml/PedalDialog.qml
    qml/ReadingOptionsDialog.qml
    qml/LowerPanel.qml
    qml/RollDot.qml
    qml/RollHead.qml
    qml/RollHint.qml
    qml/RollShowMenu.qml
    qml/RollState.qml
    qml/RollStrip.qml
    qml/RollTools.qml
    qml/RollTour.qml
    qml/SongMap.qml
    qml/PercussionPane.qml
    qml/PlayLegend.qml
    qml/InstrumentPane.qml
    qml/InstrumentShow.qml
    qml/PercussionControls.qml
    qml/PercussionStage.qml
    qml/PercussionInspector.qml
    qml/PercussionPattern.qml
    qml/StrokeDiagram.qml
    qml/StrokeButton.qml
    qml/DrumTarget.qml
    qml/PercussionKit.qml
    qml/PercussionMicrophones.qml
    qml/PercussionMixer.qml
    qml/PercussionMap.qml
    qml/PercussionPads.qml
    qml/TrackIconNames.qml
  qml/TrackIconPicker.qml
    qml/TrackColourPopup.qml
    qml/AppMenuHeading.qml
    qml/MuteSolo.qml
    qml/SightPane.qml
    qml/TrackHand.qml
    qml/TrackNameLabel.qml
    qml/TrackPan.qml
    qml/TrackRowMenu.qml
    qml/TrackVolume.qml
    qml/TrackTile.qml
    qml/TracksPane.qml
    qml/TracksMaster.qml
    qml/TracksTable.qml
    qml/HeadZoom.qml
    qml/TrackMeterFader.qml
    qml/MixValue.qml
    qml/MixerOptions.qml
    qml/PanDial.qml
    qml/MixerStyle.qml
    qml/MixerDialog.qml
    qml/MixerMenu.qml
    qml/TrackTimeline.qml
    qml/EffectsConsole.qml
    qml/ConsoleButton.qml
    qml/ConsoleStrip.qml
    qml/ConsoleSlider.qml
    qml/GestureSlider.qml
    qml/HeldDrag.qml
    qml/HoldToCompare.qml
    qml/ConsolePan.qml
    qml/ConsoleSideRack.qml
    qml/ConsoleFader.qml
    qml/ConsoleAutomation.qml
    qml/ConsoleInspector.qml
    qml/ConsoleInsert.qml
    qml/ConsoleSend.qml
    qml/ConsoleGlance.qml
    qml/ConsoleInputs.qml
    qml/ConsoleMap.qml
    qml/ConsoleChainList.qml
    qml/EffectsBar.qml
    qml/EffectsEmpty.qml
    qml/ChannelMenu.qml
    qml/ConsoleChannel.qml
    qml/ConsoleInput.qml
    qml/ConsolePanBar.qml
    qml/ConsoleSwitches.qml
    qml/EffectAddMenu.qml
    qml/EffectBar.qml
    qml/EffectGrip.qml
    qml/EffectMenu.qml
    qml/EffectSheet.qml
    qml/EffectTile.qml
    qml/TrackJoint.qml
    qml/TrackLine.qml
    qml/TrackMenu.qml
    qml/TrackMenuItem.qml
    qml/TrackMixer.qml
    qml/TrackMixerRow.qml
    qml/TrackOutput.qml
    qml/TrackView.qml
    qml/EffectPane.qml
    qml/EffectFace.qml
    qml/EffectGraph.qml
    qml/ExampleMark.qml
    qml/EffectCell.qml
    qml/EffectControls.qml
    qml/EffectTabs.qml
    qml/ConsoleLink.qml
    qml/ShapeView.qml
    qml/EffectPresetPopup.qml
    qml/RigPane.qml
    qml/RigIcons.qml
    qml/RigToolbar.qml
    qml/RigTool.qml
    qml/RigWorkspace.qml
    qml/RigSurface.qml
    qml/RigHardware.qml
    qml/RigLook.qml
    qml/RigDetails.qml
    qml/RigRoute.qml
    qml/RigInspector.qml
    qml/RigInspectorBar.qml
    qml/RigControl.qml
    qml/RigQuickCard.qml
    qml/RigDial.qml
    qml/RigCable.qml
    qml/RigCatalog.qml
    qml/RigLibrary.qml
    qml/RigMiniature.qml
    qml/RigPlate.qml
    qml/RigLayout.js
    qml/RigBrowserView.qml
    qml/RigStrip.qml
    qml/RigBoard.qml
    qml/RigBoardCard.qml
    qml/BlockBar.qml
    qml/ClipLight.qml
    qml/BlockBarState.qml
    qml/RigSnapshots.qml
    qml/RigMacros.qml
    qml/RigPathsCard.qml
    qml/RigMiniCard.qml
    qml/EffectHeader.qml
    qml/LaterMenu.qml
    qml/MenuRows.qml
    qml/MeterStrip.qml
    qml/EffectView.qml
    qml/CompressorView.qml
    qml/AxisMarks.qml
    qml/CrossoverHandle.qml
    qml/PlotHandle.qml
    qml/PlotLegend.qml
    qml/SaturationView.qml
    qml/ReverbView.qml
    qml/DelayView.qml
    qml/LimiterView.qml
    qml/MultibandView.qml
    qml/TrackCard.qml
    qml/TransientView.qml
    qml/UtilityView.qml
    qml/CaptureView.qml
    qml/CabinetView.qml
    qml/FileCard.qml
    qml/FilesNotice.qml
    qml/ResponseCurve.qml
    qml/EqView.qml
    qml/MacroKnobs.qml
    qml/Knob.qml
    qml/KnobField.qml
    qml/AddTrackDialog.qml
  qml/AddTrackFamilies.qml
  qml/AddTrackGrid.qml
  qml/AddTrackLook.qml
  qml/AddTrackOption.qml
  qml/AddTrackPick.qml
  qml/AddTrackSample.qml
  qml/AddTrackSetup.qml
  qml/AddTrackSounds.qml
  qml/AddTrackStrip.qml
  qml/AddTrackTunings.qml
    qml/KeysDialog.qml
    qml/PreferencesCatalog.qml
    qml/PreferencesDialog.qml
    qml/PreferencesSearch.js
    qml/SearchText.js
    qml/PreferenceValues.qml
    qml/PreferenceRow.qml
    qml/PreferenceControl.qml
    qml/MarkControl.qml
    qml/PreferenceArt.qml
    qml/PreferenceStage.qml
    qml/PreferencePreview.qml
    qml/PreviewLook.qml
    qml/PreviewSheet.qml
    qml/PreviewTab.qml
    qml/PreviewTimeline.qml
    qml/PreviewWindow.qml
    qml/SoundLibraries.qml
    qml/AudioExportDialog.qml
    qml/KeyboardGuide.qml
    qml/PlainLabel.qml
    qml/CutTip.qml
    qml/SongTabs.qml
    qml/SongTemplateDialog.qml
    qml/ProgramMenu.qml
    qml/TempoMapPopover.qml
    qml/TempoPlot.qml
    qml/TempoPointList.qml
  RESOURCES
    rig/board-comp.png
    rig/board-drive.png
    rig/board-delay.png
    rig/board-reverb.png
    rig/board-cab.png
    tuner/classic.svg
    tuner/inline.svg
    tuner/nut.svg
    tuner/peg.svg
    tuner/post.svg
    rig/american-dial.png
    rig/american-off.png
    rig/american-on.png
    rig/american-mini.png
    rig/bloom-mini.png
    rig/british-mini.png
    rig/chime-mini.png
    rig/edge-mini.png
    rig/forge-mini.png
    rig/modern-mini.png
    rig/roar-mini.png
    rig/sunset-mini.png
    rig/american.png
    rig/bloom-dial.png
    rig/bloom-off.png
    rig/bloom-on.png
    rig/bloom.png
    rig/boost.png
    rig/british-dial.png
    rig/british-off.png
    rig/british-on.png
    rig/british.png
    rig/cabinet.png
    rig/chime-dial.png
    rig/chime-off.png
    rig/chime-on.png
    rig/chime.png
    rig/chorus.png
    rig/comp.png
    rig/delay.png
    rig/edge-dial.png
    rig/edge-off.png
    rig/edge-on.png
    rig/edge.png
    rig/eq.png
    rig/filter.png
    rig/foot.png
    rig/forge-dial.png
    rig/forge-off.png
    rig/forge-on.png
    rig/forge.png
    rig/grid.png
    rig/jack.png
    rig/modern-dial.png
    rig/modern-off.png
    rig/modern-on.png
    rig/modern.png
    rig/pedal.png
    rig/red.png
    rig/reverb.png
    rig/roar-dial.png
    rig/roar-off.png
    rig/roar-on.png
    rig/roar.png
    rig/small-dial.png
    rig/sunset-dial.png
    rig/sunset-off.png
    rig/sunset-on.png
    rig/sunset.png
    rig/trem.png
  SOURCES
    src/accessible_controls.hpp
    src/accessible_controls.cpp
    src/audio_controller.hpp
    src/audio_controller.cpp
    src/chat_host.hpp
    src/chat_host.cpp
    src/chat_preview.cpp
    src/chat_preview.hpp
    src/chat_window.hpp
    src/chat_window.cpp
    src/single_instance.hpp
    src/single_instance.cpp
    src/chat_socket.hpp
    src/chat_socket.cpp
    src/chat_process.hpp
    src/chat_process.cpp
    src/rig_timings.hpp
    src/rig_timings.cpp
    src/asset_loader.hpp
    src/asset_loader.cpp
    src/failure_text.cpp
    src/rig_files.hpp
    src/rig_files.cpp
    src/rig_costs.hpp
    src/rig_costs.cpp
    src/rig_load.hpp
    src/rig_load.cpp
    src/key_names.hpp
    src/qml_network.hpp
    src/qml_network.cpp
    src/qml_types.hpp
    src/quit_as_crash.hpp
    src/quit_as_crash.cpp
    src/caret_editor.hpp
    src/percussion_editor.hpp
    src/percussion_editor.cpp
    src/caret_editor.cpp
    src/note_symbols.hpp
    src/note_symbols.cpp
    src/decibel_scale_item.hpp
    src/decibel_scale_item.cpp
    src/effect_shape_item.hpp
    src/effect_shape_item.cpp
    src/effect_editor.hpp
    src/effect_editor.cpp
    src/effect_preset_store.hpp
    src/effect_preset_store.cpp
    src/channel_mix.hpp
    src/channel_mix.cpp
    src/mix_console.hpp
    src/mix_console.cpp
    src/console_plan.hpp
    src/console_plan.cpp
    src/song_memory.hpp
    src/song_memory.cpp
    src/track_numbers.hpp
    src/track_numbers.cpp
    src/effect_chain_editor.hpp
    src/effect_chain_editor.cpp
    src/rig_editor.hpp
    src/rig_editor.cpp
    src/rig_surface.cpp
    src/rig_browser.hpp
    src/sound_libraries.hpp
    src/sound_libraries.cpp
    src/rig_browser.cpp
    src/rig_browser_list.hpp
    src/rig_browser_list.cpp
    src/rig_strip_model.hpp
    src/rig_strip_model.cpp
    src/rig_board_model.hpp
    src/rig_board_model.cpp
    src/rig_board_drag.hpp
    src/rig_board_drag.cpp
    src/rig_cables_item.hpp
    src/rig_cables_item.cpp
    src/compressor_editor.hpp
    src/compressor_editor.cpp
    src/compressor_items.hpp
    src/compressor_items.cpp
    src/saturation_editor.hpp
    src/saturation_editor.cpp
    src/saturation_split_editor.hpp
    src/saturation_split_editor.cpp
    src/saturation_items.hpp
    src/saturation_items.cpp
    src/reverb_editor.hpp
    src/reverb_editor.cpp
    src/reverb_items.hpp
    src/reverb_items.cpp
    src/delay_editor.hpp
    src/delay_editor.cpp
    src/delay_items.hpp
    src/delay_items.cpp
    src/handle_editor.hpp
    src/handle_editor.cpp
    src/limiter_editor.hpp
    src/limiter_editor.cpp
    src/limiter_items.hpp
    src/limiter_items.cpp
    src/multiband_editor.hpp
    src/multiband_editor.cpp
    src/multiband_items.hpp
    src/multiband_items.cpp
    src/track_icon_catalogue.hpp
    src/track_card.hpp
    src/track_card.cpp
    src/track_card_items.hpp
    src/track_card_items.cpp
    src/transient_editor.hpp
    src/transient_editor.cpp
    src/transient_items.hpp
    src/transient_items.cpp
    src/utility_editor.hpp
    src/utility_editor.cpp
    src/utility_items.hpp
    src/utility_items.cpp
    src/eq_editor.hpp
    src/eq_editor.cpp
    src/eq_items.hpp
    src/eq_items.cpp
    src/knob_dial_item.hpp
    src/knob_dial_item.cpp
    src/icon_surface_item.hpp
    src/icon_surface_item.cpp
    src/meter_bars_item.hpp
    src/meter_bars_item.cpp
    src/meter_hub.hpp
    src/meter_hub.cpp
    src/score_keys.hpp
    src/score_keys.cpp
    src/graphics_backend.hpp
    src/graphics_backend.cpp
    src/score_common.hpp
    src/score_note_tools.hpp
    src/score_note_tools.cpp
    src/played_as.hpp
    src/played_measures.hpp
    src/played_measures.cpp
    src/score_document.hpp
    src/score_document.cpp
    src/score_gestures.hpp
    src/score_gestures.cpp
    src/note_ink_item.cpp
    src/note_ink_item.hpp
    src/staff_caret.cpp
    src/staff_caret.hpp
    src/writing_aids.hpp
    src/note_handles.hpp
    src/note_handles.cpp
    src/sounding_notes.hpp
    src/sounding_notes.cpp
    src/document_set.hpp
    src/document_set.cpp
    src/measuring.hpp
    src/measuring.cpp
    src/score_page.hpp
    src/score_page.cpp
    src/dynamics_lane_item.hpp
    src/dynamics_lane_item.cpp
    src/track_draft.hpp
    src/track_draft.cpp
    src/track_sample.hpp
    src/track_sample.cpp
    src/panel_sample.hpp
    src/panel_sample.cpp
    src/symbol_panel.hpp
    src/symbol_panel.cpp
    src/menu_picture.hpp
    src/menu_picture.cpp
    src/score_sample.hpp
    src/score_sample.cpp
    src/symbol_sample_item.hpp
    src/symbol_sample_item.cpp
    src/lyric_row_item.hpp
    src/lyric_row_item.cpp
    src/lyric_sheet_model.hpp
    src/lyric_sheet_model.cpp
    src/instrument_art.hpp
    src/instrument_art.cpp
    src/instrument_view_item.hpp
    src/instrument_view_item.cpp
    src/lane_item.hpp
    src/painted_item.hpp
    src/mix_lane_item.hpp
    src/mix_lane_item.cpp
    src/notes_lane_item.hpp
    src/notes_lane_item.cpp
    src/notes_lane_paint.cpp
    src/roll_guide_item.hpp
    src/roll_guide_item.cpp
    src/song_map_item.hpp
    src/song_map_item.cpp
    src/recording_controller.hpp
    src/recording_controller.cpp
    src/recording_lane_item.hpp
    src/recording_lane_item.cpp
    src/time_ruler.hpp
    src/time_ruler.cpp
    src/track_overview.hpp
    src/track_overview.cpp
    src/fallback_fonts.hpp
    src/fallback_fonts.cpp
    src/quiet_texts.hpp
    src/quiet_texts.cpp
    src/still_watch.hpp
    src/still_watch.cpp
    src/start_times.hpp
    src/start_times.cpp
    src/startup.hpp
    src/startup.cpp
    src/chat_controller.hpp
    src/chat_controller.cpp
    src/chat_log.hpp
    src/chat_log.cpp
    src/tuner_controller.hpp
    src/tuner_controller.cpp
    src/tuner_wire.hpp
    src/tuner_wire.cpp
    src/pedal_controller.hpp
    src/pedal_controller.cpp
    src/chord_input.hpp
    src/chord_input.cpp
    src/chord_positions_model.hpp
    src/chord_positions_model.cpp
    src/song_profile.hpp
    src/song_profile.cpp
    src/found_rows.hpp
    src/found_rows.cpp
    src/song_outline.hpp
    src/song_outline.cpp
    src/tempo_map_view.hpp
    src/tempo_map_view.cpp
    src/picker_choice.hpp
    src/picker_choice.cpp
    src/window_keyboard.hpp
    src/window_keyboard.cpp
    src/tab_order.hpp)

# The generated QML type registration includes each QML_ELEMENT header by its
# bare file name, so the directory holding those headers must be on the path.
target_include_directories(ghostnote_app_qml PUBLIC src)
target_link_libraries(ghostnote_app_qml PUBLIC
  Qt6::Quick
  Qt6::Concurrent
  Qt6::Network
  ghostnote_app_view
  ghostnote::files
  ghostnote::io
  ghostnote::notation
  ghostnote::steps
  ghostnote::core
  ghostnote::audio_juce
  ghostnote::audio_fluid
  ghostnote::audio_nam
  ghostnote::audio_sndfile
  PRIVATE Qt6::Svg)

file(GLOB_RECURSE instrument_icons CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icons/instruments/*.svg")
qt_add_resources(ghostnote_app_qml "instrument_icons"
  PREFIX "/instruments"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons/instruments"
  FILES ${instrument_icons})

qt_add_resources(ghostnote_app_qml "instrument_art"
  PREFIX "/instruments-art"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/art/instruments"
  OPTIONS --no-compress
  FILES
    art/instruments/rosewood.jpg
    art/instruments/maple.jpg
    art/instruments/ebony.jpg
    art/instruments/walnut.jpg
    art/instruments/flute.svg
    art/instruments/clarinet.svg
    art/instruments/saxophone.svg
    art/instruments/trumpet.svg)

qt_add_resources(ghostnote_app_qml "percussion_art"
  PREFIX "/percussion"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/art/percussion"
  OPTIONS --no-compress
  FILES
    art/percussion/kit.png
    art/percussion/progressive.png
    art/percussion/electronic.png
    art/percussion/studio.jpg
    art/percussion/stage.jpg)

# The fonts scores are painted with, built into the library uncompressed so that
# the app and the tests find them wherever they run and read them directly from
# static storage without inflating private heap copies (START-3).
qt_add_resources(ghostnote_app_qml "fonts"
  PREFIX "/fonts"
  BASE "${GHOSTNOTE_FONT_DIR}"
  OPTIONS --no-compress
  FILES
    ${GHOSTNOTE_SCORE_FONTS}
    "${GHOSTNOTE_FONT_DIR}/Bravura.otf"
    "${GHOSTNOTE_FONT_DIR}/Bravura.json"
    "${GHOSTNOTE_FONT_DIR}/Arimo.ttf"
    "${GHOSTNOTE_FONT_DIR}/Arimo-Italic.ttf"
    "${GHOSTNOTE_FONT_DIR}/Arimo-Bold.ttf")

# Strict warnings for our sources only, not for moc/qmlcache output.
ghostnote_own_source_warnings(ghostnote_app_qml)

qt_add_executable(ghostnote WIN32 MACOSX_BUNDLE
  src/main.cpp)

# macOS asks the user before an app may listen to the microphone (the tuner,
# ADR-0029), and quits an app whose Info.plist does not say why it wants to.
set_target_properties(ghostnote PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.ghost-in-the-groove.ghostnote"
  MACOSX_BUNDLE_BUNDLE_NAME "Ghostnote"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")

# Translations of the UI strings (qsTr/tr), compiled into the executable under
# :/i18n. The `update_translations` target runs lupdate to refresh the .ts
# files from the sources; each build compiles them with lrelease.
qt_add_translations(ghostnote
  SOURCE_TARGETS ghostnote ghostnote_app_qml ghostnote_app_view
  TS_FILE_DIR i18n
  TS_FILE_BASE ghostnote
  RESOURCE_PREFIX /i18n
  LUPDATE_OPTIONS -no-obsolete -locations none)

# The controls style, built into the executable so that it finds it wherever
# it is installed.
qt_add_resources(ghostnote "style"
  PREFIX "/"
  FILES qtquickcontrols2.conf)
# The window's icon, at each size up to 256 pixels.
qt_add_resources(ghostnote "icon"
  PREFIX "/icons"
  BASE "${GHOSTNOTE_ICON_DIR}"
  FILES ${_ghostnote_icon_pngs})

# The icon and version of the executable on Windows, and the icon of the bundle
# on macOS.
if(WIN32)
  set(_ghostnote_icon_ico "${GHOSTNOTE_ICON_DIR}/ghostnote.ico")
  configure_file(ghostnote.rc.in "${CMAKE_CURRENT_BINARY_DIR}/ghostnote.rc" @ONLY)
  target_sources(ghostnote PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ghostnote.rc")
  if(MSVC)
    # The custom manifest requests the segment heap and preserves Qt's Windows settings.
    configure_file(ghostnote.manifest.in "${CMAKE_CURRENT_BINARY_DIR}/ghostnote.manifest" @ONLY)
    target_sources(ghostnote PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ghostnote.manifest")
    target_link_options(ghostnote PRIVATE "/MANIFESTUAC:NO")
  endif()
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/ghostnote.rc" PROPERTIES
    OBJECT_DEPENDS "${_ghostnote_icon_ico}")
elseif(APPLE)
  set_source_files_properties("${GHOSTNOTE_ICON_DIR}/ghostnote.icns" PROPERTIES
    MACOSX_PACKAGE_LOCATION Resources)
  target_sources(ghostnote PRIVATE "${GHOSTNOTE_ICON_DIR}/ghostnote.icns")
  set_target_properties(ghostnote PROPERTIES MACOSX_BUNDLE_ICON_FILE ghostnote.icns)
endif()

target_link_libraries(ghostnote PRIVATE
  Qt6::QuickControls2
  ghostnote_app_qml
  ghostnote_app_qmlplugin)

ghostnote_own_source_warnings(ghostnote)

# Installing (ADR-0048): the app, then the Qt libraries, plugins and QML modules
# it uses, found by Qt's deployment (windeployqt, macdeployqt, or Qt's own on
# Linux). On Windows and Linux the offscreen platform plugin comes too, so a
# package can be smoke-tested without a screen (macOS uses its cocoa plugin).
# On Windows Qt's own translations come only for the languages the app speaks,
# and the compiler runtime as DLLs (see GhostnotePackaging.cmake), not as its 25 MB
# installer.
install(TARGETS ghostnote
  BUNDLE DESTINATION .
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(WIN32)
  install(FILES $<TARGET_RUNTIME_DLLS:ghostnote> DESTINATION "${CMAKE_INSTALL_BINDIR}")
  # Left out (ADR-0145): the shader compilers, as Qt Quick draws through
  # Direct3D 11 with Windows' own d3dcompiler_47.dll (Windows 10 and later)
  # and only Direct3D 12 needs DXC; and plugins for what the app never does:
  # QML debugging, network information and TUIO touch over the network. Of the
  # TLS plugins only Windows' own Schannel comes, for the update check's HTTPS
  # (ADR-0192): OpenSSL's would need OpenSSL's libraries beside it.
  set(_ghostnote_deploy_options INCLUDE_PLUGINS qoffscreen NO_COMPILER_RUNTIME
    DEPLOY_TOOL_OPTIONS "--translations;en,es;--no-system-d3d-compiler;--no-system-dxc-compiler;--skip-plugin-types;qmltooling,networkinformation,generic;--exclude-plugins;qopensslbackend,qcertonlybackend")
elseif(NOT APPLE AND TARGET Qt6::QOffscreenIntegrationPlugin)
  # Qt's Linux deployment brings only the default platform plugin (xcb).
  install(FILES $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin> DESTINATION plugins/platforms)
endif()
if(NOT WIN32 AND NOT APPLE)
  # The desktop entry and its icon, named after the app's id (ADR-0064).
  set(_ghostnote_app_id io.github.ghost_in_the_groove.Ghostnote)
  install(FILES ghostnote.desktop
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
    RENAME "${_ghostnote_app_id}.desktop")
  install(FILES icons/ghostnote.svg
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
    RENAME "${_ghostnote_app_id}.svg")
  # The PNG images at 16 and 24 pixels give the desktop the small drawing
  # (ADR-0227), which the SVG alone would not.
  foreach(size IN ITEMS 16 24 256)
    install(FILES "${GHOSTNOTE_ICON_DIR}/ghostnote-${size}.png"
      DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps"
      RENAME "${_ghostnote_app_id}.png")
  endforeach()
endif()
# The SoundFont that comes with the packages (ADR-0069): every file of the
# folder `ghostnote.py package` fetches MuseScore General and its licence into,
# where the app looks for it (included_sound.hpp). Left empty, there is none.
set(GHOSTNOTE_SOUNDFONT_DIR "" CACHE PATH "Folder of the SoundFont installed with the app")
if(GHOSTNOTE_SOUNDFONT_DIR)
  if(APPLE)
    set(_ghostnote_soundfonts ghostnote.app/Contents/Resources/soundfonts)
  else()
    set(_ghostnote_soundfonts "${CMAKE_INSTALL_DATADIR}/ghostnote/soundfonts")
  endif()
  install(DIRECTORY "${GHOSTNOTE_SOUNDFONT_DIR}/" DESTINATION "${_ghostnote_soundfonts}")
endif()
# The guitar SFZ instrument that comes with the packages (ADR-0072): the folder
# `ghostnote.py package` fetches FreePats' clean electric guitar into, with its
# samples and licence, in a folder of its own where the app looks for it.
set(GHOSTNOTE_GUITAR_SFZ_DIR "" CACHE PATH "Folder of the guitar SFZ instrument installed with the app")
if(GHOSTNOTE_GUITAR_SFZ_DIR)
  if(APPLE)
    set(_ghostnote_sfz ghostnote.app/Contents/Resources/sfz)
  else()
    set(_ghostnote_sfz "${CMAKE_INSTALL_DATADIR}/ghostnote/sfz")
  endif()
  install(DIRECTORY "${GHOSTNOTE_GUITAR_SFZ_DIR}/" DESTINATION "${_ghostnote_sfz}/freepats-clean-guitar")
endif()
qt_generate_deploy_qml_app_script(
  TARGET ghostnote
  OUTPUT_SCRIPT _ghostnote_deploy_script
  NO_UNSUPPORTED_PLATFORM_ERROR
  ${_ghostnote_deploy_options})
install(SCRIPT "${_ghostnote_deploy_script}")
# Qt's deployment brings every Qt Quick Controls style, since QtQuick.Controls
# may pick any of them at run time. The app always picks Material
# (qtquickcontrols2.conf), which builds on Basic: the other styles' libraries,
# plugins and QML, and the native style only the Windows and macOS styles use,
# are removed from what was installed (ADR-0145). The packages' smoke tests run
# the app from what is left.
install(CODE [[
  file(GLOB_RECURSE _ghostnote_installed LIST_DIRECTORIES true
    "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/*")
  set(_ghostnote_removed 0)
  foreach(_ghostnote_path IN LISTS _ghostnote_installed)
    get_filename_component(_ghostnote_name "${_ghostnote_path}" NAME)
    string(TOLOWER "${_ghostnote_name}" _ghostnote_name)
    if(_ghostnote_name MATCHES "quickcontrols2(fluentwinui3|fusion|imagine|universal|windows|macos|ios)"
        OR _ghostnote_name MATCHES "quicknativestyle"
        OR _ghostnote_path MATCHES "/QtQuick/Controls/(FluentWinUI3|Fusion|Imagine|Universal|Windows|macOS|iOS)$"
        OR _ghostnote_path MATCHES "/QtQuick/NativeStyle$")
      if(EXISTS "${_ghostnote_path}")
        file(REMOVE_RECURSE "${_ghostnote_path}")
        math(EXPR _ghostnote_removed "${_ghostnote_removed} + 1")
      endif()
    endif()
  endforeach()
  message(STATUS "Removed ${_ghostnote_removed} files and folders of unused Qt Quick Controls styles")
]])
