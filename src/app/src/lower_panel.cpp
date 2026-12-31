// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lower_panel.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include "instrument_view.hpp"
#include "mix_lane.hpp"
#include "score_common.hpp"
#include <QEasingCurve>
#include <QStringView>
#include <QVariantMap>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

// Numbers every 1, 2, 4... measures, at most this many apart.
constexpr int kLargestStep = 1 << 16;

struct LaneSpec {
    std::string_view id;
    std::string_view commandSuffix;
    const char* name;
    std::string_view kind;
    bool defaultShown = false;
    int defaultHeight = 0;
    int smallestHeight = 0;
};

constexpr std::array<LaneSpec, LowerLanes::kLaneCount> kLanes{{
    {.id = "notes",
     .commandSuffix = "Notes",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Notes"),
     .kind = "notes",
     .defaultShown = true,
     .defaultHeight = LowerLanes::kNotesHeight,
     .smallestHeight = LowerLanes::kSmallestNotes},
    {.id = "dynamics",
     .commandSuffix = "Dynamics",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Dynamics"),
     .kind = "dynamics",
     .defaultShown = true,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
    {.id = "volume",
     .commandSuffix = "Volume",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Volume"),
     .kind = "mix",
     .defaultShown = true,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
    {.id = "pan",
     .commandSuffix = "Pan",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Pan"),
     .kind = "mix",
     .defaultShown = false,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
    {.id = "recording",
     .commandSuffix = "Recording",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Recording"),
     .kind = "recording",
     .defaultShown = false,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
    {.id = "hihat",
     .commandSuffix = "HiHat",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Hi-hat opening"),
     .kind = "dynamics", // drawn as they are (DynamicsLaneView::hatOpenings)
     .defaultShown = false,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
}};

QString toQString(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

struct ParsedEffectId {
    core::EffectId effectId = 0;
    QString paramName;
};

// A whole number from 0 written without a leading zero, or nothing.
std::optional<qint64> wholeNumber(QStringView digits) {
    if (digits.isEmpty() || (digits.size() > 1 && digits.front() == QLatin1Char('0'))) {
        return std::nullopt;
    }
    for (const QChar ch : digits) {
        if (!ch.isDigit()) {
            return std::nullopt;
        }
    }
    bool ok = false;
    const qint64 number = digits.toLongLong(&ok, 10);
    return ok ? std::optional<qint64>(number) : std::nullopt;
}

// `<number>:<parameter>` after a lane id's prefix.
std::optional<std::pair<qint64, QString>> numberAndParameter(QStringView rest) {
    const qsizetype colon = rest.indexOf(QLatin1Char(':'));
    if (colon <= 0) {
        return std::nullopt;
    }
    const std::optional<qint64> number = wholeNumber(rest.first(colon));
    const QStringView paramView = rest.sliced(colon + 1);
    if (!number || paramView.isEmpty()) {
        return std::nullopt;
    }
    for (const QChar ch : paramView) {
        if (ch.isSpace() || ch == QLatin1Char(',') || ch == QLatin1Char(';')) {
            return std::nullopt;
        }
    }
    return std::pair{*number, paramView.toString()};
}

// An effect lane's id, `effect:<id>:<parameter>`: the caret's track's effect
// whose identifier is <id> (ADR-0415).
std::optional<ParsedEffectId> parseEffectLaneId(const QString& laneId) {
    if (!laneId.startsWith(QStringLiteral("effect:"))) {
        return std::nullopt;
    }
    const auto parsed = numberAndParameter(QStringView(laneId).sliced(7));
    if (!parsed || parsed->first < 1 || parsed->first > core::kMaxEffectId) {
        return std::nullopt;
    }
    return ParsedEffectId{.effectId = static_cast<core::EffectId>(parsed->first),
                          .paramName = parsed->second};
}

QString effectLaneId(core::EffectId effectId, const QString& paramName) {
    return QStringLiteral("effect:%1:%2").arg(effectId).arg(paramName);
}

// A lane saved before effects had identifiers, `fx:<place>:<parameter>`, as
// the lane of the effect a song saved then numbers <place> + 1; empty for
// any other text.
QString migratedEffectLaneId(const QString& laneId) {
    if (!laneId.startsWith(QStringLiteral("fx:"))) {
        return {};
    }
    const auto parsed = numberAndParameter(QStringView(laneId).sliced(3));
    if (!parsed || parsed->first >= core::kMaxEffectId) {
        return {};
    }
    return effectLaneId(static_cast<core::EffectId>(parsed->first + 1), parsed->second);
}

QString fallbackEffectParamTitle(const QString& paramName) {
    QString out;
    out.reserve(paramName.size());
    bool upper = true;
    for (const QChar ch : paramName) {
        if (ch == QLatin1Char('-') || ch == QLatin1Char('_')) {
            out.append(QLatin1Char(' '));
            upper = true;
        } else if (upper) {
            out.append(ch.toUpper());
            upper = false;
        } else {
            out.append(ch);
        }
    }
    return out;
}

constexpr bool isValidQuantizeGridDen(int denominator) noexcept {
    return denominator == 4 || denominator == 8 || denominator == 12 || denominator == 16 ||
           denominator == 24 || denominator == 32;
}

int roundedPercent(double ratio) noexcept {
    return static_cast<int>(std::lround(std::clamp(ratio, 0.0, 1.0) * 100.0));
}

bool updateUnitRatio(double& target, double value) noexcept {
    if (!std::isfinite(value)) {
        return false;
    }
    const double clamped = std::clamp(value, 0.0, 1.0);
    if (clamped == target) {
        return false;
    }
    target = clamped;
    return true;
}

void parsePercentOption(QStringView option, QStringView prefix, double& target) {
    if (!option.startsWith(prefix)) {
        return;
    }
    bool ok = false;
    const int pct = option.sliced(prefix.size()).trimmed().toInt(&ok, 10);
    if (ok) {
        target = static_cast<double>(std::clamp(pct, 0, 100)) / 100.0;
    }
}

} // namespace

PlayedTime::PlayedTime(const audio::Sequence& sequence, const core::Song& song,
                       const TimeWindow& window) noexcept
    : sequence_(&sequence), song_(&song), window_(window), speed_(sequence.speed()) {}

std::span<const audio::PlayedMeasure> PlayedTime::measuresInView() const noexcept {
    const std::span<const audio::PlayedMeasure> played = sequence_->measures();
    const double from = this->from();
    const double to = this->to();
    const auto first = std::ranges::partition_point(
        played, [from](const audio::PlayedMeasure& measure) { return measure.end <= from; });
    const auto last = std::ranges::partition_point(
        std::ranges::subrange(first, played.end()),
        [to](const audio::PlayedMeasure& measure) { return measure.start < to; });
    return {first, last};
}

std::size_t PlayedTime::firstInView() const noexcept {
    const std::span<const audio::PlayedMeasure> played = sequence_->measures();
    const double from = this->from();
    return static_cast<std::size_t>(
        std::ranges::partition_point(
            played, [from](const audio::PlayedMeasure& measure) { return measure.end <= from; }) -
        played.begin());
}

std::vector<TimeMark> timeMarks(const PlayedTime& played, double beatRoom, double numberRoom) {
    std::vector<TimeMark> marks;
    if (!played.shows()) {
        return marks;
    }
    const std::span<const audio::PlayedMeasure> shown = played.measuresInView();
    if (shown.empty()) {
        return marks;
    }
    const double scale = played.pixelsPerSecond();
    double narrowest = (shown.front().end - shown.front().start) * scale;
    for (const audio::PlayedMeasure& measure : shown) {
        narrowest = std::min(narrowest, (measure.end - measure.start) * scale);
    }
    int step = 1;
    while (narrowest * step < numberRoom && step < kLargestStep) {
        step *= 2;
    }
    const auto at = [&played](double seconds) {
        return static_cast<float>(played.x(seconds));
    };
    const auto inside = [&played](float x) {
        return x >= 0.0f && static_cast<double>(x) < played.width();
    };
    const core::Song& song = played.song();
    std::size_t pass = played.firstInView();
    for (const audio::PlayedMeasure& measure : shown) {
        const std::size_t playing = pass++;
        const core::MeasureHeader& header = song.measureHeader(measure.measure);
        const auto written = static_cast<std::uint32_t>(measure.measure);
        if (const float x = at(measure.start); inside(x)) {
            marks.push_back({.x = x,
                             .measure = written,
                             .beat = 0,
                             .numbered = measure.measure % static_cast<std::size_t>(step) == 0,
                             .section = !header.section.empty()});
        }
        // Each beat where it plays: apart as its pulse shares the measure, but
        // for what a fermata or a tempo change inside it moves.
        const core::TimeSignature& time = header.timeSignature;
        const double share = (time.pulseLength() / time.measureLength()).toDouble();
        const double length = measure.end - measure.start;
        if (!(share > 0.0) || length * share * scale < beatRoom) {
            continue;
        }
        std::uint16_t beat = 1;
        for (double fraction = share; fraction < 1.0 - 1e-9; fraction += share, ++beat) {
            if (const float x = at(played.sequence().secondsIn(playing, fraction)); inside(x)) {
                marks.push_back({.x = x, .measure = written, .beat = beat});
            }
        }
    }
    return marks;
}

// ---- TimeAxis ---------------------------------------------------------------

TimeAxis::TimeAxis(QObject* parent)
    : QObject(parent), now_([] {
          return std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch())
              .count();
      }),
      scrolledByHandAt_(std::numeric_limits<std::int64_t>::min() / 2) {
    turn_.setDuration(kTurnMs);
    turn_.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&turn_, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { place(value.toDouble(), window_.pixelsPerSecond); });
}

void TimeAxis::setSequence(std::shared_ptr<const audio::Sequence> sequence,
                           std::shared_ptr<const core::Song> song) {
    if (sequence == sequence_ && song == song_) {
        return;
    }
    // With none before, the view may be past the end of what comes.
    const double before = sequence_ ? duration() : std::numeric_limits<double>::infinity();
    sequence_ = std::move(sequence);
    song_ = std::move(song);
    mark();
    emit timeChanged();
    // Only a shorter song moves the view: a wider pane may leave it further on
    // than a scroll could. Another speed may round the same length differently.
    if (sequence_ && duration() < before - 1e-6) {
        stopTurning(); // it may be turning to past the new end
        place(startAt(window_.start), window_.pixelsPerSecond);
    }
}

void TimeAxis::setNumberRoom(double pixels) {
    if (pixels != numberRoom_) {
        numberRoom_ = pixels;
        mark();
    }
}

void TimeAxis::setClock(std::function<std::int64_t()> now) {
    now_ = std::move(now);
}

std::optional<double> TimeAxis::turningTo() const {
    if (turn_.state() != QAbstractAnimation::Running) {
        return std::nullopt;
    }
    return turn_.endValue().toDouble();
}

void TimeAxis::setWidth(double width) {
    if (width == window_.width) {
        return;
    }
    window_.width = width;
    mark();
    emit viewChanged();
    emit cursorChanged();
}

double TimeAxis::span() const noexcept {
    return window_.width / window_.pixelsPerSecond;
}

bool TimeAxis::canZoomIn() const noexcept {
    return window_.pixelsPerSecond < kMaxPixelsPerSecond;
}

bool TimeAxis::canZoomOut() const noexcept {
    return window_.pixelsPerSecond > kMinPixelsPerSecond;
}

double TimeAxis::duration() const noexcept {
    return sequence_ ? sequence_->duration() * sequence_->speed() : 0.0;
}

void TimeAxis::setPosition(double seconds) {
    if (seconds == position_) {
        return;
    }
    position_ = seconds;
    emit cursorChanged();
    follow();
}

void TimeAxis::setPositionSpeed(double speed) {
    if (speed == positionSpeed_ || !(speed > 0.0)) {
        return;
    }
    positionSpeed_ = speed;
    emit cursorChanged();
    follow();
}

void TimeAxis::setFollowing(bool following) {
    if (following != following_) {
        following_ = following;
        emit cursorChanged();
    }
}

double TimeAxis::cursor() const noexcept {
    return position_ >= 0.0 ? position_ * positionSpeed_ : -1.0;
}

double TimeAxis::cursorSeconds() const noexcept {
    const double at = cursor();
    return at >= 0.0 && sequence_ ? at / sequence_->speed() : -1.0;
}

std::optional<PlayedTime> TimeAxis::played(double width) const {
    if (!sequence_ || !song_) {
        return std::nullopt;
    }
    return PlayedTime(
        *sequence_, *song_,
        {.start = window_.start, .pixelsPerSecond = window_.pixelsPerSecond, .width = width});
}

double TimeAxis::cursorX() const noexcept {
    const double at = cursor();
    return at >= 0.0 ? window_.x(at) : -1.0;
}

bool TimeAxis::cursorShown() const noexcept {
    const double x = cursorX();
    return cursor() >= 0.0 && x >= 0.0 && x <= window_.width;
}

double TimeAxis::startAt(double seconds) const noexcept {
    return std::clamp(seconds, 0.0, std::max(0.0, duration() - span() / 2.0));
}

void TimeAxis::place(double start, double pixelsPerSecond) {
    if (start == window_.start && pixelsPerSecond == window_.pixelsPerSecond) {
        return;
    }
    window_.start = start;
    window_.pixelsPerSecond = pixelsPerSecond;
    mark();
    emit viewChanged();
    emit cursorChanged();
}

void TimeAxis::stopTurning() {
    turn_.stop();
}

void TimeAxis::mark() {
    std::vector<TimeMark> marks;
    if (const std::optional<PlayedTime> shown = played(window_.width)) {
        marks = timeMarks(*shown, kBeatRoom, numberRoom_);
    }
    if (marks != marks_) {
        marks_ = std::move(marks);
        emit marksChanged();
    }
}

void TimeAxis::zoomAround(double factor, double x) {
    stopTurning();
    const double at = window_.seconds(x);
    const double pixels =
        std::clamp(window_.pixelsPerSecond * factor, kMinPixelsPerSecond, kMaxPixelsPerSecond);
    // The start for the new scale, kept within the song at that scale.
    const double span = window_.width / pixels;
    const double start = std::clamp(at - x / pixels, 0.0, std::max(0.0, duration() - span / 2.0));
    place(start, pixels);
}

void TimeAxis::zoomIn() {
    zoomAround(kZoomStep, cursorShown() ? cursorX() : window_.width / 2.0);
}

void TimeAxis::zoomOut() {
    zoomAround(1.0 / kZoomStep, cursorShown() ? cursorX() : window_.width / 2.0);
}

void TimeAxis::showWholeSong() {
    stopTurning();
    place(0.0, std::clamp(window_.width / std::max(1.0, duration()), kMinPixelsPerSecond,
                          kMaxPixelsPerSecond));
}

void TimeAxis::fitToWidth(double width) {
    stopTurning();
    const double pixels =
        std::clamp(width / std::max(1.0, duration()), kMinPixelsPerSecond, kMaxPixelsPerSecond);
    if (width == window_.width && window_.start == 0.0 && window_.pixelsPerSecond == pixels) {
        return;
    }
    window_.width = width;
    window_.start = 0.0;
    window_.pixelsPerSecond = pixels;
    mark();
    emit viewChanged();
    emit cursorChanged();
}

void TimeAxis::showAt(double seconds) {
    stopTurning();
    place(startAt(seconds - span() / 3.0), window_.pixelsPerSecond);
}

void TimeAxis::showMeasure(int measure) {
    if (!sequence_ || measure < 0) {
        return;
    }
    if (const std::optional<double> at =
            sequence_->secondsAt(static_cast<std::size_t>(measure), 0.0)) {
        showAt(*at * sequence_->speed());
    }
}

void TimeAxis::scrollBy(double seconds) {
    scrollTo(window_.start + seconds);
}

void TimeAxis::scrollTo(double start) {
    stopTurning();
    scrolledByHandAt_ = now_();
    place(startAt(start), window_.pixelsPerSecond);
}

double TimeAxis::seekAt(double x) const {
    return std::clamp(window_.seconds(x), 0.0, duration()) / positionSpeed_;
}

void TimeAxis::follow() {
    const double at = cursor();
    if (!following_ || at < 0.0) {
        return;
    }
    const double x = window_.x(at);
    if (x >= 0.0 && x <= window_.width - kFollowEdge) {
        return;
    }
    if (now_() - scrolledByHandAt_ < kHandHoldMs) {
        return;
    }
    const double to = startAt(at - span() / 3.0);
    if (const std::optional<double> turning = turningTo();
        turning && std::abs(*turning - to) * window_.pixelsPerSecond < 1.0) {
        return;
    }
    turn_.stop();
    turn_.setStartValue(window_.start);
    turn_.setEndValue(to);
    turn_.start();
}

// ---- LowerLanes -------------------------------------------------------------

LowerLanes::LowerLanes(QObject* parent) : QAbstractListModel(parent) {
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        lanes_[index] = first(index);
    }
}

LowerLanes::Lane LowerLanes::first(std::size_t index) {
    // The notes and their dynamics show at first; the volume and the pan when
    // asked for.
    const LaneSpec& spec = kLanes.at(index);
    return {.shown = spec.defaultShown, .height = spec.defaultHeight};
}

int LowerLanes::smallest(std::size_t index) {
    return kLanes.at(index).smallestHeight;
}

int LowerLanes::builtinIndexOf(const QString& lane) {
    const auto found = std::ranges::find_if(kLanes, [&lane](const LaneSpec& spec) {
        return lane == QLatin1StringView(spec.id.data(), static_cast<qsizetype>(spec.id.size()));
    });
    return found == kLanes.end() ? -1 : static_cast<int>(found - kLanes.begin());
}

int LowerLanes::effectRowIndexOf(const QString& lane) const {
    const auto found = std::ranges::find_if(
        effectLanes_, [&lane](const EffectLane& entry) { return entry.id == lane; });
    return found == effectLanes_.end() ? -1 : static_cast<int>(found - effectLanes_.begin());
}

QStringList LowerLanes::lanes() {
    QStringList out;
    out.reserve(static_cast<qsizetype>(kLanes.size()));
    for (const LaneSpec& spec : kLanes) {
        out.append(toQString(spec.id));
    }
    return out;
}

int LowerLanes::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(lanes_.size() + effectLanes_.size());
}

QVariant LowerLanes::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) {
        return {};
    }
    const auto row = static_cast<std::size_t>(index.row());
    if (row < kLanes.size()) {
        const LaneSpec& spec = kLanes.at(row);
        switch (role) {
        case LaneRole:
            return toQString(spec.id);
        case NameRole:
            return tr(spec.name);
        case CommandSuffixRole:
            return toQString(spec.commandSuffix);
        case KindRole:
            return toQString(spec.kind);
        case ShownRole:
            return lanes_.at(row).shown;
        case SizeRole:
            return lanes_.at(row).height;
        case SmallestRole:
            return spec.smallestHeight;
        case HasPointsRole:
            return builtinHasPoints_.at(row);
        case EffectIndexRole:
            return -1;
        case EffectIdRole:
            return 0;
        case EffectParamRole:
            return QString();
        case RemovableRole:
            return false;
        default:
            return {};
        }
    }
    const EffectLane& fx = effectLanes_.at(row - kLanes.size());
    switch (role) {
    case LaneRole:
        return fx.id;
    case NameRole:
        return fx.name;
    case CommandSuffixRole:
        return QString();
    case KindRole:
        return QStringLiteral("effect");
    case ShownRole:
        return fx.shown;
    case SizeRole:
        return fx.height;
    case SmallestRole:
        return kSmallest;
    case HasPointsRole:
        return fx.hasPoints;
    case EffectIndexRole:
        return fx.effectIndex;
    case EffectIdRole:
        return static_cast<int>(fx.effectId);
    case EffectParamRole:
        return fx.paramName;
    case RemovableRole:
        return true;
    default:
        return {};
    }
}

