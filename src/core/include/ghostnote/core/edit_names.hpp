// SPDX-License-Identifier: AGPL-3.0-or-later
// The undo step names that ghostnote_core's commands carry: declared once here
// so every command factory and every interface translation table share one list.
#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace ghostnote::core::edit_names {

inline constexpr std::string_view kInsertMeasures = "Insert measures";
inline constexpr std::string_view kRemoveMeasures = "Remove measures";
inline constexpr std::string_view kAddTrack = "Add track";
inline constexpr std::string_view kRemoveTrack = "Remove track";
inline constexpr std::string_view kEditMeasure = "Edit measure";
inline constexpr std::string_view kChangeMeasureHeader = "Change measure header";
inline constexpr std::string_view kEditSongInfo = "Edit song info";
inline constexpr std::string_view kChangeTempo = "Change tempo";
inline constexpr std::string_view kChangeMix = "Change mix";
inline constexpr std::string_view kChangeMixChanges = "Change mix changes";
inline constexpr std::string_view kChangeRigChanges = "Change rig changes";
inline constexpr std::string_view kChangeSends = "Change sends";
inline constexpr std::string_view kChangeRecording = "Change recording";
inline constexpr std::string_view kRenameTrack = "Rename track";
inline constexpr std::string_view kChangeTrackIcon = "Change track icon";
inline constexpr std::string_view kChangeTrackColour = "Change track colour";
inline constexpr std::string_view kChangePlayingStyle = "Change playing style";
inline constexpr std::string_view kChangeVariedTakes = "Change repeated notes";
inline constexpr std::string_view kChangeDoubled = "Change doubled track";
inline constexpr std::string_view kChangeHumanTouch = "Change human touch";
inline constexpr std::string_view kChangeSmartArticulations = "Change smart articulations";
inline constexpr std::string_view kChangeSound = "Change sound";
inline constexpr std::string_view kChangeTuning = "Change tuning";
inline constexpr std::string_view kChangeBreaks = "Change breaks";
inline constexpr std::string_view kChangeLayoutSettings = "Change layout settings";

inline constexpr std::string_view kChangeNavigationMarks = "Change navigation marks";
inline constexpr std::string_view kChangeRepeats = "Change repeats";
inline constexpr std::string_view kChangeBarline = "Change barline";
inline constexpr std::string_view kChangeTimeSignature = "Change time signature";
inline constexpr std::string_view kChangeKeySignature = "Change key signature";
inline constexpr std::string_view kChangeTripletFeel = "Change triplet feel";
inline constexpr std::string_view kChangeSection = "Change section";
inline constexpr std::string_view kSaveLoop = "Save loop";
inline constexpr std::string_view kRemoveLoop = "Remove loop";
inline constexpr std::string_view kChangeEffectChanges = "Change effect changes";
inline constexpr std::string_view kLockSystemBreaks = "Lock system breaks";
inline constexpr std::string_view kUnlockSystemBreaks = "Unlock system breaks";
inline constexpr std::string_view kChangeMeasureSpacing = "Change measure spacing";
inline constexpr std::string_view kClearLayoutAdjustments = "Clear layout adjustments";
inline constexpr std::string_view kFillWithRests = "Fill with rests";

