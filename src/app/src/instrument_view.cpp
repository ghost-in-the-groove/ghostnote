// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_view.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "score_common.hpp"
#include <QChar>
#include <QLatin1Char>
#include <QLatin1StringView>
#include <QLocale>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kOnsetEpsilonSeconds = 1e-6;
constexpr double kChordSeconds = 0.1; // no hand takes longer over a chord
constexpr double kDefaultLookbackSeconds = 16.0;
constexpr double kLookbackMeasureMultiplier = 8.0;
constexpr std::array<int, 7> kNaturalSemitones{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMajorScaleIntervals{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMinorScaleIntervals{0, 2, 3, 5, 7, 8, 10};
/// How far back a chord symbol is looked for, on each frame of playback.
/// shortcut: one held for longer is not found, an index of them would.
constexpr std::size_t kChordLookback = 32;
/// The measures whose notes choose the range shown and make a voice's line.
constexpr std::size_t kPassageMeasures = 4;
constexpr std::array<int, 5> kKeyCounts{25, 49, 61, 76, 88};
constexpr std::array<std::string_view, 15> kBodyNames{
    "none",      "guitar",     "bass",  "folk",      "fretless", "piano",   "other", "marimba",
    "xylophone", "vibraphone", "flute", "saxophone", "clarinet", "trumpet", "voice"};

[[nodiscard]] constexpr int positiveModulo(int value, int modulus) noexcept {
    return ((value % modulus) + modulus) % modulus;
}

[[nodiscard]] constexpr bool isBlackKey(int midi) noexcept {
    switch (positiveModulo(midi, core::kSemitonesPerOctave)) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] QString qstringFromView(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A bowed instrument's open strings, the highest first: its staff has none.
[[nodiscard]] std::vector<int> bowedStrings(int program) {
    switch (program) {
    case 40:
        return {76, 69, 62, 55};
    case 41:
        return {69, 62, 55, 48};
    case 42:
        return {57, 50, 43, 36};
    default:
        return {43, 38, 33, 28};
    }
}

/// Puts notes without a string on a neck: from the highest, each on the highest
/// string left that reaches it, as near the nut as it goes.
void placeOnStrings(std::vector<InstrumentNote>& notes, const std::vector<int>& strings) {
    std::ranges::sort(notes, std::ranges::greater{}, &InstrumentNote::midi);
    std::size_t next = 0;
    for (InstrumentNote& note : notes) {
        while (next < strings.size() && strings[next] > note.midi) {
            ++next;
        }
        if (next == strings.size()) {
            return;
        }
        note.string = static_cast<int>(next) + 1;
        note.fret = note.midi - strings[next];
        ++next;
    }
}

[[nodiscard]] bool isPercussionTrack(const core::Song& song, std::size_t trackIdx) noexcept {
    if (trackIdx >= song.trackCount()) {
        return true;
    }
    return song.track(trackIdx).instrument().kind == core::InstrumentKind::Percussion;
}

[[nodiscard]] std::size_t resolvePrimaryStaff(const core::Track& track,
                                              std::size_t requestedStaff) noexcept {
    const std::size_t clamped = requestedStaff < track.staffCount() ? requestedStaff : 0;
    if (track.staff(clamped).isFretted()) {
        return clamped;
    }
    for (std::size_t s = 0; s < track.staffCount(); ++s) {
        if (track.staff(s).isFretted()) {
            return s;
        }
    }
    return clamped;
}

[[nodiscard]] const core::Tuning* tuningForMeasure(const core::Staff& staff,
                                                   std::size_t measure) noexcept {
    if (!staff.isFretted()) {
        return nullptr;
    }
    if (measure < staff.measureCount()) {
        return staff.tuningAt(measure);
    }
    return staff.tuning() ? &*staff.tuning() : nullptr;
}

[[nodiscard]] const std::array<QString, 12>& pitchClassLabels(const core::KeySignature& key,
                                                              InstrumentLabelMode mode) {
    // Asked for on every frame of playback, for a key and a mode that hardly change.
    thread_local std::optional<std::pair<core::KeySignature, InstrumentLabelMode>> made;
    thread_local std::array<QString, 12> labels{};
    if (made != std::pair{key, mode}) {
        for (int pc = 0; pc < core::kSemitonesPerOctave; ++pc) {
            labels[static_cast<std::size_t>(pc)] = instrumentPitchClassLabel(60 + pc, key, mode);
        }
        made = std::pair{key, mode};
    }
    return labels;
}

[[nodiscard]] QString labelForMidi(int midi, const std::array<QString, 12>& labels,
                                   InstrumentLabelMode mode) {
    if (mode == InstrumentLabelMode::Midi) {
        return QString::number(midi);
    }
    return labels[static_cast<std::size_t>(positiveModulo(midi, core::kSemitonesPerOctave))];
}

struct WrittenNoteInfo {
    const core::Staff* staff = nullptr;
    const core::Note* note = nullptr;
};

[[nodiscard]] WrittenNoteInfo resolveWrittenNote(const core::Song& song,
                                                 const audio::PlayedNote& played) noexcept {
    if (played.track >= song.trackCount() || played.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Track& trackObj = song.track(played.track);
    if (played.staff >= trackObj.staffCount()) {
        return {};
    }
    const core::Staff& staffObj = trackObj.staff(played.staff);
    if (played.measure >= staffObj.measureCount()) {
        return {.staff = &staffObj, .note = nullptr};
    }
    const std::size_t sourceMeasure = core::repeatSource(song, staffObj, played.measure);
    if (sourceMeasure >= staffObj.measureCount()) {
        return {.staff = &staffObj, .note = nullptr};
    }
    const core::Voice& voiceObj = staffObj.measure(sourceMeasure).voices[played.voice];
    if (played.beat >= voiceObj.beats.size()) {
        return {.staff = &staffObj, .note = nullptr};
    }
    const core::Beat& beatObj = voiceObj.beats[played.beat];
    if (played.grace == 0) {
        if (played.note >= beatObj.notes.size()) {
            return {.staff = &staffObj, .note = nullptr};
        }
        return {.staff = &staffObj, .note = &beatObj.notes[played.note]};
    }
    const std::size_t graceIdx = static_cast<std::size_t>(played.grace - 1U);
    if (graceIdx >= beatObj.graces.size() || played.note >= beatObj.graces[graceIdx].notes.size()) {
        return {.staff = &staffObj, .note = nullptr};
    }
    return {.staff = &staffObj, .note = &beatObj.graces[graceIdx].notes[played.note]};
}

[[nodiscard]] InstrumentNote makeWrittenInstrumentNote(std::size_t trackIdx, const core::Note& note,
                                                       const core::Staff& staffObj,
                                                       const std::array<QString, 12>& labels,
                                                       InstrumentLabelMode labelMode) {
    const int midi = note.pitch.midiNumber();
    int string = 0;
    int fret = -1;
    if (staffObj.isFretted() && note.position) {
        string = note.position->string;
        fret = note.position->fret;
    }
    return {.track = trackIdx,
            .midi = midi,
            .string = string,
            .fret = fret,
            .finger = note.effects.fingering,
            .tied = note.effects.tiedFromPrevious,
            .dead = note.effects.deadNote,
            .label = labelForMidi(midi, labels, labelMode)};
}

[[nodiscard]] InstrumentNote makePlayedInstrumentNote(const core::Song& song,
                                                      const audio::PlayedNote& played,
                                                      std::size_t activeMeasure,
                                                      const std::array<QString, 12>& labels,
                                                      InstrumentLabelMode labelMode) {
    const WrittenNoteInfo written = resolveWrittenNote(song, played);
    int string = 0;
    int fret = -1;
    core::Finger finger = core::Finger::None;
    bool tied = false;
    bool dead = played.touch == audio::Touch::Dead;

    if (written.note != nullptr) {
        finger = written.note->effects.fingering;
        tied = written.note->effects.tiedFromPrevious;
        dead = dead || written.note->effects.deadNote;
    }

    if (written.staff != nullptr && written.staff->isFretted()) {
        if (written.note != nullptr && written.note->position) {
            string = written.note->position->string;
            fret = written.note->position->fret;
            // A trill's other note is fretted beside it; a harmonic only sounds higher.
            if (written.note->effects.harmonic.kind == core::HarmonicKind::None) {
                fret = std::max(-1, fret + played.key - written.note->pitch.midiNumber());
            }
        } else if (played.string > 0) {
            string = played.string;
            const std::size_t tuningMeasure =
                played.measure < written.staff->measureCount() ? played.measure : activeMeasure;
            if (const core::Tuning* tuning = tuningForMeasure(*written.staff, tuningMeasure);
                tuning != nullptr) {
                fret = tuning->fretFor(string, played.key, written.staff->capo()).value_or(-1);
            }
        }
    }

    return {.track = played.track,
            .midi = played.key,
            .string = string,
            .fret = fret,
            .finger = finger,
            .tied = tied,
            .dead = dead,
            .label = labelForMidi(played.key, labels, labelMode)};
}

[[nodiscard]] core::Fraction voiceBeatStart(const core::Voice& voice, std::size_t beatIndex) {
    const std::size_t limit = std::min(beatIndex, voice.beats.size());
    core::Fraction start{};
    for (std::size_t b = 0; b < limit; ++b) {
        start += voice.beats[b].duration.length();
    }
    return start;
}

[[nodiscard]] std::string_view
findLatestChordInTrack(const core::Song& song, const core::Track& track, std::size_t primaryStaff,
                       std::size_t activeMeasure, std::optional<core::Fraction> maxOffset,
                       std::optional<double> maxShare) {
    if (song.measureCount() == 0 || track.staffCount() == 0) {
        return {};
    }
    const std::size_t cappedMeasure = std::min(activeMeasure, song.measureCount() - 1);

    auto searchStaffMeasure = [&](const core::Staff& staff, std::size_t measure,
                                  bool limitActive) -> std::string_view {
        if (measure >= staff.measureCount()) {
            return {};
        }
        const std::size_t srcM = core::repeatSource(song, staff, measure);
        if (srcM >= staff.measureCount()) {
            return {};
        }
        const core::Measure& mObj = staff.measure(srcM);
        const core::Fraction mLen = song.measureHeader(measure).timeSignature.measureLength();

        std::string_view bestName;
        core::Fraction bestOffset{-1, 1};
        double bestShare = -1.0;

        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            const std::vector<core::Beat>& beats = mObj.voices[v].beats;
            if (std::ranges::none_of(
                    beats, [](const core::Beat& beat) { return static_cast<bool>(beat.chord); })) {
                continue; // most measures of a song: nothing to time
            }
            core::Fraction cursor{};
            for (const core::Beat& beat : beats) {
                const core::Fraction dur = beat.duration.length();
                if (beat.chord) {
                    if (!limitActive) {
                        if (cursor > bestOffset) {
                            bestOffset = cursor;
                            bestName = beat.chord->name;
                        }
                    } else if (maxOffset) {
                        if (cursor <= *maxOffset && cursor > bestOffset) {
                            bestOffset = cursor;
                            bestName = beat.chord->name;
                        }
                    } else if (maxShare) {
                        const double beatShare =
                            mLen > core::Fraction{} ? (cursor / mLen).toDouble() : 0.0;
                        if (beatShare <= *maxShare + kOnsetEpsilonSeconds &&
                            beatShare > bestShare) {
                            bestShare = beatShare;
                            bestName = beat.chord->name;
                        }
                    }
                }
                cursor += dur;
            }
        }
        return bestName;
    };

    const std::size_t oldest = cappedMeasure - std::min(cappedMeasure, kChordLookback);
    for (std::size_t m = cappedMeasure + 1; m-- > oldest;) {
        const bool isCurrent = (m == cappedMeasure);
        if (primaryStaff < track.staffCount()) {
            const std::string_view found =
                searchStaffMeasure(track.staff(primaryStaff), m, isCurrent);
            if (!found.empty()) {
                return found;
            }
        }
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            if (s == primaryStaff) {
                continue;
            }
            const std::string_view found = searchStaffMeasure(track.staff(s), m, isCurrent);
            if (!found.empty()) {
                return found;
            }
        }
    }
    return {};
}

[[nodiscard]] bool rectContainsInclusive(const QRectF& rect, double x, double y) noexcept {
    return x >= rect.left() && x <= rect.right() && y >= rect.top() && y <= rect.bottom();
}

} // namespace

QString instrumentBodyName(InstrumentBody body) {
    return qstringFromView(kBodyNames[static_cast<std::size_t>(body)]);
}

InstrumentBody instrumentBody(const core::Instrument& instrument, const core::Tuning* tuning) {
    const int program = instrument.midiProgram;
    const auto among = [program](int first, int last) {
        return program >= first && program <= last;
    };
    if (program == 35 && tuning != nullptr) {
        return InstrumentBody::Fretless;
    }
    if (among(40, 43)) {
        return InstrumentBody::Fretless;
    }
    if (tuning != nullptr) {
        // A bass may play through any sound: its strings say so too.
        return among(32, 39) || core::frettedClef(*tuning) == core::Clef::Bass8vb
                   ? InstrumentBody::Bass
               : tuning->stringCount() >= 6 ? InstrumentBody::Guitar
                                            : InstrumentBody::Folk;
    }
    switch (program) {
    case 9:
    case 11:
        return InstrumentBody::Vibraphone;
    case 12:
        return InstrumentBody::Marimba;
    case 13:
        return InstrumentBody::Xylophone;
    case 52:
    case 53:
    case 54:
        return InstrumentBody::Voice;
    case 56:
    case 59:
        return InstrumentBody::Trumpet;
    case 64:
    case 65:
    case 66:
    case 67:
        return InstrumentBody::Saxophone;
    case 71:
        return InstrumentBody::Clarinet;
    case 72:
    case 73:
        return InstrumentBody::Flute;
    default:
        // Pianos, organs, accordions and synthesizers have keys.
        return among(0, 7) || among(16, 21) || program == 23 || among(80, 103)
                   ? InstrumentBody::Piano
                   : InstrumentBody::Other;
    }
}

namespace {

[[nodiscard]] InstrumentViewKind kindOf(InstrumentBody body, bool keyboard) {
    switch (body) {
    case InstrumentBody::None:
        return InstrumentViewKind::None;
    case InstrumentBody::Piano:
    case InstrumentBody::Other:
        return InstrumentViewKind::Keyboard;
    case InstrumentBody::Guitar:
    case InstrumentBody::Bass:
    case InstrumentBody::Folk:
    case InstrumentBody::Fretless:
        return keyboard ? InstrumentViewKind::Keyboard : InstrumentViewKind::Fretboard;
    case InstrumentBody::Marimba:
    case InstrumentBody::Xylophone:
    case InstrumentBody::Vibraphone:
        return keyboard ? InstrumentViewKind::Keyboard : InstrumentViewKind::Bars;
    case InstrumentBody::Voice:
        return keyboard ? InstrumentViewKind::Keyboard : InstrumentViewKind::Voice;
    case InstrumentBody::Flute:
    case InstrumentBody::Saxophone:
    case InstrumentBody::Clarinet:
    case InstrumentBody::Trumpet:
        return keyboard ? InstrumentViewKind::Keyboard : InstrumentViewKind::Wind;
    }
    return InstrumentViewKind::None;
}

/// Calls `take(key, value)` with each "key=value" of `text`.
template <typename Take>
void eachOption(QStringView text, Take take) {
    for (const QStringView raw : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const qsizetype eq = raw.indexOf(QLatin1Char('='));
        const QStringView key = raw.first(std::max<qsizetype>(0, eq)).trimmed();
        const QStringView value = raw.sliced(eq + 1).trimmed();
        const auto plain = [](QStringView word) {
            return !word.isEmpty() && std::ranges::all_of(word, [](QChar letter) {
                return letter.isLetterOrNumber() || letter == u'.' || letter == u'-';
            });
        };
        if (plain(key) && plain(value)) {
            take(key, value);
        }
    }
}

[[nodiscard]] bool ofEachBody(QStringView key) {
    constexpr std::array<QStringView, 6> kOwn{u"view",  u"style", u"material",
                                              u"frets", u"keys",  u"named"};
    return std::ranges::find(kOwn, key) != kOwn.end();
}

} // namespace

InstrumentViewOptions InstrumentViewOptions::decode(const QString& text, InstrumentBody body) {
    constexpr std::array<QStringView, 5> kLabels{u"none", u"letters", u"degrees", u"solfege",
                                                 u"midi"};
    constexpr std::array<QStringView, 3> kOverlays{u"none", u"scale", u"chord"};
    constexpr std::array<QStringView, 3> kNamed{u"all", u"c", u"played"};
    InstrumentViewOptions options;
    options.labelMode = instrumentNames(InstrumentLabelMode::None);
    if (body == InstrumentBody::Fretless) {
        options.frets = kDefaultPositions;
    }
    const auto choose = [](const auto& names, QStringView value, auto& chosen) {
        if (const auto found = std::ranges::find(names, value); found != names.end()) {
            chosen = static_cast<std::remove_reference_t<decltype(chosen)>>(found - names.begin());
        }
    };
    const auto turn = [](QStringView value, bool& on) {
        if (value == u"1" || value == u"0") {
            on = value == u"1";
        }
    };
    const auto count = [](QStringView value, int most, int& chosen) {
        bool read = false;
        if (const int number = value.toInt(&read); read && number >= 0 && number <= most) {
            chosen = number;
        }
    };
    const QString own = instrumentBodyName(body) + u'.';
    std::optional<InstrumentNamed> named;
    std::optional<int> keys;
    eachOption(text, [&](QStringView key, QStringView value) {
        if (key == u"next") {
            turn(value, options.showNextNotes);
        } else if (key == u"others") {
            turn(value, options.showOtherTracks);
        } else if (key == u"hand") {
            turn(value, options.showHand);
        } else if (key == u"sound") {
            turn(value, options.keySound);
        } else if (key == u"pedals") {
            turn(value, options.pedals);
        } else if (key == u"left") {
            turn(value, options.leftHanded);
        } else if (key == u"labels") {
            choose(kLabels, value, options.labelMode);
        } else if (key == u"overlay") {
            choose(kOverlays, value, options.overlayMode);
        } else if (!key.startsWith(own)) {
            return;
        } else if (const QStringView mine = key.sliced(own.size()); mine == u"view") {
            options.keyboard = value == u"keyboard";
        } else if (mine == u"style") {
            count(value, 3, options.style);
        } else if (mine == u"material") {
            count(value, 3, options.material);
        } else if (mine == u"frets") {
            count(value, kLastFret, options.frets);
        } else if (mine == u"keys") {
            int chosen = -1;
            count(value, 88, chosen);
            if (chosen == 0 || std::ranges::find(kKeyCounts, chosen) != kKeyCounts.end()) {
                keys = chosen;
            }
        } else if (mine == u"named") {
            InstrumentNamed chosen{};
            choose(kNamed, value, chosen);
            named = chosen;
        }
    });
    if (kindOf(body, options.keyboard) == InstrumentViewKind::Keyboard) {
        // Classic, modern, realistic and study.
        constexpr std::array<int, 4> kKeys{49, 61, 88, 25};
        constexpr std::array<InstrumentNamed, 4> kNames{
            InstrumentNamed::OnlyC, InstrumentNamed::Played, InstrumentNamed::OnlyC,
            InstrumentNamed::All};
        const auto style = static_cast<std::size_t>(std::max(0, options.style));
        options.keys = kKeys[style];
        options.named = kNames[style];
    }
    options.keys = keys.value_or(options.keys);
    options.named = named.value_or(options.named);
    return options;
}

QString plainInstrumentOptions(const QString& text) {
    QStringList kept;
    eachOption(text, [&](QStringView key, QStringView value) {
        kept.append(key.toString() + u'=' + value.toString());
    });
    return kept.join(u';');
}

QString withInstrumentOption(const QString& text, InstrumentBody body, const QString& key,
                             const QString& value) {
    const QString own = instrumentBodyName(body) + u'.';
    const QString name = ofEachBody(key) ? own + key : key;
    // A style and a view start with what is theirs.
    const auto goesWith = [&](QStringView other) {
        return other.startsWith(own) && ((key == u"view" && other.sliced(own.size()) != u"frets") ||
                                         (key == u"style" && other.sliced(own.size()) != u"frets" &&
                                          other.sliced(own.size()) != u"view"));
    };
    QStringList kept;
    eachOption(text, [&](QStringView other, QStringView was) {
        if (other != name && !goesWith(other)) {
            kept.append(other.toString() + u'=' + was.toString());
        }
    });
    if (!value.isEmpty()) {
        kept.append(name + u'=' + value);
    }
    return kept.join(u';');
}

std::array<bool, 6> instrumentFingering(InstrumentBody body, int written) noexcept {
    std::array<bool, 6> down{};
    if (body == InstrumentBody::Trumpet) {
        // From F sharp 3 to C6; a bit for each valve, the first one the lowest.
        constexpr int kLowest = 54;
        constexpr std::array<std::uint8_t, 31> kValves{7, 5, 6, 3, 1, 2, 0, 7, 5, 6, 3,
                                                       1, 2, 0, 6, 3, 1, 2, 0, 3, 1, 2,
                                                       0, 1, 2, 0, 6, 3, 1, 2, 0};
        const int last = kLowest + static_cast<int>(kValves.size()) - 1;
        while (written < kLowest) {
            written += core::kSemitonesPerOctave;
        }
        while (written > last) {
            written -= core::kSemitonesPerOctave;
        }
        const std::uint8_t valves = kValves[static_cast<std::size_t>(written - kLowest)];
        for (std::size_t i = 0; i < 3; ++i) {
            down[i] = ((valves >> i) & 1U) != 0U;
        }
        return down;
    }
    // From C: a flute and a saxophone have the same in every octave.
    constexpr std::array<int, 12> kShut{1, 0, 6, 6, 5, 4, 4, 3, 3, 2, 1, 1};
    int shut = 0;
    if (body != InstrumentBody::Clarinet) {
        shut = kShut[static_cast<std::size_t>(positiveModulo(written, core::kSemitonesPerOctave))];
    } else {
        // Its second register is a twelfth over the first, which goes from E3 to
        // the open notes over E4.
        const int first = written >= 71 ? written - 19 : written;
        shut = first < 56 ? 6
               : first > 64
                   ? 0
                   : kShut[static_cast<std::size_t>((first + 7) % core::kSemitonesPerOctave)];
    }
    std::ranges::fill_n(down.begin(), shut, true);
    return down;
}

QString instrumentPitchClassLabel(int midi, const core::KeySignature& key,
                                  InstrumentLabelMode mode) {
    if (mode == InstrumentLabelMode::None) {
        return {};
    }
    const int pc = positiveModulo(midi, core::kSemitonesPerOctave);
    if (mode == InstrumentLabelMode::Midi) {
        return QString::number(midi);
    }
    if (mode == InstrumentLabelMode::NoteNames) {
        return pitchName(key.spell(60 + pc));
    }
    if (mode == InstrumentLabelMode::Solfege) {
        constexpr std::array<QStringView, 7> kSyllables{u"Do",  u"Re", u"Mi", u"Fa",
                                                        u"Sol", u"La", u"Si"};
        const core::Pitch pitch = key.spell(60 + pc);
        return kSyllables[static_cast<std::size_t>(pitch.step())] + pitchName(pitch).sliced(1);
    }
    const int tonicPc =
        positiveModulo(kNaturalSemitones[static_cast<std::size_t>(key.tonic())] + key.tonicAlter(),
                       core::kSemitonesPerOctave);
    const int degree = positiveModulo(pc - tonicPc, core::kSemitonesPerOctave);
    const QString sharp = QString(QChar(0x266F));
    const QString flat = QString(QChar(0x266D));
    switch (degree) {
    case 0:
        return QStringLiteral("1");
    case 1:
        return flat + QStringLiteral("2");
    case 2:
        return QStringLiteral("2");
    case 3:
        return flat + QStringLiteral("3");
    case 4:
        return QStringLiteral("3");
    case 5:
        return QStringLiteral("4");
    case 6:
        return key.fifths() >= 0 ? sharp + QStringLiteral("4") : flat + QStringLiteral("5");
    case 7:
        return QStringLiteral("5");
    case 8:
        return flat + QStringLiteral("6");
    case 9:
        return QStringLiteral("6");
    case 10:
        return flat + QStringLiteral("7");
    case 11:
        return QStringLiteral("7");
    default:
        return {};
    }
}

InstrumentLabelMode instrumentNames(InstrumentLabelMode mode) {
    if (mode == InstrumentLabelMode::NoteNames || mode == InstrumentLabelMode::Solfege) {
        return mode;
    }
    return QLocale().language() == QLocale::Spanish ? InstrumentLabelMode::Solfege
                                                    : InstrumentLabelMode::NoteNames;
}

QString instrumentNoteLabel(int midi, const InstrumentSnapshot& snapshot, InstrumentLabelMode mode,
                            bool octave) {
    const QString label = labelForMidi(midi, snapshot.pitchClassLabels, mode);
    const bool named =
        mode == InstrumentLabelMode::NoteNames || mode == InstrumentLabelMode::Solfege;
    if (!octave || !named) {
        return label;
    }
    return label + QString::number(snapshot.key.spell(midi).octave());
}

QString instrumentFingerLabel(core::Finger finger, InstrumentViewKind kind) {
    if (finger == core::Finger::None || kind == InstrumentViewKind::None) {
        return {};
    }
    return qstringFromView(core::fingeringText(finger, kind == InstrumentViewKind::Fretboard));
}

std::array<bool, 12> instrumentScalePitchClasses(const core::KeySignature& key) noexcept {
    std::array<bool, 12> pcs{};
    const int tonicPc =
        positiveModulo(kNaturalSemitones[static_cast<std::size_t>(key.tonic())] + key.tonicAlter(),
                       core::kSemitonesPerOctave);
    const auto& intervals =
        key.mode() == core::KeyMode::Minor ? kMinorScaleIntervals : kMajorScaleIntervals;
    for (const int step : intervals) {
        pcs[static_cast<std::size_t>((tonicPc + step) % core::kSemitonesPerOctave)] = true;
    }
    return pcs;
}

std::array<bool, 12> instrumentChordPitchClasses(std::string_view chordName) {
    // The view asks for the chord shown on every frame of playback: its name is
    // read once. shortcut: one name remembered, more if two ever alternate.
    thread_local std::string shownName;
    thread_local std::array<bool, 12> pcs{};
    if (chordName != shownName) {
        std::array<bool, 12> read{};
        std::optional<core::ChordAnalysis> chord = core::describeChordName(chordName);
        if (const std::size_t slash = chordName.rfind('/');
            !chord && slash != std::string_view::npos &&
            chordName.find_first_not_of("0123456789", slash + 1) == std::string_view::npos) {
            // "Am7/11": the chord it does know, without what is added to it.
            chord = core::describeChordName(chordName.substr(0, slash));
        }
        if (chord) {
            // Every tone the chord explorer and the CLI list, the optional ones too.
            for (const core::ChordTone& tone : chord->tones) {
                read[static_cast<std::size_t>(tone.pitchClass)] = true;
            }
        } else if (const std::optional<core::ChordNameParts> name = core::splitChordName(chordName);
                   name) {
            // No chord it knows ("C2"), or a pedal, which MusicXML brings ("Cped"):
            // what is sure of it, the root and the bass.
            for (const core::ChordPitch& pitch : {name->root, name->bass.value_or(name->root)}) {
                read[static_cast<std::size_t>(core::Pitch(pitch.step, pitch.alter, 4).midiNumber() %
                                              12)] = true;
            }
        }
        shownName = chordName;
        pcs = read;
    }
    return pcs;
}

namespace {

/// What the measures around `measure` hold on `staff`, one of the track's: how low,
/// how high and how far up the neck they go, and the line of `voice` when `snap` is of
/// one.
void readPassage(InstrumentSnapshot& snap, const core::Song& song, const core::Staff& staff,
                 std::size_t voice, int& highestFret) {
    const std::size_t from = snap.measure / kPassageMeasures * kPassageMeasures;
    const std::size_t to =
        std::min({from + kPassageMeasures, song.measureCount(), staff.measureCount()});
    snap.passageMeasures = static_cast<int>(to > from ? to - from : 0);
    for (std::size_t m = from; m < to; ++m) {
        const core::Measure& measure = staff.measure(core::repeatSource(song, staff, m));
        const core::Fraction length = song.measureHeader(m).timeSignature.measureLength();
        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            core::Fraction start{};
            for (const core::Beat& beat : measure.voices[v].beats) {
                int top = -1;
                for (const core::Note& note : beat.notes) {
                    const int midi = note.pitch.midiNumber();
                    top = std::max(top, midi);
                    snap.lowest = std::min(snap.lowest, midi);
                    snap.highest = std::max(snap.highest, midi);
                    if (note.position) {
                        highestFret = std::max(highestFret, static_cast<int>(note.position->fret));
                    }
                }
                if (snap.kind == InstrumentViewKind::Voice && v == voice && top >= 0) {
                    snap.passage.push_back(
                        {.at = static_cast<double>(m - from) + (start / length).toDouble(),
                         .midi = top});
                }
                start += beat.duration.length();
            }
        }
    }
}

// The hand's place on the neck: the frets of the notes shown, and those of the
// measure within its reach of them, at least four of them.
[[nodiscard]] std::optional<std::pair<int, int>> handPlace(const InstrumentSnapshot& snap,
                                                           const core::Measure& measure) {
    std::set<int> frets;
    for (const core::Voice& voice : measure.voices) {
        for (const core::Beat& beat : voice.beats) {
            for (const core::Note& note : beat.notes) {
                if (note.position && note.position->fret > 0) {
                    frets.insert(note.position->fret);
                }
            }
        }
    }
    int low = 0;
    int high = 0;
    const auto take = [&](int fret) {
        low = low == 0 ? fret : std::min(low, fret);
        high = std::max(high, fret);
    };
    for (const InstrumentNote& note : snap.active.empty() ? snap.upcoming : snap.active) {
        if (note.fret > 0) {
            take(note.fret);
        }
    }
    if (low == 0) {
        if (frets.empty()) {
            return std::nullopt;
        }
        take(*frets.begin());
    }
    for (const int fret : frets) {
        if (std::max(high, fret) - std::min(low, fret) <= kHandReach) {
            take(fret);
        }
    }
    return std::pair{low, std::min(std::max(high, low + 3), core::Tuning::kMaxFret)};
}

} // namespace

