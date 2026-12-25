// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/placed_changes.hpp>
#include <ghostnote/core/song.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

static_assert(sizeof(SharedValue<Measure>) == sizeof(void*));
static_assert(std::is_nothrow_move_assignable_v<MeasureHeader>);
static_assert(std::is_nothrow_copy_constructible_v<SharedValue<Measure>>);
static_assert(std::is_nothrow_copy_assignable_v<SharedValue<Measure>>);
static_assert(std::is_nothrow_move_constructible_v<SharedValue<Measure>>);
static_assert(std::is_nothrow_move_assignable_v<SharedValue<Measure>>);

// Seconds from the start of the song to `target` whole notes into it at its
// written tempos, fermatas aside. From one tempo to the next the speed holds,
// or moves linearly along the score after a gradual change (ADR-0082):
// seconds add up change by change.
double writtenSeconds(const Tempo& startTempo, const std::vector<MeasureHeader>& headers,
                      double target) {
    double seconds = 0.0;
    double from = 0.0; // where the tempo in force started
    double speed = startTempo.wholesPerSecond();
    bool gradual = false;
    Fraction start;
    for (const MeasureHeader& header : headers) {
        for (const TempoChange& change : header.tempoChanges) {
            const double at = (start + change.offset).toDouble();
            const double next = change.tempo.wholesPerSecond();
            const double slope = gradual && at > from ? (next - speed) / (at - from) : 0.0;
            seconds += rampSeconds(speed, slope, std::min(at, target) - from);
            if (at >= target) {
                return seconds;
            }
            from = at;
            speed = next;
            gradual = change.gradual;
        }
        start += header.timeSignature.measureLength();
    }
    return seconds + rampSeconds(speed, 0.0, target - from);
}

// The field of `info` (const or not) that holds `credit`.
template <typename Info>
auto& creditIn(Info& info, Credit credit) {
    switch (credit) {
    case Credit::Title:
        return info.title;
    case Credit::Subtitle:
        return info.subtitle;
    case Credit::Artist:
        return info.artist;
    case Credit::Album:
        return info.album;
    case Credit::Words:
        return info.words;
    case Credit::Music:
        return info.music;
    case Credit::Copyright:
        return info.copyright;
    case Credit::Transcriber:
        return info.transcriber;
    case Credit::Notes:
        return info.notes;
    }
    throw std::invalid_argument("creditOf: no such credit");
}

template <typename Container>
decltype(auto) checkedAt(Container& items, std::size_t index, const char* what) {
    if (index >= items.size()) {
        throw std::out_of_range(what);
    }
    return items[index];
}

// `layouts`, none when every entry is the default.
MeasureLayouts normalised(std::vector<MeasureLayout> layouts) {
    if (std::ranges::all_of(layouts, &MeasureLayout::isDefault)) {
        return {};
    }
    return MeasureLayouts(std::move(layouts));
}

// `layouts` with `count` default entries inserted at `at`; none stays none.
MeasureLayouts withInserted(const MeasureLayouts& layouts, std::size_t at, std::size_t count) {
    if (!layouts || count == 0) {
        return layouts;
    }
    std::vector<MeasureLayout> next = *layouts;
    next.insert(next.begin() + static_cast<std::ptrdiff_t>(at), count, MeasureLayout{});
    return MeasureLayouts(std::move(next));
}

// `layouts` without the entries [at, at + count); none stays none.
MeasureLayouts withRemoved(const MeasureLayouts& layouts, std::size_t at, std::size_t count) {
    if (!layouts || count == 0) {
        return layouts;
    }
    std::vector<MeasureLayout> next = *layouts;
    next.erase(next.begin() + static_cast<std::ptrdiff_t>(at),
               next.begin() + static_cast<std::ptrdiff_t>(at + count));
    return normalised(std::move(next));
}

bool loopBefore(const NamedLoop& a, const NamedLoop& b) noexcept {
    return std::tie(a.first, a.last, a.name) < std::tie(b.first, b.last, b.name);
}

void normaliseRecordingZeros(RecordingAttachment& recording) noexcept {
    if (recording.volume == 0.0) {
        recording.volume = 0.0;
    }
    for (RecordingSyncAnchor& point : recording.syncPoints) {
        if (point.recordingSeconds == 0.0) {
            point.recordingSeconds = 0.0;
        }
    }
}

} // namespace

// ---- Staff ----------------------------------------------------------------

Staff::Staff(Clef clef, std::optional<Tuning> tuning, int capo)
    : clef_(clef), tuning_(std::move(tuning)), capo_(capo) {
    if (capo < 0 || capo > Tuning::kMaxFret) {
        throw std::invalid_argument("Staff: capo outside the neck");
    }
}

void Staff::setTuning(std::optional<Tuning> tuning, int capo) {
    if (capo < 0 || capo > Tuning::kMaxFret) {
        throw std::invalid_argument("Staff: capo outside the neck");
    }
    tuning_ = std::move(tuning);
    capo_ = capo;
}

Measure& Staff::measure(std::size_t index) {
    return checkedAt(measures_, index, "Staff: no such measure").edit();
}

const Measure& Staff::measure(std::size_t index) const {
    return checkedAt(measures_, index, "Staff: no such measure").get();
}

const SharedValue<Measure>& Staff::sharedMeasure(std::size_t index) const {
    return checkedAt(measures_, index, "Staff: no such measure");
}

void Staff::swapMeasure(std::size_t index, SharedValue<Measure>& other) {
    std::swap(checkedAt(measures_, index, "Staff: no such measure"), other);
}

Clef Staff::clefAt(std::size_t m) const {
    checkedAt(measures_, m, "Staff: no such measure");
    for (std::size_t at = m + 1; at-- > 0;) {
        if (const std::optional<Clef>& clef = measures_[at].get().clef) {
            return *clef;
        }
    }
    return clef_;
}

const Tuning* Staff::tuningAt(std::size_t m) const {
    checkedAt(measures_, m, "Staff: no such measure");
    if (!tuning_) {
        return nullptr;
    }
    for (std::size_t at = m + 1; at-- > 0;) {
        if (const SharedOptional<Tuning>& tuning = measures_[at].get().tuning) {
            return &*tuning;
        }
    }
    return &*tuning_;
}

