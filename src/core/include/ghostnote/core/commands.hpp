// SPDX-License-Identifier: AGPL-3.0-or-later
// The edits a Document understands (ADR-0005). Note-level edits replace the
// measure that holds them; structure has its own commands.
#pragma once

#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// Inserts empty measures in every staff (see Song::insertMeasures).
class InsertMeasures final : public Command {
public:
    explicit InsertMeasures(std::size_t at, std::size_t count = 1) : at_(at), count_(count) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kInsertMeasures;
    }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.measures = IndexMove::inserted(at_, count_)};
    }

private:
    std::size_t at_;
    std::size_t count_;
};

/// Removes measures [at, at + count) from every staff, keeping them for undo.
class RemoveMeasures final : public Command {
public:
    explicit RemoveMeasures(std::size_t at, std::size_t count = 1) : at_(at), count_(count) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kRemoveMeasures;
    }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.measures = IndexMove::removed(at_, count_)};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    std::size_t at_;
    std::size_t count_;
    RemovedMeasures removed_;
};

/// Inserts a track before track `at` (see Song::insertTrack).
class InsertTrack final : public Command {
public:
    InsertTrack(std::size_t at, Track track) : at_(at), track_(std::move(track)) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override { return edit_names::kAddTrack; }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.tracks = IndexMove::inserted(at_, 1)};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    std::size_t at_;
    std::optional<Track> track_; // empty while the song holds it
};

/// Removes a track, keeping it for undo.
class RemoveTrack final : public Command {
public:
    explicit RemoveTrack(std::size_t index) : index_(index) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kRemoveTrack;
    }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.tracks = IndexMove::removed(index_, 1)};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    std::size_t index_;
    std::optional<Track> track_; // set while removed
};

/// Replaces one measure of one staff: the way notes, rests and effects change.
/// `name` says what the edit was, e.g. "Enter note".
class ReplaceMeasure final : public Command {
public:
    /// Whether this replacement is already known to change what playback plays,
    /// so apply() need not compare beats to find out.
    enum class SoundChange : std::uint8_t { Unknown, Changed, Unchanged };
    /// Whether this replacement is already known to change what notation draws,
    /// so apply() need not compare beats to find out.
    enum class LayoutChange : std::uint8_t { Unknown, Changed, Unchanged };

    ReplaceMeasure(std::size_t track, std::size_t staff, std::size_t measure, Measure content,
                   std::string name = std::string(edit_names::kEditMeasure),
                   SoundChange soundChange = SoundChange::Unknown,
                   LayoutChange layoutChange = LayoutChange::Unknown)
        : track_(track), staff_(staff), measure_(measure), content_(std::move(content)),
          name_(std::move(name)), soundChange_(soundChange), layoutChange_(layoutChange) {}
    /// Puts in `content` as it is shared (ADR-0051), copying none of it: a
    /// pasted measure (ADR-0160).
    ReplaceMeasure(std::size_t track, std::size_t staff, std::size_t measure,
                   SharedValue<Measure> content,
                   std::string name = std::string(edit_names::kEditMeasure),
                   SoundChange soundChange = SoundChange::Unknown,
                   LayoutChange layoutChange = LayoutChange::Unknown)
        : track_(track), staff_(staff), measure_(measure), content_(std::move(content)),
          name_(std::move(name)), soundChange_(soundChange), layoutChange_(layoutChange) {}
    void apply(Song& song) override;
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    /// Sound unchanged when the measures differ only in what does not sound:
    /// chord symbols, beat texts, lyrics, room, slurs, octave lines, golpes,
    /// fingerings and stickings. Notation unchanged when
    /// they differ only in playback-only overrides: per-note velocity and
    /// played timing.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = layoutChange_ != LayoutChange::Unchanged,
                .sound = soundChange_ != SoundChange::Unchanged};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    std::size_t staff_;
    std::size_t measure_;
    // The new content before apply(), the old one after, shared as the song
    // held it (ADR-0051): the swap copies neither.
    SharedValue<Measure> content_;
    std::string name_;
    SoundChange soundChange_ = SoundChange::Unknown;
    LayoutChange layoutChange_ = LayoutChange::Unknown;
};

/// Replaces a measure header: time signature, key signature, tempo changes.
class SetMeasureHeader final : public Command {
public:
    SetMeasureHeader(std::size_t measure, MeasureHeader header)
        : measure_(measure), header_(std::move(header)) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    /// Names what changed, e.g. "Change time signature", once applied.
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    /// Sound unchanged when only the section name or the double barline did.
    [[nodiscard]] Changes changes() const noexcept override { return changes_; }

private:
    std::size_t measure_;
    MeasureHeader header_;
    std::string_view name_ = edit_names::kChangeMeasureHeader;
    Changes changes_;
};

/// Replaces the title, artist and other song information.
class SetSongInfo final : public Command {
public:
    explicit SetSongInfo(SongInfo info) : info_(std::move(info)) {}
    void apply(Song& song) override { std::swap(song.info(), info_); }
    void revert(Song& song) override { std::swap(song.info(), info_); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kEditSongInfo;
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    /// The credits are drawn; none of it sounds.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = true, .sound = false};
    }

private:
    SongInfo info_;
};

/// Changes the tempo at the start of the song.
class SetStartTempo final : public Command {
public:
    explicit SetStartTempo(Tempo tempo) : tempo_(tempo) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeTempo;
    }

private:
    void swapWith(Song& song) noexcept;

    Tempo tempo_;
};

/// Changes how a track sits in the mix: volume, pan, mute, solo and mono.
class SetTrackMix final : public Command {
public:
    SetTrackMix(std::size_t track, TrackMix mix) : track_(track), mix_(mix) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return edit_names::kChangeMix; }
    /// The mix is neither drawn nor part of the sequence: the player applies it.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = false};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    TrackMix mix_;
};

/// Replaces how a track's volume, pan and sound change during the song
/// (ADR-0191, ADR-0208; see Song::setMixChanges).
class SetMixChanges final : public Command {
public:
    SetMixChanges(std::size_t track, std::vector<MixChange> changes)
        : track_(track), changes_(std::move(changes)) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeMixChanges;
    }
    /// Part of the sequence playback plays. Volume and pan are not drawn; the
    /// sound changes are, so changing them changes the pages.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = drawn_, .sound = true};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    void swapWith(Song& song);

    std::size_t track_;
    std::vector<MixChange> changes_;
    bool drawn_ = false; // the last apply or revert changed the sound changes
};

