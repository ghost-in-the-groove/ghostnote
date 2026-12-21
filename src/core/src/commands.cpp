// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/validation.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

// ---- Measures ----------------------------------------------------------------

void InsertMeasures::apply(Song& song) {
    song.insertMeasures(at_, count_);
}

void InsertMeasures::revert(Song& song) {
    song.removeMeasures(at_, count_);
}

void RemoveMeasures::apply(Song& song) {
    removed_ = song.takeMeasures(at_, count_);
}

void RemoveMeasures::revert(Song& song) {
    song.restoreMeasures(at_, std::move(removed_));
}

// ---- Tracks ------------------------------------------------------------------

void InsertTrack::apply(Song& song) {
    if (at_ > song.trackCount()) {
        throw std::out_of_range("InsertTrack: index past the end");
    }
    song.insertTrack(at_, std::move(*track_));
    track_.reset();
}

void InsertTrack::revert(Song& song) {
    track_ = song.takeTrack(at_);
}

void RemoveTrack::apply(Song& song) {
    track_ = song.takeTrack(index_);
}

void RemoveTrack::revert(Song& song) {
    song.insertTrack(index_, std::move(*track_));
    track_.reset();
}

// ---- Content -----------------------------------------------------------------

namespace {

// Whether beats `a` and `b` play the same: they differ at most in what does
// not sound, chord symbols, beat texts, lyrics and room (measure.hpp).
bool soundTheSame(const Beat& a, const Beat& b) {
    if (a == b) {
        return true;
    }
    Beat x = a;
    Beat y = b;
    for (Beat* beat : {&x, &y}) {
        beat->room = 0;
        beat->chord.reset();
        beat->text.reset();
        beat->lyrics.reset();
    }
    return x == y;
}

// Whether measures `a` and `b` play the same. Only beats that differ are
// copied, to be compared without what does not sound.
bool soundTheSame(const Measure& a, const Measure& b) {
    if (a.clef != b.clef || a.repeat != b.repeat) {
        return false;
    }
    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        const std::vector<Beat>& x = a.voices[v].beats;
        const std::vector<Beat>& y = b.voices[v].beats;
        if (x.size() != y.size()) {
            return false;
        }
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!soundTheSame(x[i], y[i])) {
                return false;
            }
        }
    }
    return true;
}

// Whether note effects `a` and `b` draw the same notation: everything except
// per-note velocity and played timing overrides (ADR-0303, ADR-0306).
bool notationTheSame(const NoteEffects& a, const NoteEffects& b) noexcept {
    return a.bend == b.bend && a.harmonic == b.harmonic && a.trill == b.trill &&
           a.tiedFromPrevious == b.tiedFromPrevious &&
           a.legatoFromPrevious == b.legatoFromPrevious && a.slideIn == b.slideIn &&
           a.slideOut == b.slideOut && a.vibrato == b.vibrato && a.palmMute == b.palmMute &&
           a.deadNote == b.deadNote && a.ghost == b.ghost && a.letRing == b.letRing &&
           a.staccato == b.staccato && a.staccatissimo == b.staccatissimo && a.tenuto == b.tenuto &&
           a.accent == b.accent && a.dynamic == b.dynamic && a.ornament == b.ornament &&
           a.fingering == b.fingering && a.pluck == b.pluck;
}

bool notationTheSame(const Note& a, const Note& b) noexcept {
    return a.pitch == b.pitch && a.position == b.position &&
           a.drumArticulation == b.drumArticulation && notationTheSame(a.effects, b.effects);
}

bool notationTheSame(const std::vector<Note>& a, const std::vector<Note>& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!notationTheSame(a[i], b[i])) {
            return false;
        }
    }
    return true;
}

bool notationTheSame(const Grace& a, const Grace& b) noexcept {
    return a.duration == b.duration && a.onBeat == b.onBeat && notationTheSame(a.notes, b.notes);
}

bool notationTheSame(const Beat& a, const Beat& b) {
    if (a == b) {
        return true;
    }
    if (a.duration != b.duration || a.room != b.room || a.effects != b.effects ||
        a.chord != b.chord || a.text != b.text || a.lyrics != b.lyrics ||
        !notationTheSame(a.notes, b.notes) || a.graces.size() != b.graces.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.graces.size(); ++i) {
        if (!notationTheSame(a.graces[i], b.graces[i])) {
            return false;
        }
    }
    return true;
}

// Whether measures `a` and `b` draw the same notation: they differ at most in
// per-note velocity and played timing overrides.
bool notationTheSame(const Measure& a, const Measure& b) {
    if (a.tuning != b.tuning || a.clef != b.clef || a.repeat != b.repeat) {
        return false;
    }
    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        const std::vector<Beat>& x = a.voices[v].beats;
        const std::vector<Beat>& y = b.voices[v].beats;
        if (x.size() != y.size()) {
            return false;
        }
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!notationTheSame(x[i], y[i])) {
                return false;
            }
        }
    }
    return true;
}

// `header` with the signs and the jump of `marks`.
MeasureHeader withNavigation(MeasureHeader header, const NavigationMarks& marks) {
    for (const NavigationSign sign : enumValues<NavigationSign>()) {
        header.*signFlag(sign) = marks.has(sign);
    }
    header.jump = marks.jump;
    header.jumpThen = marks.jumpThen;
    return header;
}

} // namespace