QHash<int, QByteArray> LowerLanes::roleNames() const {
    static const QHash<int, QByteArray> roles{
        {LaneRole, "lane"},
        {NameRole, "name"},
        {CommandSuffixRole, "commandSuffix"},
        {KindRole, "kind"},
        {ShownRole, "shown"},
        {SizeRole, "size"},
        {SmallestRole, "smallest"},
        {HasPointsRole, "hasPoints"},
        {EffectIndexRole, "effectIndex"},
        {EffectIdRole, "effectId"},
        {EffectParamRole, "effectParam"},
        {RemovableRole, "removable"},
    };
    return roles;
}

namespace {

/// `options` without what `LowerLanes::state` is cut by, one space between words.
QString plainOptions(QStringView options) {
    QString plain;
    for (const QChar letter : options) {
        if (letter != u';' && letter != u',') {
            plain += letter;
        }
    }
    return plain.simplified();
}

} // namespace

QString LowerLanes::state() const {
    QStringList parts;
    QStringList manualIds;
    const QStringList ids = lanes();
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        const bool persistedShown =
            manualBuiltins_.at(index) ? lanes_.at(index).shown : first(index).shown;
        parts.append(QStringLiteral("%1 %2 %3")
                         .arg(ids.at(static_cast<qsizetype>(index)))
                         .arg(persistedShown ? 1 : 0)
                         .arg(lanes_.at(index).height));
        if (manualBuiltins_.at(index)) {
            manualIds.append(ids.at(static_cast<qsizetype>(index)));
        }
    }
    for (const SavedEffect& saved : persistedEffects_) {
        const bool persistedShown = saved.manualShown ? saved.shown : false;
        parts.append(
            QStringLiteral("%1 %2 %3").arg(saved.id).arg(persistedShown ? 1 : 0).arg(saved.height));
        if (saved.manualShown) {
            manualIds.append(saved.id);
        }
    }
    QString encoded = parts.join(QLatin1Char(','));
    if (!manualIds.isEmpty()) {
        encoded += QStringLiteral(";manual=%1").arg(manualIds.join(QLatin1Char(',')));
    } else if (!persistedEffects_.empty()) {
        encoded += QStringLiteral(";manual=");
    }
    if (playedMode_) {
        encoded += QStringLiteral(";mode=played");
    }
    if (const int pct = roundedPercent(quantizeStrength_); pct != 100) {
        encoded += QStringLiteral(";qstrength=%1").arg(pct);
    }
    if (const int pct = roundedPercent(quantizeSwing_); pct != 0) {
        encoded += QStringLiteral(";qswing=%1").arg(pct);
    }
    if (quantizeGridDen_ != kDefaultQuantizeGridDen) {
        encoded += QStringLiteral(";qgrid=%1").arg(quantizeGridDen_);
    }
    if (const int pct = roundedPercent(humanizeAmount_); pct != 35) {
        encoded += QStringLiteral(";hamount=%1").arg(pct);
    }
    if (!instrumentOptions_.isEmpty()) {
        encoded += QStringLiteral(";inst=%1").arg(instrumentOptions_);
    }
    if (!rollOptions_.isEmpty()) {
        encoded += QStringLiteral(";roll=%1").arg(rollOptions_);
    }
    return encoded;
}

