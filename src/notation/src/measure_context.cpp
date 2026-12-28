// SPDX-License-Identifier: AGPL-3.0-or-later
#include "measure_context.hpp"

#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/page_layout.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ghostnote::notation::detail {

namespace {

bool sameTuning(const core::Tuning* a, const core::Tuning* b) {
    return a == b || (a != nullptr && b != nullptr && *a == *b);
}

// The repeat sign measure m of `staff` shows: its own when it counts
// (core::repeatedMeasure()), otherwise none.
core::MeasureRepeat shownRepeat(const core::Song& song, const core::Staff& staff, std::size_t m) {
    const core::MeasureRepeat repeat = staff.measure(m).repeat;
    return repeat != core::MeasureRepeat::None && core::repeatedMeasure(song, staff, m) != m
               ? repeat
               : core::MeasureRepeat::None;
}

// What measure m reads of the measure after it.
void readNext(const core::Song& song, const core::Staff& staff, std::size_t m,
              MeasureContext& context) {
    context.closingClef.reset();
    context.repeatStartAfter = false;
    if (m + 1 < staff.measureCount()) {
        const std::optional<core::Clef>& next = staff.measure(m + 1).clef;
        if (next && *next != context.clef) {
            context.closingClef = next;
        }
        context.repeatStartAfter = song.measureHeader(m + 1).repeatStart;
    }
}

// The tempo in force before each measure, as a system starting there reads it:
// the start tempo, then the last change of the measures before.
std::vector<core::Tempo> temposBefore(const core::Song& song) {
    std::vector<core::Tempo> tempos;
    tempos.reserve(song.measureCount());
    core::Tempo current = song.startTempo();
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        tempos.push_back(current);
        for (const core::TempoChange& change : song.measureHeader(m).tempoChanges) {
            current = change.tempo;
        }
    }
    return tempos;
}

