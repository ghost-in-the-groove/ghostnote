// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "failure_text.hpp"
#include "mix_lane.hpp"
#include "song_memory.hpp"
#include "track_icons.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

// The kinds as the Add menu lists them, in groups by what they do to the sound:
// a kind's group, what it does in a few words, and other words it is found by.
struct Offered {
    core::EffectKind kind;
    const char* group;
    const char* about;
    const char* words;
};
constexpr std::array kOffered{
    Offered{
        core::EffectKind::Equalizer, QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Tone"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor",
                          "Takes out what is too much and brings up what is missing"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "eq tone bass mid treble filter")},
    Offered{core::EffectKind::Wah, QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Tone"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "The vowel that speaks"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "filter pedal cry")},
    Offered{
        core::EffectKind::Compressor,
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Dynamics"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Brings the quiet nearer the loud"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "comp sustain even level")},
    Offered{core::EffectKind::Limiter,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Dynamics"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A ceiling that nothing passes"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "maximum peak loud")},
    Offered{core::EffectKind::Multiband,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Dynamics"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor",
                              "A compressor for each part of the range"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "comp bands zones")},
    Offered{core::EffectKind::TransientShaper,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Dynamics"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor",
                              "More hit or more tail, at the same volume"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "attack punch snap")},
    Offered{core::EffectKind::Saturation,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Colour"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor",
                              "Warmth and grain, from tape to crusher"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "tube valve tape warm")},
    Offered{core::EffectKind::Overdrive,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Colour"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A soft pedal, full of mids"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "drive gain screamer")},
    Offered{core::EffectKind::Distortion,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Colour"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A hard pedal, with more gain"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "drive gain metal")},
    Offered{core::EffectKind::Fuzz,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Colour"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A torn pedal, almost a saw"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "drive gain")},
    Offered{core::EffectKind::Amp, QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Colour"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor",
                              "An amplifier with its tone controls"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "amplifier head valve gain")},
    Offered{
        core::EffectKind::Chorus,
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Movement"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Several copies that drift apart"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "double wide")},
    Offered{core::EffectKind::Flanger,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Movement"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A metal sweep, like a jet"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "jet comb")},
    Offered{core::EffectKind::Phaser,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Movement"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A soft swirl"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "phase")},
    Offered{core::EffectKind::Tremolo,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Movement"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "The volume beats"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "pulse")},
    Offered{core::EffectKind::Rotary,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Movement"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "A loudspeaker that turns"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "organ speaker")},
    Offered{core::EffectKind::Reverb,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Space"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "The room it is played in"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "room hall plate spring echo")},
    Offered{core::EffectKind::Delay,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Space"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Repeats what is played"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "echo repeat")},
    Offered{core::EffectKind::Volume,
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Level"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "The volume, under the foot"),
            QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "pedal swell")},
    Offered{
        core::EffectKind::Utility, QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Level"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "Gain, width and the lows in mono"),
        QT_TRANSLATE_NOOP("ghostnote::app::EffectChainEditor", "gain width mono phase swap")},
};
// The kinds that sit only in a rig (core::onlyInRig()) are never in a chain.
static_assert(kOffered.size() == core::chainKindCount(),
              "every kind of effect a chain takes is offered");

std::optional<core::Bus> busNamed(const QString& chain) {
    if (chain == QLatin1String("reverb")) {
        return core::Bus::Reverb;
    }
    if (chain == QLatin1String("delay")) {
        return core::Bus::Delay;
    }
    if (chain == QLatin1String("master")) {
        return core::Bus::Master;
    }
    return std::nullopt;
}

} // namespace

EffectChainEditor::EffectChainEditor(QObject* parent) : EffectEditor(parent) {}

void EffectChainEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    emit historyStepping(); // what is held is of the song that shows
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    forgetSong(); // while the song that goes is still the document's
    document_ = document;
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another track.
        connect(document_, &ScoreDocument::songChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, [this] {
            forgetSong();
            emit documentChanged(); // another song, for what stays on an effect of it
            sync();
        });
        connect(document_, &ScoreDocument::caretChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::historyStepping, this, &EffectEditor::historyStepping);
    }
    emit documentChanged();
    sync();
}

void EffectChainEditor::setPinnedTrack(int track) {
    if (pinnedTrack_ == track) {
        return;
    }
    endChainPresetPreview();
    pinnedTrack_ = track;
    pinnedNumber_ =
        document_ && track >= 0 ? document_->trackNumbers().of(static_cast<std::size_t>(track)) : 0;
    sync();
    emit pinnedTrackChanged();
}