namespace {

Note fretted(const Tuning* tuning, int capo, int string, int fret, SpellingPreference preference) {
    if (tuning == nullptr) {
        throw std::logic_error("Staff: not a fretted staff");
    }
    const int midi = tuning->midiAt(string, fret, capo);
    return Note{.pitch = Pitch::fromMidi(midi, preference),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

} // namespace

Note Staff::frettedNote(int string, int fret, SpellingPreference preference) const {
    return fretted(tuning_ ? &*tuning_ : nullptr, capo_, string, fret, preference);
}

Note Staff::frettedNoteAt(std::size_t m, int string, int fret,
                          SpellingPreference preference) const {
    return fretted(tuningAt(m), capo_, string, fret, preference);
}

// ---- Track ----------------------------------------------------------------

// Calls `visit(changes)` for each list of changes during the song that
// `rigs` hold (ADR-0342, ADR-0410): each rig's blocks' effects' and then its
// macros', in a fixed order, so that what is taken from a song and put back
// is matched list for list.
template <class Rigs, class Visit>
void forEachRigLane(Rigs& rigs, Visit&& visit) {
    for (auto& rig : rigs) {
        for (auto& block : rig.blocks) {
            visit(block.effect.changes);
        }
        for (auto& macro : rig.macros) {
            visit(macro.changes);
        }
    }
}

template <class Self, class Visit>
void Song::forEachEffectLane(Self& song, Visit&& visit) {
    for (auto& track : song.tracks_) {
        for (auto& effect : track.effects_) {
            visit(effect.changes);
        }
    }
    for (auto& chain : song.busEffects_) {
        for (auto& effect : chain) {
            visit(effect.changes);
        }
    }
    for (auto& track : song.tracks_) {
        forEachRigLane(track.rigs_, visit);
    }
}

std::size_t approximateBytes(const Track& track) noexcept {
    std::size_t bytes = sizeof(Track) + detail::heapBytes(track.name()) +
                        detail::heapBytes(track.shortName()) + detail::heapBytes(track.icon()) +
                        detail::heapBytes(track.instrument().name);
    if (const auto& kit = track.instrument().kit) {
        bytes += sizeof(DrumKit) + detail::heapBytes(kit->sources);
        for (const auto& item : kit->sources) {
            bytes += detail::heapBytes(item.piece) + detail::heapBytes(item.technique);
        }
    }
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        const Staff& staff = track.staff(s);
        bytes += sizeof(Staff);
        // Each measure is held through a shared value: its control block too.
        for (std::size_t m = 0; m < staff.measureCount(); ++m) {
            bytes += sizeof(SharedValue<Measure>) + SharedValue<Measure>::controlBlockBytes() +
                     approximateBytes(staff.measure(m));
        }
    }
    for (const Effect& effect : track.effects()) {
        bytes += detail::heapBytes(effect.values) + detail::heapBytes(effect.changes);
    }
    bytes += detail::heapBytes(track.rigs()) + detail::heapBytes(track.rigChanges());
    for (const Rig& rig : track.rigs()) {
        bytes += detail::heapBytes(rig.name) + detail::heapBytes(rig.blocks) +
                 detail::heapBytes(rig.macros) + detail::heapBytes(rig.snapshots);
        for (const RigBlock& block : rig.blocks) {
            // Its files' bytes are shared by every copy of the song and held
            // once, by the assets.
            bytes += detail::heapBytes(block.effect.values) + detail::heapBytes(block.from) +
                     detail::heapBytes(block.files) + detail::heapBytes(block.effect.changes);
        }
        for (const RigMacro& macro : rig.macros) {
            bytes += detail::heapBytes(macro.name) + detail::heapBytes(macro.targets) +
                     detail::heapBytes(macro.changes);
        }
        for (const RigSnapshot& snapshot : rig.snapshots) {
            bytes += detail::heapBytes(snapshot.name) + detail::heapBytes(snapshot.values) +
                     detail::heapBytes(snapshot.macros) + detail::heapBytes(snapshot.switches);
        }
    }
    return bytes + detail::heapBytes(track.mixChanges()) + detail::heapBytes(track.effects()) +
           detail::sharedBytes(track.measureLayouts());
}

bool mixChangeBefore(const MixChange& a, const MixChange& b) noexcept {
    if (a.measure != b.measure) {
        return a.measure < b.measure;
    }
    if (a.offset != b.offset) {
        return a.offset < b.offset;
    }
    return a.parameter < b.parameter;
}

Track::Track(std::string name, Instrument instrument, std::vector<Staff> staves)
    : name_(std::move(name)), instrument_(std::move(instrument)), staves_(std::move(staves)) {
    if (staves_.empty()) {
        throw std::invalid_argument("Track: needs at least one staff");
    }
}

Track Track::fromPreset(const InstrumentPreset& preset) {
    std::optional<Tuning> tuning;
    if (!preset.tuningPreset.empty()) {
        tuning = Tuning::preset(preset.tuningPreset);
        if (!tuning) {
            throw std::logic_error("Track: instrument preset names an unknown tuning");
        }
    }
    std::vector<Staff> staves;
    for (int i = 0; i < preset.staffCount; ++i) {
        staves.emplace_back(preset.clefs.at(static_cast<std::size_t>(i)), tuning);
    }
    return Track(std::string(preset.name),
                 Instrument{.name = std::string(preset.name),
                            .kind = preset.kind,
                            .midiProgram = preset.midiProgram,
                            .writtenOffset = preset.writtenOffset},
                 std::move(staves));
}

Staff& Track::staff(std::size_t index) {
    return checkedAt(staves_, index, "Track: no such staff");
}

const Staff& Track::staff(std::size_t index) const {
    return checkedAt(staves_, index, "Track: no such staff");
}

// ---- Song -----------------------------------------------------------------

std::size_t Song::insertTrack(std::size_t at, Track track) {
    if (at > tracks_.size()) {
        throw std::out_of_range("Song: track index past the end");
    }
    for (auto& staff : track.staves_) {
        if (staff.measures_.empty()) {
            // One empty measure for all: each gets its own once it changes.
            staff.measures_.assign(headers_.size(), SharedValue<Measure>{});
        } else if (staff.measures_.size() != headers_.size()) {
            throw std::invalid_argument("Song: track has a different number of measures");
        }
    }
    if (track.layouts_ && track.layouts_->size() != headers_.size()) {
        throw std::invalid_argument("Song: track has a different number of measure layouts");
    }
    if (!track.mixChanges_.empty() && track.mixChanges_.back().measure >= headers_.size()) {
        throw std::invalid_argument("Song: track has mix changes past the last measure");
    }
    if (!track.rigChanges_.empty() && track.rigChanges_.back().measure >= headers_.size()) {
        throw std::invalid_argument("Song: track has rig changes past the last measure");
    }
    for (const Effect& effect : track.effects_) {
        if (!effect.changes.empty() && effect.changes.back().measure >= headers_.size()) {
            throw std::invalid_argument("Song: track has effect changes past the last measure");
        }
    }
    forEachRigLane(track.rigs_, [&](const std::vector<EffectChange>& list) {
        if (!list.empty() && list.back().measure >= headers_.size()) {
            throw std::invalid_argument("Song: track has rig changes past the last measure");
        }
    });
    if (!track.colour_) {
        track.colour_ = nextTrackColour(*this);
    }
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(at), std::move(track));
    return at;
}

Track Song::takeTrack(std::size_t index) {
    Track taken = std::move(checkedAt(tracks_, index, "Song: no such track"));
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(index));
    return taken;
}

Colour Track::colour() const noexcept {
    return colour_.value_or(trackColours().front());
}

void Track::setMidiProgram(int program) {
    if (!isMidi(program)) {
        throw std::invalid_argument("Track: a General MIDI program is from 0 to 127");
    }
    if (instrument_.kind == InstrumentKind::Percussion) {
        throw std::invalid_argument("Track: a drum track plays the kit, not a program");
    }
    instrument_.midiProgram = program;
}

void Track::setMix(const TrackMix& mix) {
    checkMix(mix);
    mix_ = mix;
}

void Track::setSends(const TrackSends& sends) {
    checkSends(sends);
    sends_ = sends;
}

bool Song::audible(std::size_t index) const {
    return track(index).mix().audible(
        std::ranges::any_of(tracks_, [](const Track& other) { return other.mix().solo; }));
}

void Song::setMixChanges(std::size_t index, std::vector<MixChange> changes) {
    swapMixChanges(index, changes);
}

const std::vector<Effect>& Song::effects(ChainPlace place) const {
    if (place.track) {
        return track(*place.track).effects_;
    }
    return busEffects_.at(static_cast<std::size_t>(place.bus));
}

std::vector<Effect>& Song::chainAt(ChainPlace place) {
    if (place.track) {
        return track(*place.track).effects_;
    }
    return busEffects_.at(static_cast<std::size_t>(place.bus));
}

void Song::setEffects(ChainPlace place, std::vector<Effect> effects) {
    swapEffects(place, effects);
}