void ReplaceMeasure::apply(Song& song) {
    if (soundChange_ == SoundChange::Unknown || layoutChange_ == LayoutChange::Unknown) {
        const Measure& target =
            std::as_const(song).track(track_).staff(staff_).measure(measure_); // throws first
        if (soundChange_ == SoundChange::Unknown) {
            soundChange_ = soundTheSame(target, content_.get()) ? SoundChange::Unchanged
                                                                : SoundChange::Changed;
        }
        if (layoutChange_ == LayoutChange::Unknown) {
            layoutChange_ = notationTheSame(target, content_.get()) ? LayoutChange::Unchanged
                                                                    : LayoutChange::Changed;
        }
    }
    swapWith(song);
}

void ReplaceMeasure::swapWith(Song& song) {
    song.track(track_).staff(staff_).swapMeasure(measure_, content_); // throws first
}

void SetMeasureHeader::apply(Song& song) {
    MeasureHeader& target = song.measureHeader(measure_);
    const bool time = target.timeSignature != header_.timeSignature;
    const bool key = target.keySignature != header_.keySignature;
    const bool tempo = target.tempoChanges != header_.tempoChanges;
    // The target with the new signs and jumps: equal to the new header when
    // nothing else changes.
    const MeasureHeader marks = withNavigation(target, navigationOf(header_));
    const bool navigation = marks != target;
    // The same with the new repeats and alternate endings (ADR-0016).
    MeasureHeader repeats = target;
    repeats.repeatStart = header_.repeatStart;
    repeats.repeatTimes = header_.repeatTimes;
    repeats.alternateEndings = header_.alternateEndings;
    const bool repeated = repeats != target;
    // And with the new double barline (ADR-0103).
    MeasureHeader barline = target;
    barline.doubleBar = header_.doubleBar;
    const bool barred = barline != target;
    const bool marked = navigation || repeated || barred;
    if (navigation && marks == header_) {
        name_ = edit_names::kChangeNavigationMarks;
    } else if (repeated && repeats == header_) {
        name_ = edit_names::kChangeRepeats;
    } else if (barred && barline == header_) {
        name_ = edit_names::kChangeBarline;
    } else if (!marked && time && !key && !tempo) {
        name_ = edit_names::kChangeTimeSignature;
    } else if (!marked && key && !time && !tempo) {
        name_ = edit_names::kChangeKeySignature;
    } else if (!marked && tempo && !time && !key) {
        name_ = edit_names::kChangeTempo;
    }
    // The same with the new section name and double barline, which do not
    // sound.
    MeasureHeader silent = target;
    silent.section = header_.section;
    silent.doubleBar = header_.doubleBar;
    changes_ = {.notation = true, .sound = silent != header_};
    std::swap(target, header_);
}

void SetMeasureHeader::revert(Song& song) {
    std::swap(song.measureHeader(measure_), header_);
}

void SetStartTempo::swapWith(Song& song) noexcept {
    const Tempo previous = song.startTempo();
    song.setStartTempo(tempo_);
    tempo_ = previous;
}

void SetTrackMix::swapWith(Song& song) {
    Track& track = song.track(track_);
    const TrackMix previous = track.mix();
    track.setMix(mix_);
    mix_ = previous;
}

void SetMixChanges::swapWith(Song& song) {
    song.swapMixChanges(track_, changes_);
    drawn_ = !sameSoundChanges(changes_, song.track(track_).mixChanges());
}

void SetLoops::swapWith(Song& song) {
    std::vector<NamedLoop> previous = song.loops();
    song.setLoops(std::move(loops_)); // sorts them, or throws untouched
    loops_ = std::move(previous);
}

void SetRecording::swapWith(Song& song) {
    song.swapRecording(recording_);
}

void SetTrackName::swapWith(Song& song) {
    Track& track = song.track(track_);
    std::string previous = abbreviated_ ? track.shortName() : track.name();
    if (abbreviated_) {
        track.setShortName(std::move(name_));
    } else {
        track.setName(std::move(name_));
    }
    name_ = std::move(previous);
}

void SetTrackColour::swapWith(Song& song) {
    Track& track = song.track(track_);
    const Colour previous = track.colour();
    track.setColour(colour_);
    colour_ = previous;
}

void SetTrackProgram::swapWith(Song& song) {
    Track& track = song.track(track_);
    const int previous = track.instrument().midiProgram;
    track.setMidiProgram(program_);
    program_ = previous;
}

void SetStaffTuning::swapWith(Song& song) {
    Staff& staff = song.track(track_).staff(staff_);
    std::optional<Tuning> previous = staff.tuning();
    const int previousCapo = staff.capo();
    staff.setTuning(std::move(tuning_), capo_);
    tuning_ = std::move(previous);
    capo_ = previousCapo;
}

// ---- Groups ------------------------------------------------------------------

CommandGroup::CommandGroup(std::string name, std::vector<std::unique_ptr<Command>> commands)
    : name_(std::move(name)), commands_(std::move(commands)) {
    for (const auto& command : commands_) {
        if (!command) {
            throw std::invalid_argument("CommandGroup: null command");
        }
    }
}

// ---- What the history holds (ADR-0121) -------------------------------------------

std::size_t RemoveMeasures::heldBytes() const noexcept {
    return removed_.heldBytes();
}

std::size_t SetMixChanges::heldBytes() const noexcept {
    return detail::heapBytes(changes_);
}

std::size_t SetLoops::heldBytes() const noexcept {
    std::size_t bytes = detail::heapBytes(loops_);
    for (const NamedLoop& loop : loops_) {
        bytes += loop.name.capacity();
    }
    return bytes;
}

std::size_t SetRecording::heldBytes() const noexcept {
    if (!recording_) {
        return 0;
    }
    return detail::heapBytes(recording_->path) + detail::heapBytes(recording_->syncPoints);
}

std::size_t SetMeasureLayouts::heldBytes() const noexcept {
    return detail::sharedBytes(layouts_);
}

