// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tempo_map_model.hpp"

#include <ghostnote/core/tempo.hpp>

#include "score_common.hpp"
#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ghostnote::app {

namespace {

TempoMapPoint makePoint(int measure, const core::Fraction& offset, double position,
                        const core::Tempo& tempo, bool gradual, bool first, int playCount) {
    return TempoMapPoint{
        .measure = measure,
        .offset = offset,
        .position = position,
        .bpm = tempo.bpm(),
        .wholesPerSecond = tempo.wholesPerSecond(),
        .beatDenominator = denominatorOf(tempo.beatUnit().value()),
        .dotted = tempo.beatUnit().dots() > 0,
        .gradual = gradual,
        .first = first,
        .transition = TempoTransition::Hold,
        .playCount = playCount,
    };
}

} // namespace

TempoMapSnapshot buildTempoMapSnapshot(const core::Song& song) {
    TempoMapSnapshot snapshot;
    const std::size_t count = song.measureCount();
    snapshot.measureCount = static_cast<int>(count);
    if (count == 0) {
        return snapshot;
    }

    const std::vector<std::size_t> order = song.playOrder();
    snapshot.hasRepeats = order.size() != count;
    std::vector<int> playCounts(count, 0);
    for (const std::size_t playedMeasure : order) {
        if (playedMeasure < count) {
            ++playCounts[playedMeasure];
        }
    }

    snapshot.measureStarts.clear();
    snapshot.measureStarts.reserve(count + 1);

    // Measure 0 may carry an explicit TempoChange at offset 0 (e.g. gradual); if
    // not, the song's startTempo() establishes the opening written tempo.
    const auto& firstChanges = song.measureHeader(0).tempoChanges;
    const core::TempoChange* openingChange = nullptr;
    for (const core::TempoChange& change : firstChanges) {
        if (change.offset == core::Fraction{}) {
            openingChange = &change;
        }
    }
    if (openingChange != nullptr) {
        snapshot.points.push_back(makePoint(0, core::Fraction{}, 0.0, openingChange->tempo,
                                            openingChange->gradual, true, playCounts[0]));
    } else {
        snapshot.points.push_back(
            makePoint(0, core::Fraction{}, 0.0, song.startTempo(), false, true, playCounts[0]));
    }

    double songOffset = 0.0;
    for (std::size_t m = 0; m < count; ++m) {
        snapshot.measureStarts.push_back(songOffset);
        const core::MeasureHeader& header = song.measureHeader(m);
        for (const core::TempoChange& change : header.tempoChanges) {
            if (m == 0 && change.offset == core::Fraction{}) {
                continue;
            }
            snapshot.points.push_back(makePoint(static_cast<int>(m), change.offset,
                                                songOffset + change.offset.toDouble(), change.tempo,
                                                change.gradual, false, playCounts[m]));
        }
        songOffset += header.timeSignature.measureLength().toDouble();
    }
    snapshot.measureStarts.push_back(songOffset);
    snapshot.totalLength = songOffset;

    constexpr double kSpeedEpsilon = 1e-9;
    double minBpm = snapshot.points.front().bpm;
    double maxBpm = snapshot.points.front().bpm;
    for (std::size_t i = 0; i < snapshot.points.size(); ++i) {
        TempoMapPoint& point = snapshot.points[i];
        minBpm = std::min(minBpm, point.bpm);
        maxBpm = std::max(maxBpm, point.bpm);
        if (point.gradual && i + 1 < snapshot.points.size()) {
            const TempoMapPoint& next = snapshot.points[i + 1];
            if (next.position > point.position) {
                const double diff = next.wholesPerSecond - point.wholesPerSecond;
                if (diff > kSpeedEpsilon) {
                    point.transition = TempoTransition::Accelerando;
                } else if (diff < -kSpeedEpsilon) {
                    point.transition = TempoTransition::Ritardando;
                }
            }
        }
    }
    snapshot.minBpm = minBpm;
    snapshot.maxBpm = maxBpm;
    return snapshot;
}

double effectiveTempoBpm(double writtenBpm, int speedPercent) noexcept {
    return writtenBpm * static_cast<double>(speedPercent) / 100.0;
}

int activeTempoPointIndex(const TempoMapSnapshot& snapshot, int measure) noexcept {
    if (snapshot.points.empty() || measure < 0) {
        return -1;
    }
    const int target =
        snapshot.measureCount > 0 ? std::min(measure, snapshot.measureCount - 1) : measure;
    int active = 0;
    for (std::size_t i = 0; i < snapshot.points.size(); ++i) {
        const TempoMapPoint& point = snapshot.points[i];
        if (point.measure < target ||
            (point.measure == target && point.offset == core::Fraction{})) {
            active = static_cast<int>(i);
        } else {
            break;
        }
    }
    return active;
}