void EffectChainEditor::setChain(const QString& chain) {
    const QString known = busNamed(chain) ? chain : QStringLiteral("track");
    if (chain_ == known) {
        return;
    }
    if (openId() != 0) {
        emit historyStepping(); // what is held is of the chain that shows
    }
    chain_ = known;
    emit chainChanged();
    if (openId() != 0) {
        emit viewChanged();
    }
    sync();
}

int EffectChainEditor::track() const noexcept {
    return place_ && place_->track ? static_cast<int>(*place_->track) : -1;
}

namespace {

/// What plays through a chain, by the tag of the presets made for it, and the
/// effects most used on it, the first one first.
struct Family {
    std::string_view name;
    std::array<core::EffectKind, 6> kinds;
};
using K = core::EffectKind;
constexpr std::array kFamilies{
    Family{"guitar", {K::Compressor, K::Overdrive, K::Delay, K::Reverb, K::Equalizer, K::Chorus}},
    Family{"bass",
           {K::Equalizer, K::Compressor, K::Saturation, K::Overdrive, K::Chorus, K::Limiter}},
    Family{
        "drums",
        {K::TransientShaper, K::Equalizer, K::Compressor, K::Multiband, K::Saturation, K::Reverb}},
    Family{"voice", {K::Equalizer, K::Compressor, K::Saturation, K::Delay, K::Reverb, K::Chorus}},
    Family{"master",
           {K::Equalizer, K::Compressor, K::Multiband, K::Limiter, K::Saturation, K::Utility}},
    Family{"bus", {K::Reverb, K::Delay, K::Equalizer, K::Compressor, K::Chorus, K::Limiter}},
    Family{"other", {K::Equalizer, K::Compressor, K::Reverb, K::Delay, K::Chorus, K::Saturation}},
};

/// `effect` as an EffectShape draws it (`sample`).
QVariantMap sampleOf(const core::Effect& effect) {
    return {{QStringLiteral("kind"), QString::fromUtf8(core::nameOf(effect.kind))},
            {QStringLiteral("values"), QVariantList(effect.values.begin(), effect.values.end())}};
}

/// `chain`'s, with the track it is of, none for a bus's.
const Family& familyOf(const QString& chain, const core::Track* track) {
    std::string_view name = chain == QLatin1String("master") ? "master" : "bus";
    if (track != nullptr) {
        // The instrument as its picture tells it (ADR-0474).
        const QString kind = automaticIcon(*track);
        // A synth bass is drawn as a synthesizer.
        const bool bass = kind.endsWith(QLatin1String("bass")) ||
                          (kind == QLatin1String("synth") &&
                           core::generalMidiFamily(track->instrument().midiProgram) == "Bass");
        const auto one = [&](std::initializer_list<const char*> of) {
            return std::ranges::any_of(of, [&](const char* each) { return kind == each; });
        };
        name = kind.endsWith(QLatin1String("guitar")) ||
                       one({"ukulele", "mandolin", "banjo", "lute", "shamisen"})
                   ? "guitar"
               : bass                                                     ? "bass"
               : one({"drums", "cymbal", "tom", "drum-machine", "taiko"}) ? "drums"
               : one({"voice", "choir"})                                  ? "voice"
                                                                          : "other";
    }
    return *std::ranges::find(kFamilies, name, &Family::name);
}

} // namespace

QVariantList EffectChainEditor::kinds() {
    QVariantList kinds;
    kinds.reserve(static_cast<qsizetype>(kOffered.size()));
    for (const Offered& offered : kOffered) {
        kinds.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(offered.kind))},
            {QStringLiteral("name"), formatEffectName(offered.kind)},
            {QStringLiteral("group"), tr(offered.group)},
            {QStringLiteral("about"), tr(offered.about)},
            {QStringLiteral("words"), tr(offered.words)},
        });
    }
    return kinds;
}

std::optional<core::ChainPlace> EffectChainEditor::placeNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return std::nullopt;
    }
    if (const std::optional<core::Bus> bus = busNamed(chain_)) {
        return core::ChainPlace::ofBus(*bus);
    }
    const int track = pinnedTrack_ >= 0 ? pinnedTrack_ : document_->caretTrack();
    if (track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return std::nullopt;
    }
    return core::ChainPlace::ofTrack(static_cast<std::size_t>(track));
}

const std::vector<core::Effect>* EffectChainEditor::effects() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    // Until sync() the place is the last song's or edit's, which may have had more tracks.
    if (song == nullptr || !place_ || (place_->track && *place_->track >= song->trackCount())) {
        return nullptr;
    }
    return &song->effects(*place_);
}