inline constexpr std::string_view kEnterNote = "Enter note";
inline constexpr std::string_view kInsertNote = "Insert note";
inline constexpr std::string_view kChangePitch = "Change pitch";
inline constexpr std::string_view kChangeString = "Change string";
inline constexpr std::string_view kChangeDuration = "Change duration";
inline constexpr std::string_view kDelete = "Delete";
inline constexpr std::string_view kDeleteBeat = "Delete beat";
inline constexpr std::string_view kInsertRest = "Insert rest";
inline constexpr std::string_view kChangeEffect = "Change effect";
inline constexpr std::string_view kChangeBend = "Change bend";
inline constexpr std::string_view kChangeSlide = "Change slide";
inline constexpr std::string_view kChangeVibrato = "Change vibrato";
inline constexpr std::string_view kChangeAccent = "Change accent";
inline constexpr std::string_view kChangeTrill = "Change trill";
inline constexpr std::string_view kChangeOrnament = "Change ornament";
inline constexpr std::string_view kChangeFingering = "Change fingering";
inline constexpr std::string_view kChangePluckingFinger = "Change plucking finger";
inline constexpr std::string_view kChangeSticking = "Change sticking";
inline constexpr std::string_view kChangeHarmonic = "Change harmonic";
inline constexpr std::string_view kChangeBeatEffects = "Change beat effects";
inline constexpr std::string_view kAddGraceNote = "Add grace note";
inline constexpr std::string_view kRemoveGraceNotes = "Remove grace notes";
inline constexpr std::string_view kSetChordSymbol = "Set chord symbol";
inline constexpr std::string_view kRemoveChordSymbol = "Remove chord symbol";
inline constexpr std::string_view kSetBeatText = "Set beat text";
inline constexpr std::string_view kRemoveBeatText = "Remove beat text";
inline constexpr std::string_view kSetRoom = "Set room";
inline constexpr std::string_view kRemoveRoom = "Remove room";
inline constexpr std::string_view kChangeClef = "Change clef";
inline constexpr std::string_view kWriteOutMeasureRepeat = "Write out measure repeat";
inline constexpr std::string_view kRepeatMeasure = "Repeat measure";
inline constexpr std::string_view kRepeatTwoMeasures = "Repeat two measures";
inline constexpr std::string_view kSetLyrics = "Set lyrics";
inline constexpr std::string_view kRemoveLyrics = "Remove lyrics";
inline constexpr std::string_view kMoveSyllable = "Move syllable";
inline constexpr std::string_view kSplitNote = "Split note";
inline constexpr std::string_view kChangeDynamic = "Change dynamic";
inline constexpr std::string_view kSwapVoices = "Swap voices";
inline constexpr std::string_view kMoveVoice = "Move voice";
inline constexpr std::string_view kClearVoice = "Clear voice";

inline constexpr std::string_view kChangeNoteVelocity = "Change note velocity";
inline constexpr std::string_view kChangeNoteTiming = "Change note timing";
inline constexpr std::string_view kChangeHatPedal = "Change hi-hat opening";

inline constexpr std::string_view kResizeNote = "Resize note";
inline constexpr std::string_view kAddNote = "Add note";
inline constexpr std::string_view kDeleteNote = "Delete note";
inline constexpr std::string_view kMoveNote = "Move note";
inline constexpr std::string_view kCopyNotes = "Copy notes";
inline constexpr std::string_view kPasteNotes = "Paste notes";
inline constexpr std::string_view kMoveNoteToAnotherString = "Move note to another string";
inline constexpr std::string_view kQuantizePlayedStarts = "Quantize played starts";
inline constexpr std::string_view kHumanizeNotes = "Humanize notes";

inline constexpr std::string_view kAddEffect = "Add effect";
inline constexpr std::string_view kRemoveEffect = "Remove effect";
inline constexpr std::string_view kMoveEffect = "Move effect";
inline constexpr std::string_view kBypassEffect = "Bypass effect";
inline constexpr std::string_view kTurnEffectOn = "Turn effect on";
inline constexpr std::string_view kAddBand = "Add band";
inline constexpr std::string_view kChangeBand = "Change band";
inline constexpr std::string_view kRemoveBand = "Remove band";
inline constexpr std::string_view kResetEffect = "Reset effect";
inline constexpr std::string_view kApplyPreset = "Apply preset";
inline constexpr std::string_view kApplyChainPreset = "Apply chain preset";