InstrumentSnapshot instrumentSnapshot(const core::Song& song, const audio::Sequence* sequence,
                                      const CaretPlace& caret, std::optional<double> playSeconds,
                                      const InstrumentViewOptions& options, double maxNoteDur) {
    InstrumentSnapshot snap;
    if (caret.track >= song.trackCount()) {
        return snap;
    }
    const core::Track& trackObj = song.track(caret.track);
    if (trackObj.staffCount() == 0) {
        return snap;
    }
    const std::size_t staffIdx = resolvePrimaryStaff(trackObj, caret.staff);
    const core::Staff& primaryStaff = trackObj.staff(staffIdx);
    snap.track = caret.track;
    snap.staff = staffIdx;

    if (isPercussionTrack(song, caret.track) || primaryStaff.clef() == core::Clef::Percussion) {
        return snap;
    }

    const core::Instrument& instrument = trackObj.instrument();
    snap.body = instrumentBody(instrument, tuningForMeasure(primaryStaff, caret.measure));
    snap.kind = kindOf(snap.body, options.keyboard);
    snap.writtenOffset = instrument.writtenOffset;
    snap.program = instrument.midiProgram;

    std::size_t activeMeasure =
        song.measureCount() > 0 ? std::min(caret.measure, song.measureCount() - 1) : 0;
    std::size_t activePass = 0; // the played measure, past the last one after the end

    if (playSeconds && sequence != nullptr && !sequence->measures().empty() &&
        song.measureCount() > 0) {
        const std::vector<audio::PlayedMeasure>& measures = sequence->measures();
        const std::size_t pmIdx = sequence->playedMeasureAt(*playSeconds);
        activePass = pmIdx;
        if (pmIdx < measures.size()) {
            activeMeasure = std::min(measures[pmIdx].measure, song.measureCount() - 1);
        } else {
            activeMeasure = std::min(measures.back().measure, song.measureCount() - 1);
        }
    }

    snap.measure = activeMeasure;
    if (song.measureCount() > 0) {
        snap.key = song.measureHeader(activeMeasure).keySignature;
    }
    snap.pitchClassLabels = pitchClassLabels(snap.key, options.labelMode);

    if (snap.kind == InstrumentViewKind::Fretboard) {
        snap.capo = primaryStaff.capo();
        if (const core::Tuning* tuning = tuningForMeasure(primaryStaff, activeMeasure)) {
            snap.openStringMidis.reserve(static_cast<std::size_t>(tuning->stringCount()));
            for (int s = 1; s <= tuning->stringCount(); ++s) {
                snap.openStringMidis.push_back(tuning->openString(s).midiNumber());
            }
        } else {
            snap.openStringMidis = bowedStrings(instrument.midiProgram);
        }
    }

    std::optional<core::Fraction> stoppedOffset;
    std::optional<double> playedShare;

    if (!playSeconds) {
        if (song.measureCount() > 0 && activeMeasure < primaryStaff.measureCount() &&
            caret.voice < core::Measure::kMaxVoices) {
            const std::size_t sourceMeasure = core::repeatSource(song, primaryStaff, activeMeasure);
            const core::Voice& voiceObj = primaryStaff.measure(sourceMeasure).voices[caret.voice];
            stoppedOffset = voiceBeatStart(voiceObj, caret.beat);
            if (caret.beat < voiceObj.beats.size()) {
                const core::Beat& beatObj = voiceObj.beats[caret.beat];
                snap.active.reserve(beatObj.notes.size());
                for (const core::Note& note : beatObj.notes) {
                    snap.active.push_back(makeWrittenInstrumentNote(
                        caret.track, note, primaryStaff, snap.pitchClassLabels, options.labelMode));
                }
            }

            // The neck is never empty while there is something ahead to play.
            if (options.showNextNotes || snap.active.empty()) {
                auto appendBeatNotes = [&](const core::Beat& beatObj) {
                    snap.upcoming.reserve(beatObj.notes.size());
                    for (const core::Note& note : beatObj.notes) {
                        snap.upcoming.push_back(
                            makeWrittenInstrumentNote(caret.track, note, primaryStaff,
                                                      snap.pitchClassLabels, options.labelMode));
                    }
                };
                bool foundNext = false;
                for (std::size_t b = caret.beat + 1; b < voiceObj.beats.size(); ++b) {
                    if (!voiceObj.beats[b].notes.empty()) {
                        appendBeatNotes(voiceObj.beats[b]);
                        foundNext = true;
                        break;
                    }
                }
                if (!foundNext) {
                    const std::size_t limitMeasures =
                        std::min(song.measureCount(), primaryStaff.measureCount());
                    for (std::size_t m = activeMeasure + 1; m < limitMeasures && !foundNext; ++m) {
                        const std::size_t nextSrc = core::repeatSource(song, primaryStaff, m);
                        const core::Voice& nextVoice =
                            primaryStaff.measure(nextSrc).voices[caret.voice];
                        for (const core::Beat& beatObj : nextVoice.beats) {
                            if (!beatObj.notes.empty()) {
                                appendBeatNotes(beatObj);
                                foundNext = true;
                                break;
                            }
                        }
                    }
                }
            }
        } else {
            stoppedOffset = core::Fraction{};
        }

        if (options.showOtherTracks && song.measureCount() > 0 && stoppedOffset) {
            for (std::size_t t = 0; t < song.trackCount(); ++t) {
                if (t == caret.track || isPercussionTrack(song, t)) {
                    continue;
                }
                const core::Track& otherTrack = song.track(t);
                for (std::size_t s = 0; s < otherTrack.staffCount(); ++s) {
                    const core::Staff& otherStaff = otherTrack.staff(s);
                    if (otherStaff.clef() == core::Clef::Percussion ||
                        activeMeasure >= otherStaff.measureCount()) {
                        continue;
                    }
                    const std::size_t otherSrc =
                        core::repeatSource(song, otherStaff, activeMeasure);
                    const core::Measure& mObj = otherStaff.measure(otherSrc);
                    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
                        core::Fraction cursor{};
                        for (const core::Beat& beatObj : mObj.voices[v].beats) {
                            const core::Fraction dur = beatObj.duration.length();
                            const bool atOnset = cursor == *stoppedOffset;
                            const bool sustainedAcross =
                                cursor < *stoppedOffset && *stoppedOffset < cursor + dur;
                            if ((atOnset || sustainedAcross) && !beatObj.notes.empty()) {
                                for (const core::Note& note : beatObj.notes) {
                                    snap.otherTracks.push_back(makeWrittenInstrumentNote(
                                        t, note, otherStaff, snap.pitchClassLabels,
                                        options.labelMode));
                                }
                            }
                            if (cursor > *stoppedOffset) {
                                break;
                            }
                            cursor += dur;
                        }
                    }
                }
            }
        }
    } else {
        const double t = *playSeconds;
        // As written, as the chord symbols are placed.
        playedShare = sequence != nullptr ? sequence->shareAt(activePass, t) : 0.0;
        const double measureDur =
            sequence != nullptr && activePass < sequence->measures().size()
                ? sequence->measures()[activePass].end - sequence->measures()[activePass].start
                : 0.0;

        if (sequence != nullptr && !sequence->notes().empty()) {
            const std::vector<audio::PlayedNote>& notes = sequence->notes();
            const auto upperIt = std::ranges::upper_bound(notes, t, {}, &audio::PlayedNote::start);
            const double lookback =
                maxNoteDur >= 0.0
                    ? maxNoteDur + kOnsetEpsilonSeconds
                    : std::max(kDefaultLookbackSeconds, measureDur * kLookbackMeasureMultiplier);
            const double searchFrom = std::max(0.0, t - lookback);
            const auto beginIt = std::ranges::lower_bound(notes.begin(), upperIt, searchFrom, {},
                                                          &audio::PlayedNote::start);

            // A hand strikes the notes of a chord one by one: they are one where they are
            // written (ADR-0513).
            const auto writtenAt = [sequence, &notes](const auto& note) {
                return sequence->writtenAt(static_cast<std::size_t>(note - notes.begin()));
            };
            double struck = -1.0; // where the last of the caret's track that sounds is written
            for (auto it = beginIt; it != upperIt; ++it) {
                const audio::PlayedNote& played = *it;
                if (!(played.start <= t && t < played.end)) {
                    continue;
                }
                if (played.track >= song.trackCount() || isPercussionTrack(song, played.track)) {
                    continue;
                }
                if (played.track == caret.track) {
                    struck = std::max(struck, writtenAt(it));
                    snap.active.push_back(makePlayedInstrumentNote(
                        song, played, activeMeasure, snap.pitchClassLabels, options.labelMode));
                } else if (options.showOtherTracks) {
                    snap.otherTracks.push_back(makePlayedInstrumentNote(
                        song, played, activeMeasure, snap.pitchClassLabels, options.labelMode));
                }
            }

            if (options.showNextNotes) {
                std::optional<double> next;
                for (auto it = upperIt; it != notes.end(); ++it) {
                    if (next && it->start > *next + kChordSeconds) {
                        break;
                    }
                    if (it->track != caret.track ||
                        writtenAt(it) <= struck + kOnsetEpsilonSeconds) {
                        continue;
                    }
                    if (!next) {
                        next = writtenAt(it);
                    }
                    if (std::abs(writtenAt(it) - *next) >= kOnsetEpsilonSeconds) {
                        break;
                    }
                    snap.upcoming.push_back(makePlayedInstrumentNote(
                        song, *it, activeMeasure, snap.pitchClassLabels, options.labelMode));
                }
            }
        }
    }

    int highestFret = 0;
    readPassage(snap, song, primaryStaff, caret.voice, highestFret);
    if (snap.kind == InstrumentViewKind::Keyboard) {
        // The other hand's too: what it plays is lit with the caret's.
        for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
            if (s != staffIdx) {
                readPassage(snap, song, trackObj.staff(s), caret.voice, highestFret);
            }
        }
    }
    if (!snap.passage.empty()) {
        const double at =
            static_cast<double>(activeMeasure % kPassageMeasures) +
            (playedShare ? *playedShare
                         : (stoppedOffset.value_or(core::Fraction{}) /
                            song.measureHeader(activeMeasure).timeSignature.measureLength())
                               .toDouble());
        const auto after =
            std::ranges::upper_bound(snap.passage, at + kOnsetEpsilonSeconds, {}, &PassageNote::at);
        snap.passageAt =
            snap.active.empty() ? -1 : static_cast<int>(after - snap.passage.begin()) - 1;
    }

    if (snap.kind == InstrumentViewKind::Fretboard) {
        if (!primaryStaff.isFretted()) {
            placeOnStrings(snap.active, snap.openStringMidis);
            placeOnStrings(snap.upcoming, snap.openStringMidis);
            highestFret = std::max(0, snap.highest - snap.openStringMidis.front());
        }
        for (const std::vector<InstrumentNote>* notes : {&snap.active, &snap.upcoming}) {
            for (const InstrumentNote& note : *notes) {
                highestFret = std::max(highestFret, note.fret);
            }
        }
        const int wanted = options.frets > 0 ? options.frets : std::max(12, highestFret + 1);
        snap.fretCount = std::clamp(std::max(wanted, highestFret), 1, core::Tuning::kMaxFret);
        if (options.showHand && activeMeasure < primaryStaff.measureCount()) {
            snap.hand = handPlace(
                snap, primaryStaff.measure(core::repeatSource(song, primaryStaff, activeMeasure)));
        }
    }

    // Chords are written once, over whichever track: the caret's own come first.
    std::string_view chord =
        findLatestChordInTrack(song, trackObj, staffIdx, activeMeasure, stoppedOffset, playedShare);
    for (std::size_t other = 0; other < song.trackCount() && chord.empty(); ++other) {
        if (other != caret.track) {
            chord = findLatestChordInTrack(song, song.track(other), 0, activeMeasure, stoppedOffset,
                                           playedShare);
        }
    }
    snap.chordName = qstringFromView(chord);
    switch (options.overlayMode) {
    case InstrumentOverlayMode::None:
        break;
    case InstrumentOverlayMode::Scale:
        snap.highlightedPitchClasses = instrumentScalePitchClasses(snap.key);
        break;
    case InstrumentOverlayMode::Chord:
        snap.highlightedPitchClasses = instrumentChordPitchClasses(chord);
        break;
    }

    return snap;
}