void Song::swapEffects(ChainPlace place, std::vector<Effect>& effects) {
    std::vector<Effect>& chain = chainAt(place);
    checkEffects(effects);
    for (const Effect& effect : effects) {
        if (onlyInRig(effect.kind)) {
            throw std::invalid_argument(std::format("{} {} sits only in a rig, not in a chain",
                                                    articleFor(nameOf(effect.kind)),
                                                    nameOf(effect.kind)));
        }
    }
    // Their changes in measures the song has (ADR-0342), as mix changes.
    for (const Effect& effect : effects) {
        for (const EffectChange& change : effect.changes) {
            if (change.measure >= headers_.size()) {
                throw std::invalid_argument(
                    std::format("Song: no measure {} for an effect's change", change.measure + 1));
            }
            if (change.offset < Fraction(0) ||
                change.offset >= headers_[change.measure].timeSignature.measureLength()) {
                throw std::invalid_argument(
                    std::format("Song: an effect's change outside measure {}", change.measure + 1));
            }
        }
    }
    // Each effect not numbered yet takes the next identifier (ADR-0415).
    for (Effect& effect : effects) {
        if (effect.id == 0) {
            effect.id = nextEffectId(effects);
        }
    }
    chain.swap(effects);
}

void Song::setRigs(std::size_t index, std::vector<Rig> rigs) {
    swapRigs(index, rigs);
}

void Song::swapRigs(std::size_t index, std::vector<Rig>& rigs) {
    Track& target = track(index);
    checkRigs(rigs);
    for (const RigChange& change : target.rigChanges_) {
        const Rig* rig = findRig(rigs, change.rig);
        if (rig == nullptr) {
            throw std::invalid_argument(
                std::format("Song: a rig change in measure {} names rig {}, which would go",
                            change.measure + 1, change.rig));
        }
        if (change.snapshot && rig->snapshot(*change.snapshot) == nullptr) {
            throw std::invalid_argument(std::format(
                "Song: a rig change in measure {} names snapshot {} of rig {}, which would go",
                change.measure + 1, static_cast<int>(*change.snapshot), change.rig));
        }
    }
    // Their changes during the song in measures the song has (ADR-0342).
    forEachRigLane(rigs, [&](const std::vector<EffectChange>& list) {
        for (const EffectChange& change : list) {
            if (change.measure >= headers_.size()) {
                throw std::invalid_argument(
                    std::format("Song: no measure {} for a rig's change", change.measure + 1));
            }
            if (change.offset < Fraction(0) ||
                change.offset >= headers_[change.measure].timeSignature.measureLength()) {
                throw std::invalid_argument(
                    std::format("Song: a rig's change outside measure {}", change.measure + 1));
            }
        }
    });
    for (Rig& rig : rigs) {
        for (RigBlock& block : rig.blocks) {
            block.circuit = block.effect.kind == EffectKind::Amp
                                ? std::optional(ampCircuit(rig, block))
                                : std::nullopt;
        }
    }
    target.rigs_.swap(rigs);
}

void Song::setRigChanges(std::size_t index, std::vector<RigChange> changes) {
    swapRigChanges(index, changes);
}

void Song::swapRigChanges(std::size_t index, std::vector<RigChange>& changes) {
    Track& target = track(index);
    std::ranges::sort(changes, rigChangeBefore);
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const RigChange& change = changes[i];
        if (change.measure >= headers_.size()) {
            throw std::invalid_argument(
                std::format("Song: no measure {} for a rig change", change.measure + 1));
        }
        if (change.offset < Fraction(0) ||
            change.offset >= headers_[change.measure].timeSignature.measureLength()) {
            throw std::invalid_argument(
                std::format("Song: a rig change outside measure {}", change.measure + 1));
        }
        const Rig* rig = findRig(target.rigs_, change.rig);
        if (rig == nullptr) {
            throw std::invalid_argument(std::format(
                "Song: no rig {} for a rig change in measure {}", change.rig, change.measure + 1));
        }
        if (change.snapshot && *change.snapshot >= kMaxSnapshots) {
            throw std::invalid_argument(
                std::format("Song: a rig has snapshot slots 0 to {}", kMaxSnapshots - 1));
        }
        if (change.snapshot && rig->snapshot(*change.snapshot) == nullptr) {
            throw std::invalid_argument(
                std::format("Song: rig {} has no snapshot {} for the change in measure {}",
                            change.rig, static_cast<int>(*change.snapshot), change.measure + 1));
        }
        if (i > 0 && !rigChangeBefore(changes[i - 1], change)) {
            throw std::invalid_argument(std::format(
                "Song: two rig changes at one place in measure {}", change.measure + 1));
        }
    }
    target.rigChanges_.swap(changes);
}

void Song::swapMixChanges(std::size_t index, std::vector<MixChange>& changes) {
    Track& target = track(index);
    std::ranges::sort(changes, mixChangeBefore);
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const MixChange& change = changes[i];
        if (change.measure >= headers_.size()) {
            throw std::invalid_argument(
                std::format("Song: no measure {} for a mix change", change.measure + 1));
        }
        if (change.offset < Fraction(0) ||
            change.offset >= headers_[change.measure].timeSignature.measureLength()) {
            throw std::invalid_argument(
                std::format("Song: a mix change outside measure {}", change.measure + 1));
        }
        const MixParameterFacts& row = mixParameterFacts(change.parameter);
        if (!row.accepts(change.value) || (change.gradual && !row.mayBeGradual)) {
            throw std::invalid_argument(
                row.role == MixRole::Sound
                    ? std::format("Song: a program change is a General MIDI program from {} to "
                                  "{}, at once",
                                  row.low, row.high)
                    : std::format("Song: {} must be from {} to {}", nameOf(change.parameter),
                                  row.low, row.high));
        }
        if (row.role == MixRole::Sound && target.instrument().kind == InstrumentKind::Percussion) {
            throw std::invalid_argument("Song: a drum track plays the kit, not a program");
        }
        if (i > 0 && !mixChangeBefore(changes[i - 1], change)) {
            throw std::invalid_argument(
                std::format("Song: two {} changes at one place in measure {}",
                            nameOf(change.parameter), change.measure + 1));
        }
    }
    target.mixChanges_.swap(changes);
}

Track& Song::track(std::size_t index) {
    return checkedAt(tracks_, index, "Song: no such track");
}

const Track& Song::track(std::size_t index) const {
    return checkedAt(tracks_, index, "Song: no such track");
}

std::uint8_t Song::endingsAt(std::size_t at) const noexcept {
    if (at == 0 || at >= headers_.size() || headers_[at].repeatStart) {
        return 0;
    }
    const MeasureHeader& before = headers_[at - 1];
    const std::uint8_t after = headers_[at].alternateEndings;
    return before.repeatEnd() || before.alternateEndings == after ? after : std::uint8_t{0};
}

