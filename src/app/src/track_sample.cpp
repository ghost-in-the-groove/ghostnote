// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_sample.hpp"

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion_edit.hpp>

#include "score_document.hpp"
#include <QPainter>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using namespace std::chrono_literals;
using core::Beat;
using core::Note;
using core::NoteValue;

constexpr double kTempo = 104.0; // quarter notes a minute

Beat beatOf(NoteValue value, std::vector<Note> notes) {
    return {.duration = core::Duration(value), .notes = std::move(notes)};
}

/// Writes on the strings of a staff, counted from the lowest.
class Neck {
public:
    explicit Neck(const core::Staff& staff)
        : staff_(staff), tuning_(*staff.tuning()), spelling_(core::SpellingPreference::Sharps) {
        for (int string = 1; string <= strings(); ++string) {
            if (tuning_.openString(string).alter() < 0) {
                spelling_ = core::SpellingPreference::Flats;
            }
        }
    }

    [[nodiscard]] int strings() const { return tuning_.stringCount(); }

    /// Semitones from the string `low` to the one above it.
    [[nodiscard]] int stepOver(int low) const { return open(low + 1) - open(low); }

    [[nodiscard]] Note at(int low, int fret) const {
        return staff_.frettedNote(strings() - low, fret, spelling_);
    }

    /// The lowest string at `fret` with its fifth and octave, where a hand
    /// finds them.
    [[nodiscard]] std::vector<Note> power(int fret) const {
        constexpr int kReach = 15;
        std::vector<Note> notes{at(0, fret)};
        for (const auto& [low, above] : {std::pair(1, 7), std::pair(2, 12)}) {
            const int there = low < strings() ? open(0) + fret + above - open(low) : -1;
            if (there >= 0 && there < kReach) {
                notes.push_back(at(low, there));
            }
        }
        return notes;
    }

    /// Eighth notes, one after another.
    [[nodiscard]] std::vector<Beat> run(std::initializer_list<std::pair<int, int>> places) const {
        std::vector<Beat> beats;
        beats.reserve(places.size());
        for (const auto& [low, fret] : places) {
            beats.push_back(beatOf(NoteValue::Eighth, {at(low, fret)}));
        }
        return beats;
    }

private:
    [[nodiscard]] int open(int low) const {
        return tuning_.openString(strings() - low).midiNumber();
    }

    const core::Staff& staff_;
    const core::Tuning& tuning_;
    core::SpellingPreference spelling_;
};

std::vector<Beat> frettedBeats(const core::Staff& staff, int program) {
    constexpr int kOverdrive = 29;
    constexpr int kDistortion = 30;
    constexpr int kFifth = 7;
    const Neck neck(staff);
    const int strings = neck.strings();
    if (staff.clef() == core::Clef::Bass8vb && strings >= 2) {
        return neck.run({{0, 0}, {0, 0}, {0, 3}, {1, 0}, {1, 2}, {1, 0}, {0, 3}, {0, 0}});
    }
    if (strings >= 6 && (program == kOverdrive || program == kDistortion)) {
        std::vector<Beat> riff;
        riff.push_back(beatOf(NoteValue::Quarter, neck.power(0)));
        riff.push_back(beatOf(NoteValue::Eighth, {neck.at(0, 0)}));
        riff.push_back(beatOf(NoteValue::Eighth, {neck.at(0, 0)}));
        riff.push_back(beatOf(NoteValue::Quarter, neck.power(3)));
        riff.push_back(beatOf(NoteValue::Quarter, neck.power(5)));
        return riff;
    }
    if (strings >= 6) {
        const int high = strings - 6; // a guitar's six are the highest
        return neck.run({{0, 0},
                         {high + 2, 2},
                         {high + 3, 0},
                         {high + 4, 0},
                         {high + 5, 0},
                         {high + 4, 0},
                         {high + 3, 0},
                         {high + 2, 2}});
    }
    if (strings == 5) { // a banjo's roll
        return neck.run({{2, 0}, {3, 0}, {4, 0}, {0, 0}, {2, 0}, {3, 0}, {4, 0}, {0, 0}});
    }
    if (strings == 4 && neck.stepOver(1) == kFifth) { // a mandolin's
        return neck.run({{1, 0}, {1, 2}, {2, 0}, {2, 2}, {3, 0}, {2, 2}, {2, 0}, {1, 2}});
    }
    if (strings == 4) { // a chord of the ukulele, struck and picked
        const std::vector<Note> chord{neck.at(0, 0), neck.at(1, 0), neck.at(2, 0), neck.at(3, 3)};
        std::vector<Beat> beats{beatOf(NoteValue::Quarter, chord)};
        for (const Note& note : chord) {
            beats.push_back(beatOf(NoteValue::Eighth, {note}));
        }
        beats.push_back(beatOf(NoteValue::Quarter, chord));
        return beats;
    }
    return {beatOf(NoteValue::Whole, {neck.at(0, 0)})};
}