InstrumentBody instrumentBodyAt(const core::Song& song, const CaretPlace& caret) {
    if (caret.track >= song.trackCount() || isPercussionTrack(song, caret.track) ||
        song.track(caret.track).staffCount() == 0) {
        return InstrumentBody::None;
    }
    const core::Track& track = song.track(caret.track);
    const core::Staff& staff = track.staff(resolvePrimaryStaff(track, caret.staff));
    return staff.clef() == core::Clef::Percussion
               ? InstrumentBody::None
               : instrumentBody(track.instrument(), tuningForMeasure(staff, caret.measure));
}

FretboardGeometry fretboardGeometry(const InstrumentSnapshot& snapshot, double width, double height,
                                    bool leftHanded, bool evenly, bool numbersBelow) {
    // The nut, what is left of it for the names of the strings, and the margins.
    constexpr double kNut = 83.0;
    constexpr double kBeside = 103.0;
    constexpr double kOpenWidth = 40.0;
    FretboardGeometry geom;
    const int strings = static_cast<int>(snapshot.openStringMidis.size());
    if (strings == 0 || !(width > 0.0) || !(height > 0.0)) {
        return geom;
    }
    const int frets = std::clamp(snapshot.fretCount, 1, core::Tuning::kMaxFret);
    const double count = frets;
    const auto share = [&](double fret) {
        return evenly ? fret / count
                      : (1.0 - std::exp2(-fret / 12.0)) / (1.0 - std::exp2(-count / 12.0));
    };
    const double gaps = std::max(1, strings - 1);
    const double least =
        std::round(kBeside + std::max(count * 34.0, 23.0 / (1.0 - share(count - 1.0))));
    geom.width = std::max(least, std::min(width, kBeside + count * 86.0));
    geom.height =
        std::clamp(height - 2.0, 66.0 + gaps * kLeastStringGap, 78.0 + gaps * kMostStringGap);
    geom.fretCount = frets;
    geom.leftHanded = leftHanded;
    const double length = geom.width - kBeside;
    const double boardTop = numbersBelow ? 11.0 : 26.0;
    const double boardHeight = geom.height - 40.0;
    const auto place = [&](double x) {
        return leftHanded ? geom.width - x : x;
    };
    geom.boardRect =
        QRectF(leftHanded ? geom.width - kNut - length : kNut, boardTop, length, boardHeight);

    geom.stringGap = (boardHeight - 26.0) / gaps;
    geom.openMidis.reserve(static_cast<std::size_t>(strings));
    geom.stringY.reserve(static_cast<std::size_t>(strings));
    for (int s = 0; s < strings; ++s) {
        geom.openMidis.push_back(snapshot.openStringMidis[static_cast<std::size_t>(s)] +
                                 snapshot.capo);
        geom.stringY.push_back(boardTop +
                               (strings == 1 ? 0.5 * boardHeight : 13.0 + s * geom.stringGap));
    }

    geom.fretX.reserve(static_cast<std::size_t>(frets) + 1);
    geom.fretSlots.reserve(static_cast<std::size_t>(frets) + 1);
    for (int fret = 0; fret <= frets; ++fret) {
        const double right = fret == 0 ? kNut - 5.0 : kNut + length * share(fret);
        const double left = fret == 0 ? right - kOpenWidth : kNut + length * share(fret - 1.0);
        geom.fretX.push_back(place(fret == 0 ? kNut : right));
        geom.fretSlots.push_back({.fret = fret,
                                  .left = std::min(place(left), place(right)),
                                  .right = std::max(place(left), place(right))});
    }
    return geom;
}