void LowerLanes::setState(const QString& state) {
    std::array<Lane, kLaneCount> read{};
    for (std::size_t index = 0; index < read.size(); ++index) {
        read[index] = first(index);
    }
    std::vector<SavedEffect> readEffects;
    QString nextRollOptions;
    bool nextPlayedMode = false;
    double nextQuantizeStrength = kDefaultQuantizeStrength;
    double nextQuantizeSwing = kDefaultQuantizeSwing;
    int nextQuantizeGridDen = kDefaultQuantizeGridDen;
    double nextHumanizeAmount = kDefaultHumanizeAmount;
    QStringList instTokens;
    bool inInst = false;
    bool hasManualSegment = false;
    QStringList manualTokens;
    const auto segments = QStringView(state).split(QLatin1Char(';'));
    const QStringView lanesPart = segments.isEmpty() ? QStringView{} : segments.first();
    for (const QStringView part : lanesPart.split(QLatin1Char(','))) {
        const auto words = part.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.size() != 3) {
            continue;
        }
        const QString token = words.at(0).toString();
        bool readHeight = false;
        const int height = words.at(2).toInt(&readHeight);
        const bool readShown = words.at(1) == u"0" || words.at(1) == u"1";
        if (!readHeight || !readShown) {
            continue;
        }
        const int index = builtinIndexOf(token);
        if (index >= 0) {
            const auto at = static_cast<std::size_t>(index);
            read[at] = {.shown = words.at(1) == u"1",
                        .height = std::clamp(height, smallest(at), kTallest)};
            continue;
        }
        QString lane = token;
        if (!parseEffectLaneId(lane)) {
            lane = migratedEffectLaneId(token);
        }
        if (!lane.isEmpty()) {
            const SavedEffect parsed{.id = lane,
                                     .shown = words.at(1) == u"1",
                                     .height = std::clamp(height, kSmallest, kTallest)};
            const auto existing = std::ranges::find(readEffects, lane, &SavedEffect::id);
            if (existing != readEffects.end()) {
                *existing = parsed;
            } else {
                readEffects.push_back(parsed);
            }
        }
    }
    for (qsizetype i = 1; i < segments.size(); ++i) {
        const QStringView option = segments.at(i).trimmed();
        if (option == u"mode=played") {
            inInst = false;
            nextPlayedMode = true;
        } else if (option == u"mode=written") {
            inInst = false;
            nextPlayedMode = false;
        } else if (option.startsWith(u"qstrength=")) {
            inInst = false;
            parsePercentOption(option, u"qstrength=", nextQuantizeStrength);
        } else if (option.startsWith(u"qswing=")) {
            inInst = false;
            parsePercentOption(option, u"qswing=", nextQuantizeSwing);
        } else if (option.startsWith(u"qgrid=")) {
            inInst = false;
            bool ok = false;
            const int den = option.sliced(6).trimmed().toInt(&ok, 10);
            if (ok && isValidQuantizeGridDen(den)) {
                nextQuantizeGridDen = den;
            }
        } else if (option.startsWith(u"hamount=")) {
            inInst = false;
            parsePercentOption(option, u"hamount=", nextHumanizeAmount);
        } else if (option.startsWith(u"manual=")) {
            inInst = false;
            hasManualSegment = true;
            manualTokens.clear();
            for (const QStringView raw :
                 option.sliced(7).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                QString token = raw.trimmed().toString();
                if (token.startsWith(QStringLiteral("fx:"))) {
                    token = migratedEffectLaneId(token);
                }
                if (!token.isEmpty()) {
                    manualTokens.append(std::move(token));
                }
            }
        } else if (option.startsWith(u"inst=")) {
            inInst = true;
            QString token = option.sliced(5).trimmed().toString();
            token.replace(QLatin1Char(','), QLatin1Char(';'));
            if (!token.isEmpty()) {
                instTokens.append(std::move(token));
            }
        } else if (option.startsWith(u"roll=")) {
            inInst = false;
            nextRollOptions = plainOptions(option.sliced(5));
        } else if (inInst && !option.isEmpty()) {
            QString token = option.toString();
            token.replace(QLatin1Char(','), QLatin1Char(';'));
            instTokens.append(std::move(token));
        }
    }
    const QString nextInstrumentOptions = plainInstrumentOptions(instTokens.join(QLatin1Char(';')));
    std::array<bool, kLaneCount> nextManualBuiltins{};
    if (hasManualSegment) {
        for (const QString& token : manualTokens) {
            if (const int idx = builtinIndexOf(token); idx >= 0) {
                nextManualBuiltins[static_cast<std::size_t>(idx)] = true;
            }
        }
        for (SavedEffect& fx : readEffects) {
            fx.manualShown = manualTokens.contains(fx.id);
            if (!fx.manualShown) {
                fx.shown = false;
            }
        }
    } else {
        for (std::size_t index = 0; index < read.size(); ++index) {
            nextManualBuiltins[index] = (read.at(index).shown != first(index).shown);
        }
        for (SavedEffect& fx : readEffects) {
            fx.manualShown = true;
        }
    }

    bool anyChanged = false;
    if (nextManualBuiltins != manualBuiltins_) {
        manualBuiltins_ = nextManualBuiltins;
        anyChanged = true;
    }
    for (std::size_t index = 0; index < read.size(); ++index) {
        Lane target = read.at(index);
        if (hasSynced_ && !manualBuiltins_.at(index)) {
            target.shown = first(index).shown || builtinHasContent_.at(index);
        }
        if (applyLane(index, target)) {
            anyChanged = true;
        }
    }
    const bool persistedDiff = persistedEffects_.size() != readEffects.size() ||
                               !std::ranges::equal(persistedEffects_, readEffects,
                                                   [](const SavedEffect& a, const SavedEffect& b) {
                                                       return a.id == b.id && a.shown == b.shown &&
                                                              a.height == b.height &&
                                                              a.manualShown == b.manualShown;
                                                   });
    if (persistedDiff) {
        persistedEffects_ = std::move(readEffects);
        anyChanged = true;
    }
    if (reconcileEffectLanes()) {
        anyChanged = true;
    }
    const bool modeChanged = nextPlayedMode != playedMode_;
    if (modeChanged) {
        playedMode_ = nextPlayedMode;
        emit playedModeChanged();
        anyChanged = true;
    }
    if (nextQuantizeStrength != quantizeStrength_) {
        quantizeStrength_ = nextQuantizeStrength;
        emit quantizeStrengthChanged();
        anyChanged = true;
    }
    if (nextQuantizeSwing != quantizeSwing_) {
        quantizeSwing_ = nextQuantizeSwing;
        emit quantizeSwingChanged();
        anyChanged = true;
    }
    if (nextQuantizeGridDen != quantizeGridDen_) {
        quantizeGridDen_ = nextQuantizeGridDen;
        emit quantizeGridDenChanged();
        anyChanged = true;
    }
    if (nextHumanizeAmount != humanizeAmount_) {
        humanizeAmount_ = nextHumanizeAmount;
        emit humanizeAmountChanged();
        anyChanged = true;
    }
    if (nextInstrumentOptions != instrumentOptions_) {
        instrumentOptions_ = nextInstrumentOptions;
        emit instrumentOptionsChanged();
        anyChanged = true;
    }
    if (nextRollOptions != rollOptions_) {
        rollOptions_ = nextRollOptions;
        emit rollOptionsChanged();
        anyChanged = true;
    }
    if (anyChanged) {
        emit changed();
    }
}