/// Replaces a chain of effects (ADR-0340; see Song::setEffects), as an undo
/// step of the given name ("Add effect", "Change effect"...).
class SetEffects final : public Command {
public:
    SetEffects(ChainPlace place, std::vector<Effect> effects, std::string name)
        : place_(place), effects_(std::move(effects)), name_(std::move(name)) {}
    void apply(Song& song) override { song.swapEffects(place_, effects_); }
    void revert(Song& song) override { song.swapEffects(place_, effects_); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    /// Not drawn; what playback plays.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = true};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    ChainPlace place_;
    std::vector<Effect> effects_;
    std::string name_;
};

/// Replaces a track's rigs (ADR-0410; see Song::setRigs), as an undo step of
/// the given name ("Add rig", "Change block"...).
class SetRigs final : public Command {
public:
    SetRigs(std::size_t track, std::vector<Rig> rigs, std::string name)
        : track_(track), rigs_(std::move(rigs)), name_(std::move(name)) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    /// What playback plays; drawn only by the names its rig changes show
    /// (ADR-0410, section 5), so renaming a rig the track changes to changes
    /// the pages.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = drawn_, .sound = true};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    void swapWith(Song& song);

    std::size_t track_;
    std::vector<Rig> rigs_;
    std::string name_;
    bool drawn_ = false; // the last apply or revert changed a name a change shows
};

/// Replaces where a track changes rig (ADR-0410, section 5; see
/// Song::setRigChanges), "Change rig changes".
class SetRigChanges final : public Command {
public:
    SetRigChanges(std::size_t track, std::vector<RigChange> changes)
        : track_(track), changes_(std::move(changes)) {}
    void apply(Song& song) override { song.swapRigChanges(track_, changes_); }
    void revert(Song& song) override { song.swapRigChanges(track_, changes_); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeRigChanges;
    }
    /// Drawn above the track's first staff, and what playback plays.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = true, .sound = true};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    std::size_t track_;
    std::vector<RigChange> changes_;
};

/// Changes how much of a track goes to the reverb and delay buses (ADR-0340).
class SetTrackSends final : public Command {
public:
    SetTrackSends(std::size_t track, TrackSends sends) : track_(track), sends_(sends) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeSends;
    }
    /// Not drawn; what playback plays.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = true};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    TrackSends sends_;
};

/// Replaces the song's named loops (ADR-0197; see Song::setLoops), as an undo
/// step of the given name ("Save loop", "Remove loop", "Rename loop").
class SetLoops final : public Command {
public:
    SetLoops(std::vector<NamedLoop> loops, std::string name)
        : loops_(std::move(loops)), name_(std::move(name)) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    /// Neither drawn nor played.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = false};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    void swapWith(Song& song);

    std::vector<NamedLoop> loops_;
    std::string name_;
};

/// Replaces or clears the song's attached recording (see Song::setRecording()),
/// as an undo step of the given name.
class SetRecording final : public Command {
public:
    explicit SetRecording(std::optional<RecordingAttachment> recording,
                          std::string name = std::string(edit_names::kChangeRecording))
        : recording_(std::move(recording)),
          name_(name.empty() ? std::string(edit_names::kChangeRecording) : std::move(name)) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    /// Neither drawn nor part of the sequence: the player applies the recording.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = false};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    void swapWith(Song& song);

    std::optional<RecordingAttachment> recording_;
    std::string name_;
};

/// Gives a track another name, as it is written left of its staves and in
/// the lists of tracks. An empty name leaves the track without one.
class SetTrackName final : public Command {
public:
    SetTrackName(std::size_t track, std::string name, bool abbreviated = false)
        : track_(track), name_(std::move(name)), abbreviated_(abbreviated) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kRenameTrack;
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    /// The name is drawn; it is not part of the sequence.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = !abbreviated_, .sound = false};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    std::string name_;
    bool abbreviated_;
};

/// Changes only how the track is identified in the window.
class SetTrackIcon final : public Command {
public:
    SetTrackIcon(std::size_t track, std::string key) : track_(track), key_(std::move(key)) {}
    void apply(Song& song) override { song.track(track_).swapIcon(key_); }
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeTrackIcon;
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = false};
    }

private:
    std::size_t track_;
    std::string key_;
};

/// Changes how a track's strings are plucked (ADR-0495).
class SetPlayingStyle final : public Command {
public:
    SetPlayingStyle(std::size_t track, PlayingStyle style) noexcept
        : track_(track), style_(style) {}
    void apply(Song& song) override;
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangePlayingStyle;
    }

private:
    std::size_t track_;
    PlayingStyle style_;
};

/// Changes whether a track's repeated notes vary (ADR-0495).
class SetVariedTakes final : public Command {
public:
    SetVariedTakes(std::size_t track, bool varied) noexcept : track_(track), varied_(varied) {}
    void apply(Song& song) override;
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeVariedTakes;
    }

private:
    std::size_t track_;
    bool varied_;
};

/// Changes whether a track plays takes of its own (ADR-0495).
class SetDoubled final : public Command {
public:
    SetDoubled(std::size_t track, bool on) noexcept : track_(track), on_(on) {}
    void apply(Song& song) override;
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeDoubled;
    }

private:
    std::size_t track_;
    bool on_;
};

/// Changes whether a track is played as a person plays it (ADR-0513).
class SetHumanTouch final : public Command {
public:
    SetHumanTouch(std::size_t track, bool on) noexcept : track_(track), on_(on) {}
    void apply(Song& song) override;
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeHumanTouch;
    }

private:
    std::size_t track_;
    bool on_;
};

/// Changes whether a track's player chooses its open articulations (ADR-0514).
class SetSmartArticulations final : public Command {
public:
    SetSmartArticulations(std::size_t track, bool on) noexcept : track_(track), on_(on) {}
    void apply(Song& song) override;
    void revert(Song& song) override { apply(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeSmartArticulations;
    }

private:
    std::size_t track_;
    bool on_;
};

/// Gives a track another colour (ADR-0419).
class SetTrackColour final : public Command {
public:
    SetTrackColour(std::size_t track, Colour colour) : track_(track), colour_(colour) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeTrackColour;
    }
    /// The colour shows in the window only: not on the page, not in the sound.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = false};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    Colour colour_;
};

/// Gives a track another General MIDI program, the sound it plays with
/// (ADR-0206; see Track::setMidiProgram()).
class SetTrackProgram final : public Command {
public:
    SetTrackProgram(std::size_t track, int program) : track_(track), program_(program) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeSound;
    }
    /// The program is not drawn; playback plays the track with another sound.
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = false, .sound = true};
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    int program_;
};

/// Gives a staff another tuning and capo, its notes staying where they are
/// (makeRetune moves them with it, ADR-0046).
class SetStaffTuning final : public Command {
public:
    SetStaffTuning(std::size_t track, std::size_t staff, std::optional<Tuning> tuning, int capo)
        : track_(track), staff_(staff), tuning_(std::move(tuning)), capo_(capo) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeTuning;
    }

private:
    void swapWith(Song& song);

    std::size_t track_;
    std::size_t staff_;
    std::optional<Tuning> tuning_;
    int capo_;
};