std::size_t InsertTrack::heldBytes() const noexcept {
    return track_ ? approximateBytes(*track_) : 0;
}

std::size_t RemoveTrack::heldBytes() const noexcept {
    return track_ ? approximateBytes(*track_) : 0;
}

namespace {

std::size_t headerBytes(const MeasureHeader& header) noexcept {
    return sizeof(MeasureHeader) + detail::heapBytes(header.tempoChanges) +
           detail::heapBytes(header.section);
}

std::size_t songInfoBytes(const SongInfo& info) noexcept {
    static constexpr std::array<std::string SongInfo::*, 9> kFields{
        &SongInfo::title,     &SongInfo::subtitle,    &SongInfo::artist,
        &SongInfo::album,     &SongInfo::words,       &SongInfo::music,
        &SongInfo::copyright, &SongInfo::transcriber, &SongInfo::notes,
    };
    std::size_t bytes = sizeof(SongInfo);
    for (const auto field : kFields) {
        bytes += detail::heapBytes(info.*field);
    }
    return bytes;
}

} // namespace

std::size_t SetMeasureHeader::heldBytes() const noexcept {
    return headerBytes(header_);
}

std::size_t SetSongInfo::heldBytes() const noexcept {
    return songInfoBytes(info_);
}

std::size_t SetTrackIcon::heldBytes() const noexcept {
    return detail::heapBytes(key_);
}

std::size_t SetTrackName::heldBytes() const noexcept {
    return detail::heapBytes(name_);
}

std::size_t ReplaceMeasure::heldBytes() const noexcept {
    return approximateBytes(content_.get());
}

void ReplaceSong::apply(Song& song) {
    std::swap(song, held_);
}

void ReplaceSong::revert(Song& song) {
    std::swap(song, held_);
}

std::size_t ReplaceSong::heldBytes() const noexcept {
    std::size_t bytes = songInfoBytes(held_.info());
    for (std::size_t m = 0; m < held_.measureCount(); ++m) {
        bytes += headerBytes(held_.measureHeader(m));
    }
    for (std::size_t t = 0; t < held_.trackCount(); ++t) {
        bytes += approximateBytes(held_.track(t));
    }
    if (held_.recording()) {
        bytes += detail::heapBytes(held_.recording()->path) +
                 detail::heapBytes(held_.recording()->syncPoints);
    }
    return bytes;
}

std::size_t CommandGroup::heldBytes() const noexcept {
    std::size_t bytes = 0;
    for (const auto& command : commands_) {
        bytes += command->heldBytes();
    }
    return bytes;
}

Changes CommandGroup::changes() const noexcept {
    Changes changes{.notation = false, .sound = false};
    for (const auto& command : commands_) {
        changes = changes | command->changes();
    }
    return changes;
}

void CommandGroup::apply(Song& song) {
    std::size_t applied = 0;
    try {
        for (; applied < commands_.size(); ++applied) {
            commands_[applied]->apply(song);
        }
    } catch (...) {
        while (applied > 0) {
            commands_[--applied]->revert(song);
        }
        throw;
    }
}

void CommandGroup::revert(Song& song) {
    std::size_t remaining = commands_.size();
    try {
        while (remaining > 0) {
            commands_[remaining - 1]->revert(song);
            --remaining;
        }
    } catch (...) {
        for (; remaining < commands_.size(); ++remaining) {
            commands_[remaining]->apply(song);
        }
        throw;
    }
}

// ---- Signatures --------------------------------------------------------------