void Song::insertMeasures(std::size_t at, std::size_t count) {
    const std::size_t oldSize = headers_.size();
    if (at > oldSize) {
        throw std::out_of_range("Song: insert position past the end");
    }
    if (count == 0) {
        return;
    }
    if (count > headers_.max_size() - oldSize) {
        throw std::length_error("Song: too many measures");
    }
    const std::size_t size = oldSize + count;
    const auto offset = static_cast<std::ptrdiff_t>(at);
    MeasureHeader header = headers_.empty() ? MeasureHeader{}
                           : at > 0         ? headers_[at - 1].continuation()
                                            : headers_.front().continuation();
    header.alternateEndings = endingsAt(at);
    const SharedValue<Measure> empty;
    // Prepare layouts and new header values before changing any measure count.
    MeasureLayouts songLayout = withInserted(layouts_, at, count);
    std::vector<std::pair<MeasureLayouts*, MeasureLayouts>> trackLayouts;
    for (auto& track : tracks_) {
        if (track.layouts_) {
            trackLayouts.emplace_back(&track.layouts_, withInserted(track.layouts_, at, count));
        }
    }
    std::vector<MeasureHeader> inserted;
    if (at != oldSize) {
        inserted.resize(count, header);
    }
    std::size_t insertedStaves = 0;
    try {
        for (auto& track : tracks_) {
            for (auto& staff : track.staves_) {
                staff.measures_.insert(staff.measures_.begin() + offset, count, empty);
                ++insertedStaves;
            }
        }
        if (at == oldSize) {
            headers_.resize(size, header);
        } else {
            // Once resize succeeds, move assignment can open the gap without allocating.
            headers_.resize(size);
            std::move_backward(headers_.begin() + offset,
                               headers_.begin() + static_cast<std::ptrdiff_t>(oldSize),
                               headers_.end());
            std::move(inserted.begin(), inserted.end(), headers_.begin() + offset);
        }
    } catch (...) {
        // Each staff insertion has the strong guarantee. Rolling back the
        // earlier ones only moves shared handles and cannot allocate.
        for (auto& track : tracks_) {
            for (auto& staff : track.staves_) {
                if (insertedStaves == 0) {
                    throw;
                }
                const auto first = staff.measures_.begin() + offset;
                staff.measures_.erase(first, first + static_cast<std::ptrdiff_t>(count));
                --insertedStaves;
            }
        }
        throw;
    }
    for (auto& track : tracks_) {
        // Mix changes move with their measures (ADR-0191), as do its
        // effects' changes (ADR-0342).
        moveForInsertedMeasures(track.mixChanges_, at, count);
        moveForInsertedMeasures(track.rigChanges_, at, count);
    }
    forEachEffectLane(
        *this, [&](std::vector<EffectChange>& list) { moveForInsertedMeasures(list, at, count); });
    for (auto& [target, layout] : trackLayouts) {
        *target = std::move(layout);
    }
    layouts_ = std::move(songLayout);
    for (NamedLoop& loop : loops_) {
        loop.first += loop.first >= at ? count : 0;
        loop.last += loop.last >= at ? count : 0;
    }
    if (recording_) {
        for (RecordingSyncAnchor& point : recording_->syncPoints) {
            if (point.measure >= at) {
                point.measure += count;
            }
        }
    }
}

std::size_t RemovedMeasures::heldBytes() const noexcept {
    std::size_t bytes = headers_.size() * sizeof(MeasureHeader);
    for (const SharedValue<Measure>& measure : measures_) {
        bytes += approximateBytes(measure.get());
    }
    for (const MeasureLayouts& layouts : layouts_) {
        bytes += detail::sharedBytes(layouts);
    }
    for (const std::vector<MixChange>& changes : mixChanges_) {
        bytes += detail::heapBytes(changes);
    }
    for (const std::vector<RigChange>& changes : rigChanges_) {
        bytes += detail::heapBytes(changes);
    }
    for (const std::vector<EffectChange>& changes : effectChanges_) {
        bytes += detail::heapBytes(changes);
    }
    bytes += detail::heapBytes(loops_);
    if (recording_) {
        bytes += detail::heapBytes(recording_->path) + detail::heapBytes(recording_->syncPoints);
    }
    for (const Carried& kept : carried_) {
        if (kept.measure) {
            bytes += approximateBytes(kept.measure->get());
        }
    }
    return bytes;
}

void Song::removeMeasures(std::size_t at, std::size_t count) {
    removeMeasuresImpl(at, count, nullptr);
}

RemovedMeasures Song::takeMeasures(std::size_t at, std::size_t count) {
    RemovedMeasures taken;
    removeMeasuresImpl(at, count, &taken);
    return taken;
}

void Song::removeMeasuresImpl(std::size_t at, std::size_t count, RemovedMeasures* taken) {
    if (at > headers_.size() || count > headers_.size() - at) {
        throw std::out_of_range("Song: measure range outside the song");
    }
    if (count == 0) {
        if (taken != nullptr) {
            *taken = {};
        }
        return;
    }
    const std::size_t end = at + count;
    struct AfterGap {
        std::size_t track = 0;
        std::size_t staff = 0;
        Staff* staffPtr = nullptr;
        std::optional<Tuning> initial{};
        std::optional<SharedValue<Measure>> measure{};
        std::optional<Tuning> priorInitial{};
        std::optional<SharedValue<Measure>> priorMeasure{};
    };
    MeasureLayouts songLayout = withRemoved(layouts_, at, count);
    std::vector<std::pair<MeasureLayouts*, MeasureLayouts>> trackLayouts;
    std::vector<AfterGap> carried;
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        Track& track = tracks_[t];
        if (track.layouts_) {
            trackLayouts.emplace_back(&track.layouts_, withRemoved(track.layouts_, at, count));
        }
        for (std::size_t s = 0; s < track.staves_.size(); ++s) {
            Staff& staff = track.staves_[s];
            if (!staff.tuning_ || end == headers_.size()) {
                continue;
            }
            const auto& explicitTuning = staff.measures_[end].get().tuning;
            if (at == 0) {
                const Tuning& initial = *staff.tuningAt(end);
                if (explicitTuning || initial != *staff.tuning_) {
                    std::optional<SharedValue<Measure>> measure;
                    std::optional<SharedValue<Measure>> priorMeasure;
                    if (explicitTuning) {
                        priorMeasure = staff.measures_[end];
                        measure = *priorMeasure;
                        measure->edit().tuning.reset();
                    }
                    carried.push_back({.track = t,
                                       .staff = s,
                                       .staffPtr = &staff,
                                       .initial = initial,
                                       .measure = std::move(measure),
                                       .priorInitial = staff.tuning_,
                                       .priorMeasure = std::move(priorMeasure)});
                }
            } else if (!explicitTuning) {
                for (std::size_t m = end; m-- > at;) {
                    const auto& tuning = staff.measures_[m].get().tuning;
                    if (!tuning) {
                        continue;
                    }
                    if (*tuning != *staff.tuningAt(at - 1)) {
                        SharedValue<Measure> priorMeasure = staff.measures_[end];
                        SharedValue<Measure> measure = priorMeasure;
                        measure.edit().tuning = tuning;
                        carried.push_back({.track = t,
                                           .staff = s,
                                           .staffPtr = &staff,
                                           .measure = std::move(measure),
                                           .priorMeasure = std::move(priorMeasure)});
                    }
                    break;
                }
            }
        }
    }
    // The clef in force after the gap stays, as its tuning does (ADR-0087).
    for (std::size_t t = 0; end < headers_.size() && t < tracks_.size(); ++t) {
        for (std::size_t s = 0; s < tracks_[t].staves_.size(); ++s) {
            Staff& staff = tracks_[t].staves_[s];
            const Clef clef = staff.clefAt(end);
            if (staff.measures_[end].get().clef ||
                clef == (at > 0 ? staff.clefAt(at - 1) : staff.clef_)) {
                continue;
            }
            auto kept = std::ranges::find(carried, &staff, &AfterGap::staffPtr);
            if (kept == carried.end()) {
                kept = carried.insert(kept, AfterGap{.track = t, .staff = s, .staffPtr = &staff});
            }
            if (!kept->measure) {
                kept->measure = kept->priorMeasure = staff.measures_[end];
            }
            kept->measure->edit().clef = clef;
        }
    }
    RemovedMeasures snapshot;
    if (taken != nullptr) {
        std::size_t staves = 0;
        for (const Track& track : tracks_) {
            staves += track.staves_.size();
        }
        snapshot.headers_.resize(count);
        snapshot.measures_.reserve(staves * count);
        snapshot.layouts_.reserve(tracks_.size() + 1);
        snapshot.mixChanges_.reserve(tracks_.size());
        snapshot.rigChanges_.reserve(tracks_.size());
        snapshot.layouts_.push_back(layouts_);
        for (const Track& track : tracks_) {
            snapshot.layouts_.push_back(track.layouts_);
            snapshot.mixChanges_.push_back(track.mixChanges_);
            snapshot.rigChanges_.push_back(track.rigChanges_);
        }
        // The effects' changes only when one has any: most songs have none.
        std::size_t effects = 0;
        bool changing = false;
        forEachEffectLane(*this, [&](const std::vector<EffectChange>& list) {
            ++effects;
            changing = changing || !list.empty();
        });
        if (changing) {
            snapshot.effectChanges_.reserve(effects);
            forEachEffectLane(*this, [&](const std::vector<EffectChange>& list) {
                snapshot.effectChanges_.push_back(list);
            });
        }
        snapshot.loops_ = loops_;
        snapshot.recording_ = recording_;
        for (const Track& track : tracks_) {
            for (const Staff& staff : track.staves_) {
                for (std::size_t m = at; m < end; ++m) {
                    snapshot.measures_.push_back(staff.sharedMeasure(m));
                }
            }
        }
        snapshot.carried_.reserve(carried.size());
        for (auto& kept : carried) {
            snapshot.carried_.push_back({.track = kept.track,
                                         .staff = kept.staff,
                                         .measure = std::move(kept.priorMeasure),
                                         .initial = std::move(kept.priorInitial)});
        }
    }
    // From here on, only move, erase and update the prepared values.
    for (auto& kept : carried) {
        if (kept.initial) {
            kept.staffPtr->tuning_ = *kept.initial;
        }
        if (kept.measure) {
            kept.staffPtr->measures_[end] = std::move(*kept.measure);
        }
    }
    const auto first = static_cast<std::ptrdiff_t>(at);
    const auto last = static_cast<std::ptrdiff_t>(end);
    if (taken != nullptr) {
        std::move(headers_.begin() + first, headers_.begin() + last, snapshot.headers_.begin());
    }
    headers_.erase(headers_.begin() + first, headers_.begin() + last);
    for (auto& track : tracks_) {
        for (auto& staff : track.staves_) {
            staff.measures_.erase(staff.measures_.begin() + first, staff.measures_.begin() + last);
        }
        // Those in the measures removed go with them (ADR-0191, ADR-0342).
        moveForRemovedMeasures(track.mixChanges_, at, end);
        moveForRemovedMeasures(track.rigChanges_, at, end);
    }
    forEachEffectLane(
        *this, [&](std::vector<EffectChange>& list) { moveForRemovedMeasures(list, at, end); });
    for (auto& [target, layout] : trackLayouts) {
        *target = std::move(layout);
    }
    layouts_ = std::move(songLayout);
    // A loop keeps what is left of it: its measures before the gap, then
    // those after it; with none left it goes.
    std::erase_if(loops_,
                  [&](const NamedLoop& loop) { return loop.first >= at && loop.last < end; });
    for (NamedLoop& loop : loops_) {
        if (loop.last < at) {
            continue;
        }
        loop.first = loop.first < at ? loop.first : std::max(loop.first, end) - count;
        loop.last = loop.last >= end ? loop.last - count : at - 1;
    }
    std::ranges::sort(loops_, loopBefore);
    if (recording_) {
        std::erase_if(recording_->syncPoints, [&](const RecordingSyncAnchor& point) {
            return point.measure >= at && point.measure < end;
        });
        for (RecordingSyncAnchor& point : recording_->syncPoints) {
            if (point.measure >= end) {
                point.measure -= count;
            }
        }
    }
    if (taken != nullptr) {
        *taken = std::move(snapshot);
    }
}

