// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_draft.hpp"

#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/tuning.hpp>

#include "general_midi.hpp"
#include "instrument_catalogue.hpp"
#include "track_icons.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// What a tuning is for: "guitar" of "guitar-drop-d".
std::string_view neckOf(std::string_view tuning) {
    return tuning.substr(0, tuning.find('-'));
}

/// The standard tunings of a neck, one for each number of strings it comes with.
std::vector<core::Tuning> necks(std::string_view neck) {
    std::vector<core::Tuning> found;
    for (const std::string_view id : core::Tuning::presetNames()) {
        const core::Tuning tuning = *core::Tuning::preset(id);
        if (neckOf(id) == neck &&
            !std::ranges::contains(found, tuning.stringCount(), &core::Tuning::stringCount)) {
            found.push_back(tuning);
        }
    }
    return found;
}

QString idOf(const core::Tuning& tuning) {
    for (const std::string_view id : core::Tuning::presetNames()) {
        if (core::Tuning::preset(id) == tuning) {
            return qstring(id);
        }
    }
    return {};
}

bool hasFlats(const core::Tuning& tuning) {
    for (int string = 1; string <= tuning.stringCount(); ++string) {
        if (tuning.openString(string).alter() < 0) {
            return true;
        }
    }
    return false;
}

} // namespace

std::optional<core::Tuning> turnedString(const core::Tuning& tuning, int string, int semitones) {
    if (string < 1 || string > tuning.stringCount()) {
        return std::nullopt;
    }
    std::vector<core::Pitch> open;
    for (int s = 1; s <= tuning.stringCount(); ++s) {
        open.push_back(tuning.openString(s));
    }
    core::Pitch& turned = open[static_cast<std::size_t>(string - 1)];
    const int note = turned.midiNumber() + semitones;
    if (note < TrackDraft::kLowestString || note > TrackDraft::kHighestString) {
        return std::nullopt;
    }
    turned = core::Pitch::fromMidi(note, hasFlats(tuning) ? core::SpellingPreference::Flats
                                                          : core::SpellingPreference::Sharps);
    return core::Tuning(std::span<const core::Pitch>(open));
}

void TrackDraft::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    if (document != nullptr) {
        // Another track may have taken the name or the colour.
        connect(document, &ScoreDocument::songChanged, this, &TrackDraft::changed);
    }
    emit documentChanged();
    emit changed();
}

QString TrackDraft::preset() const {
    return preset_ != nullptr ? qstring(preset_->id) : QString();
}

QString TrackDraft::instrument() const {
    return preset_ != nullptr ? instrumentPresetName(preset_->id) : QString();
}

// ---- What it is called and looks like -------------------------------------

QString TrackDraft::freeName() const {
    const QString plain = instrument();
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || plain.isEmpty()) {
        return plain;
    }
    const auto isTaken = [song](const std::string& name) {
        for (std::size_t t = 0; t < song->trackCount(); ++t) {
            if (song->track(t).name() == name) {
                return true;
            }
        }
        return false;
    };
    QString free = plain;
    for (int number = 2; isTaken(free.toStdString()); ++number) {
        free = QStringLiteral("%1 %2").arg(plain).arg(number);
    }
    return free;
}

QString TrackDraft::name() const {
    return name_ ? *name_ : freeName();
}

void TrackDraft::setName(const QString& name) {
    if (name != this->name()) {
        name_ = name;
        emit changed();
    }
}

QString TrackDraft::shortName() const {
    if (shortName_) {
        return *shortName_;
    }
    return preset_ != nullptr ? instrumentPresetShortName(preset_->id) : QString();
}

void TrackDraft::setShortName(const QString& name) {
    if (name != shortName()) {
        shortName_ = name;
        emit changed();
    }
}

QColor TrackDraft::colour() const {
    if (colour_) {
        return *colour_;
    }
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    const core::Colour next =
        song != nullptr ? core::nextTrackColour(*song) : core::trackColours().front();
    return {next.red, next.green, next.blue};
}

void TrackDraft::setColour(const QColor& colour) {
    if (colour.isValid() && colour != this->colour()) {
        colour_ = colour;
        emit changed();
    }
}