namespace {

// New headers for some measures, by measure in ascending order.
using NewHeaders = std::vector<std::pair<std::size_t, MeasureHeader>>;

// The header `headers` give measure m, or null.
MeasureHeader* newHeaderOf(NewHeaders& headers, std::size_t m) {
    const auto found = std::ranges::lower_bound(headers, m, {}, &NewHeaders::value_type::first);
    return found != headers.end() && found->first == m ? &found->second : nullptr;
}

// Moves what the new headers leave past their measures' ends (ADR-0042,
// ADR-0191): of the tempo changes of a measure, and of a track's mix changes
// of one parameter in it, the last one at or past the end moves to the start
// of the next measure, unless one of its kind already starts it (that one
// comes later and wins); in the last measure it goes, as do the others. A
// measure a tempo change moves into gets a new header too. Returns the
// SetMixChanges the tracks need, and the SetEffects the chains whose effects'
// changes move (ADR-0342): each list is inside its measures under the old
// headers as under the new, so they go first in an edit that undoes in
// reverse.
std::vector<std::unique_ptr<Command>> fitToHeaders(const Song& song, NewHeaders& headers) {
    const std::size_t count = song.measureCount();
    for (std::size_t i = 0; i < headers.size(); ++i) {
        const std::size_t m = headers[i].first;
        std::vector<TempoChange>& tempos = headers[i].second.tempoChanges;
        const Fraction end = headers[i].second.timeSignature.measureLength();
        const auto past = std::ranges::lower_bound(tempos, end, {}, &TempoChange::offset);
        if (past == tempos.end()) {
            continue;
        }
        const TempoChange last = tempos.back();
        tempos.erase(past, tempos.end());
        if (m + 1 == count) {
            continue;
        }
        MeasureHeader* next = newHeaderOf(headers, m + 1);
        if (next == nullptr) {
            // Only the run's end: inserting there keeps the order.
            const auto at =
                std::ranges::upper_bound(headers, m, {}, &NewHeaders::value_type::first);
            next = &headers.insert(at, {m + 1, song.measureHeader(m + 1)})->second;
        }
        if (next->tempoChanges.empty() || next->tempoChanges.front().offset != Fraction{}) {
            next->tempoChanges.insert(
                next->tempoChanges.begin(),
                TempoChange{.offset = {}, .tempo = last.tempo, .gradual = last.gradual});
        }
    }

    std::vector<std::unique_ptr<Command>> steps;
    const auto isPast = [&headers](const auto& change) {
        const MeasureHeader* header = newHeaderOf(headers, change.measure);
        return header != nullptr && change.offset >= header->timeSignature.measureLength();
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        std::optional<std::vector<MixChange>> kept = keptInsideMeasures(
            std::span<const MixChange>(song.track(t).mixChanges()), count, isPast, mixChangeBefore);
        if (kept) {
            steps.push_back(std::make_unique<SetMixChanges>(t, std::move(*kept)));
        }
        // The rig changes the same way (ADR-0410, section 5).
        std::optional<std::vector<RigChange>> rigs = keptInsideMeasures(
            std::span<const RigChange>(song.track(t).rigChanges()), count, isPast, rigChangeBefore);
        if (rigs) {
            steps.push_back(std::make_unique<SetRigChanges>(t, std::move(*rigs)));
        }
    }
    // The changes during the song of each track's rigs (ADR-0410): their
    // blocks' and macros' lists, a track's as one step.
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        std::vector<Rig> fitted;
        const auto fit = [&](std::vector<EffectChange>& list, std::size_t) {
            std::optional<std::vector<EffectChange>> kept = keptInsideMeasures(
                std::span<const EffectChange>(list), count, isPast, effectChangeBefore);
            if (kept) {
                list = std::move(*kept);
            }
        };
        const std::vector<Rig>& rigs = song.track(t).rigs();
        for (std::size_t r = 0; r < rigs.size(); ++r) {
            bool changed = false;
            const auto check = [&](const std::vector<EffectChange>& list) {
                changed = changed || keptInsideMeasures(std::span<const EffectChange>(list), count,
                                                        isPast, effectChangeBefore)
                                         .has_value();
            };
            for (const RigBlock& block : rigs[r].blocks) {
                check(block.effect.changes);
            }
            for (const RigMacro& macro : rigs[r].macros) {
                check(macro.changes);
            }
            if (!changed) {
                continue;
            }
            if (fitted.empty()) {
                fitted = rigs;
            }
            for (RigBlock& block : fitted[r].blocks) {
                fit(block.effect.changes, r);
            }
            for (RigMacro& macro : fitted[r].macros) {
                fit(macro.changes, r);
            }
        }
        if (!fitted.empty()) {
            steps.push_back(std::make_unique<SetRigs>(t, std::move(fitted),
                                                      std::string(edit_names::kChangeRigChanges)));
        }
    }
    // The effects' changes the same way (ADR-0342), each chain as one step.
    const auto fitChain = [&](ChainPlace place) {
        const std::vector<Effect>& chain = song.effects(place);
        std::vector<Effect> fitted;
        for (std::size_t e = 0; e < chain.size(); ++e) {
            std::optional<std::vector<EffectChange>> kept = keptInsideMeasures(
                std::span<const EffectChange>(chain[e].changes), count, isPast, effectChangeBefore);
            if (!kept) {
                continue;
            }
            if (fitted.empty()) {
                fitted = chain;
            }
            fitted[e].changes = std::move(*kept);
        }
        if (!fitted.empty()) {
            steps.push_back(std::make_unique<SetEffects>(
                place, std::move(fitted), std::string(edit_names::kChangeEffectChanges)));
        }
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        fitChain(ChainPlace::ofTrack(t));
    }
    for (std::size_t b = 0; b < kEnumCount<Bus>; ++b) {
        fitChain(ChainPlace::ofBus(static_cast<Bus>(b)));
    }
    return steps;
}

// The new headers as one undo step named `name`, with what is anchored in
// their measures kept inside them (fitToHeaders()).
std::unique_ptr<Command> setHeaders(const Song& song, NewHeaders headers, std::string name) {
    std::vector<std::unique_ptr<Command>> steps = fitToHeaders(song, headers);
    for (auto& [m, header] : headers) {
        steps.push_back(std::make_unique<SetMeasureHeader>(m, std::move(header)));
    }
    return std::make_unique<CommandGroup>(std::move(name), std::move(steps));
}

// One new header per measure from `from` while `field` of its header equals
// the value it had at `from`, each setting `field` to `value`.
template <typename Value, typename Field>
std::unique_ptr<Command> changeRun(const Song& song, std::size_t from, const Value& value,
                                   Field field, std::string_view name) {
    if (from >= song.measureCount()) {
        throw std::out_of_range(std::string(name) + ": no such measure");
    }
    const Value old = song.measureHeader(from).*field;
    if (old == value) {
        return nullptr;
    }
    NewHeaders headers;
    for (std::size_t m = from; m < song.measureCount() && song.measureHeader(m).*field == old;
         ++m) {
        MeasureHeader header = song.measureHeader(m);
        header.*field = value;
        headers.emplace_back(m, std::move(header));
    }
    return setHeaders(song, std::move(headers), std::string(name));
}

} // namespace

std::unique_ptr<Command> changeTimeSignature(const Song& song, std::size_t from,
                                             TimeSignature time) {
    return changeRun(song, from, time, &MeasureHeader::timeSignature,
                     edit_names::kChangeTimeSignature);
}

std::unique_ptr<Command> changeKeySignature(const Song& song, std::size_t from, KeySignature key) {
    return changeRun(song, from, key, &MeasureHeader::keySignature,
                     edit_names::kChangeKeySignature);
}

