// SPDX-License-Identifier: AGPL-3.0-or-later
#include "percussion_editor.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/performance.hpp>

#include "score_common.hpp"
#include <QCoreApplication>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {
namespace {
// The catalogue lives in core. Mark its literals for lupdate without a runtime lookup table.
[[maybe_unused]] constexpr const char* names[] = {
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High Q"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Slap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Ride choke"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Reverse cymbal"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Side stick (alternate)"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Metronome"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Metronome bell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Acoustic kick"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Kick"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Side stick"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Snare"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Hand clap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Electric snare"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low floor tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Closed hi-hat"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Floor tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Hi-hat pedal"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Open hi-hat"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Mid tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High-mid tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High crash"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High tom"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Ride"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "China"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Ride bell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Tambourine"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Splash"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Cowbell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Medium crash"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Vibraslap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Second ride"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High bongo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low bongo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted high conga"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Open high conga"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low conga"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High timbale"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low timbale"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High agogo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low agogo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Cabasa"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Maracas"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Short whistle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Long whistle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Short guiro"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Long guiro"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Claves"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High woodblock"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low woodblock"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted cuica"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Open cuica"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted triangle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Open triangle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Shaker"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Jingle bell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Bell tree"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Castanets"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Surdo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted surdo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Rimshot"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Half-open hi-hat"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Ride edge"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Splash choke"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "China choke"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High crash choke"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Medium crash choke"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low cowbell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low cowbell tip"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Cowbell tip"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High cowbell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High cowbell tip"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted high bongo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High bongo slap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted low bongo"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low bongo slap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Low conga slap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Muted low conga"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "High conga slap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Tambourine return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Tambourine roll"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Tambourine hand"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Gran cassa"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Piatti"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Piatti hand"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Cabasa return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Left maraca return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Right maraca"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Right maraca return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Shaker return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Bell tree return"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Thumb tap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Finger tap"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Alternate ride"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Alternate ride bell"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Hi-hat"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Toms"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Crash"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Bells"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Congas"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Bongos"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Timbales"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Shakers"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Triangle"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Auxiliary"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Other"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Unmapped"),
    // The microphones a sampled kit names (ADR-0515).
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Close microphones"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Overheads"),
    QT_TRANSLATE_NOOP("ghostnote::app::PercussionEditor", "Room"),
};
QString groupName(core::DrumGroup group) {
    return drumSoundName(core::drumGroupName(group));
}
} // namespace
QString PercussionEditor::label(int id) const {
    return drumSoundName(core::drumSound(id).name);
}
void PercussionEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    shape_.reset(); // another song: told again whatever it holds
    if (document) {
        connect(document, &ScoreDocument::songChanged, this, &PercussionEditor::refresh);
        connect(document, &ScoreDocument::caretChanged, this, &PercussionEditor::refreshCaret);
        connect(document, &ScoreDocument::sequenceChanged, this, &PercussionEditor::lightHits);
    }
    emit documentChanged();
    refresh();
}
const core::Track* PercussionEditor::track() const {
    const auto* song = document_ ? document_->editedSong() : nullptr;
    if (!song || !core::hasCaret(*song)) {
        return nullptr;
    }
    const auto at = document_->caret();
    if (at.track >= song->trackCount()) {
        return nullptr;
    }
    const auto& value = song->track(at.track);
    return value.instrument().kind == core::InstrumentKind::Percussion ? &value : nullptr;
}
void PercussionEditor::refreshCaret() {
    if (document_ && document_->caretTrack() != track_) {
        refresh();
        return;
    }
    const int lane = track() ? document_->caret().string : 0;
    if (lane_ != lane) {
        lane_ = lane;
        emit laneChanged();
    }
    lightHits();
}
void PercussionEditor::refresh() {
    patternDirty_ = true;
    static const std::vector<core::DrumSource> kNoSources;
    track_ = document_ ? document_->caretTrack() : -1;
    Shape shape;
    const core::DrumUsage none{};
    const core::DrumUsage* usage = &none;
    const core::DrumKit* kit = nullptr;
    if (const auto* current = track()) {
        usage = &index_.update(*current);
        const auto& own = current->instrument().kit;
        kit = own ? &*own : nullptr;
        shape.track = track_;
        shape.brushes = kit != nullptr && kit->brushes;
        shape.padsFirst = usage->pads && !usage->kit;
        std::ranges::transform(usage->used, shape.used.begin(),
                               [](std::size_t hits) { return hits != 0; });
    } else {
        index_ = {};
    }
    // The strokes to choose from are told again only when they are others: the
    // panel makes an item for each.
    const auto& sources = kit != nullptr ? kit->sources : kNoSources;
    const bool moved = shape_ != shape || kitSources_ != sources;
    if (moved) {
        shape_ = shape;
        kitSources_ = sources;
        listKit();
    }
    listGroups(*usage, kit);
    QVariantMap microphones;
    if (kit != nullptr) {
        for (const core::DrumMicrophone& microphone : kit->microphones) {
            microphones.insert(QString::number(microphone.controller), microphone.level);
        }
    }
    if (microphones != microphones_) {
        microphones_ = std::move(microphones);
        emit microphonesChanged();
    }
    if (moved) {
        emit kitChanged();
    }
    refreshCaret();
}
void PercussionEditor::listGroups(const core::DrumUsage& usage, const core::DrumKit* kit) {
    QVariantList groups;
    QStringList families;
    for (std::size_t i = 0; i < core::kDrumGroups; ++i) {
        const auto level = kit != nullptr ? kit->levels[i] : core::DrumLevel{};
        if (!usage.hits[i] && level == core::DrumLevel{}) {
            continue;
        }
        QStringList voices;
        for (std::size_t v = 0; v < usage.voices[i].size(); ++v) {
            if (usage.voices[i][v]) {
                voices.append(QString::number(static_cast<int>(v + 1)));
            }
        }
        families.append(groupName(static_cast<core::DrumGroup>(i)));
        groups.append(QVariantMap{{QStringLiteral("group"), static_cast<int>(i)},
                                  {QStringLiteral("name"), families.back()},
                                  {QStringLiteral("hits"), static_cast<int>(usage.hits[i])},
                                  {QStringLiteral("voices"), voices.join(QStringLiteral(", "))},
                                  {QStringLiteral("measures"), static_cast<int>(usage.measures[i])},
                                  {QStringLiteral("volume"), level.volume},
                                  {QStringLiteral("pan"), level.pan},
                                  {QStringLiteral("mute"), level.mute},
                                  {QStringLiteral("solo"), level.solo}});
    }
    if (groups != groups_) {
        groups_ = std::move(groups);
        emit groupsChanged();
    }
    if (families != families_) {
        families_ = std::move(families);
        emit familiesChanged();
    }
}
void PercussionEditor::listKit() {
    sources_.clear();
    strokes_.clear();
    if (!shape_ || shape_->track < 0) {
        return;
    }
    std::array<QString, 128> origins{};
    for (const auto& item : kitSources_) {
        if (!core::isMidi(item.id)) {
            continue;
        }
        const QString description =
            QString::fromStdString(item.piece + " " + item.technique).simplified();
        sources_.append(
            QVariantMap{{QStringLiteral("number"), static_cast<int>(sources_.size() + 1)},
                        {QStringLiteral("title"), QStringLiteral("%1 · %2 · MIDI %3")
                                                      .arg(sources_.size() + 1)
                                                      .arg(description)
                                                      .arg(item.midi)},
                        {QStringLiteral("code"), item.id},
                        {QStringLiteral("line"), item.line}});
        auto& source = origins[static_cast<std::size_t>(item.id)];
        if (!source.isEmpty()) {
            source += QStringLiteral(" / ");
        }
        source += description.isEmpty() ? QStringLiteral("MIDI %1").arg(item.midi) : description;
    }
    for (int id = 0; id <= 127; ++id) {
        const auto index = static_cast<std::size_t>(id);
        const auto info = core::drumSound(id);
        if (!shape_->used[index] && info.name == "Unmapped" && origins[index].isEmpty()) {
            continue;
        }
        int order = 5;
        for (int digit = 1; digit <= 4; ++digit) {
            if (core::drumChoice(info.piece, digit) == id) {
                order = digit;
                break;
            }
        }
        strokes_.append(QVariantMap{{QStringLiteral("code"), id},
                                    {QStringLiteral("order"), order},
                                    {QStringLiteral("name"), label(id)},
                                    {QStringLiteral("source"), origins[index]},
                                    {QStringLiteral("used"), shape_->used[index]},
                                    {QStringLiteral("family"), groupName(info.group)},
                                    {QStringLiteral("group"), static_cast<int>(info.group)},
                                    {QStringLiteral("piece"), info.piece},
                                    {QStringLiteral("midi"), info.output}});
    }
}
QVariantList PercussionEditor::choices() const {
    QVariantList choices;
    const int key = core::drumLaneKeyAt(lane_);
    if (key == 0) {
        return choices;
    }
    for (int n = 1; n <= 4; ++n) {
        const int id = core::drumChoice(key, n);
        if (id >= 0) {
            choices.append(id);
        }
    }
    return choices;
}
void PercussionEditor::setPosition(double seconds) {
    if (position_ == seconds) {
        return;
    }
    position_ = seconds;
    lightHits();
    emit positionChanged();
}
void PercussionEditor::lightHits() {
    QVariantList hits;
    const auto* current = track();
    updatePattern(current);
    if (current && position_ >= 0.0) {
        if (const auto sequence = document_->sequence()) {
            const double time = position_ / sequence->speed();
            const auto& notes = sequence->notes();
            auto it = std::ranges::lower_bound(notes, time - 0.15, {}, &audio::PlayedNote::start);
            for (; it != notes.end() && it->start <= time; ++it) {
                if (it->track == static_cast<std::uint32_t>(track_)) {
                    hits.append(it->strikeKey());
                }
            }
        }
    } else if (current) {
        const auto c = document_->caret();
        if (c.staff < current->staffCount() && c.measure < current->staff(c.staff).measureCount() &&
            c.voice < core::Measure::kMaxVoices) {
            const auto& beats = current->staff(c.staff).measure(c.measure).voices[c.voice].beats;
            if (c.beat < beats.size()) {
                for (const auto& n : beats[c.beat].notes) {
                    hits.append(core::drumId(n));
                }
            }
        }
    }
    if (hits != active_) {
        active_ = std::move(hits);
        emit hitsChanged();
    }
}
void PercussionEditor::updatePattern(const core::Track* current) {
    constexpr std::size_t pageSize = 16;
    auto at = current ? document_->caret() : core::Caret{};
    double progress = -1.0;
    if (current && position_ >= 0.0) {
        if (const auto seq = document_->sequence()) {
            const double time = position_ / seq->speed();
            const auto pass = seq->playedMeasureAt(time);
            if (pass < seq->measures().size()) {
                const auto& bar = seq->measures()[pass];
                at.measure = bar.measure;
                if (bar.end > bar.start) {
                    progress = std::clamp((time - bar.start) / (bar.end - bar.start), 0.0, 1.0);
                }
            }
        }
    }
    const auto* staff =
        current && at.staff < current->staffCount() ? &current->staff(at.staff) : nullptr;
    if (!staff || at.measure >= staff->measureCount() || at.voice >= core::Measure::kMaxVoices) {
        patternDirty_ = true;
        if (!pattern_.isEmpty()) {
            pattern_.clear();
            currentStep_ = -1;
            emit patternChanged();
            emit currentStepChanged();
        }
        return;
    }
    const auto& song = *document_->editedSong();
    // Where a voice of a measure is written, and whether it has room for more.
    struct Written {
        const std::vector<core::Beat>* beats = nullptr;
        bool open = false;
        [[nodiscard]] std::size_t steps() const { return beats->size() + (open ? 1U : 0U); }
    };
    const auto writtenAt = [&](std::size_t measure) {
        const std::size_t source = core::repeatSource(song, *staff, measure);
        const auto& beats = staff->measure(source).voices[at.voice].beats;
        core::Fraction filled{};
        for (const auto& beat : beats) {
            filled = filled + beat.duration.length();
        }
        const auto length = song.measureHeader(measure).timeSignature.measureLength();
        return Written{.beats = &beats,
                       .open = beats.empty() || (filled < length && source == measure)};
    };
    const bool moved = patternDirty_ || at.measure != patternAt_.measure ||
                       at.staff != patternAt_.staff || at.voice != patternAt_.voice;
    if (moved) {
        const Written here = writtenAt(at.measure);
        starts_.clear();
        const auto length = song.measureHeader(at.measure).timeSignature.measureLength();
        core::Fraction offset{};
        for (const auto& beat : *here.beats) {
            starts_.push_back(
                offset < length ? (core::playedOffset(song, at.measure, offset) / length).toDouble()
                                : 1.0);
            offset = offset + beat.duration.length();
        }
        if (here.open) {
            starts_.push_back(1.0);
        }
    }
    if (progress >= 0.0) {
        const auto end = std::ranges::upper_bound(starts_, progress);
        at.beat = end == starts_.begin() ? 0 : static_cast<std::size_t>(end - starts_.begin() - 1);
    }
    at.beat = std::min(at.beat, starts_.size() - 1);
    // The four measures it is in when their beats are few, or two, or the
    // sixteen beats of its own.
    std::size_t from = at.measure;
    std::size_t to = at.measure + 1;
    if (moved) {
        for (const std::size_t span : {std::size_t{4}, std::size_t{2}}) {
            const std::size_t first = at.measure / span * span;
            const std::size_t last = std::min(first + span, staff->measureCount());
            std::size_t steps = 0;
            for (std::size_t measure = first; measure < last && steps <= pageSize; ++measure) {
                steps += writtenAt(measure).steps();
            }
            if (steps <= pageSize) {
                from = first;
                to = last;
                break;
            }
        }
    } else {
        from = patternFrom_;
        to = patternTo_;
    }
    const auto page = to - from > 1 ? 0 : at.beat / pageSize * pageSize;
    if (patternDirty_ || from != patternFrom_ || to != patternTo_ || page != patternPage_ ||
        at.staff != patternAt_.staff || at.voice != patternAt_.voice) {
        patternFrom_ = from;
        patternTo_ = to;
        patternPage_ = page;
        patternDirty_ = false;
        pattern_.clear();
        for (std::size_t measure = from; measure < to; ++measure) {
            const Written written = writtenAt(measure);
            for (auto i = page; i < std::min(page + pageSize, written.steps()); ++i) {
                QVariantList codes;
                if (i < written.beats->size()) {
                    for (const auto& note : (*written.beats)[i].notes) {
                        codes.append(core::drumId(note));
                    }
                }
                pattern_.append(
                    QVariantMap{{QStringLiteral("measure"), static_cast<int>(measure)},
                                {QStringLiteral("beat"), static_cast<int>(i)},
                                {QStringLiteral("group"),
                                 static_cast<int>(to - from > 1 ? measure - from : (i - page) / 4)},
                                {QStringLiteral("append"), i == written.beats->size()},
                                {QStringLiteral("codes"), codes}});
            }
        }
        emit patternChanged();
    }
    if (moved) {
        patternAt_ = at;
        patternStart_ = 0;
        for (std::size_t measure = from; measure < at.measure; ++measure) {
            patternStart_ += writtenAt(measure).steps();
        }
    }
    const auto index = static_cast<int>(patternStart_ + at.beat - page);
    if (currentStep_ != index) {
        currentStep_ = index;
        emit currentStepChanged();
    }
}