QString TrackDraft::icon() const {
    if (!icon_.isEmpty() || preset_ == nullptr) {
        return icon_;
    }
    // A preset's own drawing stands while it sounds as it came.
    const QString own = instrumentPresetIcon(*preset_);
    const QString usual = automaticIcon(sound());
    return program_ == preset_->midiProgram &&
                   own != automaticIcon(core::Track::fromPreset(*preset_))
               ? own
               : usual;
}

QStringList TrackDraft::icons() const {
    if (preset_ == nullptr) {
        return {};
    }
    const QString usual = automaticIcon(sound());
    QStringList keys{instrumentPresetIcon(*preset_)};
    for (const QString& key : QStringList{usual} + iconAlternatives(usual)) {
        if (!keys.contains(key)) {
            keys.append(key);
        }
    }
    return keys;
}

void TrackDraft::setIcon(const QString& key) {
    if (key != icon() && icons().contains(key)) {
        icon_ = key;
        emit changed();
    }
}

// ---- What it plays --------------------------------------------------------

QString TrackDraft::kind() const {
    return preset_ != nullptr ? qstring(core::nameOf(preset_->kind)) : QString();
}

void TrackDraft::setProgram(int program) {
    const int sane = core::clampMidi(program);
    if (preset_ != nullptr && preset_->kind != core::InstrumentKind::Percussion &&
        sane != program_) {
        program_ = sane;
        emit changed();
    }
}

QString TrackDraft::soundName() const {
    if (preset_ == nullptr) {
        return {};
    }
    return preset_->kind == core::InstrumentKind::Percussion ? tr("General MIDI drum kit")
                                                             : app::soundName(program_);
}

void TrackDraft::setView(int view) {
    const auto chosen = static_cast<ScoreDocument::View>(
        std::clamp(view, 0, static_cast<int>(ScoreDocument::View::Both)));
    if (isFretted() && chosen != view_) {
        view_ = chosen;
        emit changed();
    }
}

bool TrackDraft::isBass() const {
    return preset_ != nullptr && neckOf(preset_->tuningPreset) == "bass";
}

QVariantList TrackDraft::stringChoices() const {
    // The six pairs of a twelve-string guitar are tuned as one string each.
    if (!isFretted() || preset_->id == "twelve-string-guitar") {
        return {};
    }
    const std::vector<core::Tuning> found = necks(neckOf(preset_->tuningPreset));
    QVariantList counts;
    if (found.size() > 1) {
        for (const core::Tuning& tuning : found) {
            counts.append(tuning.stringCount());
        }
    }
    return counts;
}

void TrackDraft::setStrings(int count) {
    if (count == strings() || !stringChoices().contains(count)) {
        return;
    }
    const std::vector<core::Tuning> found = necks(neckOf(preset_->tuningPreset));
    tuning_ = *std::ranges::find(found, count, &core::Tuning::stringCount);
    emit changed();
}

void TrackDraft::setCapo(int fret) {
    const int sane = takesCapo() ? std::clamp(fret, 0, kMaxCapo) : 0;
    if (sane != capo_) {
        capo_ = sane;
        emit changed();
    }
}

bool TrackDraft::takesCapo() const {
    return isFretted() && !isBass();
}

QString TrackDraft::tuning() const {
    return tuning_ ? QString::fromStdString(tuning_->toString()) : QString();
}

QString TrackDraft::tuningName() const {
    if (!tuning_) {
        return {};
    }
    const QString id = idOf(*tuning_);
    return id.isEmpty() ? tr("Custom") : app::tuningName(id.toStdString());
}

QVariantList TrackDraft::tunings() const {
    QVariantList found;
    if (!tuning_) {
        return found;
    }
    for (const std::string_view id : core::Tuning::presetNames()) {
        const core::Tuning tuning = *core::Tuning::preset(id);
        if (neckOf(id) == neckOf(preset_->tuningPreset) && tuning.stringCount() == strings()) {
            found.append(QVariantMap{
                {QStringLiteral("id"), qstring(id)},
                {QStringLiteral("name"), app::tuningName(id)},
                {QStringLiteral("notes"), QString::fromStdString(tuning.toString())},
            });
        }
    }
    return found;
}

QStringList TrackDraft::openStrings() const {
    QStringList notes;
    for (int string = 1; string <= strings(); ++string) {
        notes.append(QString::fromStdString(tuning_->openString(string).toString()));
    }
    return notes;
}