const TempoMapPoint* tempoPointAtMeasure(const TempoMapSnapshot& snapshot, int measure) noexcept {
    const int index = activeTempoPointIndex(snapshot, measure);
    if (index < 0 || static_cast<std::size_t>(index) >= snapshot.points.size()) {
        return nullptr;
    }
    return &snapshot.points[static_cast<std::size_t>(index)];
}

QString formatTempoBpm(double bpm) {
    const double rounded = std::round(bpm);
    if (std::abs(bpm - rounded) < 0.05) {
        return QString::number(static_cast<int>(rounded));
    }
    return QString::number(bpm, 'f', 1);
}

QString measurePositionLabel(int measure, const core::Fraction& offset) {
    const int oneBased = measure + 1;
    if (offset == core::Fraction{}) {
        return QString::number(oneBased);
    }
    return QStringLiteral("%1 + %2/%3")
        .arg(oneBased)
        .arg(offset.numerator())
        .arg(offset.denominator());
}

QString beatUnitLabel(int denominator, bool dotted) {
    if (!dotted) {
        switch (denominator) {
        case 1:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Whole note");
        case 2:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Half note");
        case 4:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Quarter note");
        case 8:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Eighth note");
        case 16:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Sixteenth note");
        case 32:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Thirty-second note");
        case 64:
            return QCoreApplication::translate("ghostnote::app::TempoMap", "Sixty-fourth note");
        default:
            return QStringLiteral("1/%1").arg(denominator);
        }
    }
    switch (denominator) {
    case 1:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted whole note");
    case 2:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted half note");
    case 4:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted quarter note");
    case 8:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted eighth note");
    case 16:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted sixteenth note");
    case 32:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted thirty-second note");
    case 64:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted sixty-fourth note");
    default:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Dotted 1/%1")
            .arg(denominator);
    }
}

QString beatUnitSymbol(int denominator, bool dotted) {
    QChar glyph(u'\uECA5');
    switch (denominator) {
    case 1:
        glyph = QChar(u'\uECA2');
        break;
    case 2:
        glyph = QChar(u'\uECA3');
        break;
    case 4:
        glyph = QChar(u'\uECA5');
        break;
    case 8:
        glyph = QChar(u'\uECA7');
        break;
    case 16:
        glyph = QChar(u'\uECA9');
        break;
    case 32:
        glyph = QChar(u'\uECAB');
        break;
    case 64:
        glyph = QChar(u'\uECAD');
        break;
    default:
        break;
    }
    return dotted ? QString(glyph) + QChar(u'\uECB7') : QString(glyph);
}

QString transitionKey(TempoTransition transition) {
    switch (transition) {
    case TempoTransition::Hold:
        return QStringLiteral("hold");
    case TempoTransition::Accelerando:
        return QStringLiteral("accelerando");
    case TempoTransition::Ritardando:
        return QStringLiteral("ritardando");
    }
    return QStringLiteral("hold");
}

QString transitionLabel(TempoTransition transition) {
    switch (transition) {
    case TempoTransition::Hold:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Hold");
    case TempoTransition::Accelerando:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Accelerando");
    case TempoTransition::Ritardando:
        return QCoreApplication::translate("ghostnote::app::TempoMap", "Ritardando");
    }
    return QCoreApplication::translate("ghostnote::app::TempoMap", "Hold");
}

const std::vector<TempoBeatUnitOption>& standardTempoBeatUnits() {
    static const std::vector<TempoBeatUnitOption> kOptions = {
        {.denominator = 1, .dotted = false},  {.denominator = 2, .dotted = true},
        {.denominator = 2, .dotted = false},  {.denominator = 4, .dotted = true},
        {.denominator = 4, .dotted = false},  {.denominator = 8, .dotted = true},
        {.denominator = 8, .dotted = false},  {.denominator = 16, .dotted = true},
        {.denominator = 16, .dotted = false},
    };
    return kOptions;
}

std::optional<double> parseTempoBpmInput(const QString& text) {
    QString normalized = text.trimmed();
    if (normalized.isEmpty()) {
        return std::nullopt;
    }
    normalized.replace(QLatin1Char(','), QLatin1Char('.'));

    bool sawDigit = false;
    bool sawDot = false;
    for (const QChar ch : normalized) {
        if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
            sawDigit = true;
            continue;
        }
        if (ch == QLatin1Char('.') && !sawDot) {
            sawDot = true;
            continue;
        }
        return std::nullopt;
    }
    if (!sawDigit) {
        return std::nullopt;
    }
    bool ok = false;
    const double value = normalized.toDouble(&ok);
    if (!ok || !std::isfinite(value) || !core::Tempo::inRange(value)) {
        return std::nullopt;
    }
    return value;
}

std::optional<int> parseMeasureNumberInput(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }
    for (const QChar ch : trimmed) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return std::nullopt;
        }
    }
    bool ok = false;
    const int value = trimmed.toInt(&ok, 10);
    if (!ok || value < 1) {
        return std::nullopt;
    }
    return value;
}

} // namespace ghostnote::app