std::optional<FretboardHit> hitFretboard(const FretboardGeometry& geometry, double x,
                                         double y) noexcept {
    if (geometry.stringY.empty() ||
        !(std::abs(y - 0.5 * (geometry.stringY.front() + geometry.stringY.back())) <=
          0.5 * (geometry.stringY.back() - geometry.stringY.front() + geometry.stringGap))) {
        return std::nullopt;
    }
    const auto slot = std::ranges::find_if(geometry.fretSlots,
                                           [x](const FretSlot& each) { return each.contains(x); });
    if (slot == geometry.fretSlots.end()) {
        return std::nullopt;
    }
    const auto string = static_cast<std::size_t>(
        std::clamp(std::lround((y - geometry.stringY.front()) / std::max(1.0, geometry.stringGap)),
                   0L, static_cast<long>(geometry.stringY.size()) - 1L));
    const int midi = geometry.openMidis[string] + slot->fret;
    if (!core::isMidi(midi)) {
        return std::nullopt;
    }
    return FretboardHit{.string = static_cast<int>(string) + 1, .fret = slot->fret, .midi = midi};
}

std::pair<int, int> instrumentKeyRange(int chosen, int lowest, int highest) noexcept {
    const bool any = lowest <= highest;
    const int span = any ? highest - lowest + 1 : 0;
    int count = chosen;
    double centre = 60.0;
    const auto holding = [](int notes) {
        const auto found =
            std::ranges::find_if(kKeyCounts, [notes](int keys) { return keys >= notes; });
        return found == kKeyCounts.end() ? kKeyCounts.back() : *found;
    };
    if (chosen == 0) {
        const int low = std::min(60, any ? lowest : 60);
        const int high = std::max(60, any ? highest : 60);
        count = holding(high - low + 5);
        centre = 0.5 * (low + high);
    } else if (span > count || (span == count && isBlackKey(lowest))) {
        count = holding(span + 1);
    }
    if (count == kKeyCounts.back() &&
        (!any || (lowest >= kPianoMinMidi && highest <= kPianoMaxMidi))) {
        return {kPianoMinMidi, count};
    }
    const auto from = [&] {
        return count == 76 ? 28
                           : std::clamp(static_cast<int>(std::lround(centre - 0.5 * (count - 1))),
                                        12, 128 - count);
    };
    int first = from();
    if (any && (lowest < first || highest >= first + count)) {
        centre = std::clamp(12.0 * std::round((lowest + highest) / 24.0), 36.0, 84.0);
        first = from();
        while (lowest < first) {
            first -= core::kSemitonesPerOctave;
        }
        while (highest >= first + count) {
            first += core::kSemitonesPerOctave;
        }
    }
    // White at both ends, without leaving the highest note out.
    const int step = any && highest == first + count - 1 ? 1 : -1;
    while (isBlackKey(first) || isBlackKey(first + count - 1)) {
        first += step;
    }
    return {std::clamp(first, 0, 128 - count), count};
}