void EffectChainEditor::sync() {
    if (pinnedTrack_ >= 0) {
        // The track pinned, wherever the tracks around it left it.
        const std::optional<std::size_t> at = document_ && document_->editedSong() != nullptr
                                                  ? document_->trackNumbers().at(pinnedNumber_)
                                                  : std::nullopt;
        const int now = at ? static_cast<int>(*at) : -1;
        if (now != pinnedTrack_) {
            pinnedTrack_ = now;
            emit pinnedTrackChanged();
        }
    }
    const std::optional<core::ChainPlace> place = placeNow();
    const std::uint64_t number =
        place && place->track ? document_->trackNumbers().of(*place->track) : 0;
    if (place_ && (number != placeNumber_ || (number == 0 && place != place_))) {
        // What the wheel or the keys turned is not in the song until they rest:
        // it is kept where it was turned before another place shows, or given
        // up with a track that is not there any more.
        givenUp_ = place_->track &&
                   (!document_ || document_->trackNumbers().at(placeNumber_) != place_->track);
        emit historyStepping();
        givenUp_ = false;
    }
    placeNumber_ = number;
    std::vector<Row> rows;
    if (place) {
        const std::vector<core::Effect>& chain = document_->editedSong()->effects(*place);
        rows.reserve(chain.size());
        for (const core::Effect& effect : chain) {
            rows.push_back(rowOf(effect));
        }
    }
    const bool placeMoved = place != place_;
    showRows(std::move(rows), placeMoved, [&] {
        place_ = place;
        emit placeChanged();
    });
    const QString family =
        place ? QString::fromUtf8(
                    familyOf(chain_, place->track ? &document_->editedSong()->track(*place->track)
                                                  : nullptr)
                        .name)
              : QString();
    if (family_ != family) {
        family_ = family;
        emit familyChanged();
    }
}

template <typename Make>
bool EffectChainEditor::edit(Make make) {
    if (!document_ || !place_ || givenUp_ || document_->editedSong() == nullptr) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*document_->editedSong(), *place_);
    } catch (const std::exception& refused) {
        document_->refuse(failureText(refused));
        return false;
    }
    return command && document_->executeEdit(std::move(command));
}

bool EffectChainEditor::add(const QString& kind, int at) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    if (!made) {
        return false;
    }
    if (full()) {
        if (document_) {
            document_->refuse(tr("A chain holds %n effects at most.", "", most()));
        }
        return false;
    }
    const std::optional<std::size_t> before =
        at >= 0 && at < count() ? std::optional<std::size_t>(static_cast<std::size_t>(at))
                                : std::nullopt;
    // The player's own default for the kind, when they made one: the effect
    // starts from it, in the same step.
    const std::vector<double> start = ownStart(*made);
    const bool added = addingEffects(*document_, [&] {
        return edit([&](const core::Song& song, core::ChainPlace place) {
            return core::addEffect(song, place, *made, before, start);
        });
    });
    if (added) {
        setCurrent(before ? at : count() - 1);
    }
    return added;
}

void EffectChainEditor::remove(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    // The current card stays on its effect (sync()); the one taken out
    // leaves the effect after it current, or the one before at the end.
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::removeEffect(song, place, static_cast<std::size_t>(index));
    });
}

void EffectChainEditor::move(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to) {
        return;
    }
    // The current card stays on its effect, wherever the move leaves it
    // (sync()).
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::moveEffect(song, place, static_cast<std::size_t>(from),
                                static_cast<std::size_t>(to));
    });
}

void EffectChainEditor::forgetSong() {
    endChainPresetPreview();
    chainList_.clear();
    // Before the pin goes: that reads the chain, and a view kept from the last run, set
    // while no song showed, is for the first that does.
    if (place_) {
        openAs(0);
    }
    setPinnedTrack(-1);
    forgetPresets();
}

// ---- Chain presets (ADR-0413, section 7; ADR-0457) ---------------------------------

QVariantList EffectChainEditor::chainPresetList(const QString& search) {
    endChainPresetPreview();
    chainList_.clear();
    QVariantList rows;
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr) {
        return rows;
    }
    chainList_ = presetStore().chainPresets(search);
    rows.reserve(static_cast<qsizetype>(chainList_.size()));
    for (std::size_t r = 0; r < chainList_.size(); ++r) {
        const EffectPresetStore::Entry& entry = chainList_[r];
        rows.push_back(QVariantMap{
            {QStringLiteral("row"), static_cast<int>(r)},
            {QStringLiteral("title"), entry.title},
            {QStringLiteral("tags"), entry.tags.join(QStringLiteral(", "))},
            {QStringLiteral("says"),
             entry.preset ? formatPresetChainWords(*entry.preset) : QString()},
            {QStringLiteral("mine"), entry.source == EffectPresetStore::Source::Player},
            {QStringLiteral("usable"), entry.usable()},
            {QStringLiteral("problem"), entry.problem},
            {QStringLiteral("fits"), entry.preset && core::chainPresetFits(*chain, *entry.preset)},
        });
    }
    return rows;
}