void PercussionEditor::goToStep(int index) {
    if (!track() || position_ >= 0.0 || index < 0 || index >= pattern_.size()) {
        return;
    }
    const auto c = document_->caret();
    const QVariantMap step = pattern_.at(index).toMap();
    document_->caretToNote(track_, static_cast<int>(c.staff),
                           step.value(QStringLiteral("measure")).toInt(), static_cast<int>(c.voice),
                           step.value(QStringLiteral("beat")).toInt(), c.string);
}

void PercussionEditor::hit(int id) {
    if (!track() || !core::isMidi(id)) {
        return;
    }
    document_->enterTyped(core::enterDrum(*document_->editedSong(), document_->caret(),
                                          document_->session().input(), id, true));
}
void PercussionEditor::mix(int group, int volume, int pan, bool muted, bool solo) {
    if (!track() || group < 0 || group >= static_cast<int>(core::kDrumGroups) || volume < 0 ||
        volume > 100 || pan < -100 || pan > 100) {
        return;
    }
    if (auto edit = core::mixDrums(*document_->editedSong(), document_->caret().track,
                                   static_cast<core::DrumGroup>(group),
                                   {.volume = volume, .pan = pan, .mute = muted, .solo = solo})) {
        document_->executeEdit(std::move(edit));
    }
}
void PercussionEditor::mixMicrophone(int controller, int level) {
    if (!track() || !core::isMidi(controller) || level < -1 || level > 127) {
        return;
    }
    if (auto edit =
            core::mixMicrophone(*document_->editedSong(), document_->caret().track, controller,
                                level < 0 ? std::nullopt : std::optional(level))) {
        document_->executeEdit(std::move(edit));
    }
}
void PercussionEditor::assignSource(int source, int id) {
    if (!track() || source < 1 || source > sources_.size() || id < 1 || !core::isMidi(id)) {
        return;
    }
    if (auto edit = core::assignDrumSource(*document_->editedSong(), document_->caret().track,
                                           static_cast<std::size_t>(source), id)) {
        document_->executeEdit(std::move(edit));
    }
}
void PercussionEditor::extract(int group) {
    if (!track() || group < 0 || group >= static_cast<int>(core::kDrumGroups)) {
        return;
    }
    const auto family = static_cast<core::DrumGroup>(group);
    try {
        if (auto edit = core::extractDrums(*document_->editedSong(), document_->caret().track,
                                           family, groupName(family).toStdString())) {
            document_->executeEdit(std::move(edit));
        }
    } catch (const std::exception&) {
        document_->refuse(tr("Cannot separate grace notes from their main beat."));
    }
}
void PercussionEditor::useBrushes(bool on) {
    if (!track()) {
        return;
    }
    if (auto edit = core::setBrushes(*document_->editedSong(), document_->caret().track, on)) {
        document_->executeEdit(std::move(edit));
    }
}
} // namespace ghostnote::app