void addGroove(core::Song& song) {
    constexpr int kKick = 36;
    constexpr int kSnare = 38;
    constexpr int kHat = 42;
    constexpr std::array<int, 8> kUnderTheHat{kKick, 0, kSnare, 0, kKick, kKick, kSnare, 0};
    const core::Duration eighth(NoteValue::Eighth);
    song.track(0).staff(0).measure(0).voices[0].beats.assign(kUnderTheHat.size(),
                                                             Beat{.duration = eighth});
    core::Caret caret;
    for (const int drum : kUnderTheHat) {
        for (const int key : {kHat, drum}) {
            if (key == 0) {
                continue;
            }
            if (const core::Entry entry = core::enterDrum(song, caret, eighth, key, false);
                entry.command) {
                entry.command->apply(song);
            }
        }
        ++caret.beat;
    }
}

// Where a melody starts as it is written: in the middle of the staff, or where
// that instrument is at ease.
int writtenRoot(core::Clef clef, int program) {
    switch (program) {
    case 53: // voice
    case 54:
        return 65;
    case 57: // trombone
        return 53;
    case 58: // tuba
        return 41;
    case 60: // French horn
        return 67;
    default:
        break;
    }
    switch (clef) {
    case core::Clef::Bass:
    case core::Clef::Bass8vb:
        return 48;
    case core::Clef::Alto:
    case core::Clef::Tenor:
        return 60;
    default:
        return 72;
    }
}

// The key a part of an instrument that sounds `offset` semitones below what it
// reads is written in without a signature.
core::KeySignature plainKey(int offset) {
    constexpr int kFifths = 7;
    constexpr int kOctave = core::kSemitonesPerOctave;
    int fifths = ((offset * kFifths) % kOctave + kOctave) % kOctave;
    if (fifths > kOctave / 2) {
        fifths -= kOctave;
    }
    return {-fifths, core::KeyMode::Major};
}

void addNotes(core::Song& song, const core::Instrument& instrument) {
    constexpr int kTimpani = 47;
    constexpr int kChoir = 52;
    constexpr int kBrassSection = 61;
    core::Track& track = song.track(0);
    const core::KeySignature key = plainKey(instrument.writtenOffset);
    song.measureHeader(0).keySignature = key;
    const auto notes = [&](std::initializer_list<int> written) {
        std::vector<Note> made;
        made.reserve(written.size());
        for (const int midi : written) {
            made.push_back({.pitch = key.spell(core::clampMidi(midi - instrument.writtenOffset))});
        }
        return made;
    };
    std::vector<Beat>& beats = track.staff(0).measure(0).voices[0].beats;
    if (instrument.midiProgram == kTimpani) {
        for (const int midi : {48, 43, 43, 48}) {
            beats.push_back(beatOf(NoteValue::Quarter, notes({midi})));
        }
        return;
    }
    if (track.staffCount() == 1 &&
        (instrument.midiProgram == kChoir || instrument.midiProgram == kBrassSection)) {
        for (const auto& chord : {std::array{65, 69, 72}, std::array{67, 71, 74},
                                  std::array{69, 72, 76}, std::array{67, 71, 74}}) {
            beats.push_back(beatOf(NoteValue::Quarter, notes({chord[0], chord[1], chord[2]})));
        }
        return;
    }
    const int root = writtenRoot(track.staff(0).clef(), instrument.midiProgram);
    for (const auto& [step, value] :
         {std::pair(0, NoteValue::Eighth), std::pair(2, NoteValue::Eighth),
          std::pair(4, NoteValue::Eighth), std::pair(7, NoteValue::Eighth),
          std::pair(9, NoteValue::Quarter), std::pair(7, NoteValue::Eighth),
          std::pair(4, NoteValue::Eighth)}) {
        beats.push_back(beatOf(value, notes({root + step})));
    }
    if (track.staffCount() > 1) {
        track.staff(1).measure(0).voices[0].beats = {beatOf(NoteValue::Half, notes({48, 55})),
                                                     beatOf(NoteValue::Half, notes({45, 52}))};
    }
}