/// Replaces the measure layouts of one scope as a whole (ADR-0152). Changes
/// what is drawn, never what sounds.
class SetMeasureLayouts final : public Command {
public:
    SetMeasureLayouts(LayoutScope scope, MeasureLayouts layouts,
                      std::string_view name = edit_names::kChangeBreaks)
        : scope_(scope), layouts_(std::move(layouts)), name_(name) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = true, .sound = false};
    }

private:
    void swapWith(Song& song);

    LayoutScope scope_;
    MeasureLayouts layouts_; // the new ones before apply(), the old ones after
    std::string_view name_;
};

/// Replaces the song's layout settings (ADR-0153). Changes what is drawn,
/// never what sounds.
class SetLayoutSettings final : public Command {
public:
    explicit SetLayoutSettings(LayoutSettings settings) : settings_(settings) {}
    void apply(Song& song) override { swapWith(song); }
    void revert(Song& song) override { swapWith(song); }
    [[nodiscard]] std::string_view name() const noexcept override {
        return edit_names::kChangeLayoutSettings;
    }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.notation = true, .sound = false};
    }

private:
    void swapWith(Song& song);

    LayoutSettings settings_;
};

/// Puts another song in the song's place, as reading text tablature again
/// with other reading options does (ADR-0256): one undo step that holds the
/// song it replaced. `name` says why, e.g. "Reading options".
class ReplaceSong final : public Command {
public:
    ReplaceSong(Song song, std::string name) : held_(std::move(song)), name_(std::move(name)) {}
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] Changes changes() const noexcept override {
        return {.tracks = IndexMove::unknown(), .measures = IndexMove::unknown()};
    }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;

private:
    Song held_; // the song not in place: the new one, then the one it replaced
    std::string name_;
};

/// Several commands as one undo step, applied in order and reverted in reverse.
/// If one fails, the ones already applied are reverted and the error propagates.
class CommandGroup final : public Command {
public:
    /// Throws std::invalid_argument if a command is null.
    CommandGroup(std::string name, std::vector<std::unique_ptr<Command>> commands);
    void apply(Song& song) override;
    void revert(Song& song) override;
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }
    [[nodiscard]] std::size_t heldBytes() const noexcept override;
    /// What any of its commands changes.
    [[nodiscard]] Changes changes() const noexcept override;

private:
    std::string name_;
    std::vector<std::unique_ptr<Command>> commands_;
};

/// Puts in the measures of `after` that are not those of `before`, as one undo
/// step named `name`; null when none differs. What a run of edits comes to when
/// each is tried on a copy of the song that holds the ones before it: the
/// measures the songs share (ADR-0051) are passed over by address, and none is
/// copied. Whatever else differs between the songs is left out. Throws
/// std::invalid_argument for songs of other tracks, staves or measures.
[[nodiscard]] std::unique_ptr<Command> replaceMeasures(const Song& before, const Song& after,
                                                       std::string_view name);

/// Changes the time signature from measure `from` until the next measure whose
/// time signature differs from the one `from` had: what changing it "here"
/// means in an editor. One undo step; null when nothing would change. Throws
/// std::out_of_range when the song has no measure `from`. What a shorter
/// measure leaves past its end moves to the start of the next measure: the
/// last tempo change, and each track's last mix change of each parameter,
/// unless one of its kind already starts that measure; the others, and those
/// in the song's last measure, go (ADR-0042, ADR-0191).
[[nodiscard]] std::unique_ptr<Command> changeTimeSignature(const Song& song, std::size_t from,
                                                           TimeSignature time);

/// The same for the key signature.
/// Changes the triplet feel (ADR-0104) from measure `from` until the next
/// change of it, as one undo step ("Change triplet feel"); nullptr when it is
/// already that. Throws std::out_of_range for a missing measure.
[[nodiscard]] std::unique_ptr<Command> changeTripletFeel(const Song& song, std::size_t from,
                                                         TripletFeel feel);
[[nodiscard]] std::unique_ptr<Command> changeKeySignature(const Song& song, std::size_t from,
                                                          KeySignature key);

/// Sets one line of the song's credits to `text` (empty clears it), as one
/// undo step, "Edit song info"; null when it reads `text` already.
[[nodiscard]] std::unique_ptr<Command> changeCredit(const Song& song, Credit credit,
                                                    std::string text);

/// Names the section that starts at measure `measure` (ADR-0062); an empty
/// name takes it off. One undo step, "Change section"; null when the measure
/// has that name already. Throws std::out_of_range when the song has no
/// measure `measure`.
[[nodiscard]] std::unique_ptr<Command> changeSection(const Song& song, std::size_t measure,
                                                     std::string name);

/// Saves `loop` with the song's named loops (ADR-0197), in place of the one
/// of its name: one SetLoops, "Save loop"; null when the song has it already.
/// Throws std::invalid_argument for an empty name or measures outside the
/// song or the wrong way round.
[[nodiscard]] std::unique_ptr<Command> saveLoop(const Song& song, NamedLoop loop);

/// Takes away the named loop `name` (ADR-0197), "Remove loop"; null when the
/// song has none of that name.
[[nodiscard]] std::unique_ptr<Command> removeLoop(const Song& song, std::string_view name);

/// Replaces or clears the song's attached recording (see Song::setRecording()),
/// as one undo step; null when nothing would change. Throws std::invalid_argument
/// as checkRecordingAttachment() does before returning a command.
[[nodiscard]] std::unique_ptr<Command> changeRecording(const Song& song,
                                                       std::optional<RecordingAttachment> recording,
                                                       std::string name = {});

/// Sets the change of `parameter` at `offset` whole notes into `measure` of
/// track `track` to `value`, sudden or `gradual`, or with no `value` takes it
/// away (ADR-0191): one SetMixChanges, "Change mix changes"; null when nothing
/// would change. Throws std::out_of_range for a missing track; executing it
/// throws std::invalid_argument as Song::setMixChanges does for a place
/// outside the song or a value outside TrackMix's range.
[[nodiscard]] std::unique_ptr<Command> changeMix(const Song& song, std::size_t track,
                                                 std::size_t measure, const Fraction& offset,
                                                 MixParameter parameter,
                                                 std::optional<double> value, bool gradual = false);

// The marks of a measure header, a group at a time (ADR-0123): each takes the
// whole group, checks it and is one undo step named as SetMeasureHeader names
// a change of that group alone. Each is null when the measure has those marks
// already, and throws std::out_of_range ("Song: no such measure") when the song
// has no measure `measure`.

/// Gives measure `measure` exactly the signs and the jump of `marks`
/// (ADR-0049), "Change navigation marks". Without a jump nothing ends the
/// music early: `jumpThen` is taken as JumpThen::End. Throws
/// std::invalid_argument for a jump or a jumpThen that is no enumerator.
[[nodiscard]] std::unique_ptr<Command> changeNavigation(const Song& song, std::size_t measure,
                                                        const NavigationMarks& marks);