inline constexpr std::string_view kAddRig = "Add rig";
inline constexpr std::string_view kCopyRig = "Copy rig";
inline constexpr std::string_view kRenameRig = "Rename rig";
inline constexpr std::string_view kTrimRig = "Trim rig";
inline constexpr std::string_view kRemoveRig = "Remove rig";
inline constexpr std::string_view kAddBlock = "Add block";
inline constexpr std::string_view kRemoveBlock = "Remove block";
inline constexpr std::string_view kMoveBlock = "Move block";
inline constexpr std::string_view kChangeBlock = "Change block";
inline constexpr std::string_view kFollowLane = "Follow lane";
inline constexpr std::string_view kStopFollowingLane = "Stop following lane";
inline constexpr std::string_view kBypassBlock = "Bypass block";
inline constexpr std::string_view kTurnBlockOn = "Turn block on";
inline constexpr std::string_view kSetBlockFile = "Set block file";
inline constexpr std::string_view kRemoveBlockFile = "Remove block file";
inline constexpr std::string_view kFindFile = "Find file";
inline constexpr std::string_view kNameFile = "Name file";
inline constexpr std::string_view kCreditFile = "Credit file";
inline constexpr std::string_view kLicenceFile = "Set file licence";
inline constexpr std::string_view kDescribeFile = "Describe file";
inline constexpr std::string_view kSetMacro = "Set macro";
inline constexpr std::string_view kClearMacro = "Clear macro";
inline constexpr std::string_view kAssignMacro = "Assign macro";
inline constexpr std::string_view kUnassignMacro = "Unassign macro";
inline constexpr std::string_view kChangeMacroChanges = "Change macro changes";
inline constexpr std::string_view kChangeBlockChanges = "Change block changes";
inline constexpr std::string_view kStoreSnapshot = "Store snapshot";
inline constexpr std::string_view kChangeSnapshot = "Change snapshot";
inline constexpr std::string_view kClearSnapshot = "Clear snapshot";
inline constexpr std::string_view kLoadRig = "Load rig";
inline constexpr std::string_view kAddCable = "Add cable";
inline constexpr std::string_view kRemoveCable = "Remove cable";
inline constexpr std::string_view kConnectBlocks = "Connect blocks";
inline constexpr std::string_view kMoveCable = "Move cable";
inline constexpr std::string_view kAddPath = "Add path";
inline constexpr std::string_view kPlaceBlock = "Place block";
inline constexpr std::string_view kLayOutRig = "Lay out rig";
inline constexpr std::string_view kResetBlock = "Reset block";
inline constexpr std::string_view kChangeBlockKind = "Change block kind";
inline constexpr std::string_view kGiveToRig = "Give to the whole rig";
inline constexpr std::string_view kChangeRig = "Change rig";
inline constexpr std::string_view kReorderRigs = "Reorder rigs";

inline constexpr std::string_view kWriteMeasure = "Write measure";
inline constexpr std::string_view kTranspose = "Transpose";
inline constexpr std::string_view kChooseStringsAndFrets = "Choose strings and frets";
inline constexpr std::string_view kPaste = "Paste";

