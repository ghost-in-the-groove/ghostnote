// SPDX-License-Identifier: AGPL-3.0-or-later
#include "translations.hpp"

#include <ghostnote/core/edit_names.hpp>

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cstddef>

namespace ghostnote::app {
namespace {

constexpr char kContext[] = "ghostnote::app::ScoreDocument";

namespace names = ghostnote::core::edit_names;

constexpr std::array kEditNames{
    // App-only edits
    Translation{"Reading options",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Reading options")},
    Translation{"Scale velocities",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Scale velocities")},
    Translation{"Offset velocities",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Offset velocities")},
    Translation{"Draw velocity line",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Draw velocity line")},
    Translation{
        "Reset played timing to notation",
        QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Reset played timing to notation")},
    Translation{"Change note properties",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change note properties")},
    Translation{"Attach recording",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Attach recording")},
    Translation{"Remove recording",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove recording")},
    Translation{"Set first downbeat",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set first downbeat")},
    Translation{"Move recording sync point",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move recording sync point")},
    Translation{"Remove recording sync point",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove recording sync point")},
    Translation{"Change recording volume",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change recording volume")},
    Translation{"Mute recording",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Mute recording")},
    Translation{"Unmute recording",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Unmute recording")},
    Translation{"Change recording tuning",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change recording tuning")},

    // Core commands (ghostnote::core::edit_names)
    Translation{names::kInsertMeasures,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Insert measures")},
    Translation{names::kRemoveMeasures,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove measures")},
    Translation{names::kAddTrack, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add track")},
    Translation{names::kRemoveTrack,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove track")},
    Translation{names::kEditMeasure,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Edit measure")},
    Translation{names::kChangeMeasureHeader,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change measure header")},
    Translation{names::kEditSongInfo,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Edit song info")},
    Translation{names::kChangeTempo,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change tempo")},
    Translation{names::kChangeMix,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change mix")},
    Translation{names::kChangeMixChanges, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument",
                                                            "Change the mix during the song")},
    Translation{names::kChangeRigChanges,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change rig changes")},
    Translation{names::kChangeSends,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change sends")},
    Translation{names::kChangeRecording,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change recording")},
    Translation{names::kRenameTrack,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Rename track")},
    Translation{names::kChangeTrackIcon,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change track icon")},
    Translation{names::kChangeTrackColour,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change track colour")},
    Translation{names::kChangeSound,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change sound")},
    Translation{names::kChangeTuning,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change tuning")},
    Translation{names::kChangeBreaks,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change breaks")},
    Translation{names::kChangeLayoutSettings,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change layout settings")},
    Translation{names::kChangeNavigationMarks,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change navigation marks")},
    Translation{names::kChangeRepeats,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change repeats")},
    Translation{names::kChangeBarline,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change barline")},
    Translation{names::kChangeTimeSignature,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change time signature")},
    Translation{names::kChangeKeySignature,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change key signature")},
    Translation{names::kChangeTripletFeel,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change triplet feel")},
    Translation{names::kChangeSection,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change section")},
    Translation{names::kSaveLoop, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Save loop")},
    Translation{names::kRemoveLoop,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove loop")},
    Translation{names::kChangeEffectChanges,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change effect changes")},
    Translation{names::kLockSystemBreaks,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Lock system breaks")},
    Translation{names::kUnlockSystemBreaks,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Unlock system breaks")},
    Translation{names::kChangeMeasureSpacing,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change measure spacing")},
    Translation{names::kClearLayoutAdjustments,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Clear layout adjustments")},
    Translation{names::kFillWithRests,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Fill with rests")},
    Translation{names::kEnterNote,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Enter note")},
    Translation{names::kInsertNote,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Insert note")},
    Translation{names::kChangePitch,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change pitch")},
    Translation{names::kChangeString,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change string")},
    Translation{names::kChangeDuration,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change duration")},
    Translation{names::kDelete, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Delete")},
    Translation{names::kDeleteBeat,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Delete beat")},
    Translation{names::kInsertRest,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Insert rest")},
    Translation{names::kChangeEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change effect")},
    Translation{names::kChangeBend,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change bend")},
    Translation{names::kChangeSlide,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change slide")},
    Translation{names::kChangeVibrato,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change vibrato")},
    Translation{names::kChangeAccent,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change accent")},
    Translation{names::kChangeTrill,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change trill")},
    Translation{names::kChangeOrnament,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change ornament")},
    Translation{names::kChangeFingering,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change fingering")},
    Translation{names::kChangePluckingFinger,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change plucking finger")},
    Translation{names::kChangeSticking,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change sticking")},
    Translation{names::kChangeHarmonic,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change harmonic")},
    Translation{names::kChangeBeatEffects,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change beat effects")},
    Translation{names::kAddGraceNote,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add grace note")},
    Translation{names::kRemoveGraceNotes,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove grace notes")},
    Translation{names::kSetChordSymbol,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set chord symbol")},
    Translation{names::kRemoveChordSymbol,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove chord symbol")},
    Translation{names::kSetBeatText,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set beat text")},
    Translation{names::kRemoveBeatText,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove beat text")},
    Translation{names::kSetRoom, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set room")},
    Translation{names::kRemoveRoom,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove room")},
    Translation{names::kChangeClef,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change clef")},
    Translation{names::kWriteOutMeasureRepeat,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Write out measure repeat")},
    Translation{names::kRepeatMeasure,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Repeat measure")},
    Translation{names::kRepeatTwoMeasures,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Repeat two measures")},
    Translation{names::kSetLyrics,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set lyrics")},
    Translation{names::kRemoveLyrics,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove lyrics")},
    Translation{names::kChangeDynamic,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change dynamic")},
    Translation{names::kSwapVoices,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Swap voices")},
    Translation{names::kMoveVoice,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move voice")},
    Translation{names::kClearVoice,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Clear voice")},
    Translation{names::kChangeNoteVelocity,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change note velocity")},
    Translation{names::kChangeNoteTiming,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change note timing")},
    Translation{names::kResizeNote,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Resize note")},
    Translation{names::kAddNote, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add note")},
    Translation{names::kDeleteNote,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Delete note")},
    Translation{names::kMoveNote, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move note")},
    Translation{names::kCopyNotes,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Copy notes")},
    Translation{names::kMoveNoteToAnotherString,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move note to another string")},
    Translation{names::kQuantizePlayedStarts,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Quantize played starts")},
    Translation{names::kHumanizeNotes,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Humanize notes")},
    Translation{names::kAddEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add effect")},
    Translation{names::kRemoveEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove effect")},
    Translation{names::kMoveEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move effect")},
    Translation{names::kBypassEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Turn effect off")},
    Translation{names::kTurnEffectOn,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Turn effect on")},
    Translation{names::kAddBand, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add band")},
    Translation{names::kChangeBand,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change band")},
    Translation{names::kRemoveBand,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove band")},
    Translation{names::kResetEffect,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Reset effect")},
    Translation{names::kApplyPreset,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Apply preset")},
    Translation{names::kApplyChainPreset,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Apply chain preset")},
    Translation{names::kAddRig, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add rig")},
    Translation{names::kCopyRig, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Copy rig")},
    Translation{names::kRenameRig,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Rename rig")},
    Translation{names::kTrimRig, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Trim rig")},
    Translation{names::kRemoveRig,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove rig")},
    Translation{names::kAddBlock, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add block")},
    Translation{names::kRemoveBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove block")},
    Translation{names::kMoveBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move block")},
    Translation{names::kChangeBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change block")},
    Translation{names::kFollowLane,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Follow lane")},
    Translation{names::kStopFollowingLane,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Stop following lane")},
    Translation{names::kBypassBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Turn block off")},
    Translation{names::kTurnBlockOn,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Turn block on")},
    Translation{names::kSetBlockFile,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set block file")},
    Translation{names::kRemoveBlockFile,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove block file")},
    Translation{names::kFindFile, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Find file")},
    Translation{names::kNameFile, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Name file")},
    Translation{names::kCreditFile,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Credit file")},
    Translation{names::kLicenceFile,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set file licence")},
    Translation{names::kDescribeFile,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Describe file")},
    Translation{names::kSetMacro, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Set macro")},
    Translation{names::kClearMacro,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Clear macro")},
    Translation{names::kAssignMacro,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Assign macro")},
    Translation{names::kUnassignMacro,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Unassign macro")},
    Translation{names::kChangeMacroChanges,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change macro changes")},
    Translation{names::kChangeBlockChanges,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change block changes")},
    Translation{names::kStoreSnapshot,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Store snapshot")},
    Translation{names::kChangeSnapshot,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change snapshot")},
    Translation{names::kClearSnapshot,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Clear snapshot")},
    Translation{names::kLoadRig, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Load rig")},
    Translation{names::kAddCable, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add cable")},
    Translation{names::kRemoveCable,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Remove cable")},
    Translation{names::kConnectBlocks,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Connect blocks")},
    Translation{names::kMoveCable,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Move cable")},
    Translation{names::kAddPath, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Add path")},
    Translation{names::kPlaceBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Place block")},
    Translation{names::kLayOutRig,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Lay out rig")},
    Translation{names::kResetBlock,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Reset block")},
    Translation{names::kChangeBlockKind,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change block kind")},
    Translation{names::kGiveToRig,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Give to the whole rig")},
    Translation{names::kChangeRig,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Change rig")},
    Translation{names::kReorderRigs,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Reorder rigs")},
    Translation{names::kWriteMeasure,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Write measure")},
    Translation{names::kTranspose, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Transpose")},
    Translation{names::kChooseStringsAndFrets,
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Choose strings and frets")},
    Translation{names::kPaste, QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Paste")},
};

// The names of Tuning::presetNames().
constexpr std::array kTuningNames{
    Translation{"guitar", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, standard")},
    Translation{"guitar-drop-d",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, drop D")},
    Translation{"guitar-half-step-down",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, half a step down")},
    Translation{"guitar-dadgad",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, DADGAD")},
    Translation{"guitar-open-g",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, open G")},
    Translation{"guitar-open-d",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Guitar, open D")},
    Translation{"guitar-7",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Seven-string guitar")},
    Translation{"guitar-8",
                QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Eight-string guitar")},
    Translation{"bass", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Bass, standard")},
    Translation{"bass-drop-d", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Bass, drop D")},
    Translation{"bass-5", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Five-string bass")},
    Translation{"bass-6", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Six-string bass")},
    Translation{"ukulele", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Ukulele")},
    Translation{"mandolin", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Mandolin")},
    Translation{"banjo", QT_TRANSLATE_NOOP("ghostnote::app::ScoreDocument", "Banjo")},
};

constexpr bool validTable(std::span<const Translation> table) noexcept {
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (table[i].key.empty() || table[i].text == nullptr || *table[i].text == '\0') {
            return false;
        }
        for (std::size_t j = i + 1; j < table.size(); ++j) {
            if (table[i].key == table[j].key) {
                return false;
            }
        }
    }
    return true;
}

static_assert(validTable(kEditNames));
static_assert(validTable(kTuningNames));

QString lookupTranslation(std::span<const Translation> table, std::string_view key) {
    const auto found = std::ranges::find(table, key, &Translation::key);
    return found == table.end() ? qstring(key) : QCoreApplication::translate(kContext, found->text);
}

bool hasKey(std::span<const Translation> table, std::string_view key) noexcept {
    return std::ranges::find(table, key, &Translation::key) != table.end();
}

} // namespace

QLocale interfaceLocale(const QString& language, const QLocale& system) {
    const QLocale shown(language);
    // The C locale has no catalogs: Qt's texts are in English under it already.
    const bool same = shown.language() == system.language() ||
                      (system.language() == QLocale::C && shown.language() == QLocale::English);
    return same ? system : QLocale(shown.language(), system.territory());
}

std::span<const Translation> editNameTranslations() noexcept {
    return kEditNames;
}

bool hasEditNameTranslation(std::string_view name) noexcept {
    return hasKey(kEditNames, name);
}

QString translateEditName(std::string_view name) {
    return lookupTranslation(kEditNames, name);
}

std::span<const Translation> tuningPresetTranslations() noexcept {
    return kTuningNames;
}

bool hasTuningPresetTranslation(std::string_view preset) noexcept {
    return hasKey(kTuningNames, preset);
}

QString translateTuningPreset(std::string_view preset) {
    return lookupTranslation(kTuningNames, preset);
}

} // namespace ghostnote::app