/// Gives measure `measure` exactly the repeat barlines and alternate endings
/// of `marks` (ADR-0016), "Change repeats". Throws std::invalid_argument, as
/// checkRepeatTimes() does, for a number of times other than 0 (no end
/// repeat) or 2 to 255.
[[nodiscard]] std::unique_ptr<Command> changeRepeats(const Song& song, std::size_t measure,
                                                     const RepeatMarks& marks);

/// Closes measure `measure` with a double barline or a single one (ADR-0103),
/// "Change barline"; it does not change the sound.
[[nodiscard]] std::unique_ptr<Command> changeBarline(const Song& song, std::size_t measure,
                                                     bool doubleBar);

/// Sets the break before each measure of `breaks`, {measure, break}, in the
/// measure layouts of `scope` (ADR-0152), as one undo step named `name` (a
/// string literal: the command keeps a view of it); a later entry for the same
/// measure wins. Null when every measure has its
/// break already. Throws std::out_of_range for a missing track or measure and
/// std::invalid_argument for a break that is no enumerator.
[[nodiscard]] std::unique_ptr<Command>
changeBreaks(const Song& song, LayoutScope scope,
             std::span<const std::pair<std::size_t, Break>> breaks,
             std::string_view name = edit_names::kChangeBreaks);

/// Sets the system breaks and keeps of measures [first, last) of `scope` back
/// to Break::Auto, page breaks staying (ADR-0152), as one undo step, "Unlock
/// system breaks"; null when none has one. Throws std::out_of_range for a
/// missing track or a range past the song.
[[nodiscard]] std::unique_ptr<Command> unlockBreaks(const Song& song, LayoutScope scope,
                                                    std::size_t first, std::size_t last);

/// Sets the spacing of each measure of `spacings`, {measure, percent of its
/// ideal spaces}, in the measure layouts of `scope` (ADR-0152), as one undo
/// step, "Change measure spacing"; a later entry for the same measure wins.
/// Null when every measure has its spacing already. Throws std::out_of_range
/// for a missing track or measure and std::invalid_argument for a percent
/// outside MeasureLayout::kMinSpacing to kMaxSpacing.
[[nodiscard]] std::unique_ptr<Command>
changeMeasureSpacing(const Song& song, LayoutScope scope,
                     std::span<const std::pair<std::size_t, std::uint8_t>> spacings);

/// The layout adjustments of `parts` that measures [first, last) hold in
/// `scope` (ADR-0152): room before the beats of the scope's tracks (every
/// track for the song's scope), spacing and breaks in the scope's measure
/// layouts. Reads a byte per beat. Throws std::out_of_range for a missing
/// track or a range outside the song.
[[nodiscard]] LayoutAdjustmentCount layoutAdjustmentCount(const Song& song, LayoutScope scope,
                                                          std::size_t first, std::size_t last,
                                                          LayoutParts parts);

/// Clears what layoutAdjustmentCount() counts, as one undo step, "Clear layout
/// adjustments", that does not change the sound. Only measures that hold room
/// are copied; a scope left with nothing holds no measure layouts. Null when
/// there is nothing to clear. Throws as layoutAdjustmentCount() does.
[[nodiscard]] std::unique_ptr<Command> resetLayout(const Song& song, LayoutScope scope,
                                                   std::size_t first, std::size_t last,
                                                   LayoutParts parts);

/// What fillRests() makes: its command, null when it changes nothing, and how
/// many short voices it fills and how many it leaves short because rests
/// cannot write their gap (after an unfinished 5:3 tuplet).
struct RestFill {
    std::unique_ptr<Command> command;
    std::size_t filled = 0;
    std::size_t left = 0;
};

/// Fills with rests, as fillWithRests() does, every short voice of every
/// staff of track `track` in measures [first, last), as one undo step, "Fill
/// with rests". Empty voices (measure rests) and long ones are left as they
/// are, and only the measures it changes are copied. Throws
/// std::out_of_range for a missing track or a range outside the song.
[[nodiscard]] RestFill fillRests(const Song& song, std::size_t track, std::size_t first,
                                 std::size_t last);

/// Gives the song the layout settings `settings` as one undo step, "Change
/// layout settings"; null when it has them already. Throws
/// std::invalid_argument as checkLayoutSettings() does.
[[nodiscard]] std::unique_ptr<Command> changeLayoutSettings(const Song& song,
                                                            const LayoutSettings& settings);

/// Gives track `track` the name `name` (empty leaves the track without one),
/// as one undo step, "Rename track"; null when it already has that name.
/// Throws std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeTrackName(const Song& song, std::size_t track,
                                                       std::string name, bool abbreviated = false);

/// Empty restores the automatic icon. An unchanged key gives no command.
[[nodiscard]] std::unique_ptr<Command> changeTrackIcon(const Song& song, std::size_t track,
                                                       std::string key);

/// Plays track `track` in `style` (ADR-0495), Auto for its instrument's own
/// way, as one undo step, "Change playing style"; null when it already does.
/// Throws std::out_of_range for a missing track, and std::invalid_argument for
/// a style its instrument is not played in.
[[nodiscard]] std::unique_ptr<Command> changePlayingStyle(const Song& song, std::size_t track,
                                                          PlayingStyle style);

/// Varies the repeated notes of track `track` or leaves them alike (ADR-0495),
/// as one undo step, "Change repeated notes"; null when it already does. Throws
/// std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeVariedTakes(const Song& song, std::size_t track,
                                                         bool varied);

/// Plays track `track` as a person would or to the letter (ADR-0513), as one
/// undo step, "Change human touch"; null when it already does. Throws
/// std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeHumanTouch(const Song& song, std::size_t track,
                                                        bool on);

/// Gives track `track` takes of its own or not (ADR-0495), as one undo step,
/// "Change doubled track"; null when it already is so. Throws std::out_of_range
/// for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeDoubled(const Song& song, std::size_t track, bool on);

/// Lets the player of track `track` choose its open articulations or not
/// (ADR-0514), as one undo step, "Change smart articulations"; null when it
/// already does. Throws std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeSmartArticulations(const Song& song, std::size_t track,
                                                                bool on);

/// Gives track `track` the colour `colour` (ADR-0419), as one undo step,
/// "Change track colour"; null when it has that colour already. Throws
/// std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> changeTrackColour(const Song& song, std::size_t track,
                                                         Colour colour);

/// Gives track `track` the General MIDI program `program` (0 to 127,
/// ADR-0206), as one undo step, "Change sound"; null when it already plays
/// that program. Throws std::out_of_range for a missing track and
/// std::invalid_argument for a program outside 0 to 127 or on a drum track,
/// even when `program` equals the stored field.
[[nodiscard]] std::unique_ptr<Command> changeTrackProgram(const Song& song, std::size_t track,
                                                          int program);