QString TrackDraft::tune(const QString& text) {
    if (!tuning_) {
        return {};
    }
    const std::string simple = text.simplified().toStdString();
    std::optional<core::Tuning> read = core::Tuning::preset(simple);
    if (!read) {
        read = core::Tuning::parse(simple);
    }
    if (!read) {
        return tr("Write the strings from low to high, like D2 A2 D3 G3 B3 E4.");
    }
    if (read->stringCount() != strings()) {
        return tr("That is %n string(s), and this track has %1.", "", read->stringCount())
            .arg(strings());
    }
    if (*read != *tuning_) {
        tuning_ = *read;
        emit changed();
    }
    return {};
}

void TrackDraft::turn(int string, int semitones) {
    auto turned = tuning_ && semitones != 0 ? turnedString(*tuning_, string, semitones)
                                            : std::optional<core::Tuning>{};
    if (turned) {
        tuning_ = *std::move(turned);
        emit changed();
    }
}

bool TrackDraft::choosesStaves() const {
    return preset_ != nullptr &&
           (preset_->staffCount > 1 || preset_->kind == core::InstrumentKind::Keyboard);
}

void TrackDraft::setStaves(int count) {
    const int sane = std::clamp(count, 1, 2);
    if (choosesStaves() && sane != staves_) {
        staves_ = sane;
        emit changed();
    }
}

QString TrackDraft::transposition() const {
    if (preset_ == nullptr || core::hasOctave(preset_->clefs[0])) {
        return {}; // the clef says it
    }
    switch (preset_->writtenOffset) {
    case 2:
        return tr("Sounds a tone lower than written");
    case 7:
        return tr("Sounds a fifth lower than written");
    case 9:
        return tr("Sounds a sixth lower than written");
    case 14:
        return tr("Sounds a ninth lower than written");
    case 21:
        return tr("Sounds an octave and a sixth lower than written");
    case -12:
        return tr("Sounds an octave higher than written");
    case -24:
        return tr("Sounds two octaves higher than written");
    default:
        return {};
    }
}

// ---- The track ------------------------------------------------------------

core::Track TrackDraft::sound() const {
    std::vector<core::Staff> staves;
    if (staves_ > 1) {
        staves = {core::Staff(core::Clef::Treble), core::Staff(core::Clef::Bass)};
    } else {
        staves.emplace_back(preset_->clefs[0], tuning_, capo_);
    }
    return {std::string(),
            core::Instrument{.name = std::string(preset_->name),
                             .kind = preset_->kind,
                             .midiProgram = program_,
                             .writtenOffset = preset_->writtenOffset},
            std::move(staves)};
}

core::Track TrackDraft::track() const {
    core::Track track = sound();
    const QString given = name().trimmed();
    track.setName((given.isEmpty() ? freeName() : given).toStdString());
    track.setShortName(shortName().trimmed().toStdString());
    const QColor seen = colour();
    track.setColour({.red = static_cast<std::uint8_t>(seen.red()),
                     .green = static_cast<std::uint8_t>(seen.green()),
                     .blue = static_cast<std::uint8_t>(seen.blue())});
    if (const QString key = icon(); key != automaticIcon(track)) {
        track.setIcon(key.toStdString());
    }
    return track;
}

void TrackDraft::choose(const QString& preset, const QString& tuning) {
    const core::InstrumentPreset* found = core::findInstrumentPreset(preset.toStdString());
    if (found == nullptr) {
        return;
    }
    preset_ = found;
    program_ = found->midiProgram;
    icon_.clear();
    capo_ = 0;
    staves_ = found->staffCount;
    tuning_.reset();
    if (!found->tuningPreset.empty()) {
        tuning_ = core::Tuning::preset(tuning.toStdString());
        if (!tuning_) {
            tuning_ = core::Tuning::preset(found->tuningPreset);
        }
    }
    view_ = tuning_ ? ScoreDocument::View::Both : ScoreDocument::View::Standard;
    emit changed();
}

void TrackDraft::forget() {
    name_.reset();
    shortName_.reset();
    colour_.reset();
    emit changed();
}

int TrackDraft::add() {
    if (!document_ || preset_ == nullptr) {
        return -1;
    }
    const int at = document_->appendTrack(track(), static_cast<notation::TrackView>(view_));
    if (at >= 0) {
        forget();
    }
    return at;
}

} // namespace ghostnote::app