void LowerLanes::setPlayedMode(bool played) {
    if (played == playedMode_) {
        return;
    }
    playedMode_ = played;
    emit playedModeChanged();
    emit changed();
}

void LowerLanes::setQuantizeStrength(double strength) {
    if (updateUnitRatio(quantizeStrength_, strength)) {
        emit quantizeStrengthChanged();
        emit changed();
    }
}

void LowerLanes::setQuantizeSwing(double swing) {
    if (updateUnitRatio(quantizeSwing_, swing)) {
        emit quantizeSwingChanged();
        emit changed();
    }
}

void LowerLanes::setQuantizeGridDen(int denominator) {
    if (!isValidQuantizeGridDen(denominator) || denominator == quantizeGridDen_) {
        return;
    }
    quantizeGridDen_ = denominator;
    emit quantizeGridDenChanged();
    emit changed();
}

void LowerLanes::setHumanizeAmount(double amount) {
    if (updateUnitRatio(humanizeAmount_, amount)) {
        emit humanizeAmountChanged();
        emit changed();
    }
}

void LowerLanes::setRollOptions(const QString& options) {
    const QString plain = plainOptions(options);
    if (plain == rollOptions_) {
        return;
    }
    rollOptions_ = plain;
    emit rollOptionsChanged();
    emit changed();
}