void Song::restoreMeasures(std::size_t at, RemovedMeasures&& removed) {
    const std::size_t oldSize = headers_.size();
    if (at > oldSize) {
        throw std::out_of_range("Song: restore position past the end");
    }
    const std::size_t count = removed.count();
    if (count == 0) {
        removed = {};
        return;
    }
    if (count > headers_.max_size() - oldSize) {
        throw std::length_error("Song: too many measures");
    }
    std::size_t staves = 0;
    for (const Track& track : tracks_) {
        staves += track.staves_.size();
    }
    std::size_t effects = 0;
    forEachEffectLane(*this, [&](const std::vector<EffectChange>&) { ++effects; });
    if (removed.layouts_.size() != tracks_.size() + 1 ||
        removed.mixChanges_.size() != tracks_.size() ||
        removed.rigChanges_.size() != tracks_.size() ||
        removed.measures_.size() != staves * count ||
        (!removed.effectChanges_.empty() && removed.effectChanges_.size() != effects)) {
        throw std::invalid_argument("Song: removed measures do not match the song");
    }
    for (const RemovedMeasures::Carried& kept : removed.carried_) {
        if (kept.track >= tracks_.size() || kept.staff >= tracks_[kept.track].staves_.size() ||
            (kept.measure && at == oldSize)) {
            throw std::invalid_argument("Song: removed measures do not match the song");
        }
    }
    const std::size_t size = oldSize + count;
    const auto offset = static_cast<std::ptrdiff_t>(at);
    const SharedValue<Measure> empty;
    std::size_t insertedStaves = 0;
    try {
        for (auto& track : tracks_) {
            for (auto& staff : track.staves_) {
                staff.measures_.insert(staff.measures_.begin() + offset, count, empty);
                ++insertedStaves;
            }
        }
        headers_.resize(size);
    } catch (...) {
        for (auto& track : tracks_) {
            for (auto& staff : track.staves_) {
                if (insertedStaves == 0) {
                    throw;
                }
                const auto first = staff.measures_.begin() + offset;
                staff.measures_.erase(first, first + static_cast<std::ptrdiff_t>(count));
                --insertedStaves;
            }
        }
        throw;
    }
    // All allocations succeeded; move the snapshot back without allocating.
    if (at != oldSize) {
        std::move_backward(headers_.begin() + offset,
                           headers_.begin() + static_cast<std::ptrdiff_t>(oldSize), headers_.end());
    }
    std::move(removed.headers_.begin(), removed.headers_.end(), headers_.begin() + offset);
    auto next = removed.measures_.begin();
    for (auto& track : tracks_) {
        for (auto& staff : track.staves_) {
            for (std::size_t m = at; m < at + count; ++m) {
                staff.measures_[m] = std::move(*next++);
            }
        }
    }
    layouts_ = std::move(removed.layouts_[0]);
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        tracks_[t].layouts_ = std::move(removed.layouts_[t + 1]);
        tracks_[t].mixChanges_ = std::move(removed.mixChanges_[t]);
        tracks_[t].rigChanges_ = std::move(removed.rigChanges_[t]);
    }
    if (!removed.effectChanges_.empty()) {
        auto kept = removed.effectChanges_.begin();
        forEachEffectLane(*this,
                          [&](std::vector<EffectChange>& list) { list = std::move(*kept++); });
    }
    loops_ = std::move(removed.loops_);
    recording_ = std::move(removed.recording_);
    for (RemovedMeasures::Carried& kept : removed.carried_) {
        Staff& staff = tracks_[kept.track].staves_[kept.staff];
        if (kept.initial) {
            staff.tuning_ = std::move(kept.initial);
        }
        if (kept.measure) {
            staff.measures_[at + count] = std::move(*kept.measure);
        }
    }
    removed = {};
}

void Song::setLoops(std::vector<NamedLoop> loops) {
    for (const NamedLoop& loop : loops) {
        if (loop.name.empty()) {
            throw std::invalid_argument("Song: a loop needs a name");
        }
        if (loop.first > loop.last || loop.last >= headers_.size()) {
            throw std::invalid_argument(
                std::format("Song: loop \"{}\" is not measures inside the song", loop.name));
        }
    }
    std::ranges::sort(loops, loopBefore);
    // Read from the end: of several repeated names, the error names the first.
    std::unordered_set<std::string_view> names;
    const NamedLoop* twice = nullptr;
    for (const NamedLoop& loop : loops | std::views::reverse) {
        if (!names.insert(loop.name).second) {
            twice = &loop;
        }
    }
    if (twice != nullptr) {
        throw std::invalid_argument(std::format("Song: two loops are named \"{}\"", twice->name));
    }
    loops_ = std::move(loops);
}