/// Gives track `track` the mix `mix` (volume 0 to 1, pan -1 to 1, mute and
/// solo; ADR-0020), as one undo step, "Change mix"; null when nothing changes.
/// Throws std::out_of_range for a missing track and std::invalid_argument
/// when volume or pan is out of range or not a number (matching Track::setMix).
[[nodiscard]] std::unique_ptr<Command> changeTrackMix(const Song& song, std::size_t track,
                                                      const TrackMix& mix);

// The chains of effects (ADR-0340), an edit at a time: each is one SetEffects
// named as below, null when nothing would change. Each throws
// std::out_of_range for a missing track or effect, and std::invalid_argument
// for what Song::setEffects() rejects.

/// Puts an effect of `kind`, every parameter at its default, into the chain at
/// `place`, before its effect `at` or, with none, at its end: "Add effect".
/// With `start` (a kind's every value, in order: the player's own defaults for
/// it, ADR-0457) it starts from them instead, in the same step.
/// Throws std::invalid_argument when the chain holds kMaxEffects already, or
/// for another number of values than the kind has.
[[nodiscard]] std::unique_ptr<Command> addEffect(const Song& song, ChainPlace place,
                                                 EffectKind kind,
                                                 std::optional<std::size_t> at = std::nullopt,
                                                 std::span<const double> start = {});

/// Takes effect `index` out of the chain at `place`: "Remove effect".
[[nodiscard]] std::unique_ptr<Command> removeEffect(const Song& song, ChainPlace place,
                                                    std::size_t index);

/// Moves effect `from` of the chain at `place` to be its effect `to`, the
/// others keeping their order: "Move effect"; null when `from == to`.
[[nodiscard]] std::unique_ptr<Command> moveEffect(const Song& song, ChainPlace place,
                                                  std::size_t from, std::size_t to);

/// Bypasses effect `index` of the chain at `place`, or turns it on again:
/// "Bypass effect" or "Turn effect on"; null when it is so already.
[[nodiscard]] std::unique_ptr<Command> bypassEffect(const Song& song, ChainPlace place,
                                                    std::size_t index, bool bypassed);

/// Sets parameter `parameter` (its place in effectParameters()) of effect
/// `index` of the chain at `place` to `value`: "Change effect"; null when it
/// has that value. Throws std::out_of_range for a parameter its kind lacks.
[[nodiscard]] std::unique_ptr<Command> setEffectParameter(const Song& song, ChainPlace place,
                                                          std::size_t index, std::size_t parameter,
                                                          double value);

/// Sets the change of parameter `parameter` of effect `index` of the chain at
/// `place` at `offset` whole notes into `measure` to `value`, sudden or
/// `gradual`, or with no `value` takes it away (ADR-0342): "Change effect
/// changes"; null when nothing would change. Throws std::out_of_range for a
/// missing effect or a parameter its kind lacks, std::invalid_argument for a
/// value the parameter does not allow, a switch or a choice that would move
/// gradually, or a place outside the song.
[[nodiscard]] std::unique_ptr<Command> changeEffect(const Song& song, ChainPlace place,
                                                    std::size_t index, std::size_t parameter,
                                                    std::size_t measure, const Fraction& offset,
                                                    std::optional<double> value,
                                                    bool gradual = false);

/// Puts `band` into a free band (firstFreeEqBand()) of the equaliser `index` of the chain
/// at `place` (ADR-0341): "Add band". Throws std::invalid_argument when the
/// effect is not an equaliser, every band is taken, `band` has no shape or
/// one of its values is out of range.
[[nodiscard]] std::unique_ptr<Command> addEqBand(const Song& song, ChainPlace place,
                                                 std::size_t index, const EqBand& band);

/// Sets band `band` of the equaliser `index` of the chain at `place` to
/// `value`: "Change band"; null when it is so already. Throws
/// std::out_of_range for a band past the last and std::invalid_argument as
/// addEqBand() does.
[[nodiscard]] std::unique_ptr<Command> changeEqBand(const Song& song, ChainPlace place,
                                                    std::size_t index, std::size_t band,
                                                    const EqBand& value);

/// Frees band `band` of the equaliser `index` of the chain at `place`, its
/// values back to their defaults: "Remove band". Throws std::out_of_range for
/// a band past the last and std::invalid_argument when the band is free
/// already or the effect is not an equaliser.
[[nodiscard]] std::unique_ptr<Command> removeEqBand(const Song& song, ChainPlace place,
                                                    std::size_t index, std::size_t band);

/// Gives track `track` the sends `sends` (ADR-0340), "Change sends"; null when
/// it has them. Throws std::out_of_range for a missing track and
/// std::invalid_argument as checkSends() does.
[[nodiscard]] std::unique_ptr<Command> changeTrackSends(const Song& song, std::size_t track,
                                                        const TrackSends& sends);

// A track's rigs (ADR-0410), an edit at a time: each is one SetRigs named as
// below, null when nothing would change. Rigs and blocks are named by their
// identifiers, never by place. Each throws std::out_of_range for a missing
// track, rig or block, and std::invalid_argument for what Song::setRigs()
// rejects.

/// Adds a rig named `name`, with no block, after the track's others: "Add
/// rig". Its identifier is one above the track's highest.
[[nodiscard]] std::unique_ptr<Command> addRig(const Song& song, std::size_t track,
                                              std::string name);

/// Adds a copy of rig `rig` named `name` after it, with a new identifier and
/// its blocks' as they are: "Copy rig".
[[nodiscard]] std::unique_ptr<Command> copyRig(const Song& song, std::size_t track, RigId rig,
                                               std::string name);

/// Names rig `rig` `name`: "Rename rig"; null when it has that name.
[[nodiscard]] std::unique_ptr<Command> renameRig(const Song& song, std::size_t track, RigId rig,
                                                 std::string name);

/// Sets rig `rig`'s trim of the level into it to `decibels`, within
/// kMaxRigTrim either way: "Trim rig"; null when it is that already.
[[nodiscard]] std::unique_ptr<Command> trimRig(const Song& song, std::size_t track, RigId rig,
                                               double decibels);

/// Takes rig `rig` off the track, and the changes to it with it: "Remove
/// rig". The rig after it, if it was the first, plays from the start.
[[nodiscard]] std::unique_ptr<Command> removeRig(const Song& song, std::size_t track, RigId rig);

/// Sets the change of rig at `offset` whole notes into `measure` of track
/// `track` to rig `rig`, or with none takes it away (ADR-0410, section 5):
/// one SetRigChanges, "Change rig changes"; null when nothing would change.
/// Throws std::out_of_range for a missing track or rig and
/// std::invalid_argument as Song::setRigChanges() does.
/// The change plays snapshot `snapshot` of the rig when it has one (ADR-0410,
/// section 5: the rig as it stands when none); one of a rig that has none is
/// refused. A change to the rig already in force is the light case, a change
/// of snapshot alone.
[[nodiscard]] std::unique_ptr<Command>
changeRig(const Song& song, std::size_t track, std::size_t measure, const Fraction& offset,
          std::optional<RigId> rig, std::optional<std::uint8_t> snapshot = std::nullopt);