std::unique_ptr<Command> changeTripletFeel(const Song& song, std::size_t from, TripletFeel feel) {
    return changeRun(song, from, feel, &MeasureHeader::tripletFeel, edit_names::kChangeTripletFeel);
}

// ---- Tempo -------------------------------------------------------------------

std::unique_ptr<Command> changeTempo(const Song& song, std::size_t measure,
                                     std::optional<double> bpm, std::optional<Duration> beatUnit) {
    if (measure >= song.measureCount() && measure != 0) {
        throw std::out_of_range("Change tempo: no such measure");
    }
    const auto atStart = [](const TempoChange& change) {
        return change.offset == Fraction{};
    };
    if (measure == 0 && (song.measureCount() == 0 ||
                         std::ranges::none_of(song.measureHeader(0).tempoChanges, atStart))) {
        // The song's own tempo starts the first measure, which always has one
        // (ADR-0042); a new one counts in `beatUnit` or the beat it counts in.
        if (!bpm) {
            return nullptr;
        }
        const Tempo tempo(
            *bpm, beatUnit.value_or(song.startTempo().beatUnit())); // Tempo checks the range
        if (tempo == song.startTempo()) {
            return nullptr;
        }
        return std::make_unique<SetStartTempo>(tempo);
    }
    MeasureHeader header = song.measureHeader(measure);
    // A new tempo stays gradual (ADR-0082).
    const bool gradual = std::ranges::any_of(header.tempoChanges, [](const TempoChange& change) {
        return change.offset == Fraction{} && change.gradual;
    });
    std::erase_if(header.tempoChanges, atStart);
    if (bpm) {
        // Tempo checks the range.
        const Tempo tempo(*bpm, beatUnit.value_or(song.tempoAt(measure).beatUnit()));
        header.tempoChanges.insert(header.tempoChanges.begin(),
                                   TempoChange{.offset = {}, .tempo = tempo, .gradual = gradual});
    }
    if (header == song.measureHeader(measure)) {
        return nullptr;
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(measure, std::move(header)));
    return std::make_unique<CommandGroup>(std::string(edit_names::kChangeTempo), std::move(steps));
}

std::unique_ptr<Command> changeTempoGradual(const Song& song, std::size_t measure, bool gradual) {
    if (measure >= song.measureCount()) {
        throw std::out_of_range("Change tempo: no such measure");
    }
    if (measure == 0) {
        throw std::invalid_argument("Change tempo: the first measure plays at the song's tempo");
    }
    MeasureHeader header = song.measureHeader(measure);
    auto& changes = header.tempoChanges;
    if (changes.empty() || changes.front().offset != Fraction{}) {
        if (!gradual) {
            return nullptr;
        }
        changes.insert(changes.begin(),
                       TempoChange{.offset = {}, .tempo = song.tempoAt(measure), .gradual = true});
    } else if (changes.front().gradual == gradual) {
        return nullptr;
    } else {
        changes.front().gradual = gradual;
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(measure, std::move(header)));
    return std::make_unique<CommandGroup>(std::string(edit_names::kChangeTempo), std::move(steps));
}

std::unique_ptr<Command> changeCredit(const Song& song, Credit credit, std::string text) {
    if (creditOf(song.info(), credit) == text) {
        return nullptr;
    }
    SongInfo info = song.info();
    creditOf(info, credit) = std::move(text);
    return std::make_unique<SetSongInfo>(std::move(info));
}

std::unique_ptr<Command> changeSection(const Song& song, std::size_t measure, std::string name) {
    if (measure >= song.measureCount()) {
        throw std::out_of_range("Change section: no such measure");
    }
    if (song.measureHeader(measure).section == name) {
        return nullptr;
    }
    MeasureHeader header = song.measureHeader(measure);
    header.section = std::move(name);
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(measure, std::move(header)));
    return std::make_unique<CommandGroup>(std::string(edit_names::kChangeSection),
                                          std::move(steps));
}

// ---- Named loops (ADR-0197) --------------------------------------------------------

std::unique_ptr<Command> saveLoop(const Song& song, NamedLoop loop) {
    if (loop.name.empty()) {
        throw std::invalid_argument("Save loop: a loop needs a name");
    }
    if (loop.first > loop.last || loop.last >= song.measureCount()) {
        throw std::invalid_argument("Save loop: not measures inside the song");
    }
    std::vector<NamedLoop> loops = song.loops();
    const auto same = std::ranges::find(loops, loop.name, &NamedLoop::name);
    if (same != loops.end() && *same == loop) {
        return nullptr;
    }
    if (same != loops.end()) {
        *same = std::move(loop);
    } else {
        loops.push_back(std::move(loop));
    }
    return std::make_unique<SetLoops>(std::move(loops), std::string(edit_names::kSaveLoop));
}

std::unique_ptr<Command> removeLoop(const Song& song, std::string_view name) {
    std::vector<NamedLoop> loops = song.loops();
    if (std::erase_if(loops, [name](const NamedLoop& loop) { return loop.name == name; }) == 0) {
        return nullptr;
    }
    return std::make_unique<SetLoops>(std::move(loops), std::string(edit_names::kRemoveLoop));
}

std::unique_ptr<Command>
changeRecording(const Song& song, std::optional<RecordingAttachment> recording, std::string name) {
    if (recording) {
        checkRecordingAttachment(*recording, song.measureCount());
    }
    if (song.recording() == recording) {
        return nullptr;
    }
    if (name.empty()) {
        name = edit_names::kChangeRecording;
    }
    return std::make_unique<SetRecording>(std::move(recording), std::move(name));
}

// ---- Mix changes (ADR-0191) --------------------------------------------------------