inline constexpr std::array kCoreEditNames{
    kInsertMeasures,
    kRemoveMeasures,
    kAddTrack,
    kRemoveTrack,
    kEditMeasure,
    kChangeMeasureHeader,
    kEditSongInfo,
    kChangeTempo,
    kChangeMix,
    kChangeMixChanges,
    kChangeRigChanges,
    kChangeSends,
    kChangeRecording,
    kRenameTrack,
    kChangeTrackIcon,
    kChangeTrackColour,
    kChangePlayingStyle,
    kChangeVariedTakes,
    kChangeDoubled,
    kChangeHumanTouch,
    kChangeSmartArticulations,
    kChangeSound,
    kChangeTuning,
    kChangeBreaks,
    kChangeLayoutSettings,
    kChangeNavigationMarks,
    kChangeRepeats,
    kChangeBarline,
    kChangeTimeSignature,
    kChangeKeySignature,
    kChangeTripletFeel,
    kChangeSection,
    kSaveLoop,
    kRemoveLoop,
    kChangeEffectChanges,
    kLockSystemBreaks,
    kUnlockSystemBreaks,
    kChangeMeasureSpacing,
    kClearLayoutAdjustments,
    kFillWithRests,
    kEnterNote,
    kInsertNote,
    kChangePitch,
    kChangeString,
    kChangeDuration,
    kDelete,
    kDeleteBeat,
    kInsertRest,
    kChangeEffect,
    kChangeBend,
    kChangeSlide,
    kChangeVibrato,
    kChangeAccent,
    kChangeTrill,
    kChangeOrnament,
    kChangeFingering,
    kChangePluckingFinger,
    kChangeSticking,
    kChangeHarmonic,
    kChangeBeatEffects,
    kAddGraceNote,
    kRemoveGraceNotes,
    kSetChordSymbol,
    kRemoveChordSymbol,
    kSetBeatText,
    kRemoveBeatText,
    kSetRoom,
    kRemoveRoom,
    kChangeClef,
    kWriteOutMeasureRepeat,
    kRepeatMeasure,
    kRepeatTwoMeasures,
    kSetLyrics,
    kRemoveLyrics,
    kMoveSyllable,
    kSplitNote,
    kChangeDynamic,
    kSwapVoices,
    kMoveVoice,
    kClearVoice,
    kChangeNoteVelocity,
    kChangeNoteTiming,
    kChangeHatPedal,
    kResizeNote,
    kAddNote,
    kDeleteNote,
    kMoveNote,
    kCopyNotes,
    kPasteNotes,
    kMoveNoteToAnotherString,
    kQuantizePlayedStarts,
    kHumanizeNotes,
    kAddEffect,
    kRemoveEffect,
    kMoveEffect,
    kBypassEffect,
    kTurnEffectOn,
    kAddBand,
    kChangeBand,
    kRemoveBand,
    kResetEffect,
    kApplyPreset,
    kApplyChainPreset,
    kAddRig,
    kCopyRig,
    kRenameRig,
    kTrimRig,
    kRemoveRig,
    kAddBlock,
    kRemoveBlock,
    kMoveBlock,
    kChangeBlock,
    kFollowLane,
    kStopFollowingLane,
    kBypassBlock,
    kTurnBlockOn,
    kSetBlockFile,
    kRemoveBlockFile,
    kFindFile,
    kNameFile,
    kCreditFile,
    kLicenceFile,
    kDescribeFile,
    kSetMacro,
    kClearMacro,
    kAssignMacro,
    kUnassignMacro,
    kChangeMacroChanges,
    kChangeBlockChanges,
    kStoreSnapshot,
    kChangeSnapshot,
    kClearSnapshot,
    kLoadRig,
    kAddCable,
    kRemoveCable,
    kConnectBlocks,
    kMoveCable,
    kAddPath,
    kPlaceBlock,
    kLayOutRig,
    kResetBlock,
    kChangeBlockKind,
    kGiveToRig,
    kChangeRig,
    kReorderRigs,
    kWriteMeasure,
    kTranspose,
    kChooseStringsAndFrets,
    kPaste,
};

[[nodiscard]] constexpr bool validCoreEditNames() noexcept {
    for (std::size_t i = 0; i < kCoreEditNames.size(); ++i) {
        if (kCoreEditNames[i].empty()) {
            return false;
        }
        for (std::size_t j = i + 1; j < kCoreEditNames.size(); ++j) {
            if (kCoreEditNames[i] == kCoreEditNames[j]) {
                return false;
            }
        }
    }
    return true;
}

static_assert(validCoreEditNames());

/// Every undo step name declared in ghostnote_core.
[[nodiscard]] constexpr std::span<const std::string_view> coreEditNames() noexcept {
    return kCoreEditNames;
}

} // namespace ghostnote::core::edit_names