QVariantMap EffectChainEditor::startingPoints() {
    // Asked for while the chain is changing, so the place is read again.
    const std::optional<core::ChainPlace> place = placeNow();
    if (!place) {
        return {};
    }
    const QVariantList rows = chainPresetList();
    const Family& family =
        familyOf(chain_, place->track ? &document_->editedSong()->track(*place->track) : nullptr);
    QVariantList mine;
    QVariantList others;
    for (std::size_t r = 0; r < chainList_.size(); ++r) {
        const EffectPresetStore::Entry& entry = chainList_[r];
        if (!entry.usable() || !entry.preset) {
            continue;
        }
        // One made for another instrument is in the list of them all.
        const std::vector<std::string>& tags = entry.preset->tags;
        const bool told = std::ranges::any_of(
            kFamilies, [&](const Family& each) { return std::ranges::contains(tags, each.name); });
        const bool own = entry.source == EffectPresetStore::Source::Player;
        if (told ? std::ranges::contains(tags, family.name) : own) {
            QVariantMap row = rows[static_cast<qsizetype>(r)].toMap();
            QVariantList held;
            for (const core::Effect& effect : entry.preset->effects) {
                held.push_back(sampleOf(effect));
            }
            row.insert(QStringLiteral("effects"), held);
            (own ? mine : others).push_back(row);
        }
    }
    QVariantList used;
    const QVariantList all = kinds();
    for (const core::EffectKind kind : family.kinds) {
        const QString name = QString::fromUtf8(core::nameOf(kind));
        const auto found = std::ranges::find_if(all, [&](const QVariant& each) {
            return each.toMap().value(QStringLiteral("kind")) == name;
        });
        if (found != all.end()) {
            QVariantMap one = found->toMap();
            one.insert(QStringLiteral("sample"), sampleOf(core::Effect::of(kind)));
            used.push_back(one);
        }
    }
    return {{QStringLiteral("family"), QString::fromUtf8(family.name)},
            {QStringLiteral("chains"), mine + others},
            {QStringLiteral("kinds"), used}};
}

bool EffectChainEditor::previewChainPreset(int row) {
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr || row < 0 || static_cast<std::size_t>(row) >= chainList_.size()) {
        return false;
    }
    const std::shared_ptr<const core::PresetFile>& preset =
        chainList_[static_cast<std::size_t>(row)].preset;
    if (!preset || !core::chainPresetFits(*chain, *preset)) {
        endChainPresetPreview();
        return false;
    }
    auto wanted = preset->effects.begin();
    for (const core::Effect& effect : *chain) {
        if (core::isReturnFader(effect)) {
            continue; // the return's level, which a preset leaves alone
        }
        const core::EffectId id = effect.id;
        auto heard =
            std::ranges::find_if(chainHeard_, [id](const auto& each) { return each.first == id; });
        if (heard == chainHeard_.end()) {
            chainHeard_.emplace_back(id, std::vector<bool>{});
            heard = chainHeard_.end() - 1;
        }
        hearValues(id, wanted->values, heard->second);
        ++wanted;
    }
    return true;
}

void EffectChainEditor::endChainPresetPreview() {
    for (auto& heard : chainHeard_) {
        endHearing(heard.first, heard.second, false);
    }
    chainHeard_.clear();
}

bool EffectChainEditor::chooseChainPreset(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= chainList_.size()) {
        return false;
    }
    const std::shared_ptr<const core::PresetFile> preset =
        chainList_[static_cast<std::size_t>(row)].preset;
    if (!preset) {
        return false;
    }
    const bool changed = addingEffects(*document_, [&] {
        return edit([&](const core::Song& song, core::ChainPlace place) {
            return core::applyChainPreset(song, place, *preset);
        });
    });
    // The effects heard are gone (their identifiers with them), or stand at
    // the preset's values already.
    for (auto& heard : chainHeard_) {
        endHearing(heard.first, heard.second, changed);
    }
    chainHeard_.clear();
    return changed;
}