std::unique_ptr<Command> changeMix(const Song& song, std::size_t track, std::size_t measure,
                                   const Fraction& offset, MixParameter parameter,
                                   std::optional<double> value, bool gradual) {
    const MixChange wanted{.measure = measure,
                           .offset = offset,
                           .parameter = parameter,
                           .value = value.value_or(0.0),
                           .gradual = value.has_value() && gradual};
    std::optional<std::vector<MixChange>> changes =
        withChangeAt(std::span<const MixChange>(song.track(track).mixChanges()), wanted,
                     value.has_value(), mixChangeBefore);
    if (!changes) {
        return nullptr;
    }
    return std::make_unique<SetMixChanges>(track, std::move(*changes));
}

// ---- Measure marks (ADR-0123) ----------------------------------------------------

namespace {

// `header` as one undo step named `name` for measure `measure`, null when the
// song has that header there already.
std::unique_ptr<Command> changeHeader(const Song& song, std::size_t measure, MeasureHeader header,
                                      std::string_view name) {
    if (header == song.measureHeader(measure)) {
        return nullptr;
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(measure, std::move(header)));
    return std::make_unique<CommandGroup>(std::string(name), std::move(steps));
}

} // namespace

std::unique_ptr<Command> changeNavigation(const Song& song, std::size_t measure,
                                          const NavigationMarks& marks) {
    const MeasureHeader& header = song.measureHeader(measure); // throws first
    if (!enumFromIndex<JumpTo>(std::to_underlying(marks.jump)) ||
        !enumFromIndex<JumpThen>(std::to_underlying(marks.jumpThen))) {
        throw std::invalid_argument("not a jump");
    }
    NavigationMarks wanted = marks;
    if (wanted.jump == JumpTo::None) {
        wanted.jumpThen = JumpThen::End; // nothing to end the music after
    }
    return changeHeader(song, measure, withNavigation(header, wanted),
                        edit_names::kChangeNavigationMarks);
}

std::unique_ptr<Command> changeRepeats(const Song& song, std::size_t measure,
                                       const RepeatMarks& marks) {
    MeasureHeader header = song.measureHeader(measure); // throws first
    if (marks.times != 0) {
        checkRepeatTimes(marks.times);
    }
    header.repeatStart = marks.start;
    header.repeatTimes = static_cast<std::uint8_t>(marks.times);
    header.alternateEndings = marks.endings;
    return changeHeader(song, measure, std::move(header), edit_names::kChangeRepeats);
}

std::unique_ptr<Command> changeBarline(const Song& song, std::size_t measure, bool doubleBar) {
    MeasureHeader header = song.measureHeader(measure); // throws first
    header.doubleBar = doubleBar;
    return changeHeader(song, measure, std::move(header), edit_names::kChangeBarline);
}

// ---- Layout adjustments ------------------------------------------------------

void SetMeasureLayouts::swapWith(Song& song) {
    MeasureLayouts current = song.measureLayouts(scope_);
    song.setMeasureLayouts(scope_, layouts_); // a shared copy: nothing lost if it throws
    layouts_ = std::move(current);
}

namespace {

// The measure layouts of `scope` with `set(layout, value)` applied to the
// layout of each {measure, value} of `changes`, as one command named `name`:
// null when nothing changed, and an empty scope when all is back to the default.
template <typename Value, typename Set>
std::unique_ptr<Command> changeLayouts(const Song& song, LayoutScope scope,
                                       std::span<const std::pair<std::size_t, Value>> changes,
                                       std::string_view name, Set set) {
    const MeasureLayouts& held = song.measureLayouts(scope); // throws first
    std::vector<MeasureLayout> next =
        held ? *held : std::vector<MeasureLayout>(song.measureCount());
    bool changed = false;
    for (const auto& [measure, value] : changes) {
        if (measure >= next.size()) {
            throw std::out_of_range("Song: no such measure");
        }
        const MeasureLayout was = next[measure];
        set(next[measure], value); // checks the value
        changed = changed || next[measure] != was;
    }
    if (!changed) {
        return nullptr;
    }
    MeasureLayouts layouts;
    if (!std::ranges::all_of(next, &MeasureLayout::isDefault)) {
        layouts = MeasureLayouts(std::move(next));
    }
    return std::make_unique<SetMeasureLayouts>(scope, std::move(layouts), name);
}

} // namespace

std::unique_ptr<Command> changeBreaks(const Song& song, LayoutScope scope,
                                      std::span<const std::pair<std::size_t, Break>> breaks,
                                      std::string_view name) {
    return changeLayouts(song, scope, breaks, name, [](MeasureLayout& layout, Break kind) {
        if (nameOf(kind).empty()) {
            throw std::invalid_argument("changeBreaks: no such break");
        }
        layout.breakBefore = kind;
    });
}

std::unique_ptr<Command> unlockBreaks(const Song& song, LayoutScope scope, std::size_t first,
                                      std::size_t last) {
    const MeasureLayouts& held = song.measureLayouts(scope); // throws first
    if (first > last || last > song.measureCount()) {
        throw std::out_of_range("Song: no such measure");
    }
    std::vector<std::pair<std::size_t, Break>> breaks;
    if (held) {
        for (std::size_t m = first; m < last; ++m) {
            const Break kind = (*held)[m].breakBefore;
            if (kind == Break::System || kind == Break::Keep) {
                breaks.emplace_back(m, Break::Auto);
            }
        }
    }
    return changeBreaks(song, scope, breaks, edit_names::kUnlockSystemBreaks);
}