// The macros, snapshots and lanes of a rig (ADR-0410, section 2), an edit at a
// time, each one SetRigs named as below and null when nothing would change.
// Slots count from 0. Each throws std::out_of_range for a missing track, rig,
// block, macro or snapshot or a slot past the last, and std::invalid_argument
// for what Song::setRigs() rejects.

/// Puts a macro named `name` at `value` (0 to 1) in slot `slot`, keeping its
/// targets: "Set macro".
[[nodiscard]] std::unique_ptr<Command> setRigMacro(const Song& song, std::size_t track, RigId rig,
                                                   std::size_t slot, std::string name,
                                                   double value);

/// Frees macro `slot`, the parameters it drove staying where it has them, and
/// its values in the snapshots going: "Clear macro".
[[nodiscard]] std::unique_ptr<Command> clearRigMacro(const Song& song, std::size_t track, RigId rig,
                                                     std::size_t slot);

/// Makes macro `slot` drive parameter `parameter` of block `block` from `from`
/// (at the macro's 0) to `to` (at its 1; below `from` to invert it), or moves
/// its range if it does already: "Assign macro". A parameter with a lane, a
/// snapshot value, a followed lane or another macro is refused.
[[nodiscard]] std::unique_ptr<Command> assignRigMacro(const Song& song, std::size_t track,
                                                      RigId rig, std::size_t slot, RigBlockId block,
                                                      std::size_t parameter, double from,
                                                      double to);

/// Stops macro `slot` driving that parameter, which stays where the macro had
/// it: "Unassign macro"; null when it did not.
[[nodiscard]] std::unique_ptr<Command> unassignRigMacro(const Song& song, std::size_t track,
                                                        RigId rig, std::size_t slot,
                                                        RigBlockId block, std::size_t parameter);

/// Sets the change of macro `slot` at `offset` whole notes into `measure` to
/// `value` (0 to 1), sudden or `gradual`, or with no `value` takes it away
/// (ADR-0342): "Change macro changes".
[[nodiscard]] std::unique_ptr<Command> changeRigMacro(const Song& song, std::size_t track,
                                                      RigId rig, std::size_t slot,
                                                      std::size_t measure, const Fraction& offset,
                                                      std::optional<double> value,
                                                      bool gradual = false);

/// Sets the change of parameter `parameter` of block `block` as changeEffect()
/// does for a chain's effect (ADR-0342): "Change block changes".
[[nodiscard]] std::unique_ptr<Command>
changeRigBlock(const Song& song, std::size_t track, RigId rig, RigBlockId block,
               std::size_t parameter, std::size_t measure, const Fraction& offset,
               std::optional<double> value, bool gradual = false);

/// Stores snapshot `slot` named `name`, empty if it is new: "Store snapshot".
[[nodiscard]] std::unique_ptr<Command> storeRigSnapshot(const Song& song, std::size_t track,
                                                        RigId rig, std::size_t slot,
                                                        std::string name);

/// Sets what snapshot `slot` holds for parameter `parameter` of block `block`
/// to `value`, or with none takes it away: "Change snapshot".
[[nodiscard]] std::unique_ptr<Command> setRigSnapshotValue(const Song& song, std::size_t track,
                                                           RigId rig, std::size_t slot,
                                                           RigBlockId block, std::size_t parameter,
                                                           std::optional<double> value);

/// Sets what snapshot `slot` holds for macro `macro`, or takes it away.
[[nodiscard]] std::unique_ptr<Command> setRigSnapshotMacro(const Song& song, std::size_t track,
                                                           RigId rig, std::size_t slot,
                                                           std::size_t macro,
                                                           std::optional<double> value);

/// Sets whether snapshot `slot` bypasses block `block`, or with none leaves it
/// as the rig has it.
[[nodiscard]] std::unique_ptr<Command> setRigSnapshotSwitch(const Song& song, std::size_t track,
                                                            RigId rig, std::size_t slot,
                                                            RigBlockId block,
                                                            std::optional<bool> bypassed);

/// Makes snapshot `slot` as the rig stands: it keeps its name and holds no
/// value, macro or switch of its own, so the rig changes that name it go on
/// naming it: "Store snapshot". Null when it holds none already.
[[nodiscard]] std::unique_ptr<Command> resetRigSnapshot(const Song& song, std::size_t track,
                                                        RigId rig, std::size_t slot);

/// Frees snapshot `slot`; the rig changes that named it play the rig as it
/// stands, in the same undo step: "Clear snapshot".
[[nodiscard]] std::unique_ptr<Command> clearRigSnapshot(const Song& song, std::size_t track,
                                                        RigId rig, std::size_t slot);

/// Adds a block of `kind`, every parameter at its default, to rig `rig`:
/// in front of block `before`, taking what it took while it takes the new
/// block, or with none after the last block: "Add block". Its identifier is
/// the rig's nextBlock. An octaver or a whammy pedal with none goes to the
/// rig's input, after the blocks made at the source (core::madeAtSource()).
///
/// With a `file` the block plays it from the start, in the same step (a
/// capture dropped on the rig, ADR-0441, section 7); it goes in as
/// setRigBlockFile() puts one. Throws std::invalid_argument for a file a block
/// of `kind` does not play.
///
/// With `start` (a kind's every value, in order: the player's own defaults for
/// it, ADR-0457) the block starts from them instead of the kind's own, in the
/// same step. Throws std::invalid_argument for another number of values.
[[nodiscard]] std::unique_ptr<Command> addRigBlock(const Song& song, std::size_t track, RigId rig,
                                                   EffectKind kind,
                                                   std::optional<RigBlockId> before = std::nullopt,
                                                   std::shared_ptr<const Asset> file = nullptr,
                                                   std::span<const double> start = {});

/// Takes block `block` out of rig `rig`, each block it fed taking what it
/// took: "Remove block".
[[nodiscard]] std::unique_ptr<Command> removeRigBlock(const Song& song, std::size_t track,
                                                      RigId rig, RigBlockId block);

/// Takes block `block` out of its place as removeRigBlock() does and puts it
/// in front of block `before` as addRigBlock() does, or with none after the
/// last block: "Move block"; null when it is there already.
[[nodiscard]] std::unique_ptr<Command> moveRigBlock(const Song& song, std::size_t track, RigId rig,
                                                    RigBlockId block,
                                                    std::optional<RigBlockId> before);

/// Sets parameter `parameter` (its place in effectParameters()) of block
/// `block` to `value`: "Change block"; null when it has that value. Throws
/// std::out_of_range for a parameter its kind lacks.
[[nodiscard]] std::unique_ptr<Command> setRigBlockParameter(const Song& song, std::size_t track,
                                                            RigId rig, RigBlockId block,
                                                            std::size_t parameter, double value);