namespace {

/// The strip of notes under a wind or a voice, or beside it: 25 of them from
/// `first`, in one row or in two.
void addStrip(KeyboardGeometry& geom, int first, double left, double width, double cell, double gap,
              double rowHeight, double keyHeight) {
    const int across = geom.rows == 1 ? 25 : 13;
    geom.unit = cell;
    geom.count = 25;
    for (int row = 0; row < geom.rows; ++row) {
        const int cells = across - row;
        for (int i = 0; i < cells; ++i) {
            const int midi = first + row * across + i;
            geom.keys.push_back(
                {.midi = midi,
                 .sharp = isBlackKey(midi),
                 .rect = QRectF(left + 0.5 * (width - cells * cell) + i * cell + 0.5 * gap,
                                geom.line + row * rowHeight, cell - gap, keyHeight)});
        }
    }
}

/// The first of a strip's 25 notes: around the passage, with the one that sounds
/// always among them.
[[nodiscard]] int stripStart(const InstrumentSnapshot& snapshot, bool byOctaves) {
    const bool any = snapshot.lowest <= snapshot.highest;
    const int low = any ? snapshot.lowest : 60;
    const int high = any ? snapshot.highest : byOctaves ? 72 : 60;
    const int sounding = snapshot.active.empty() ? (low + high) / 2 : snapshot.active.front().midi;
    const int around =
        byOctaves
            ? std::max(high - 24,
                       std::min(static_cast<int>(std::lround((low + high) / 24.0)) * 12 - 12, low))
            : static_cast<int>(std::lround(0.5 * (low + high))) - 12;
    return std::clamp(around, std::max(0, sounding - 24), std::max(0, std::min(103, sounding)));
}

void layBars(KeyboardGeometry& geom, InstrumentBody body, int first, int naturals, double width,
             double height) {
    const bool xylophone = body == InstrumentBody::Xylophone;
    const bool vibraphone = body == InstrumentBody::Vibraphone;
    const double edge = vibraphone ? 37.0 : 23.0;
    const double ratio = xylophone ? 4.7 : 5.25;
    const double fit = (width - 2.0 * edge - 20.0) / naturals;
    const double most = std::min(xylophone ? 49.0 : 55.0, (height - 10.0) / ratio);
    const double step = std::floor(std::max(
        28.0, std::min(fit >= 29.0 ? fit : std::max(32.0, std::min(width / 13.0, 41.0)), most)));
    geom.unit = step;
    geom.width = naturals * step + 2.0 * edge;
    geom.height = std::min(height - 4.0, std::round(step * ratio) + 4.0);
    const double h = geom.height;
    const double middle = std::round(h * (xylophone ? 0.45 : vibraphone ? 0.368 : 0.385));
    geom.line = middle;
    const double bar = step - (xylophone ? 6.0 : 3.0);
    int natural = -1;
    std::vector<InstrumentKey> sharps;
    for (int i = 0; i < geom.count; ++i) {
        const int midi = first + i;
        const double t = static_cast<double>(i) / std::max(1, geom.count - 1);
        const bool sharp = isBlackKey(midi);
        natural += sharp ? 0 : 1;
        const double x = edge + (sharp ? natural + 1.0 : natural + 0.5) * step;
        const double wide = sharp ? std::round(bar * (xylophone ? 0.9 : 0.935)) : bar;
        const double top = sharp ? std::max(8.0, std::round(8.0 + t * h *
                                                                      (xylophone    ? 0.089
                                                                       : vibraphone ? 0.046
                                                                                    : 0.097)))
                                 : middle + 6.0;
        const double end = sharp ? middle - 5.0
                                 : std::round(h * (xylophone    ? 0.90 - 0.12 * t
                                                   : vibraphone ? 0.78 - 0.075 * t
                                                                : 0.82 - 0.147 * t));
        (sharp ? sharps : geom.keys)
            .push_back({.midi = midi,
                        .sharp = sharp,
                        .rect = QRectF(x - 0.5 * wide, top, wide, end - top)});
    }
    geom.keys.insert(geom.keys.end(), sharps.begin(), sharps.end());
}

void layPiano(KeyboardGeometry& geom, int first, int naturals, double width, double height) {
    constexpr double kAspect = 4.85;
    const double space = std::min(56.0, (height - 24.0) / kAspect);
    const double fit = (width - 40.0) / naturals;
    const double white = std::max(
        24.0,
        std::floor(fit >= 24.0 ? std::min(fit, space)
                               : std::min(space, std::clamp((width - 16.0) / 15.0, 26.0, 40.0))));
    const double black = std::round(white * 0.64);
    geom.unit = white;
    geom.width = naturals * white + 22.0;
    geom.height = std::round(white * kAspect) + 20.0;
    int natural = -1;
    std::vector<InstrumentKey> sharps;
    for (int i = 0; i < geom.count; ++i) {
        const int midi = first + i;
        const bool sharp = isBlackKey(midi);
        natural += sharp ? 0 : 1;
        const double x = 11.0 + (sharp ? (natural + 1.0) * white - 0.5 * black : natural * white);
        (sharp ? sharps : geom.keys)
            .push_back({.midi = midi,
                        .sharp = sharp,
                        .rect = QRectF(x, 11.0, sharp ? black : white - 1.0,
                                       std::round((geom.height - 24.0) * (sharp ? 0.62 : 1.0)))});
    }
    geom.keys.insert(geom.keys.end(), sharps.begin(), sharps.end());
}

} // namespace