std::unique_ptr<Command>
changeMeasureSpacing(const Song& song, LayoutScope scope,
                     std::span<const std::pair<std::size_t, std::uint8_t>> spacings) {
    return changeLayouts(
        song, scope, spacings, edit_names::kChangeMeasureSpacing,
        [](MeasureLayout& layout, std::uint8_t spacing) {
            if (spacing < MeasureLayout::kMinSpacing || spacing > MeasureLayout::kMaxSpacing) {
                throw std::invalid_argument("changeMeasureSpacing: spacing is 50 to 200 percent");
            }
            layout.spacing = spacing;
        });
}

namespace {

// Checks a scope and a range of its measures [first, last).
void checkRange(const Song& song, LayoutScope scope, std::size_t first, std::size_t last) {
    (void)song.measureLayouts(scope); // throws for a missing track
    if (first > last || last > song.measureCount()) {
        throw std::out_of_range("Song: no such measure");
    }
}

// The tracks whose beats hold a scope's room, [first, second): its own, or
// every track for the song's.
std::pair<std::size_t, std::size_t> tracksOf(const Song& song, LayoutScope scope) {
    return scope.track ? std::pair{*scope.track, *scope.track + 1}
                       : std::pair{std::size_t{0}, song.trackCount()};
}

std::size_t beatsWithRoom(const Measure& measure) {
    std::size_t count = 0;
    for (const Voice& voice : measure.voices) {
        for (const Beat& beat : voice.beats) {
            count += beat.room != 0 ? 1 : 0;
        }
    }
    return count;
}

// Calls `visit(track, staff, measure index, measure)` for each measure
// [first, last) of every staff of the scope's tracks.
template <typename Visit>
void forEachMeasureOf(const Song& song, LayoutScope scope, std::size_t first, std::size_t last,
                      Visit visit) {
    const auto [from, to] = tracksOf(song, scope);
    for (std::size_t t = from; t < to; ++t) {
        const Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (std::size_t m = first; m < last; ++m) {
                visit(t, s, m, track.staff(s).measure(m));
            }
        }
    }
}

bool clears(const MeasureLayout& layout, LayoutParts parts) {
    return (parts.spacing && layout.spacing != MeasureLayout::kDefaultSpacing) ||
           (parts.breaks && layout.breakBefore != Break::Auto);
}

} // namespace

LayoutAdjustmentCount layoutAdjustmentCount(const Song& song, LayoutScope scope, std::size_t first,
                                            std::size_t last, LayoutParts parts) {
    checkRange(song, scope, first, last);
    LayoutAdjustmentCount count;
    if (parts.room) {
        forEachMeasureOf(song, scope, first, last,
                         [&](std::size_t, std::size_t, std::size_t, const Measure& measure) {
                             count.room += beatsWithRoom(measure);
                         });
    }
    if (const MeasureLayouts& held = song.measureLayouts(scope); held) {
        for (std::size_t m = first; m < last; ++m) {
            const MeasureLayout& layout = (*held)[m];
            count.spacing += parts.spacing && layout.spacing != MeasureLayout::kDefaultSpacing;
            count.breaks += parts.breaks && layout.breakBefore != Break::Auto;
        }
    }
    return count;
}

std::unique_ptr<Command> resetLayout(const Song& song, LayoutScope scope, std::size_t first,
                                     std::size_t last, LayoutParts parts) {
    checkRange(song, scope, first, last);
    std::vector<std::unique_ptr<Command>> commands;
    if (parts.room) {
        forEachMeasureOf(song, scope, first, last,
                         [&](std::size_t t, std::size_t s, std::size_t m, const Measure& measure) {
                             if (beatsWithRoom(measure) == 0) {
                                 return; // not copied: it stays shared (ADR-0051)
                             }
                             Measure cleared = measure;
                             for (Voice& voice : cleared.voices) {
                                 for (Beat& beat : voice.beats) {
                                     beat.room = 0;
                                 }
                             }
                             commands.push_back(std::make_unique<ReplaceMeasure>(
                                 t, s, m, std::move(cleared), std::string(edit_names::kEditMeasure),
                                 ReplaceMeasure::SoundChange::Unchanged));
                         });
    }
    if (const MeasureLayouts& held = song.measureLayouts(scope); held) {
        std::vector<std::pair<std::size_t, LayoutParts>> measures;
        for (std::size_t m = first; m < last; ++m) {
            if (clears((*held)[m], parts)) {
                measures.emplace_back(m, parts);
            }
        }
        auto layouts = changeLayouts(
            song, scope, std::span<const std::pair<std::size_t, LayoutParts>>(measures),
            edit_names::kClearLayoutAdjustments, [](MeasureLayout& layout, LayoutParts cleared) {
                if (cleared.spacing) {
                    layout.spacing = MeasureLayout::kDefaultSpacing;
                }
                if (cleared.breaks) {
                    layout.breakBefore = Break::Auto;
                }
            });
        if (layouts) {
            commands.push_back(std::move(layouts));
        }
    }
    if (commands.empty()) {
        return nullptr;
    }
    return std::make_unique<CommandGroup>(std::string(edit_names::kClearLayoutAdjustments),
                                          std::move(commands));
}