void checkRecordingAttachment(const RecordingAttachment& recording, std::size_t measureCount) {
    if (recording.path.empty()) {
        throw std::invalid_argument("Song: recording path must not be empty");
    }
    if (!std::isfinite(recording.volume) || recording.volume < kMinRecordingVolume ||
        recording.volume > kMaxRecordingVolume) {
        throw std::invalid_argument(
            std::format("Song: recording volume must be from {} to {}, not {}", kMinRecordingVolume,
                        kMaxRecordingVolume, recording.volume));
    }
    if (!std::isfinite(recording.referenceA4Hz) ||
        recording.referenceA4Hz < kMinRecordingReferenceA4Hz ||
        recording.referenceA4Hz > kMaxRecordingReferenceA4Hz) {
        throw std::invalid_argument(std::format(
            "Song: recording reference A4 must be from {} to {} Hz, not {}",
            kMinRecordingReferenceA4Hz, kMaxRecordingReferenceA4Hz, recording.referenceA4Hz));
    }
    for (std::size_t i = 0; i < recording.syncPoints.size(); ++i) {
        const RecordingSyncAnchor& point = recording.syncPoints[i];
        if (point.measure > measureCount ||
            (point.measure == measureCount && point.position > 0.0)) {
            throw std::invalid_argument(std::format(
                "Song: recording sync point measure {} is past the song", point.measure));
        }
        if (!(point.position >= 0.0 && point.position < 1.0)) {
            throw std::invalid_argument(
                "Song: recording sync point position must be from 0 to under 1");
        }
        if (!std::isfinite(point.recordingSeconds) || point.recordingSeconds < 0.0) {
            throw std::invalid_argument(
                "Song: recording sync point timestamp must be finite and non-negative");
        }
        if (!recording.followsPlayOrder && point.occurrence != 0) {
            throw std::invalid_argument("Song: recording sync point names an occurrence, but the "
                                        "recording does not follow the play order");
        }
        if (i > 0) {
            const RecordingSyncAnchor& prev = recording.syncPoints[i - 1];
            if (!anchoredBefore(prev, point) ||
                (!recording.followsPlayOrder && point.recordingSeconds <= prev.recordingSeconds)) {
                throw std::invalid_argument("Song: recording sync points must have strictly "
                                            "increasing places in the score and timestamps");
            }
        }
    }
}

void Song::swapRecording(std::optional<RecordingAttachment>& recording) {
    if (recording) {
        checkRecordingAttachment(*recording, headers_.size());
        normaliseRecordingZeros(*recording);
    }
    std::swap(recording_, recording);
}

void Song::setRecording(std::optional<RecordingAttachment> recording) {
    swapRecording(recording);
}

void checkRepeatTimes(int times) {
    constexpr int kMaxTimes = std::numeric_limits<decltype(MeasureHeader::repeatTimes)>::max();
    if (times < 2 || times > kMaxTimes) {
        throw std::invalid_argument(
            std::format("a section plays 2 to {} times, not {}", kMaxTimes, times));
    }
}

std::uint8_t endingBit(int time) {
    if (time < 1 || time > MeasureHeader::kMaxEnding) {
        throw std::invalid_argument(
            std::format("times through are 1 to {}, not {}", MeasureHeader::kMaxEnding, time));
    }
    return static_cast<std::uint8_t>(1U << static_cast<unsigned>(time - 1));
}

MeasureHeader& Song::measureHeader(std::size_t index) {
    return checkedAt(headers_, index, "Song: no such measure");
}

const MeasureHeader& Song::measureHeader(std::size_t index) const {
    return checkedAt(headers_, index, "Song: no such measure");
}

// ---- Layout adjustments -----------------------------------------------------

void checkLayoutSettings(const LayoutSettings& settings) {
    // Each check is written so that NaN fails too.
    const auto within = [](double value, double min, double max, const char* what) {
        if (!(value >= min && value <= max)) {
            throw std::invalid_argument(std::format(
                "layout settings: {} must be from {} to {}, not {}", what, min, max, value));
        }
    };
    using S = LayoutSettings;
    within(settings.paperWidth, S::kMinPaper, S::kMaxPaper, "the paper width");
    within(settings.paperHeight, S::kMinPaper, S::kMaxPaper, "the paper height");
    within(settings.staffSpace, S::kMinStaffSpace, S::kMaxStaffSpace, "the staff space");
    within(settings.margin, 0.0, std::min(settings.paperWidth, settings.paperHeight) / 3,
           "the margin");
    within(settings.density, S::kMinDensity, S::kMaxDensity, "the density");
    within(settings.staffDistance, 0.0, S::kMaxDistance, "the staff distance");
    within(settings.staffInkGap, 0.0, S::kMaxDistance, "the staff ink gap");
    within(settings.systemDistance, 0.0, S::kMaxDistance, "the system distance");
    within(settings.systemInkGap, 0.0, S::kMaxDistance, "the system ink gap");
    within(settings.lastSystemFill, 0.0, 1.0, "the last system's fill");
}

void Song::setLayoutSettings(const LayoutSettings& settings) {
    checkLayoutSettings(settings);
    settings_ = settings;
}

MeasureLayouts& Song::layoutsOf(LayoutScope scope) {
    return scope.track ? checkedAt(tracks_, *scope.track, "Song: no such track").layouts_
                       : layouts_;
}

const MeasureLayouts& Song::measureLayouts(LayoutScope scope) const {
    return scope.track ? checkedAt(tracks_, *scope.track, "Song: no such track").layouts_
                       : layouts_;
}

MeasureLayout Song::measureLayout(LayoutScope scope, std::size_t measure) const {
    const MeasureLayouts& layouts = measureLayouts(scope);
    checkedAt(headers_, measure, "Song: no such measure");
    return layouts ? (*layouts)[measure] : MeasureLayout{};
}

void Song::setMeasureLayouts(LayoutScope scope, MeasureLayouts layouts) {
    MeasureLayouts& held = layoutsOf(scope);
    if (layouts && layouts->size() != headers_.size()) {
        throw std::invalid_argument("Song: measure layouts are one per measure");
    }
    if (layouts && std::ranges::all_of(*layouts, &MeasureLayout::isDefault)) {
        layouts.reset();
    }
    held = std::move(layouts);
}

// ---- Timeline ---------------------------------------------------------------

void Song::checkPosition(std::size_t measure, const Fraction& offset) const {
    const bool inside = measure < headers_.size() && offset >= Fraction(0) &&
                        offset <= headers_[measure].timeSignature.measureLength();
    const bool atEnd = measure == headers_.size() && offset.isZero();
    if (!inside && !atEnd) {
        throw std::out_of_range("Song: position outside the song");
    }
}

Fraction Song::measureStart(std::size_t measure) const {
    if (measure > headers_.size()) {
        throw std::out_of_range("Song: no such measure");
    }
    Fraction start;
    for (std::size_t m = 0; m < measure; ++m) {
        start += headers_[m].timeSignature.measureLength();
    }
    return start;
}