notation::DisplayList layOut(const core::Song& song, notation::TrackView view,
                             const notation::EngravingFont& font) {
    constexpr std::array<std::size_t, 1> kFirst{0};
    return notation::layoutSystem(song, notation::selectTracks(song, kFirst, view), font);
}

} // namespace

namespace {

// A measure of 4/4 with nothing in it but `track`'s instrument, set as it is.
core::Song measureFor(const core::Track& track) {
    std::vector<core::Staff> staves;
    staves.reserve(track.staffCount());
    for (std::size_t i = 0; i < track.staffCount(); ++i) {
        const core::Staff& own = track.staff(i);
        staves.emplace_back(own.clef(), own.tuning(), own.capo());
    }
    core::Song song;
    song.appendMeasures(1);
    song.setStartTempo(core::Tempo(kTempo));
    song.addTrack(core::Track("", track.instrument(), std::move(staves)));
    song.track(0).setPlayingStyle(track.playingStyle());
    song.track(0).setVariedTakes(track.variedTakes());
    song.track(0).setDoubled(track.doubled());
    song.track(0).setHumanTouch(track.humanTouch());
    song.track(0).setSmartArticulations(track.smartArticulations());
    return song;
}

} // namespace

core::Song trackSampleSong(const core::Track& track) {
    core::Song song = measureFor(track);
    const core::Staff& first = song.track(0).staff(0);
    if (track.instrument().kind == core::InstrumentKind::Percussion) {
        addGroove(song);
    } else if (first.isFretted()) {
        std::vector<Beat> beats = frettedBeats(first, track.instrument().midiProgram);
        song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    } else {
        addNotes(song, track.instrument());
    }
    return song;
}

Phrase trackPhrase(const core::Track& track) {
    return {.song = std::make_shared<const core::Song>(trackSampleSong(track)),
            .from = 0.0,
            .to = 4 * 60.0 / kTempo};
}

Phrase drumPhrase(const core::Track& track, core::Note stroke) {
    core::Song song = measureFor(track);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        beatOf(NoteValue::Quarter, {std::move(stroke)})};
    return {.song = std::make_shared<const core::Song>(std::move(song)),
            .from = 0.0,
            .to = 60.0 / kTempo};
}

Phrase notePhrase(const core::Track& track, int midi, int string, int fret, bool rings) {
    core::Song song = measureFor(track);
    std::size_t on = 0;
    while (string > 0 && on + 1 < song.track(0).staffCount() &&
           !song.track(0).staff(on).isFretted()) {
        ++on;
    }
    core::Staff& staff = song.track(0).staff(on);
    const bool fretted =
        staff.isFretted() && string > 0 && fret >= 0 && string <= staff.tuning()->stringCount();
    // `midi` as it is told: the tuning may be another one further on in the song.
    Note note{.pitch = core::Pitch::fromMidi(core::clampMidi(midi))};
    if (fretted) {
        note.position = {.string = static_cast<std::int8_t>(string),
                         .fret = static_cast<std::int8_t>(fret)};
    }
    staff.measure(0).voices[0].beats = {
        beatOf(rings ? NoteValue::Whole : NoteValue::Quarter, {std::move(note)})};
    return {.song = std::make_shared<const core::Song>(std::move(song)),
            .from = 0.0,
            .to = (rings ? 4 : 1) * 60.0 / kTempo};
}

notation::DisplayList trackSample(const core::Track& track, notation::TrackView view,
                                  const notation::EngravingFont& font, double wide) {
    constexpr double kPerSpace = 4.0; // Beat::room counts quarters of a space
    core::Song song = trackSampleSong(track);
    notation::DisplayList list = layOut(song, view, font);
    const double spare = wide - list.width;
    if (spare < 1.0) {
        return list;
    }
    for (Beat& beat : song.track(0).staff(0).measure(0).voices[0].beats) {
        const double share = beat.duration.length().toDouble(); // of a measure of 4/4
        beat.room = static_cast<std::int8_t>(std::clamp(std::floor(spare * share * kPerSpace), 0.0,
                                                        static_cast<double>(Beat::kMaxRoom)));
    }
    return layOut(song, view, font);
}

// ---- TrackSampleItem ------------------------------------------------------

TrackSampleItem::TrackSampleItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    tick_.setInterval(30ms);
    connect(&tick_, &QTimer::timeout, this, &TrackSampleItem::light);
}

void TrackSampleItem::set(QColor& member, const QColor& value) {
    if (member != value) {
        member = value;
        update();
        emit coloursChanged();
    }
}