void LowerLanes::setInstrumentOptions(const QString& options) {
    const QString normalized = plainInstrumentOptions(options);
    if (normalized == instrumentOptions_) {
        return;
    }
    instrumentOptions_ = normalized;
    emit instrumentOptionsChanged();
    emit changed();
}

int LowerLanes::shownHeight() const {
    int height = 0;
    for (const Lane& lane : lanes_) {
        height += lane.shown ? lane.height : 0;
    }
    for (const EffectLane& fx : effectLanes_) {
        height += fx.shown ? fx.height : 0;
    }
    return height;
}

QStringList LowerLanes::shownLanes() const {
    QStringList shown;
    const QStringList ids = lanes();
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        if (lanes_.at(index).shown) {
            shown.append(ids.at(static_cast<qsizetype>(index)));
        }
    }
    for (const EffectLane& fx : effectLanes_) {
        if (fx.shown) {
            shown.append(fx.id);
        }
    }
    return shown;
}

bool LowerLanes::hasHiddenLanes() const {
    for (const Lane& lane : lanes_) {
        if (!lane.shown) {
            return true;
        }
    }
    for (const EffectLane& fx : effectLanes_) {
        if (!fx.shown) {
            return true;
        }
    }
    return false;
}

bool LowerLanes::hasHiddenWithPoints() const {
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        if (!lanes_.at(index).shown && builtinHasPoints_.at(index)) {
            return true;
        }
    }
    for (const EffectLane& fx : effectLanes_) {
        if (!fx.shown && fx.hasPoints) {
            return true;
        }
    }
    return false;
}