bool EffectChainEditor::saveChainPresetAs(const QString& name, const QString& tags) {
    const std::vector<core::Effect>* chain = effects();
    const QString title = name.trimmed();
    if (chain == nullptr) {
        return false;
    }
    if (std::ranges::all_of(*chain, core::isReturnFader)) {
        emit presetFailed(tr("A chain with no effect makes no preset."));
        return false;
    }
    if (title.isEmpty() || title.toUtf8().size() > static_cast<qsizetype>(core::kMaxPresetName)) {
        emit presetFailed(tr("A preset needs a name of 1 to %1 characters.")
                              .arg(static_cast<int>(core::kMaxPresetName)));
        return false;
    }
    const std::optional<EffectPresetStore::Entry> had =
        presetStore().playersNamed(std::nullopt, title);
    try {
        const core::PresetFile preset =
            core::chainPresetOf(*chain, title.toStdString(), core::presetTags(tags.toStdString()));
        if (auto saved = presetStore().save(preset, had ? had->file : QString{}); !saved) {
            emit presetFailed(saved.error());
            return false;
        }
    } catch (const std::invalid_argument& refused) {
        emit presetFailed(failureText(refused));
        return false;
    }
    return true;
}

bool EffectChainEditor::hasChainPreset(const QString& name) {
    return presetStore().playersNamed(std::nullopt, name.trimmed()).has_value();
}

bool EffectChainEditor::removeChainPreset(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= chainList_.size() ||
        chainList_[static_cast<std::size_t>(row)].source != EffectPresetStore::Source::Player) {
        return false;
    }
    if (auto removed = presetStore().remove(chainList_[static_cast<std::size_t>(row)].file);
        !removed) {
        emit presetFailed(removed.error());
        return false;
    }
    chainList_.clear();
    return true;
}

// ---- What the frame reads and writes of an effect (EffectEditor) -------------

const core::Effect* EffectChainEditor::effectWithId(core::EffectId id) const {
    const std::vector<core::Effect>* chain = effects();
    if (chain == nullptr || id == 0) {
        return nullptr;
    }
    const std::optional<std::size_t> at = core::effectIndexOf(*chain, id);
    return at && *at < chain->size() ? &(*chain)[*at] : nullptr;
}

bool EffectChainEditor::writeValue(core::EffectId id, std::size_t parameter, double value) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectParameter(song, core::ChainEffectAddress{place, id}, parameter,
                                               value);
           });
}

bool EffectChainEditor::writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                                    std::string_view name) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectParameters(song, core::ChainEffectAddress{place, id}, values,
                                                name);
           });
}

QString EffectChainEditor::presetPlace() const {
    if (!place_) {
        return {};
    }
    return document_ ? keptPlace(*document_, *place_) : QString{};
}

bool EffectChainEditor::writeBypass(core::EffectId id, bool bypassed) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::bypassEffect(song, core::ChainEffectAddress{place, id}, bypassed);
           });
}

bool EffectChainEditor::writeReset(core::EffectId id, std::span<const std::size_t> places,
                                   std::span<const double> to) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::resetEffect(song, core::ChainEffectAddress{place, id}, places, to);
           });
}

bool EffectChainEditor::writeMacro(core::EffectId id, std::size_t macro, double position) {
    return effectWithId(id) != nullptr && edit([&](const core::Song& song, core::ChainPlace place) {
               return core::setEffectMacro(song, core::ChainEffectAddress{place, id}, macro,
                                           position);
           });
}

bool EffectChainEditor::hearValue(core::EffectId id, std::size_t parameter, double value) {
    if (!place_ || !document_) {
        return false;
    }
    document_->previewEffect({.place = *place_, .id = id, .parameter = parameter, .value = value});
    return true;
}

void EffectChainEditor::hearPart(core::EffectId id, std::optional<std::size_t> part) {
    if (document_ && place_) {
        document_->soloEffect({.place = *place_, .id = id, .part = part});
    }
}

core::ValueReading EffectChainEditor::valueReading() const {
    return document_ ? document_->valueReading() : core::ValueReading{};
}

bool EffectChainEditor::editOpen(const OpenEdit& make) {
    const int at = open();
    if (at < 0 || openEffectNow() == nullptr) {
        return false;
    }
    return edit([&](const core::Song& song, core::ChainPlace place) {
        return make(song, place, static_cast<std::size_t>(at));
    });
}

// ---- The view kept ----------------------------------------------------------------

QString EffectChainEditor::view() const {
    return (openId() == 0 || (track() >= 0 && track() != document_->caretTrack()))
               ? QString()
               : QStringLiteral("%1:%2").arg(chain_).arg(openId());
}

void EffectChainEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    if (!number || id == 0 || id > core::kMaxEffectId) {
        setOpenId(0);
        return;
    }
    setChain(view.left(colon));
    setOpenId(static_cast<int>(id));
}

} // namespace ghostnote::app