KeyboardGeometry keyboardGeometry(const InstrumentSnapshot& snapshot, int keys, double width,
                                  double height) {
    KeyboardGeometry geom;
    if (!(width > 0.0) || !(height > 0.0)) {
        return geom;
    }
    if (snapshot.kind == InstrumentViewKind::Wind) {
        const bool horn =
            snapshot.body == InstrumentBody::Saxophone || snapshot.body == InstrumentBody::Trumpet;
        geom.width = std::max(300.0, std::min(width, horn ? 1350.0 : 1450.0));
        geom.height = std::min(horn ? 421.0 : 324.0, height);
        const bool split = horn && geom.width >= 830.0 && height >= 145.0;
        geom.rows = split || geom.width < 740.0 ? 2 : 1;
        const double row =
            std::clamp(std::round(geom.height / (geom.rows == 1 ? 5.3 : 6.25)), 30.0, 49.0);
        const double column = split ? std::clamp(geom.width * 0.494, 388.0, 633.0) : geom.width;
        geom.split = split ? geom.width - column - 14.0 : 0.0;
        geom.line = geom.height - row * geom.rows - 4.0;
        const double cards =
            std::min(column - (split ? 25.0 : 10.0), geom.rows == 1 ? 1280.0 : 680.0);
        const double cell = cards / (geom.rows == 1 ? 25.0 : 13.0);
        addStrip(geom, stripStart(snapshot, true), geom.split + (split ? 8.0 : 0.0), column, cell,
                 cell < 31.0 ? 2.0 : 4.0, row, row - 5.0);
        return geom;
    }
    if (snapshot.kind == InstrumentViewKind::Voice) {
        geom.width = std::max(300.0, std::min(width, 1120.0));
        geom.height = std::min(342.0, height);
        geom.rows = geom.width < 725.0 ? 2 : 1;
        const double row =
            std::clamp(std::round(geom.height / (geom.rows == 2 ? 6.2 : 5.2)), 29.0, 51.0);
        geom.line = geom.height - geom.rows * row - 7.0;
        addStrip(geom, stripStart(snapshot, false), 0.0, geom.width,
                 std::min(46.0, (geom.width - 12.0) / (geom.rows == 1 ? 25.0 : 13.0)), 2.0, row,
                 row - 4.0);
        return geom;
    }
    const auto [first, count] = instrumentKeyRange(keys, snapshot.lowest, snapshot.highest);
    geom.count = count;
    geom.keys.reserve(static_cast<std::size_t>(count));
    int naturals = 0;
    for (int midi = first; midi < first + count; ++midi) {
        naturals += isBlackKey(midi) ? 0 : 1;
    }
    if (snapshot.kind == InstrumentViewKind::Bars) {
        layBars(geom, snapshot.body, first, naturals, width, height);
    } else {
        layPiano(geom, first, naturals, width, height);
    }
    return geom;
}

std::optional<int> hitKeyboard(const KeyboardGeometry& geometry, double x, double y) noexcept {
    for (auto key = geometry.keys.rbegin(); key != geometry.keys.rend(); ++key) {
        if (rectContainsInclusive(key->rect, x, y) && core::isMidi(key->midi)) {
            return key->midi;
        }
    }
    return std::nullopt;
}

double instrumentLeastHeight(const InstrumentSnapshot& snapshot) noexcept {
    switch (snapshot.kind) {
    case InstrumentViewKind::Fretboard:
        return 68.0 + kLeastStringGap *
                          std::max<double>(
                              1.0, static_cast<double>(snapshot.openStringMidis.size()) - 1.0);
    case InstrumentViewKind::Keyboard:
        return 142.0;
    case InstrumentViewKind::Bars:
        return 158.0;
    case InstrumentViewKind::Wind:
    case InstrumentViewKind::Voice:
        return 146.0;
    case InstrumentViewKind::None:
        break;
    }
    return 1.0;
}

} // namespace ghostnote::app