QVariantList LowerLanes::foldedLanesWithPoints() const {
    QVariantList out;
    const QStringList ids = lanes();
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        if (lanes_.at(index).shown || !builtinHasPoints_.at(index)) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("lane"), ids.at(static_cast<qsizetype>(index)));
        entry.insert(QStringLiteral("name"), tr(kLanes.at(index).name));
        entry.insert(QStringLiteral("effectIndex"), -1);
        entry.insert(QStringLiteral("effectId"), 0);
        entry.insert(QStringLiteral("effectParam"), QString());
        out.append(entry);
    }
    for (const EffectLane& fx : effectLanes_) {
        if (fx.shown || !fx.hasPoints) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("lane"), fx.id);
        entry.insert(QStringLiteral("name"), fx.name);
        entry.insert(QStringLiteral("effectIndex"), fx.effectIndex);
        entry.insert(QStringLiteral("effectId"), static_cast<int>(fx.effectId));
        entry.insert(QStringLiteral("effectParam"), fx.paramName);
        out.append(entry);
    }
    return out;
}

bool LowerLanes::readTrackEffects(std::span<const core::Effect> effects) {
    const bool sameChain =
        std::ranges::equal(effects, cachedTrackEffects_,
                           [](const core::Effect& effect, const TrackEffectCache& cached) {
                               return effect.id == cached.id && effect.kind == cached.kind;
                           });
    if (!sameChain) {
        ++effectNameBuilds_;
        std::vector<TrackEffectCache> next;
        next.reserve(effects.size());
        for (std::size_t e = 0; e < effects.size(); ++e) {
            const core::Effect& effect = effects[e];
            const auto sameKindTotal =
                std::ranges::count(effects, effect.kind, &core::Effect::kind);
            const QString baseTitle = formatEffectName(effect.kind);
            TrackEffectCache cache{.id = effect.id, .kind = effect.kind, .title = baseTitle};
            if (sameKindTotal > 1) {
                const auto occurrence =
                    std::ranges::count(effects.first(e), effect.kind, &core::Effect::kind) + 1;
                cache.title = QStringLiteral("%1 %2").arg(baseTitle).arg(occurrence);
            }
            const std::span<const core::EffectParameter> specs =
                core::effectParameters(effect.kind);
            cache.params.reserve(specs.size());
            for (std::size_t p = 0; p < specs.size(); ++p) {
                cache.params.push_back({.name = qstring(specs[p].name),
                                        .label = formatEffectParamName(effect.kind, p)});
            }
            next.push_back(std::move(cache));
        }
        cachedTrackEffects_ = std::move(next);
    }
    bool moved = !sameChain;
    for (std::size_t e = 0; e < effects.size(); ++e) {
        std::vector<TrackParamCache>& params = cachedTrackEffects_[e].params;
        std::vector<bool> points(params.size(), false);
        for (const core::EffectChange& change : effects[e].changes) {
            if (change.parameter < points.size()) {
                points[change.parameter] = true;
            }
        }
        for (std::size_t p = 0; p < params.size(); ++p) {
            if (params[p].hasPoints != points[p]) {
                params[p].hasPoints = points[p];
                moved = true;
            }
        }
    }
    return moved;
}

void LowerLanes::syncWithSong(const core::Song* song, int caretTrack) {
    std::array<bool, kLaneCount> nextBuiltinPoints{};
    std::array<bool, kLaneCount> nextBuiltinContent{
        first(0).shown,
        first(1).shown,
        false,
        false,
        song != nullptr && song->recording().has_value(),
        false};
    std::span<const core::Effect> effects;
    const bool syncedBefore = std::exchange(hasSynced_, song != nullptr);

    if (song != nullptr && caretTrack >= 0 &&
        static_cast<std::size_t>(caretTrack) < song->trackCount()) {
        const core::Track& track = song->track(static_cast<std::size_t>(caretTrack));
        for (const core::MixChange& change : track.mixChanges()) {
            if (change.parameter == core::MixParameter::Volume) {
                nextBuiltinPoints[2] = true;
            } else if (change.parameter == core::MixParameter::Pan) {
                nextBuiltinPoints[3] = true;
            }
            if (nextBuiltinPoints[2] && nextBuiltinPoints[3]) {
                break;
            }
        }
        nextBuiltinContent[2] = nextBuiltinPoints[2];
        nextBuiltinContent[3] = nextBuiltinPoints[3];
        nextBuiltinContent[5] = nextBuiltinPoints[5] = core::tellsHatPedal(track);
        effects = track.effects();
    }

    builtinHasContent_ = nextBuiltinContent;

    bool anyChanged = false;
    for (std::size_t index = 0; index < kLaneCount; ++index) {
        if (builtinHasPoints_.at(index) != nextBuiltinPoints.at(index)) {
            builtinHasPoints_[index] = nextBuiltinPoints[index];
            const QModelIndex row = this->index(static_cast<int>(index));
            emit dataChanged(row, row, {HasPointsRole});
            anyChanged = true;
        }
        if (!manualBuiltins_.at(index)) {
            const bool targetShown = first(index).shown || builtinHasContent_.at(index);
            if (applyLane(index, {.shown = targetShown, .height = lanes_.at(index).height})) {
                anyChanged = true;
            }
        }
    }

    // The rows follow the chain and what was chosen of its lanes; a choice
    // brings them up to date as it is made.
    const bool chainMoved = readTrackEffects(effects);
    if ((chainMoved || hasSynced_ != syncedBefore) && reconcileEffectLanes()) {
        anyChanged = true;
    }
    if (anyChanged) {
        emit changed();
    }
}