/// Makes parameter `parameter` of block `block` follow the score lane
/// `source`, or with none stop following one: "Follow lane" or "Stop
/// following lane"; null when it is so already. Throws std::out_of_range for
/// a parameter its kind lacks, std::invalid_argument for one that does not
/// glide (a switch, a choice, a ratio).
[[nodiscard]] std::unique_ptr<Command> followRigBlockLane(const Song& song, std::size_t track,
                                                          RigId rig, RigBlockId block,
                                                          std::size_t parameter,
                                                          std::optional<LaneSource> source);

/// Bypasses block `block`, or turns it on again: "Bypass block" or "Turn
/// block on"; null when it is so already.
[[nodiscard]] std::unique_ptr<Command> bypassRigBlock(const Song& song, std::size_t track,
                                                      RigId rig, RigBlockId block, bool bypassed);

/// Sets file `slot` (0 for the first) of block `block` to `file`, or with
/// no file takes it away, the files after it moving up: "Set block file" or
/// "Remove block file"; null when nothing would change. A slot one past the
/// block's last file adds one. Throws std::invalid_argument for a slot
/// further on, or a file its kind does not play (blockFiles()).
///
/// Every command that brings files into the song (this one, loadRig() and
/// replaceRig()) leaves each file either here or missing in the whole song
/// (ADR-0447): the bytes it brings go in the same step into every block that
/// misses them, and a missing file it brings takes the bytes the song has.
/// Each place keeps what it says of the file; what it does not say is taken
/// from the one that was found.
[[nodiscard]] std::unique_ptr<Command> setRigBlockFile(const Song& song, std::size_t track,
                                                       RigId rig, RigBlockId block,
                                                       std::size_t slot,
                                                       std::shared_ptr<const Asset> file);

/// Says what file `slot` of block `block` is called, who made it and under
/// which licence, as `about` has it: "Name file", "Credit file" or "Set file
/// licence" when one of those three changes, "Describe file" for several; null
/// when nothing does. The place says it alone: the same file in another block
/// keeps what it says. Throws std::invalid_argument for a slot the block does
/// not have, or an `about` that changes the file's kind or extension, or is
/// not one an asset may have (kMaxAssetText).
[[nodiscard]] std::unique_ptr<Command> describeRigBlockFile(const Song& song, std::size_t track,
                                                            RigId rig, RigBlockId block,
                                                            std::size_t slot, AssetAbout about);

/// A place in the song whose file is missing: file `slot` of block `block`.
struct MissingFile {
    std::size_t track = 0;
    RigId rig = 0;
    RigBlockId block = 0;
    std::size_t slot = 0;
    AssetRef file{};
};

/// Every place in the song whose file is missing, by track, rig and block.
[[nodiscard]] std::vector<MissingFile> missingFiles(const Song& song);

/// Gives `file` to every place in the song that misses it, known by its hash,
/// as one undo step: "Find file"; null when none does, so that a file that is
/// another one is never put in by itself (setRigBlockFile() does it on
/// purpose). Throws std::invalid_argument for a file itself missing.
[[nodiscard]] std::unique_ptr<Command> findRigFile(const Song& song, const Asset& file);

/// Adds `rig`, as a rig file holds it, after the track's others with a new
/// identifier, its blocks and files as they are: "Load rig".
[[nodiscard]] std::unique_ptr<Command> loadRig(const Song& song, std::size_t track, Rig rig);

/// Adds `cable` into block `block`, besides what it takes already (summed):
/// "Add cable"; null when it takes it already.
[[nodiscard]] std::unique_ptr<Command> addRigCable(const Song& song, std::size_t track, RigId rig,
                                                   RigBlockId block, const RigCable& cable);

/// Takes `cable` away from block `block`: "Remove cable". Throws
/// std::invalid_argument when the block does not take it, or takes nothing
/// else.
[[nodiscard]] std::unique_ptr<Command> removeRigCable(const Song& song, std::size_t track,
                                                      RigId rig, RigBlockId block,
                                                      const RigCable& cable);

// The edits a board makes (ADR-0441): a gesture each, one SetRigs, throwing as
// the edits above do. What they refuse, they refuse naming the reason and
// leave the song as it was: a cable that would close a loop, a port a block
// lacks, a block left taking nothing, more than 4 paths side by side, more
// than 24 blocks, a cable written twice.

/// Adds a block of `kind` into the cable `cable` that block `into` takes,
/// which now runs into the new block and out of it into `into`, in the port
/// the cable had: "Add block". The new block stands in front of `into`; its
/// identifier is the rig's next. Throws std::invalid_argument when `into`
/// takes no such cable.
[[nodiscard]] std::unique_ptr<Command> insertRigBlockOnCable(const Song& song, std::size_t track,
                                                             RigId rig, EffectKind kind,
                                                             RigBlockId into,
                                                             const RigCable& cable);

/// Adds a block of `kind` into the cable that goes into the rig's output, which
/// the rig does not hold as a cable of any block: the new block stands after
/// the last one, takes its first output and gives the output what the last
/// block gave: "Add block". On a rig with no block it takes the rig's input.
/// Unlike addRigBlock() it never moves a block made at the source: an octaver
/// or a whammy pedal asked for here is refused, naming the reason, as
/// insertRigBlockOnCable() refuses it elsewhere than at the input.
[[nodiscard]] std::unique_ptr<Command> appendRigBlock(const Song& song, std::size_t track,
                                                      RigId rig, EffectKind kind);

/// Takes block `block` out of its place, its neighbours joined as
/// removeRigBlock() joins them, and puts it into the cable `cable` that block
/// `into` takes, which now runs into it and out of it into `into`, in the port
/// the cable had: "Move block". The block keeps its values, its switch, its
/// macros' targets and its snapshots' values, and forgets the cell it was put
/// at. Null when the block stands there already (it is `into`, or the cable
/// leaves it). Throws std::invalid_argument when `into` takes no such cable
/// or the rig would not hold.
[[nodiscard]] std::unique_ptr<Command> moveRigBlockOntoCable(const Song& song, std::size_t track,
                                                             RigId rig, RigBlockId block,
                                                             RigBlockId into,
                                                             const RigCable& cable);

/// Adds `cable` into block `into` as addRigCable() does, and where it comes
/// from a block that stands after `into` moves `into` and the blocks it feeds
/// to behind that block, keeping their order: "Connect blocks". Throws
/// std::invalid_argument for a loop (the block already feeds the one the
/// cable comes from) or a cable `into` takes already.
[[nodiscard]] std::unique_ptr<Command> connectRigBlocks(const Song& song, std::size_t track,
                                                        RigId rig, RigBlockId into,
                                                        const RigCable& cable);

/// Moves the start of the cable `cable` that block `into` takes to `source`
/// (its block and port; the port it enters stays), reordering as
/// connectRigBlocks() does: "Move cable"; null when it starts there. Throws
/// std::invalid_argument when `into` takes no such cable, takes one from
/// `source` already, or for a loop.
[[nodiscard]] std::unique_ptr<Command> moveRigCableSource(const Song& song, std::size_t track,
                                                          RigId rig, RigBlockId into,
                                                          const RigCable& cable,
                                                          const RigCable& source);

