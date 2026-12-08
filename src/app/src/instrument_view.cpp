// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_view.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <QChar>
#include <QLatin1Char>
#include <QLatin1StringView>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kOnsetEpsilonSeconds = 1e-6;
constexpr double kDefaultLookbackSeconds = 16.0;
constexpr double kLookbackMeasureMultiplier = 8.0;
constexpr std::array<int, 7> kNaturalSemitones{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMajorScaleIntervals{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMinorScaleIntervals{0, 2, 3, 5, 7, 8, 10};
constexpr std::array<int, 10> kInlayFrets{3, 5, 7, 9, 12, 15, 17, 19, 21, 24};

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

[[nodiscard]] QString pitchClassName(const core::Pitch& pitch) {
    constexpr std::string_view kLetters = "CDEFGAB";
    QString text(QChar::fromLatin1(kLetters[static_cast<std::size_t>(pitch.step())]));
    for (int i = 0; i < pitch.alter(); ++i) {
        text += QChar(0x266F);
    }
    for (int i = 0; i > pitch.alter(); --i) {
        text += QChar(0x266D);
    }
    return text;
}

[[nodiscard]] std::optional<bool> parseBoolToken(QStringView value) noexcept {
    if (value == u"1" || value.compare(u"true", Qt::CaseInsensitive) == 0) {
        return true;
    }
    if (value == u"0" || value.compare(u"false", Qt::CaseInsensitive) == 0) {
        return false;
    }
    return std::nullopt;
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

[[nodiscard]] std::array<QString, 12> buildPitchClassLabels(const core::KeySignature& key,
                                                            InstrumentLabelMode mode) {
    std::array<QString, 12> labels{};
    if (mode == InstrumentLabelMode::None) {
        return labels;
    }
    for (int pc = 0; pc < core::kSemitonesPerOctave; ++pc) {
        labels[static_cast<std::size_t>(pc)] = instrumentPitchClassLabel(60 + pc, key, mode);
    }
    return labels;
}

[[nodiscard]] QString labelForMidi(int midi, const std::array<QString, 12>& labels,
                                   InstrumentLabelMode mode) {
    if (mode == InstrumentLabelMode::None) {
        return {};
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
        } else if (played.string > 0) {
            string = played.string;
            const std::size_t tuningMeasure =
                played.measure < written.staff->measureCount() ? played.measure : activeMeasure;
            if (const core::Tuning* tuning = tuningForMeasure(*written.staff, tuningMeasure);
                tuning != nullptr && string <= tuning->stringCount()) {
                const int computed =
                    played.key - (tuning->openString(string).midiNumber() + written.staff->capo());
                if (computed >= 0 && computed <= core::Tuning::kMaxFret) {
                    fret = computed;
                }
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
            core::Fraction cursor{};
            for (const core::Beat& beat : mObj.voices[v].beats) {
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
                        double beatShare = 0.0;
                        if (mLen > core::Fraction{}) {
                            const core::Fraction clamped =
                                cursor <= mLen ? core::playedOffset(song, measure, cursor) : mLen;
                            beatShare = (clamped / mLen).toDouble();
                        }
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

    for (std::size_t m = cappedMeasure + 1; m-- > 0;) {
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

[[nodiscard]] constexpr int chordPitchClass(const core::ChordPitch& pitch) noexcept {
    return positiveModulo(kNaturalSemitones[static_cast<std::size_t>(pitch.step)] + pitch.alter,
                          core::kSemitonesPerOctave);
}

[[nodiscard]] bool matchPrefix(std::string_view text, std::size_t pos,
                               std::string_view token) noexcept {
    return text.substr(pos).starts_with(token);
}

[[nodiscard]] bool rectContainsInclusive(const QRectF& rect, double x, double y) noexcept {
    return x >= rect.left() && x <= rect.right() && y >= rect.top() && y <= rect.bottom();
}

} // namespace

QString InstrumentViewOptions::encode() const {
    QStringList tokens;
    if (showNextNotes) {
        tokens.append(QStringLiteral("next=1"));
    }
    if (showOtherTracks) {
        tokens.append(QStringLiteral("others=1"));
    }
    switch (labelMode) {
    case InstrumentLabelMode::None:
        break;
    case InstrumentLabelMode::NoteNames:
        tokens.append(QStringLiteral("labels=notes"));
        break;
    case InstrumentLabelMode::ScaleDegrees:
        tokens.append(QStringLiteral("labels=degrees"));
        break;
    }
    switch (overlayMode) {
    case InstrumentOverlayMode::None:
        break;
    case InstrumentOverlayMode::Scale:
        tokens.append(QStringLiteral("overlay=scale"));
        break;
    case InstrumentOverlayMode::Chord:
        tokens.append(QStringLiteral("overlay=chord"));
        break;
    }
    if (leftHanded) {
        tokens.append(QStringLiteral("left=1"));
    }
    return tokens.join(QLatin1Char(';'));
}

InstrumentViewOptions InstrumentViewOptions::decode(const QString& text) {
    InstrumentViewOptions options;
    const auto parts = QStringView(text).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QStringView raw : parts) {
        const QStringView token = raw.trimmed();
        const qsizetype eq = token.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            continue;
        }
        const QStringView key = token.left(eq).trimmed();
        const QStringView val = token.mid(eq + 1).trimmed();
        if (key == u"next") {
            if (const auto b = parseBoolToken(val)) {
                options.showNextNotes = *b;
            }
        } else if (key == u"others") {
            if (const auto b = parseBoolToken(val)) {
                options.showOtherTracks = *b;
            }
        } else if (key == u"left") {
            if (const auto b = parseBoolToken(val)) {
                options.leftHanded = *b;
            }
        } else if (key == u"labels") {
            if (val.compare(u"none", Qt::CaseInsensitive) == 0) {
                options.labelMode = InstrumentLabelMode::None;
            } else if (val.compare(u"notes", Qt::CaseInsensitive) == 0 ||
                       val.compare(u"note-names", Qt::CaseInsensitive) == 0) {
                options.labelMode = InstrumentLabelMode::NoteNames;
            } else if (val.compare(u"degrees", Qt::CaseInsensitive) == 0 ||
                       val.compare(u"scale-degrees", Qt::CaseInsensitive) == 0) {
                options.labelMode = InstrumentLabelMode::ScaleDegrees;
            }
        } else if (key == u"overlay") {
            if (val.compare(u"none", Qt::CaseInsensitive) == 0) {
                options.overlayMode = InstrumentOverlayMode::None;
            } else if (val.compare(u"scale", Qt::CaseInsensitive) == 0) {
                options.overlayMode = InstrumentOverlayMode::Scale;
            } else if (val.compare(u"chord", Qt::CaseInsensitive) == 0) {
                options.overlayMode = InstrumentOverlayMode::Chord;
            }
        }
    }
    return options;
}

QString instrumentPitchClassLabel(int midi, const core::KeySignature& key,
                                  InstrumentLabelMode mode) {
    if (mode == InstrumentLabelMode::None) {
        return {};
    }
    const int pc = positiveModulo(midi, core::kSemitonesPerOctave);
    if (mode == InstrumentLabelMode::NoteNames) {
        return pitchClassName(key.spell(60 + pc));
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

std::array<bool, 12> instrumentChordPitchClasses(std::string_view chordName) noexcept {
    std::array<bool, 12> pcs{};
    const std::optional<core::ChordNameParts> parts = core::splitChordName(chordName);
    if (!parts) {
        return pcs;
    }
    const int rootPc = chordPitchClass(parts->root);
    auto addInterval = [&](int semitones) {
        pcs[static_cast<std::size_t>(
            positiveModulo(rootPc + semitones, core::kSemitonesPerOctave))] = true;
    };

    // Normalize whitespace and parentheses into a compact stack buffer.
    std::array<char, 64> cleaned{};
    std::size_t cleanLen = 0;
    for (const char ch : parts->suffix) {
        if (ch == ' ' || ch == '\t' || ch == '(' || ch == ')') {
            continue;
        }
        if (cleanLen < cleaned.size()) {
            cleaned[cleanLen++] = ch;
        }
    }
    const std::string_view s(cleaned.data(), cleanLen);

    addInterval(0);
    if (s == "ped") {
        if (parts->bass) {
            pcs[static_cast<std::size_t>(chordPitchClass(*parts->bass))] = true;
        }
        return pcs;
    }

    bool hasThird = true;
    bool hasFifth = true;
    int third = 4;
    int fifth = 7;
    std::optional<int> seventh;
    bool dim = false;
    std::array<bool, 12> extra{};
    auto addExtra = [&](int semitones) {
        extra[static_cast<std::size_t>(positiveModulo(semitones, core::kSemitonesPerOctave))] =
            true;
    };

    std::size_t pos = 0;
    if (s == "5") {
        hasThird = false;
        pos = 1;
    } else if (matchPrefix(s, 0, "dim")) {
        third = 3;
        fifth = 6;
        dim = true;
        pos = 3;
    } else if (matchPrefix(s, 0, "\xC2\xB0")) { // U+00B0 degree sign
        third = 3;
        fifth = 6;
        dim = true;
        pos = 2;
    } else if (s == "o" || matchPrefix(s, 0, "o7")) {
        third = 3;
        fifth = 6;
        dim = true;
        pos = 1;
    } else if (matchPrefix(s, 0, "\xC3\xB8")) { // U+00F8 half-diminished
        third = 3;
        fifth = 6;
        seventh = 10;
        pos = 2;
    } else if (matchPrefix(s, 0, "min")) {
        third = 3;
        pos = 3;
    } else if (matchPrefix(s, 0, "m") && !matchPrefix(s, 0, "maj")) {
        third = 3;
        pos = 1;
    } else if (matchPrefix(s, 0, "-")) {
        third = 3;
        pos = 1;
    } else if (matchPrefix(s, 0, "aug")) {
        fifth = 8;
        pos = 3;
    } else if (matchPrefix(s, 0, "+")) {
        fifth = 8;
        pos = 1;
    }

    while (pos < s.size()) {
        if (matchPrefix(s, pos, "maj13") || matchPrefix(s, pos, "M13")) {
            seventh = 11;
            addExtra(2);
            addExtra(9);
            pos += matchPrefix(s, pos, "maj13") ? 5 : 3;
        } else if (matchPrefix(s, pos, "maj11") || matchPrefix(s, pos, "M11")) {
            seventh = 11;
            addExtra(2);
            addExtra(5);
            pos += matchPrefix(s, pos, "maj11") ? 5 : 3;
        } else if (matchPrefix(s, pos, "maj9") || matchPrefix(s, pos, "M9")) {
            seventh = 11;
            addExtra(2);
            pos += matchPrefix(s, pos, "maj9") ? 4 : 2;
        } else if (matchPrefix(s, pos, "maj7") || matchPrefix(s, pos, "M7") ||
                   matchPrefix(s, pos,
                               "\xCE\x94"
                               "7")) {
            seventh = 11;
            pos += matchPrefix(s, pos, "maj7") ? 4 : (matchPrefix(s, pos, "M7") ? 2 : 3);
        } else if (matchPrefix(s, pos, "maj")) {
            pos += 3;
        } else if (matchPrefix(s, pos, "\xCE\x94")) {
            seventh = 11;
            pos += 2;
        } else if (matchPrefix(s, pos, "6/9")) {
            addExtra(9);
            addExtra(2);
            pos += 3;
        } else if (matchPrefix(s, pos, "add13")) {
            addExtra(9);
            pos += 5;
        } else if (matchPrefix(s, pos, "add11")) {
            addExtra(5);
            pos += 5;
        } else if (matchPrefix(s, pos, "add9")) {
            addExtra(2);
            pos += 4;
        } else if (matchPrefix(s, pos, "add6")) {
            addExtra(9);
            pos += 4;
        } else if (matchPrefix(s, pos, "add4")) {
            addExtra(5);
            pos += 4;
        } else if (matchPrefix(s, pos, "add2")) {
            addExtra(2);
            pos += 4;
        } else if (matchPrefix(s, pos, "sus4")) {
            hasThird = true;
            third = 5;
            pos += 4;
        } else if (matchPrefix(s, pos, "sus2")) {
            hasThird = true;
            third = 2;
            pos += 4;
        } else if (matchPrefix(s, pos, "sus")) {
            hasThird = true;
            third = 5;
            pos += 3;
        } else if (matchPrefix(s, pos, "omit5") || matchPrefix(s, pos, "no5")) {
            hasFifth = false;
            pos += matchPrefix(s, pos, "omit5") ? 5 : 3;
        } else if (matchPrefix(s, pos, "omit3") || matchPrefix(s, pos, "no3")) {
            hasThird = false;
            pos += matchPrefix(s, pos, "omit3") ? 5 : 3;
        } else if (matchPrefix(s, pos, "b5") || matchPrefix(s, pos, "-5")) {
            hasFifth = true;
            fifth = 6;
            pos += 2;
        } else if (matchPrefix(s, pos, "#5") || matchPrefix(s, pos, "+5")) {
            hasFifth = true;
            fifth = 8;
            pos += 2;
        } else if (matchPrefix(s, pos, "b9") || matchPrefix(s, pos, "-9")) {
            addExtra(1);
            pos += 2;
        } else if (matchPrefix(s, pos, "#9") || matchPrefix(s, pos, "+9")) {
            addExtra(3);
            pos += 2;
        } else if (matchPrefix(s, pos, "#11") || matchPrefix(s, pos, "+11")) {
            addExtra(6);
            pos += 3;
        } else if (matchPrefix(s, pos, "b11") || matchPrefix(s, pos, "-11")) {
            addExtra(4);
            pos += 3;
        } else if (matchPrefix(s, pos, "b13") || matchPrefix(s, pos, "-13")) {
            addExtra(8);
            pos += 3;
        } else if (matchPrefix(s, pos, "#13")) {
            addExtra(10);
            pos += 3;
        } else if (matchPrefix(s, pos, "alt")) {
            hasFifth = false;
            if (!seventh) {
                seventh = 10;
            }
            addExtra(1);
            addExtra(3);
            addExtra(6);
            addExtra(8);
            pos += 3;
        } else if (matchPrefix(s, pos, "13")) {
            if (!seventh) {
                seventh = 10;
            }
            addExtra(2);
            addExtra(9);
            pos += 2;
        } else if (matchPrefix(s, pos, "11")) {
            if (!seventh) {
                seventh = 10;
            }
            addExtra(2);
            addExtra(5);
            pos += 2;
        } else if (matchPrefix(s, pos, "9")) {
            if (!seventh) {
                seventh = 10;
            }
            addExtra(2);
            pos += 1;
        } else if (matchPrefix(s, pos, "7")) {
            if (!seventh) {
                seventh = dim ? 9 : 10;
            }
            pos += 1;
        } else if (matchPrefix(s, pos, "6")) {
            addExtra(9);
            pos += 1;
        } else if (matchPrefix(s, pos, "+")) {
            hasFifth = true;
            fifth = 8;
            pos += 1;
        } else {
            ++pos;
        }
    }

    if (hasThird) {
        addInterval(third);
    }
    if (hasFifth) {
        addInterval(fifth);
    }
    if (seventh) {
        addInterval(*seventh);
    }
    for (std::size_t i = 0; i < extra.size(); ++i) {
        if (extra[i]) {
            addInterval(static_cast<int>(i));
        }
    }
    if (parts->bass) {
        pcs[static_cast<std::size_t>(chordPitchClass(*parts->bass))] = true;
    }
    return pcs;
}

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

    snap.kind =
        primaryStaff.isFretted() ? InstrumentViewKind::Fretboard : InstrumentViewKind::Keyboard;

    std::size_t activeMeasure =
        song.measureCount() > 0 ? std::min(caret.measure, song.measureCount() - 1) : 0;
    double activeMeasureStart = 0.0;
    double activeMeasureEnd = 0.0;

    if (playSeconds && sequence != nullptr && !sequence->measures().empty() &&
        song.measureCount() > 0) {
        const std::vector<audio::PlayedMeasure>& measures = sequence->measures();
        const std::size_t pmIdx = sequence->playedMeasureAt(*playSeconds);
        if (pmIdx < measures.size()) {
            activeMeasure = std::min(measures[pmIdx].measure, song.measureCount() - 1);
            activeMeasureStart = measures[pmIdx].start;
            activeMeasureEnd = measures[pmIdx].end;
        } else {
            activeMeasure = std::min(measures.back().measure, song.measureCount() - 1);
            activeMeasureStart = measures.back().end;
            activeMeasureEnd = measures.back().end;
        }
    }

    snap.measure = activeMeasure;
    if (song.measureCount() > 0) {
        snap.key = song.measureHeader(activeMeasure).keySignature;
    }
    snap.overlayPitchClassLabels = buildPitchClassLabels(snap.key, options.labelMode);

    if (snap.kind == InstrumentViewKind::Fretboard) {
        snap.capo = primaryStaff.capo();
        if (const core::Tuning* tuning = tuningForMeasure(primaryStaff, activeMeasure)) {
            snap.openStringMidis.reserve(static_cast<std::size_t>(tuning->stringCount()));
            for (int s = 1; s <= tuning->stringCount(); ++s) {
                snap.openStringMidis.push_back(tuning->openString(s).midiNumber());
            }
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
                    snap.active.push_back(makeWrittenInstrumentNote(caret.track, note, primaryStaff,
                                                                    snap.overlayPitchClassLabels,
                                                                    options.labelMode));
                }
            }

            if (options.showNextNotes) {
                auto appendBeatNotes = [&](const core::Beat& beatObj) {
                    snap.upcoming.reserve(beatObj.notes.size());
                    for (const core::Note& note : beatObj.notes) {
                        snap.upcoming.push_back(makeWrittenInstrumentNote(
                            caret.track, note, primaryStaff, snap.overlayPitchClassLabels,
                            options.labelMode));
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
                                        t, note, otherStaff, snap.overlayPitchClassLabels,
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
        const double measureDur = std::max(0.0, activeMeasureEnd - activeMeasureStart);
        playedShare =
            measureDur > 0.0 ? std::clamp((t - activeMeasureStart) / measureDur, 0.0, 1.0) : 0.0;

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

            for (auto it = beginIt; it != upperIt; ++it) {
                const audio::PlayedNote& played = *it;
                if (!(played.start <= t && t < played.end)) {
                    continue;
                }
                if (played.track >= song.trackCount() || isPercussionTrack(song, played.track)) {
                    continue;
                }
                if (played.track == caret.track) {
                    snap.active.push_back(makePlayedInstrumentNote(song, played, activeMeasure,
                                                                   snap.overlayPitchClassLabels,
                                                                   options.labelMode));
                } else if (options.showOtherTracks) {
                    snap.otherTracks.push_back(
                        makePlayedInstrumentNote(song, played, activeMeasure,
                                                 snap.overlayPitchClassLabels, options.labelMode));
                }
            }

            if (options.showNextNotes) {
                std::optional<double> nextStart;
                for (auto it = upperIt; it != notes.end(); ++it) {
                    if (nextStart && std::abs(it->start - *nextStart) >= kOnsetEpsilonSeconds) {
                        break;
                    }
                    if (it->track != caret.track) {
                        continue;
                    }
                    if (!nextStart) {
                        nextStart = it->start;
                    }
                    snap.upcoming.push_back(makePlayedInstrumentNote(
                        song, *it, activeMeasure, snap.overlayPitchClassLabels, options.labelMode));
                }
            }
        }
    }

    if (snap.kind == InstrumentViewKind::Fretboard) {
        int maxPhysical = std::max(kDefaultFretCount, snap.capo);
        for (const InstrumentNote& note : snap.active) {
            if (note.fret >= 0) {
                maxPhysical = std::max(maxPhysical, snap.capo + note.fret);
            }
        }
        for (const InstrumentNote& note : snap.upcoming) {
            if (note.fret >= 0) {
                maxPhysical = std::max(maxPhysical, snap.capo + note.fret);
            }
        }
        snap.fretCount = std::clamp(maxPhysical, kDefaultFretCount, core::Tuning::kMaxFret);
    }

    switch (options.overlayMode) {
    case InstrumentOverlayMode::None:
        break;
    case InstrumentOverlayMode::Scale:
        snap.highlightedPitchClasses = instrumentScalePitchClasses(snap.key);
        break;
    case InstrumentOverlayMode::Chord: {
        const std::string_view chord = findLatestChordInTrack(
            song, trackObj, staffIdx, activeMeasure, stoppedOffset, playedShare);
        if (!chord.empty()) {
            snap.chordName = qstringFromView(chord);
            snap.highlightedPitchClasses = instrumentChordPitchClasses(chord);
        }
        break;
    }
    }

    return snap;
}

FretboardGeometry fretboardGeometry(std::span<const int> openStringMidis, int capo, int fretCount,
                                    double width, double height, bool leftHanded) {
    FretboardGeometry geom;
    geom.width = width;
    geom.height = height;
    geom.stringCount = static_cast<int>(openStringMidis.size());
    geom.fretCount = std::clamp(fretCount, 1, core::Tuning::kMaxFret);
    geom.capo = std::clamp(capo, 0, geom.fretCount);
    geom.leftHanded = leftHanded;
    geom.openStringMidis.assign(openStringMidis.begin(), openStringMidis.end());

    if (openStringMidis.empty() || !(width > 0.0) || !(height > 0.0)) {
        return geom;
    }

    const double padX = std::min(8.0, width * 0.02);
    const double usableWidth = std::max(1.0, width - 2.0 * padX);
    const double openWidth =
        std::min(usableWidth * 0.2, std::clamp(usableWidth * 0.055, 16.0, 34.0));
    const double nutWidth = std::min(openWidth * 0.5, std::clamp(usableWidth * 0.008, 3.0, 6.0));
    const double openLeft = padX;
    const double neckStart = openLeft + openWidth;
    const double neckEnd = padX + usableWidth;
    const double neckSpan = std::max(1.0, neckEnd - neckStart);

    const double padY = height >= 24.0 ? std::clamp(height * 0.14, 6.0, 24.0) : height * 0.1;
    const double topY = padY;
    const double bottomY = std::max(topY, height - padY);
    const int nStrings = geom.stringCount;
    geom.stringY.reserve(static_cast<std::size_t>(nStrings));
    if (nStrings == 1) {
        geom.stringY.push_back(0.5 * (topY + bottomY));
    } else {
        const double stepY = (bottomY - topY) / static_cast<double>(nStrings - 1);
        for (int s = 0; s < nStrings; ++s) {
            geom.stringY.push_back(topY + static_cast<double>(s) * stepY);
        }
    }

    const double halfGapY =
        nStrings > 1 ? 0.5 * std::abs(geom.stringY[1] - geom.stringY[0]) : 0.5 * height;
    const double boardTop = std::max(0.0, geom.stringY.front() - std::min(padY, halfGapY));
    const double boardBottom = std::min(height, geom.stringY.back() + std::min(padY, halfGapY));
    const double boardHeight = std::max(1.0, boardBottom - boardTop);

    auto mapX = [&](double rightHandedX) noexcept {
        return leftHanded ? (width - rightHandedX) : rightHandedX;
    };
    auto makeRectX = [&](double x0, double x1, double y, double h) noexcept {
        const double mx0 = mapX(x0);
        const double mx1 = mapX(x1);
        return QRectF(std::min(mx0, mx1), y, std::abs(mx1 - mx0), h);
    };

    geom.boardRect = makeRectX(neckStart, neckEnd, boardTop, boardHeight);
    geom.nutRect = makeRectX(neckStart - nutWidth, neckStart, boardTop, boardHeight);

    const double dMax = 1.0 - std::exp2(-static_cast<double>(geom.fretCount) / 12.0);
    geom.fretX.reserve(static_cast<std::size_t>(geom.fretCount + 1));
    for (int f = 0; f <= geom.fretCount; ++f) {
        const double norm = (1.0 - std::exp2(-static_cast<double>(f) / 12.0)) / dMax;
        geom.fretX.push_back(mapX(neckStart + neckSpan * norm));
    }

    geom.fretSlots.reserve(static_cast<std::size_t>(geom.fretCount + 1));
    {
        const double mx0 = mapX(openLeft);
        const double mx1 = mapX(neckStart);
        geom.fretSlots.push_back(
            {.fret = 0, .left = std::min(mx0, mx1), .right = std::max(mx0, mx1)});
    }
    for (int f = 1; f <= geom.fretCount; ++f) {
        const double x0 = geom.fretX[static_cast<std::size_t>(f - 1)];
        const double x1 = geom.fretX[static_cast<std::size_t>(f)];
        geom.fretSlots.push_back({.fret = f, .left = std::min(x0, x1), .right = std::max(x0, x1)});
    }

    if (geom.capo > 0 && static_cast<std::size_t>(geom.capo) < geom.fretSlots.size()) {
        const FretSlot& slot = geom.fretSlots[static_cast<std::size_t>(geom.capo)];
        const double slotWidth = slot.right - slot.left;
        const double capoWidth =
            std::min(slotWidth * 0.65, std::clamp(slotWidth * 0.34, 4.0, 10.0));
        const double capoX = slot.center() - 0.5 * capoWidth;
        geom.capoRect = QRectF(capoX, boardTop, capoWidth, boardHeight);
    }

    for (const int fret : kInlayFrets) {
        if (fret <= geom.fretCount) {
            geom.inlays.push_back({.fret = fret,
                                   .doubleDot = (fret == 12 || fret == 24),
                                   .x = geom.fretSlots[static_cast<std::size_t>(fret)].center()});
        }
    }

    return geom;
}

FretboardGeometry fretboardGeometry(const InstrumentSnapshot& snapshot, double width, double height,
                                    bool leftHanded) {
    return fretboardGeometry(snapshot.openStringMidis, snapshot.capo, snapshot.fretCount, width,
                             height, leftHanded);
}

std::optional<FretboardHit> hitFretboard(const FretboardGeometry& geometry, double x,
                                         double y) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || geometry.stringCount <= 0 ||
        geometry.openStringMidis.size() != static_cast<std::size_t>(geometry.stringCount) ||
        geometry.stringY.size() != static_cast<std::size_t>(geometry.stringCount) ||
        geometry.fretSlots.empty()) {
        return std::nullopt;
    }

    const double halfGap = geometry.stringCount > 1
                               ? 0.5 * std::abs(geometry.stringY[1] - geometry.stringY[0])
                               : 0.5 * geometry.height;
    if (y < geometry.stringY.front() - halfGap || y > geometry.stringY.back() + halfGap) {
        return std::nullopt;
    }

    std::size_t bestString = 0;
    double bestDist = std::abs(y - geometry.stringY[0]);
    for (std::size_t s = 1; s < geometry.stringY.size(); ++s) {
        const double dist = std::abs(y - geometry.stringY[s]);
        if (dist < bestDist) {
            bestDist = dist;
            bestString = s;
        }
    }

    std::optional<int> physicalFret;
    for (const FretSlot& slot : geometry.fretSlots) {
        if (slot.contains(x)) {
            physicalFret = slot.fret;
            break;
        }
    }
    if (!physicalFret) {
        return std::nullopt;
    }

    int relativeFret = 0;
    if (geometry.capo == 0) {
        relativeFret = *physicalFret;
    } else if (*physicalFret == 0 || *physicalFret == geometry.capo) {
        relativeFret = 0;
    } else if (*physicalFret < geometry.capo) {
        return std::nullopt;
    } else {
        relativeFret = *physicalFret - geometry.capo;
    }

    if (relativeFret < 0 || geometry.capo + relativeFret > core::Tuning::kMaxFret) {
        return std::nullopt;
    }

    const int midi = geometry.openStringMidis[bestString] + geometry.capo + relativeFret;
    if (!core::isMidi(midi)) {
        return std::nullopt;
    }

    return FretboardHit{
        .string = static_cast<int>(bestString + 1), .fret = relativeFret, .midi = midi};
}

std::pair<int, int> keyboardMidiRange(const InstrumentSnapshot& snapshot) noexcept {
    int minMidi = kKeyboardDefaultMinMidi;
    int maxMidi = kKeyboardDefaultMaxMidi;

    auto cover = [&](std::span<const InstrumentNote> notes) noexcept {
        for (const InstrumentNote& note : notes) {
            if (!core::isMidi(note.midi)) {
                continue;
            }
            const int clamped = std::clamp(note.midi, kPianoMinMidi, kPianoMaxMidi);
            if (clamped < minMidi) {
                const int octaveFloor =
                    (clamped / core::kSemitonesPerOctave) * core::kSemitonesPerOctave;
                minMidi = std::max(kPianoMinMidi, octaveFloor);
            }
            if (clamped > maxMidi) {
                const int octaveCeil =
                    ((clamped + core::kSemitonesPerOctave - 1) / core::kSemitonesPerOctave) *
                    core::kSemitonesPerOctave;
                maxMidi = std::min(kPianoMaxMidi, octaveCeil);
            }
        }
    };

    cover(snapshot.active);
    cover(snapshot.upcoming);
    cover(snapshot.otherTracks);
    return {minMidi, maxMidi};
}

KeyboardGeometry keyboardGeometry(double width, double height, int minMidi, int maxMidi) {
    KeyboardGeometry geom;
    geom.width = width;
    geom.height = height;
    const int lo = std::clamp(minMidi, kPianoMinMidi, kPianoMaxMidi);
    const int hi = std::clamp(std::max(lo, maxMidi), kPianoMinMidi, kPianoMaxMidi);
    geom.minMidi = lo;
    geom.maxMidi = hi;

    if (!(width > 0.0) || !(height > 0.0)) {
        return geom;
    }

    int whiteCount = 0;
    for (int m = lo; m <= hi; ++m) {
        if (!isBlackKey(m)) {
            ++whiteCount;
        }
    }
    if (whiteCount == 0) {
        return geom;
    }

    const double whiteWidth = width / static_cast<double>(whiteCount);
    const double blackWidth = whiteWidth * 0.6;
    const double blackHeight = height * 0.62;

    geom.whiteKeys.reserve(static_cast<std::size_t>(whiteCount));
    geom.blackKeys.reserve(static_cast<std::size_t>(hi - lo + 1 - whiteCount));

    int whiteIndex = 0;
    for (int m = lo; m <= hi; ++m) {
        if (!isBlackKey(m)) {
            geom.whiteKeys.push_back({.midi = m,
                                      .black = false,
                                      .rect = QRectF(static_cast<double>(whiteIndex) * whiteWidth,
                                                     0.0, whiteWidth, height)});
            ++whiteIndex;
        } else {
            const double rawX = static_cast<double>(whiteIndex) * whiteWidth - 0.5 * blackWidth;
            const double clampedX = std::clamp(rawX, 0.0, std::max(0.0, width - blackWidth));
            geom.blackKeys.push_back(
                {.midi = m, .black = true, .rect = QRectF(clampedX, 0.0, blackWidth, blackHeight)});
        }
    }
    return geom;
}

KeyboardGeometry keyboardGeometry(const InstrumentSnapshot& snapshot, double width, double height) {
    const auto [minMidi, maxMidi] = keyboardMidiRange(snapshot);
    return keyboardGeometry(width, height, minMidi, maxMidi);
}

std::optional<int> hitKeyboard(const KeyboardGeometry& geometry, double x, double y) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0 || x > geometry.width || y < 0.0 ||
        y > geometry.height) {
        return std::nullopt;
    }
    for (const KeyboardKey& key : geometry.blackKeys) {
        if (rectContainsInclusive(key.rect, x, y)) {
            return key.midi;
        }
    }
    for (const KeyboardKey& key : geometry.whiteKeys) {
        if (rectContainsInclusive(key.rect, x, y)) {
            return key.midi;
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::app