void LowerLanes::toggleEffectLane(int effectId, const QString& paramName) {
    if (effectId < 1 || paramName.isEmpty()) {
        return;
    }
    const auto wanted = static_cast<core::EffectId>(effectId);
    const QString id = effectLaneId(wanted, paramName);
    if (!parseEffectLaneId(id)) {
        return;
    }
    if (hasSynced_) {
        const auto found = std::ranges::find(cachedTrackEffects_, wanted, &TrackEffectCache::id);
        if (found == cachedTrackEffects_.end()) {
            return;
        }
        const auto& params = found->params;
        if (std::ranges::find(params, paramName, &TrackParamCache::name) == params.end()) {
            return;
        }
    }

    const auto savedIt = std::ranges::find(persistedEffects_, id, &SavedEffect::id);
    const int row = effectRowIndexOf(id);
    const bool currentShown =
        row >= 0
            ? effectLanes_.at(static_cast<std::size_t>(row)).shown
            : (savedIt != persistedEffects_.end() && savedIt->manualShown ? savedIt->shown : false);
    const int height = row >= 0
                           ? effectLanes_.at(static_cast<std::size_t>(row)).height
                           : (savedIt != persistedEffects_.end() ? savedIt->height : kLaneHeight);
    upsertSavedEffect(id, !currentShown, height, /*manualShown=*/true);
    if (reconcileEffectLanes()) {
        emit changed();
    }
}

void LowerLanes::removeEffectLane(const QString& laneId) {
    if (!parseEffectLaneId(laneId)) {
        return;
    }
    const auto savedCount = persistedEffects_.size();
    std::erase_if(persistedEffects_,
                  [&laneId](const SavedEffect& entry) { return entry.id == laneId; });
    const bool persistedChanged = persistedEffects_.size() != savedCount;
    const bool rowsChanged = reconcileEffectLanes();
    if (persistedChanged || rowsChanged) {
        emit changed();
    }
}

bool LowerLanes::isShown(const QString& lane) const {
    if (const int index = builtinIndexOf(lane); index >= 0) {
        return lanes_.at(static_cast<std::size_t>(index)).shown;
    }
    const int fxIndex = effectRowIndexOf(lane);
    return fxIndex >= 0 && effectLanes_.at(static_cast<std::size_t>(fxIndex)).shown;
}

int LowerLanes::height(const QString& lane) const {
    if (const int index = builtinIndexOf(lane); index >= 0) {
        return lanes_.at(static_cast<std::size_t>(index)).height;
    }
    const int fxIndex = effectRowIndexOf(lane);
    return fxIndex < 0 ? 0 : effectLanes_.at(static_cast<std::size_t>(fxIndex)).height;
}

void LowerLanes::show(const QString& lane, bool shown) {
    if (const int index = builtinIndexOf(lane); index >= 0) {
        const auto at = static_cast<std::size_t>(index);
        const bool wasManual = manualBuiltins_.at(at);
        manualBuiltins_[at] = true;
        const bool laneChanged = applyLane(at, {.shown = shown, .height = lanes_.at(at).height});
        if (laneChanged || !wasManual) {
            emit changed();
        }
        if (laneChanged && shown) {
            emit laneOpened(lane);
        }
        return;
    }
    const int fxIndex = effectRowIndexOf(lane);
    if (fxIndex < 0) {
        return;
    }
    const EffectLane& existing = effectLanes_.at(static_cast<std::size_t>(fxIndex));
    const auto savedIt = std::ranges::find(persistedEffects_, lane, &SavedEffect::id);
    const bool wasManual = savedIt != persistedEffects_.end() && savedIt->manualShown;
    if (existing.shown == shown && wasManual) {
        return;
    }
    upsertSavedEffect(lane, shown, existing.height, /*manualShown=*/true);
    if (reconcileEffectLanes() || !wasManual) {
        emit changed();
    }
    if (shown) {
        emit laneOpened(lane);
    }
}

void LowerLanes::resize(const QString& lane, int height) {
    if (const int index = builtinIndexOf(lane); index >= 0) {
        const auto at = static_cast<std::size_t>(index);
        set(at,
            {.shown = lanes_.at(at).shown, .height = std::clamp(height, smallest(at), kTallest)});
        return;
    }
    const int fxIndex = effectRowIndexOf(lane);
    if (fxIndex < 0) {
        return;
    }
    const int clamped = std::clamp(height, kSmallest, kTallest);
    const EffectLane& existing = effectLanes_.at(static_cast<std::size_t>(fxIndex));
    if (existing.height == clamped) {
        return;
    }
    const auto savedIt = std::ranges::find(persistedEffects_, lane, &SavedEffect::id);
    const bool keepManual = savedIt != persistedEffects_.end() && savedIt->manualShown;
    upsertSavedEffect(lane, keepManual ? existing.shown : false, clamped, keepManual);
    if (reconcileEffectLanes()) {
        emit changed();
    }
}

void LowerLanes::upsertSavedEffect(const QString& id, bool shown, int height, bool manualShown) {
    const auto found = std::ranges::find(persistedEffects_, id, &SavedEffect::id);
    if (found != persistedEffects_.end()) {
        found->shown = shown;
        found->height = height;
        found->manualShown = manualShown;
    } else {
        persistedEffects_.push_back(
            {.id = id, .shown = shown, .height = height, .manualShown = manualShown});
    }
}