void TrackSampleItem::setDraft(TrackDraft* draft) {
    if (draft_ == draft) {
        return;
    }
    if (draft_) {
        draft_->disconnect(this);
    }
    draft_ = draft;
    if (draft != nullptr) {
        connect(draft, &TrackDraft::changed, this, &TrackSampleItem::follow);
    }
    follow();
    emit draftChanged();
}

void TrackSampleItem::setLargest(double pixels) {
    if (largest_ != pixels) {
        largest_ = pixels;
        polish();
        emit largestChanged();
    }
}

// A name typed or a colour chosen changes nothing here.
void TrackSampleItem::follow() {
    std::optional<core::Track> now;
    if (draft_ && draft_->isReady()) {
        now = draft_->sound();
    }
    const int view = draft_ ? draft_->view() : -1;
    if (now != track_ || view != view_) {
        track_ = std::move(now);
        view_ = view;
        polish();
    }
}

void TrackSampleItem::geometryChange(const QRectF& now, const QRectF& before) {
    QQuickPaintedItem::geometryChange(now, before);
    if (now.size() != before.size()) {
        polish();
    }
}

void TrackSampleItem::updatePolish() {
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    list_ = {};
    strings_.clear();
    scale_ = staffLeft_ = staffTop_ = staffBottom_ = stringGap_ = 0.0;
    column_.reset();
    if (font != nullptr && track_ && width() > 0.0 && height() > 0.0) {
        const auto view = static_cast<notation::TrackView>(view_);
        constexpr double kBrace = 1.4; // staff spaces left of two staves
        const double before = track_->staffCount() > 1 ? kBrace : 0.2;
        list_ = trackSample(*track_, view, *font, 0.0);
        const double high = list_.bottom - list_.top;
        scale_ = std::min({largest_, width() / (list_.width + before), height() / high});
        list_ = trackSample(*track_, view, *font, width() / scale_ - before);
        scale_ = std::min(scale_, width() / (list_.width + before));
        staffLeft_ = before * scale_;
        top_ = (height() - (list_.bottom - list_.top) * scale_) / 2 - list_.top * scale_;
        const notation::StaffBox& first = list_.staves.front();
        const notation::StaffBox& last = list_.staves.back();
        staffTop_ = top_ + first.y * scale_;
        staffBottom_ = top_ + (last.y + last.height) * scale_;
        if (last.view == notation::StaffView::Tablature && last.lines > 1) {
            stringGap_ = last.height * scale_ / static_cast<double>(last.lines - 1);
            for (std::size_t line = 0; line < last.lines; ++line) {
                strings_.append(top_ + last.y * scale_ + static_cast<double>(line) * stringGap_);
            }
        }
    }
    update();
    emit placed();
}

void TrackSampleItem::setHeard(bool heard) {
    if (heard == tick_.isActive()) {
        return;
    }
    if (heard) {
        since_.start();
        tick_.start();
    } else {
        tick_.stop();
    }
    light();
    emit heardChanged();
}

void TrackSampleItem::light() {
    std::optional<std::size_t> now;
    if (tick_.isActive()) {
        const double measures =
            static_cast<double>(since_.elapsed()) / 1000.0 / (4 * 60.0 / kTempo);
        for (std::size_t i = 0; i < list_.columns.size() && measures < 1.0; ++i) {
            if (list_.columns[i].start.toDouble() <= measures) {
                now = i;
            }
        }
    }
    if (now != column_) {
        column_ = now;
        update();
    }
}

void TrackSampleItem::paint(QPainter* painter) {
    if (scale_ <= 0.0) {
        return;
    }
    painter->translate(staffLeft_, top_);
    ScoreDocument::painter().paint(*painter, list_, scale_, inks_);
    if (!column_ || *column_ >= list_.columns.size()) {
        return;
    }
    // Its notes again over themselves, in the other ink.
    constexpr double kNear = 1.5; // staff spaces around the column
    const double x = list_.columns[*column_].x;
    const auto isHere = [x](const auto& item) {
        return std::abs(item.origin.x - x) < kNear;
    };
    notation::DisplayList heard;
    heard.width = list_.width;
    heard.top = list_.top;
    heard.bottom = list_.bottom;
    std::ranges::copy_if(list_.glyphs, std::back_inserter(heard.glyphs), [&](const auto& glyph) {
        return glyph.role == notation::Role::Notehead && isHere(glyph);
    });
    std::ranges::copy_if(list_.texts, std::back_inserter(heard.texts), [&](const auto& text) {
        return text.role == notation::Role::FretNumber && isHere(text);
    });
    ScoreColours inks = inks_;
    inks.ink = lit_;
    ScoreDocument::painter().paint(*painter, heard, scale_, inks);
}

} // namespace ghostnote::app