namespace {

// The highest time through that each measure's run of alternate endings plays:
// the one a run plays after a jump. 0 for a measure played every time.
std::vector<int> lastEndings(const std::vector<MeasureHeader>& headers) {
    std::vector<int> last(headers.size(), 0);
    std::size_t m = 0;
    while (m < headers.size()) {
        if (headers[m].alternateEndings == 0) {
            ++m;
            continue;
        }
        const std::size_t first = m;
        unsigned endings = 0;
        for (; m < headers.size() && headers[m].alternateEndings != 0; ++m) {
            endings |= headers[m].alternateEndings;
        }
        const int highest = static_cast<int>(std::bit_width(endings));
        std::fill(last.begin() + static_cast<std::ptrdiff_t>(first),
                  last.begin() + static_cast<std::ptrdiff_t>(m), highest);
    }
    return last;
}

// The measure a jump from `from` goes to, or nullopt when its sign is missing.
std::optional<std::size_t> jumpTarget(const std::vector<MeasureHeader>& headers, std::size_t from,
                                      JumpTo to) {
    if (to == JumpTo::Start) {
        return 0;
    }
    for (std::size_t m = from + 1; m-- > 0;) {
        if (to == JumpTo::Segno ? headers[m].segno : headers[m].segnoSegno) {
            return m;
        }
    }
    return std::nullopt;
}

// The first coda (or double coda) sign after `from`, or nullopt.
std::optional<std::size_t> codaAfter(const std::vector<MeasureHeader>& headers, std::size_t from,
                                     bool doubleCoda) {
    for (std::size_t m = from + 1; m < headers.size(); ++m) {
        if (doubleCoda ? headers[m].doubleCoda : headers[m].coda) {
            return m;
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<std::size_t> Song::playOrder() const {
    const std::size_t count = headers_.size();
    const std::size_t limit = count * 256; // a guard: valid repeats stay far below it
    std::vector<std::size_t> order;
    order.reserve(count);
    std::size_t start = 0; // first measure of the section being repeated
    int time = 1;          // time through that section
    bool jumped = false;   // the current measure was reached by repeating
    // Once a jump was taken: what ends the music, and the endings played.
    std::optional<JumpThen> after;
    std::vector<int> lastEnding;
    std::vector<bool> taken(count, false);
    std::size_t measure = 0;
    while (measure < count && order.size() < limit) {
        const MeasureHeader& header = headers_[measure];
        if (header.repeatStart && !jumped) {
            start = measure;
            time = 1;
        }
        jumped = false;
        const bool played = header.playedOnTime(after ? lastEnding[measure] : time);
        if (played) {
            order.push_back(measure);
            if (!after && header.repeatEnd() && time < header.repeatTimes) {
                ++time;
                measure = start;
                jumped = true;
                continue;
            }
            if (after == JumpThen::Fine && header.fine) {
                break;
            }
            if ((after == JumpThen::Coda && header.toCoda) ||
                (after == JumpThen::DoubleCoda && header.toDoubleCoda)) {
                if (const auto coda = codaAfter(headers_, measure, after == JumpThen::DoubleCoda)) {
                    after = JumpThen::End;
                    measure = *coda;
                    start = *coda;
                    continue;
                }
            }
            if (header.jump != JumpTo::None && !taken[measure]) {
                if (const auto target = jumpTarget(headers_, measure, header.jump)) {
                    taken[measure] = true;
                    if (!after) {
                        lastEnding = lastEndings(headers_);
                    }
                    after = header.jumpThen;
                    measure = *target;
                    start = *target;
                    continue;
                }
            }
        }
        // A new section starts after the last alternate ending, or after a
        // finished repeat that no alternate ending follows.
        const std::size_t next = measure + 1;
        const bool nextIsEnding = next < count && headers_[next].alternateEndings != 0;
        if (!nextIsEnding && (header.alternateEndings != 0 || (played && header.repeatEnd()))) {
            start = next;
            time = 1;
        }
        measure = next;
    }
    return order;
}

double Song::secondsAt(std::size_t measure, const Fraction& offset) const {
    checkPosition(measure, offset);
    const Fraction target =
        measureStart(measure) + (measure < measureCount()
                                     ? swung(headers_[measure].tripletFeel, offset,
                                             headers_[measure].timeSignature.measureLength())
                                     : offset);
    const auto written = [this](const Fraction& at) {
        return writtenSeconds(startTempo_, headers_, at.toDouble());
    };
    double seconds = written(target);
    // A hold before `target` adds stretch - 1 times the time of what it holds.
    Fraction start;
    for (std::size_t m = 0; m < measureCount() && start < target; ++m) {
        for (const FermataHold& hold : fermataHolds(m)) {
            const Fraction from = start + hold.start;
            if (from >= target) {
                break;
            }
            const Fraction to = std::min(start + hold.end, target);
            seconds += (hold.stretch - 1.0) * (written(to) - written(from));
        }
        start += headers_[m].timeSignature.measureLength();
    }
    return seconds;
}

namespace {

// The beats of `measure` under the pedal, each a piece of a span.
void addPedalPieces(const Measure& measure, std::vector<PedalSpan>& pieces) {
    const auto isPedalled = [](const Beat& beat) {
        return beat.effects.pedal != Pedal::None;
    };
    for (const Voice& voice : measure.voices) {
        // As Song::fermataHolds(): look for the last beat under it first.
        const auto last = std::find_if(voice.beats.rbegin(), voice.beats.rend(), isPedalled);
        Fraction at;
        for (auto beat = voice.beats.begin(); beat != last.base(); ++beat) {
            const Fraction length = beat->duration.length();
            if (isPedalled(*beat)) {
                pieces.push_back({.start = at,
                                  .end = at + length,
                                  .change = beat->effects.pedal == Pedal::Change});
            }
            at += length;
        }
    }
}

// The pieces joined where they overlap or meet, cut where a change starts.
std::vector<PedalSpan> joinPedalPieces(std::vector<PedalSpan>& pieces) {
    if (pieces.empty()) { // most measures: nothing to sort
        return {};
    }
    std::ranges::stable_sort(pieces, std::less<>{}, &PedalSpan::start);
    std::vector<PedalSpan> spans;
    for (const PedalSpan& piece : pieces) {
        if (spans.empty() || spans.back().end < piece.start) {
            spans.push_back(piece);
            continue;
        }
        PedalSpan& last = spans.back();
        if (piece.change && last.start < piece.start) {
            // Cut: what goes on past the change is a new span.
            const Fraction end = std::max(last.end, piece.end);
            last.end = piece.start;
            spans.push_back({.start = piece.start, .end = end, .change = true});
        } else {
            last.end = std::max(last.end, piece.end);
            last.change = last.change || piece.change;
        }
    }
    return spans;
}

} // namespace

std::vector<PedalSpan> pedalSpans(const Measure& measure) {
    std::vector<PedalSpan> pieces;
    addPedalPieces(measure, pieces);
    return joinPedalPieces(pieces);
}

std::vector<PedalSpan> Song::pedalSpans(std::size_t track, std::size_t measure) const {
    if (track >= trackCount() || measure >= measureCount()) {
        throw std::out_of_range("Song::pedalSpans: track or measure out of range");
    }
    std::vector<PedalSpan> pieces;
    const Track& part = tracks_[track];
    for (std::size_t s = 0; s < part.staffCount(); ++s) {
        // A measure repeat holds the pedal of the measure it repeats (ADR-0102).
        const Staff& staff = part.staff(s);
        addPedalPieces(staff.measure(repeatSource(*this, staff, measure)), pieces);
    }
    return joinPedalPieces(pieces);
}

std::vector<PedalSpan> Song::pedalSpans(std::size_t track, std::size_t measure,
                                        std::span<const std::vector<std::size_t>> sources) const {
    std::vector<PedalSpan> pieces;
    const Track& part = this->track(track);
    for (std::size_t s = 0; s < part.staffCount(); ++s) {
        addPedalPieces(part.staff(s).measure(sources[s].at(measure)), pieces);
    }
    return joinPedalPieces(pieces);
}

namespace {

// The marks of a measure of a track, `Mark{start, value}` for each beat whose
// `field` holds one: those of every staff and voice, by where they start.
template <typename Mark, typename Value>
std::vector<Mark> marksOf(const Song& song, std::size_t track, std::size_t measure,
                          Value BeatEffects::* field) {
    std::vector<Mark> marks;
    const Track& part = song.track(track);
    for (std::size_t s = 0; s < part.staffCount(); ++s) {
        const Staff& staff = part.staff(s);
        for (const Voice& voice : staff.measure(repeatSource(song, staff, measure)).voices) {
            Fraction at;
            for (const Beat& beat : voice.beats) {
                if (beat.effects.*field != Value::None) {
                    marks.push_back({at, beat.effects.*field});
                }
                at += beat.duration.length();
            }
        }
    }
    std::ranges::stable_sort(marks, [](const Mark& a, const Mark& b) { return a.start < b.start; });
    return marks;
}

} // namespace

std::vector<WahMark> Song::wahMarks(std::size_t track, std::size_t measure) const {
    if (track >= trackCount() || measure >= measureCount()) {
        throw std::out_of_range("Song::wahMarks: track or measure out of range");
    }
    return marksOf<WahMark>(*this, track, measure, &BeatEffects::wah);
}

std::vector<PizzicatoMark> Song::pizzicatoMarks(std::size_t track, std::size_t measure) const {
    if (track >= trackCount() || measure >= measureCount()) {
        throw std::out_of_range("Song::pizzicatoMarks: track or measure out of range");
    }
    return marksOf<PizzicatoMark>(*this, track, measure, &BeatEffects::pizzicato);
}

std::vector<FermataHold> Song::fermataHolds(std::size_t measure) const {
    if (measure >= measureCount()) {
        throw std::out_of_range("Song::fermataHolds: measure out of range");
    }
    const auto isHeld = [](const Beat& beat) {
        return beat.effects.fermata != Fermata::None;
    };
    const Fraction end = headers_[measure].timeSignature.measureLength();
    std::vector<FermataHold> held;
    for (const Track& track : tracks_) {
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (const Voice& voice : track.staff(s).measure(measure).voices) {
                // Most voices hold nothing: find that, and where the last hold
                // is, before summing lengths, which costs far more than a look.
                const auto lastHeld =
                    std::find_if(voice.beats.rbegin(), voice.beats.rend(), isHeld);
                Fraction at;
                for (auto beat = voice.beats.begin(); beat != lastHeld.base() && at < end; ++beat) {
                    const Fraction length = beat->duration.length();
                    if (isHeld(*beat)) {
                        held.push_back({.start = at,
                                        .end = std::min(at + length, end),
                                        .stretch = fermataStretch(beat->effects.fermata)});
                    }
                    at += length;
                }
            }
        }
    }
    if (held.empty()) {
        return held;
    }
    // Cut at every start and end; each piece takes the longest stretch over it.
    std::vector<Fraction> cuts;
    for (const FermataHold& hold : held) {
        cuts.push_back(hold.start);
        cuts.push_back(hold.end);
    }
    std::ranges::sort(cuts);
    cuts.erase(std::ranges::unique(cuts).begin(), cuts.end());
    std::vector<FermataHold> holds;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        double stretch = 1.0;
        for (const FermataHold& hold : held) {
            if (hold.start <= cuts[i] && cuts[i + 1] <= hold.end) {
                stretch = std::max(stretch, hold.stretch);
            }
        }
        if (stretch == 1.0) {
            continue;
        }
        if (!holds.empty() && holds.back().end == cuts[i] && holds.back().stretch == stretch) {
            holds.back().end = cuts[i + 1];
        } else {
            holds.push_back({.start = cuts[i], .end = cuts[i + 1], .stretch = stretch});
        }
    }
    return holds;
}

Tempo Song::tempoAt(std::size_t measure, const Fraction& offset) const {
    checkPosition(measure, offset);
    Tempo tempo = startTempo_;
    for (std::size_t m = 0; m <= measure && m < headers_.size(); ++m) {
        for (const TempoChange& change : headers_[m].tempoChanges) {
            if (m == measure && change.offset > offset) {
                break;
            }
            tempo = change.tempo;
        }
    }
    return tempo;
}

std::string& creditOf(SongInfo& info, Credit credit) {
    return creditIn(info, credit);
}

std::size_t repeatedMeasure(const Song& song, const Staff& staff, std::size_t measure) {
    const Measure& current = staff.measure(measure);
    std::size_t back = 0;
    switch (current.repeat) {
    case MeasureRepeat::None:
        break;
    case MeasureRepeat::One:
        back = 1;
        break;
    case MeasureRepeat::TwoFirst:
    case MeasureRepeat::TwoSecond:
        back = 2;
        break;
    }
    if (back == 0 || measure < back || !current.isEmpty()) {
        return measure;
    }
    const TimeSignature& from = song.measureHeader(measure - back).timeSignature;
    const TimeSignature& here = song.measureHeader(measure).timeSignature;
    // Equal signatures need no lengths: this is asked along whole runs of repeats.
    if (from != here && from.measureLength() != here.measureLength()) {
        return measure;
    }
    return measure - back;
}

std::size_t repeatSource(const Song& song, const Staff& staff, std::size_t measure) {
    std::size_t at = measure;
    for (;;) {
        const std::size_t from = repeatedMeasure(song, staff, at);
        if (from == at) {
            return at;
        }
        at = from;
    }
}

std::vector<std::size_t> repeatSources(const Song& song, const Staff& staff) {
    std::vector<std::size_t> sources(staff.measureCount());
    for (std::size_t m = 0; m < sources.size(); ++m) {
        const std::size_t from = repeatedMeasure(song, staff, m);
        sources[m] = from == m ? m : sources[from];
    }
    return sources;
}

ExpandedMeasureRepeat expandMeasureRepeat(const Measure& original, const Measure& sourceMeasure,
                                          std::size_t targetMeasure, std::size_t sourceIndex,
                                          const Tuning* sourceTuning, const Tuning* targetTuning,
                                          int capo, RepeatFretPolicy policy, bool clearRepeat) {
    ExpandedMeasureRepeat result{
        .measure = original,
        .source = sourceIndex,
        .droppedFrets = false,
    };
    result.measure.voices = sourceMeasure.voices;
    if (clearRepeat) {
        result.measure.repeat = MeasureRepeat::None;
    }
    if (targetTuning != nullptr && (sourceTuning == nullptr || *targetTuning != *sourceTuning)) {
        try {
            placeWrittenFrets(result.measure, *targetTuning, capo, targetMeasure);
        } catch (const std::invalid_argument&) {
            if (policy == RepeatFretPolicy::RequirePlayable) {
                throw;
            }
            result.measure.voices = sourceMeasure.voices;
            const auto drop = [&](Note& note) {
                if (const auto& pos = note.position;
                    pos && (pos->string < 1 || pos->string > targetTuning->stringCount() ||
                            pos->fret < 0 || capo + pos->fret > Tuning::kMaxFret ||
                            targetTuning->openString(pos->string).midiNumber() + capo + pos->fret !=
                                note.pitch.midiNumber())) {
                    note.position.reset();
                }
            };
            for (Voice& voice : result.measure.voices) {
                for (Beat& beat : voice.beats) {
                    std::ranges::for_each(beat.notes, drop);
                    for (Grace& grace : beat.graces) {
                        std::ranges::for_each(grace.notes, drop);
                    }
                }
            }
            result.droppedFrets = true;
        }
    }
    return result;
}

ExpandedMeasureRepeat expandMeasureRepeat(const Song& song, const Staff& staff, std::size_t measure,
                                          RepeatFretPolicy policy, bool clearRepeat) {
    const std::size_t source = repeatSource(song, staff, measure);
    return expandMeasureRepeat(staff.measure(measure), staff.measure(source), measure, source,
                               staff.tuningAt(source), staff.tuningAt(measure), staff.capo(),
                               policy, clearRepeat);
}

const std::string& creditOf(const SongInfo& info, Credit credit) {
    return creditIn(info, credit);
}

} // namespace ghostnote::core