RestFill fillRests(const Song& song, std::size_t track, std::size_t first, std::size_t last) {
    const LayoutScope scope = LayoutScope::ofTrack(track);
    checkRange(song, scope, first, last);
    RestFill fill;
    std::vector<std::unique_ptr<Command>> commands;
    forEachMeasureOf(
        song, scope, first, last,
        [&](std::size_t t, std::size_t s, std::size_t m, const Measure& measure) {
            const TimeSignature time = song.measureHeader(m).timeSignature;
            std::optional<Measure> filled; // copied only when a voice changes (ADR-0051)
            for (std::size_t v = 0; v < measure.voices.size(); ++v) {
                if (voiceFill(measure.voices[v], time) != VoiceFill::Incomplete) {
                    continue;
                }
                const std::optional<std::vector<Duration>> rests =
                    restsToFill(measure.voices[v], time);
                if (!rests) {
                    ++fill.left;
                    continue;
                }
                if (!filled) {
                    filled = measure;
                }
                std::vector<Beat>& beats = filled->voices[v].beats;
                beats.reserve(beats.size() + rests->size());
                for (const Duration& rest : *rests) {
                    beats.push_back(Beat{.duration = rest, .notes = {}});
                }
                ++fill.filled;
            }
            if (filled) {
                commands.push_back(std::make_unique<ReplaceMeasure>(
                    t, s, m, std::move(*filled), std::string(edit_names::kFillWithRests)));
            }
        });
    if (!commands.empty()) {
        fill.command = std::make_unique<CommandGroup>(std::string(edit_names::kFillWithRests),
                                                      std::move(commands));
    }
    return fill;
}

void SetLayoutSettings::swapWith(Song& song) {
    const LayoutSettings current = song.layoutSettings();
    song.setLayoutSettings(settings_); // checks before anything changes
    settings_ = current;
}

std::unique_ptr<Command> changeLayoutSettings(const Song& song, const LayoutSettings& settings) {
    checkLayoutSettings(settings);
    if (settings == song.layoutSettings()) {
        return nullptr;
    }
    return std::make_unique<SetLayoutSettings>(settings);
}

// ---- Tracks and measures -----------------------------------------------------

std::unique_ptr<Command> changeTrackName(const Song& song, std::size_t track, std::string name,
                                         bool abbreviated) {
    const auto& target = song.track(track);
    if (name == (abbreviated ? target.shortName() : target.name())) {
        return nullptr;
    }
    return std::make_unique<SetTrackName>(track, std::move(name), abbreviated);
}

std::unique_ptr<Command> changeTrackIcon(const Song& song, std::size_t track, std::string key) {
    if (key == song.track(track).icon()) {
        return nullptr;
    }
    return std::make_unique<SetTrackIcon>(track, std::move(key));
}

std::unique_ptr<Command> changeTrackColour(const Song& song, std::size_t track, Colour colour) {
    if (colour == song.track(track).colour()) {
        return nullptr;
    }
    return std::make_unique<SetTrackColour>(track, colour);
}

std::unique_ptr<Command> changeTrackProgram(const Song& song, std::size_t track, int program) {
    const Instrument& instrument = song.track(track).instrument();
    if (!isMidi(program)) {
        throw std::invalid_argument("Track: a General MIDI program is from 0 to 127");
    }
    if (instrument.kind == InstrumentKind::Percussion) {
        throw std::invalid_argument("Track: a drum track plays the kit, not a program");
    }
    if (program == instrument.midiProgram) {
        return nullptr;
    }
    return std::make_unique<SetTrackProgram>(track, program);
}

std::unique_ptr<Command> changeTrackMix(const Song& song, std::size_t track, const TrackMix& mix) {
    const Track& target = song.track(track);
    // Written so that NaN fails too.
    if (!(mix.volume >= 0.0 && mix.volume <= 1.0)) {
        throw std::invalid_argument("Track: volume must be from 0 to 1");
    }
    if (!(mix.pan >= -1.0 && mix.pan <= 1.0)) {
        throw std::invalid_argument("Track: pan must be from -1 to 1");
    }
    if (mix == target.mix()) {
        return nullptr;
    }
    return std::make_unique<SetTrackMix>(track, mix);
}

std::unique_ptr<Command> insertMeasures(const Song& song, std::size_t at, std::size_t count) {
    if (at > song.measureCount()) {
        throw std::out_of_range("Song: insert position past the end");
    }
    if (count == 0) {
        return nullptr;
    }
    if (count > std::vector<MeasureHeader>{}.max_size() - song.measureCount()) {
        throw std::length_error("Song: too many measures");
    }
    return std::make_unique<InsertMeasures>(at, count);
}

std::unique_ptr<Command> removeMeasures(const Song& song, std::size_t at, std::size_t count) {
    if (at > song.measureCount() || count > song.measureCount() - at) {
        throw std::out_of_range("Song: measure range outside the song");
    }
    if (count == 0) {
        return nullptr;
    }
    return std::make_unique<RemoveMeasures>(at, count);
}

std::unique_ptr<Command> insertTrack(const Song& song, std::size_t at, Track track) {
    if (at > song.trackCount()) {
        throw std::out_of_range("Song: track index past the end");
    }
    const std::size_t measures = song.measureCount();
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const std::size_t count = track.staff(s).measureCount();
        if (count != 0 && count != measures) {
            throw std::invalid_argument("Song: track has a different number of measures");
        }
    }
    if (track.measureLayouts() && track.measureLayouts()->size() != measures) {
        throw std::invalid_argument("Song: track has a different number of measure layouts");
    }
    if (!track.mixChanges().empty() && track.mixChanges().back().measure >= measures) {
        throw std::invalid_argument("Song: track has mix changes past the last measure");
    }
    for (const Effect& effect : track.effects()) {
        if (!effect.changes.empty() && effect.changes.back().measure >= measures) {
            throw std::invalid_argument("Song: track has effect changes past the last measure");
        }
    }
    return std::make_unique<InsertTrack>(at, std::move(track));
}

std::unique_ptr<Command> removeTrack(const Song& song, std::size_t index) {
    (void)song.track(index);
    return std::make_unique<RemoveTrack>(index);
}

} // namespace ghostnote::core