/// Moves the end of the cable `cable` that block `into` takes: it now enters
/// block `to`, at input `toPort`, from the same output: "Move cable".
/// Reorders as connectRigBlocks() does. Throws std::invalid_argument when
/// `into` takes no such cable or takes nothing else, `to` takes the same cable
/// already, or for a loop.
[[nodiscard]] std::unique_ptr<Command> moveRigCableTarget(const Song& song, std::size_t track,
                                                          RigId rig, RigBlockId into,
                                                          const RigCable& cable, RigBlockId to,
                                                          std::uint8_t toPort);

/// Puts a path beside blocks `first` to `last` (in the rig's order): a new
/// split in front of `first`, taking what it took and feeding it from its
/// first output, and a new mix behind `last` taking `last` on its first input
/// and the split's second output on its second, feeding what `last` fed:
/// "Add path". A split and a mix are two blocks of the 24. Throws
/// std::invalid_argument when `last` stands before `first`.
[[nodiscard]] std::unique_ptr<Command> addRigPath(const Song& song, std::size_t track, RigId rig,
                                                  RigBlockId first, RigBlockId last);

/// Puts block `block` at `cell` of the board, or where the board lays it out
/// itself with `std::nullopt`: "Place block"; null when it is there. The
/// sound does not change. Throws std::invalid_argument for a cell outside
/// the board.
[[nodiscard]] std::unique_ptr<Command> placeRigBlock(const Song& song, std::size_t track, RigId rig,
                                                     RigBlockId block,
                                                     std::optional<BoardCell> cell);

/// Makes block `block` a block of `kind` in the place it holds: its place in
/// the list, its cables, its switch, its place on the board and its identifier
/// stay, its parameters are the kind's defaults, and what named the old kind's
/// parameters goes (the macros' targets, the snapshots' values, the parameters
/// that follow a lane, its changes during the song and its files):
/// "Change block kind". With `file`, the new kind plays it from the start.
/// Null when it is of that kind. Throws std::out_of_range for a missing block
/// and std::invalid_argument, naming the reason, when the rig would not hold
/// (a port the new kind lacks, a block made at the source that does not stand
/// there, a file the kind does not play).
[[nodiscard]] std::unique_ptr<Command> changeRigBlockKind(const Song& song, std::size_t track,
                                                          RigId rig, RigBlockId block,
                                                          EffectKind kind,
                                                          std::shared_ptr<const Asset> file = {});

/// Gives snapshot `slot`'s value of `block`'s `parameter` to the whole rig: the
/// rig's own value becomes it and the snapshot, now like the rig, no longer
/// holds one, as a snapshot holds only what differs: "Give to the whole rig".
/// Null when the snapshot holds no value of it. Throws std::out_of_range for
/// a missing rig, snapshot or block.
[[nodiscard]] std::unique_ptr<Command> giveRigSnapshotValueToRig(const Song& song,
                                                                 std::size_t track, RigId rig,
                                                                 std::size_t slot, RigBlockId block,
                                                                 std::size_t parameter);

/// Replaces rig `rig` by `with`, in place and keeping its identifier, so that
/// the rig changes of the song that name it stay (ADR-0441): the rig takes
/// `with`'s name, trim, blocks, macros and snapshots. `with`'s own lanes are
/// timed for another song and go; each macro of `with` takes the lane the old
/// rig's macro in the same slot had (Ghostnote's rigs use the same four slots),
/// and a lane of the old rig that no slot of `with` takes, or one of its
/// blocks, goes (lanesLostByReplacing() counts them). A rig change that names a
/// snapshot slot `with` has not is kept and plays the rig as it stands, as when
/// the snapshot is cleared (clearRigSnapshot()). One step, "Change rig"; null
/// when the rig would be as it is. Throws std::out_of_range for a missing track
/// or rig and std::invalid_argument, naming the reason, when `with` is not a
/// rig a track may hold.
[[nodiscard]] std::unique_ptr<Command> replaceRig(const Song& song, std::size_t track, RigId rig,
                                                  Rig with);

/// How many lanes of rig `rig` replaceRig() with `with` takes away: those of
/// its blocks and of its macros in a slot `with` has no macro in, which hold
/// at least one change. Throws std::out_of_range for a missing track or rig.
[[nodiscard]] std::size_t lanesLostByReplacing(const Song& song, std::size_t track, RigId rig,
                                               const Rig& with);

/// Puts the track's rigs in the order of `order`, which names each of them
/// once; the first is the sound from the start of the song: "Reorder rigs".
/// Null when they stand so. Throws std::out_of_range for a missing track and
/// std::invalid_argument for an identifier that is not the track's, one named
/// twice or one left out.
[[nodiscard]] std::unique_ptr<Command> reorderRigs(const Song& song, std::size_t track,
                                                   std::span<const RigId> order);

/// Forgets where every block of the rig was put, for the board to lay them out
/// again: "Lay out rig"; null when none was put.
[[nodiscard]] std::unique_ptr<Command> layOutRig(const Song& song, std::size_t track, RigId rig);

/// Inserts `count` empty measures before measure `at` (`at == measureCount()`
/// appends) in every staff, as one undo step, "Insert measures"; null when
/// `count == 0`. Throws std::out_of_range when `at > song.measureCount()` and
/// std::length_error when the song has no room for them
/// (hasRoomForMeasures()).
[[nodiscard]] std::unique_ptr<Command> insertMeasures(const Song& song, std::size_t at,
                                                      std::size_t count = 1);

/// Removes measures [at, at + count) from every staff, keeping them for
/// undo, as one undo step, "Remove measures"; null when `count == 0`. When
/// they start with the last of an alternate ending that goes on before them, its
/// end repeat moves to the measure before (ADR-0016). Throws
/// std::out_of_range when the range is outside the song.
[[nodiscard]] std::unique_ptr<Command> removeMeasures(const Song& song, std::size_t at,
                                                      std::size_t count = 1);

/// Inserts `track` before track `at` (`at == trackCount()` appends), as one
/// undo step, "Add track". Throws std::out_of_range when
/// `at > song.trackCount()`, and std::invalid_argument when a staff, the
/// track's measure layouts or its mix changes do not fit the song's measures
/// (matching Song::insertTrack), and std::length_error when the song has no
/// room for it (hasRoomForTrack()).
[[nodiscard]] std::unique_ptr<Command> insertTrack(const Song& song, std::size_t at, Track track);

/// Removes track `index`, keeping it for undo, as one undo step, "Remove
/// track". Throws std::out_of_range for a missing track.
[[nodiscard]] std::unique_ptr<Command> removeTrack(const Song& song, std::size_t index);

} // namespace ghostnote::core