bool LowerLanes::reconcileEffectLanes() {
    std::vector<EffectLane> target;
    target.reserve(persistedEffects_.size() + cachedTrackEffects_.size());

    // The caret's track's effect whose identifier is `effectId`, by its
    // place now (ADR-0415); -1 when the chain holds none.
    const auto placeOf = [this](core::EffectId effectId) {
        const auto found = std::ranges::find(cachedTrackEffects_, effectId, &TrackEffectCache::id);
        return found == cachedTrackEffects_.end()
                   ? -1
                   : static_cast<int>(found - cachedTrackEffects_.begin());
    };
    const auto findParam = [this](int place, const QString& paramName) -> const TrackParamCache* {
        if (place < 0) {
            return nullptr;
        }
        const auto& params = cachedTrackEffects_[static_cast<std::size_t>(place)].params;
        const auto it = std::ranges::find(params, paramName, &TrackParamCache::name);
        return it == params.end() ? nullptr : &(*it);
    };

    for (const SavedEffect& saved : persistedEffects_) {
        const std::optional<ParsedEffectId> parsed = parseEffectLaneId(saved.id);
        if (!parsed) {
            continue;
        }
        if (hasSynced_) {
            const int place = placeOf(parsed->effectId);
            const TrackParamCache* param = findParam(place, parsed->paramName);
            if (param == nullptr) {
                continue;
            }
            if (!saved.manualShown && !param->hasPoints) {
                continue;
            }
            const QString& effectTitle = cachedTrackEffects_[static_cast<std::size_t>(place)].title;
            target.push_back({.id = saved.id,
                              .name = QStringLiteral("%1 \u00B7 %2").arg(effectTitle, param->label),
                              .effectId = parsed->effectId,
                              .effectIndex = place,
                              .paramName = parsed->paramName,
                              .shown = saved.manualShown ? saved.shown : param->hasPoints,
                              .height = std::clamp(saved.height, kSmallest, kTallest),
                              .hasPoints = param->hasPoints});
        } else {
            target.push_back({.id = saved.id,
                              .name = QStringLiteral("%1 %2 \u00B7 %3")
                                          .arg(tr("FX"))
                                          .arg(parsed->effectId)
                                          .arg(fallbackEffectParamTitle(parsed->paramName)),
                              .effectId = parsed->effectId,
                              .effectIndex = -1,
                              .paramName = parsed->paramName,
                              .shown = saved.manualShown ? saved.shown : false,
                              .height = std::clamp(saved.height, kSmallest, kTallest),
                              .hasPoints = false});
        }
    }

    if (hasSynced_) {
        for (std::size_t e = 0; e < cachedTrackEffects_.size(); ++e) {
            const TrackEffectCache& fx = cachedTrackEffects_[e];
            for (const TrackParamCache& param : fx.params) {
                if (!param.hasPoints) {
                    continue;
                }
                const QString id = effectLaneId(fx.id, param.name);
                if (std::ranges::find(target, id, &EffectLane::id) != target.end()) {
                    continue;
                }
                target.push_back({.id = id,
                                  .name = QStringLiteral("%1 \u00B7 %2").arg(fx.title, param.label),
                                  .effectId = fx.id,
                                  .effectIndex = static_cast<int>(e),
                                  .paramName = param.name,
                                  .shown = true,
                                  .height = kLaneHeight,
                                  .hasPoints = true});
            }
        }
    }

    bool anyChanged = false;
    // Step 1: remove any existing rows missing from `target`.
    for (std::size_t i = effectLanes_.size(); i > 0; --i) {
        const std::size_t idx = i - 1;
        if (std::ranges::find(target, effectLanes_[idx].id, &EffectLane::id) == target.end()) {
            const int row = static_cast<int>(kLaneCount + idx);
            beginRemoveRows({}, row, row);
            effectLanes_.erase(effectLanes_.begin() + static_cast<std::ptrdiff_t>(idx));
            endRemoveRows();
            anyChanged = true;
        }
    }

    // Step 2: check if remaining rows are in `target` order; clear only if reordered.
    std::size_t lastTargetPos = 0;
    bool orderPreserved = true;
    for (const EffectLane& existing : effectLanes_) {
        const auto posIt = std::ranges::find(target, existing.id, &EffectLane::id);
        const auto pos = static_cast<std::size_t>(posIt - target.begin());
        if (pos < lastTargetPos) {
            orderPreserved = false;
            break;
        }
        lastTargetPos = pos;
    }
    if (!orderPreserved && !effectLanes_.empty()) {
        const int firstRow = static_cast<int>(kLaneCount);
        const int lastRow = static_cast<int>(kLaneCount + effectLanes_.size() - 1);
        beginRemoveRows({}, firstRow, lastRow);
        effectLanes_.clear();
        endRemoveRows();
        anyChanged = true;
    }

    // Step 3: update existing rows in place and insert missing rows in target order.
    for (std::size_t i = 0; i < target.size(); ++i) {
        if (i < effectLanes_.size() && effectLanes_[i].id == target[i].id) {
            EffectLane& current = effectLanes_[i];
            const EffectLane& next = target[i];
            QList<int> roles;
            if (current.name != next.name) {
                roles.append(NameRole);
            }
            if (current.shown != next.shown) {
                roles.append(ShownRole);
            }
            if (current.height != next.height) {
                roles.append(SizeRole);
            }
            if (current.hasPoints != next.hasPoints) {
                roles.append(HasPointsRole);
            }
            if (current.effectIndex != next.effectIndex) {
                roles.append(EffectIndexRole); // its effect moved (ADR-0415)
            }
            if (!roles.isEmpty()) {
                current = next;
                const QModelIndex row = this->index(static_cast<int>(kLaneCount + i));
                emit dataChanged(row, row, roles);
                anyChanged = true;
            }
        } else {
            const int row = static_cast<int>(kLaneCount + i);
            beginInsertRows({}, row, row);
            effectLanes_.insert(effectLanes_.begin() + static_cast<std::ptrdiff_t>(i), target[i]);
            endInsertRows();
            anyChanged = true;
        }
    }
    return anyChanged;
}

bool LowerLanes::applyLane(std::size_t index, Lane lane) {
    Lane& now = lanes_.at(index);
    QList<int> roles;
    if (now.shown != lane.shown) {
        roles.append(ShownRole);
    }
    if (now.height != lane.height) {
        roles.append(SizeRole);
    }
    if (roles.isEmpty()) {
        return false;
    }
    now = lane;
    const QModelIndex row = this->index(static_cast<int>(index));
    emit dataChanged(row, row, roles);
    return true;
}

void LowerLanes::set(std::size_t index, Lane lane) {
    if (applyLane(index, lane)) {
        emit changed();
    }
}

} // namespace ghostnote::app