// Whether what the staves' writers read of their tracks besides the measures
// is the same in both songs: names (the first system's, and its indent),
// instruments, playing styles, clefs, tunings and capos.
bool sameTracks(const core::Song& before, const core::Song& now,
                std::span<const StaffSelection> staves) {
    for (const StaffSelection& selection : staves) {
        if (selection.track >= before.trackCount() || selection.track >= now.trackCount()) {
            return false;
        }
        const core::Track& was = before.track(selection.track);
        const core::Track& is = now.track(selection.track);
        if (was.name() != is.name() || was.instrument() != is.instrument() ||
            was.playingStyle() != is.playingStyle() || was.staffCount() != is.staffCount()) {
            return false;
        }
        for (std::size_t s = 0; s < is.staffCount(); ++s) {
            const core::Staff& a = was.staff(s);
            const core::Staff& b = is.staff(s);
            if (a.clef() != b.clef() || a.tuning() != b.tuning() || a.capo() != b.capo()) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

bool operator==(const MeasureContext& a, const MeasureContext& b) {
    return a.clef == b.clef && a.closingClef == b.closingClef && sameTuning(a.tuning, b.tuning) &&
           sameTuning(a.tuningBefore, b.tuningBefore) && a.repeat == b.repeat &&
           a.repeatStartAfter == b.repeatStartAfter;
}

const MeasureContext& StaffContext::at(std::size_t m) {
    if (m == measure_) {
        return context_;
    }
    const core::Measure& measure = staff_.measure(m); // throws for a missing one
    if (measure_ != std::numeric_limits<std::size_t>::max() && measure_ + 1 == m) {
        // From the measure before: what carries on, and what changes here.
        context_.clef = measure.clef.value_or(context_.clef);
        context_.tuningBefore = context_.tuning;
        if (measure.tuning && context_.tuning != nullptr) {
            context_.tuning = &*measure.tuning;
        }
    } else {
        context_.clef = staff_.clefAt(m);
        context_.tuning = staff_.tuningAt(m);
        context_.tuningBefore = m > 0 ? staff_.tuningAt(m - 1) : nullptr;
    }
    context_.repeat = shownRepeat(song_, staff_, m);
    readNext(song_, staff_, m, context_);
    measure_ = m;
    return context_;
}

// ---- LayoutChanges ---------------------------------------------------------------------

LayoutChanges::LayoutChanges(const core::Song& before, const core::Song& now,
                             std::span<const StaffSelection> staves)
    : before_(before), now_(now), staves_(staves),
      related_(before.measureCount() == now.measureCount() && sameTracks(before, now, staves)) {
    if (!related_) {
        return;
    }
    const std::size_t count = now.measureCount();
    flags_.assign(count, 0);
    firstOn_.assign(staves.size(), kNone);
    if (&before == &now) {
        return;
    }
    // Measure 0 draws the start tempo, and every system after it reads it.
    if (before.startTempo() != now.startTempo() && count > 0) {
        flags_.front() |= kOwn;
        firstHeader_ = 0;
    }
    std::vector<bool> headers(count, false);
    for (std::size_t m = 0; m < count; ++m) {
        if (before.measureHeader(m) != now.measureHeader(m)) {
            headers[m] = true;
            flags_[m] |= kOwn;
            firstHeader_ = std::min(firstHeader_, m);
        }
    }
    std::vector<bool> differs;
    for (std::size_t i = 0; i < staves.size(); ++i) {
        differs = headers;
        compareStaff(i, differs);
    }
    // A track's sound changes are drawn above its first staff, not held in
    // its measures (ADR-0208). The staves of a track come together.
    for (std::size_t i = 0; i < staves.size(); ++i) {
        if (i > 0 && staves[i].track == staves[i - 1].track) {
            continue;
        }
        const core::Track& was = before.track(staves[i].track);
        const core::Track& is = now.track(staves[i].track);
        if (was.mixChanges() != is.mixChanges()) {
            for (const std::size_t m :
                 core::soundChangeMeasures(was.mixChanges(), is.mixChanges())) {
                if (m < count) {
                    flags_[m] |= kOwn;
                }
            }
        }
        // Its rig changes, drawn there by their rigs' names (ADR-0410).
        if (!was.rigChanges().empty() || !is.rigChanges().empty()) {
            for (const std::size_t m : core::rigChangeMeasures(was.rigs(), was.rigChanges(),
                                                               is.rigs(), is.rigChanges())) {
                if (m < count) {
                    flags_[m] |= kOwn;
                }
            }
        }
    }
    markTempoRamps();
    // The measures whose spacing differs (ADR-0152). A stored break changes
    // only where the systems break, which is worked out again anyway.
    const core::LayoutScope scope = layoutScope(staves);
    const core::MeasureLayouts& layoutsWere = before.measureLayouts(scope);
    const core::MeasureLayouts& layoutsAre = now.measureLayouts(scope);
    if (layoutsWere != layoutsAre) {
        const auto spacing = [](const core::MeasureLayouts& layouts, std::size_t m) {
            return layouts ? (*layouts)[m].spacing : core::MeasureLayout::kDefaultSpacing;
        };
        for (std::size_t m = 0; m < count; ++m) {
            if (spacing(layoutsWere, m) != spacing(layoutsAre, m)) {
                flags_[m] |= kOwn;
            }
        }
    }
}

// Marks the measures whose content differs on staff i, given those whose
// header does in `differs`, and those whose context differs. A context is
// worked out only where it may differ: where a measure it reads directly
// (from two before to the one after) differs, and on from there while what
// carries on from measure to measure differs. Measures the two songs share
// compare by address.
void LayoutChanges::compareStaff(std::size_t i, std::vector<bool>& differs) {
    const StaffSelection& selection = staves_[i];
    const core::Staff& was = before_.track(selection.track).staff(selection.staff);
    const core::Staff& is = now_.track(selection.track).staff(selection.staff);
    const std::size_t count = differs.size();
    for (std::size_t m = 0; m < count; ++m) {
        const core::Measure& a = was.measure(m);
        const core::Measure& b = is.measure(m);
        if (&a != &b && a != b) {
            differs[m] = true;
            flags_[m] |= kOwn;
            firstOn_[i] = std::min(firstOn_[i], m);
        }
    }
    if (firstOn_[i] == kNone && firstHeader_ == kNone) {
        return;
    }
    // Whether what measure m plays differs, read when m is a repeat sign: the
    // notes after it may be tied to that, from as far back as a run of signs
    // goes (ADR-0102, ADR-0394).
    const auto playsOther = [&](std::size_t m) {
        const std::size_t source = core::repeatSource(now_, is, m);
        return source != core::repeatSource(before_, was, m) || (flags_[source] & kOwn) != 0;
    };
    StaffContext wasAt(before_, was);
    StaffContext isAt(now_, is);
    bool carried = false; // whether what carries on into the next measure differs
    for (std::size_t m = 0; m < count; ++m) {
        const std::size_t from = m >= 2 ? m - 2 : 0;
        const std::size_t to = std::min(count, m + 2);
        if (m > 0 && is.measure(m).repeat == core::MeasureRepeat::None &&
            is.measure(m - 1).repeat != core::MeasureRepeat::None && playsOther(m - 1)) {
            flags_[m] |= kContext;
        }
        const bool near = std::any_of(differs.begin() + static_cast<std::ptrdiff_t>(from),
                                      differs.begin() + static_cast<std::ptrdiff_t>(to),
                                      [](bool d) { return d; });
        if (!carried && !near) {
            continue; // as the measure before, which carried the same on
        }
        const MeasureContext& a = wasAt.at(m);
        const MeasureContext& b = isAt.at(m);
        if (!(a == b)) {
            flags_[m] |= kContext;
        }
        carried = a.clef != b.clef || !sameTuning(a.tuning, b.tuning);
    }
}

// A gradual tempo change draws its word and dashed line on to the next change,
// which picks the word (ADR-0082): where a measure's changes differ, so do the
// contexts of the measures of a ramp running into it or out of it.
void LayoutChanges::markTempoRamps() {
    if (firstHeader_ == kNone) {
        return;
    }
    const auto changesIn = [](const core::Song& song, std::size_t m) -> const auto& {
        return song.measureHeader(m).tempoChanges;
    };
    const auto rampsOut = [&](std::size_t m) {
        return (!changesIn(before_, m).empty() && changesIn(before_, m).back().gradual) ||
               (!changesIn(now_, m).empty() && changesIn(now_, m).back().gradual);
    };
    const auto hasChanges = [&](std::size_t m) {
        return !changesIn(before_, m).empty() || !changesIn(now_, m).empty();
    };
    const std::size_t count = now_.measureCount();
    const auto mark = [this](std::size_t from, std::size_t to) { // [from, to)
        for (std::size_t m = from; m < to; ++m) {
            flags_[m] |= kContext;
        }
    };
    for (std::size_t m = firstHeader_; m < count; ++m) {
        if (changesIn(before_, m) == changesIn(now_, m)) {
            continue;
        }
        std::size_t from = m; // just after the measure with changes before m
        while (from > 0 && !hasChanges(from - 1)) {
            --from;
        }
        std::size_t to = m + 1; // the measure with changes after m
        while (to < count && !hasChanges(to)) {
            ++to;
        }
        const bool rampIn = from > 0 && rampsOut(from - 1);
        if (rampIn) {
            mark(from - 1, m);
        }
        // A ramp out of m, or one that ran on through m without a change.
        const bool through =
            rampIn && (changesIn(before_, m).empty() || changesIn(now_, m).empty());
        if ((rampsOut(m) || through) && to < count) {
            mark(m, to + 1);
        }
    }
}

bool LayoutChanges::measureAgain(std::size_t m) const {
    if (!related_) {
        return true;
    }
    return flags_[m] != 0 || (m > 0 && (flags_[m - 1] & kOwn) != 0);
}

bool LayoutChanges::layOutAgain(std::size_t first, std::size_t last) const {
    if (!related_) {
        return true;
    }
    const std::size_t to = std::min(last + 1, flags_.size());
    for (std::size_t m = first > 0 ? first - 1 : 0; m < to; ++m) {
        if (flags_[m] != 0) {
            return true;
        }
    }
    return !sameStart(first);
}

// Whether what a system starting at `first` reads from before it is the same:
// the tempo, if a header before it changed, and on each staff whose notes
// before it changed, the dynamic in force and the syllables held into it.
bool LayoutChanges::sameStart(std::size_t first) const {
    if (firstHeader_ < first) {
        if (temposWere_.empty()) {
            temposWere_ = temposBefore(before_);
            temposAre_ = temposBefore(now_);
        }
        if (temposWere_[first] != temposAre_[first]) {
            return false;
        }
    }
    for (std::size_t i = 0; i < staves_.size(); ++i) {
        if (firstOn_[i] < first) {
            const StaffSelection& selection = staves_[i];
            const core::Staff& was = before_.track(selection.track).staff(selection.staff);
            const core::Staff& is = now_.track(selection.track).staff(selection.staff);
            if (dynamicBefore(was, first) != dynamicBefore(is, first) ||
                heldInto(was, first) != heldInto(is, first)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace ghostnote::notation::detail
