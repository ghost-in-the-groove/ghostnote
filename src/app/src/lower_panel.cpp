// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lower_panel.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include <QEasingCurve>
#include <QStringView>

#include <algorithm>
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
     .defaultShown = false,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
    {.id = "pan",
     .commandSuffix = "Pan",
     .name = QT_TRANSLATE_NOOP("ghostnote::app::LowerLanes", "Pan"),
     .kind = "mix",
     .defaultShown = false,
     .defaultHeight = LowerLanes::kLaneHeight,
     .smallestHeight = LowerLanes::kSmallest},
}};

QString toQString(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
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

std::vector<TimeMark> timeMarks(const audio::Sequence& sequence, const core::Song& song,
                                const TimeWindow& window, double beatRoom, double numberRoom) {
    std::vector<TimeMark> marks;
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || !(window.width > 0.0) || !(window.pixelsPerSecond > 0.0)) {
        return marks;
    }
    // The window in the sequence's own seconds.
    const double speed = sequence.speed();
    const double from = window.start / speed;
    const double to = window.end() / speed;
    const auto first = std::ranges::partition_point(
        played, [from](const audio::PlayedMeasure& measure) { return measure.end <= from; });
    const auto last = std::ranges::partition_point(
        std::ranges::subrange(first, played.end()),
        [to](const audio::PlayedMeasure& measure) { return measure.start < to; });
    const std::span<const audio::PlayedMeasure> shown(first, last);
    if (shown.empty()) {
        return marks;
    }
    const double scale = speed * window.pixelsPerSecond; // pixels a second of the sequence
    double narrowest = (shown.front().end - shown.front().start) * scale;
    for (const audio::PlayedMeasure& measure : shown) {
        narrowest = std::min(narrowest, (measure.end - measure.start) * scale);
    }
    int step = 1;
    while (narrowest * step < numberRoom && step < kLargestStep) {
        step *= 2;
    }
    const auto at = [&window, speed](double seconds) {
        return static_cast<float>(window.x(seconds * speed));
    };
    const auto inside = [&window](float x) {
        return x >= 0.0f && static_cast<double>(x) < window.width;
    };
    for (const audio::PlayedMeasure& measure : shown) {
        const core::MeasureHeader& header = song.measureHeader(measure.measure);
        const auto written = static_cast<std::uint32_t>(measure.measure);
        if (const float x = at(measure.start); inside(x)) {
            marks.push_back({.x = x,
                             .measure = written,
                             .beat = 0,
                             .numbered = measure.measure % static_cast<std::size_t>(step) == 0,
                             .section = !header.section.empty()});
        }
        // The beats share the measure's time evenly, as its pulse shares its
        // length: a tempo change inside the measure moves them but a little.
        const core::TimeSignature& time = header.timeSignature;
        const double share = (time.pulseLength() / time.measureLength()).toDouble();
        const double length = measure.end - measure.start;
        if (!(share > 0.0) || length * share * scale < beatRoom) {
            continue;
        }
        std::uint16_t beat = 1;
        for (double fraction = share; fraction < 1.0 - 1e-9; fraction += share, ++beat) {
            if (const float x = at(measure.start + length * fraction); inside(x)) {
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
    sequence_ = std::move(sequence);
    song_ = std::move(song);
    mark();
    emit timeChanged();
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
    if (sequence_ && song_) {
        marks = timeMarks(*sequence_, *song_, window_, kBeatRoom, numberRoom_);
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

int LowerLanes::indexOf(const QString& lane) {
    const auto found = std::ranges::find_if(kLanes, [&lane](const LaneSpec& spec) {
        return lane == QLatin1StringView(spec.id.data(), static_cast<qsizetype>(spec.id.size()));
    });
    return found == kLanes.end() ? -1 : static_cast<int>(found - kLanes.begin());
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
    return parent.isValid() ? 0 : static_cast<int>(lanes_.size());
}

QVariant LowerLanes::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) {
        return {};
    }
    const auto row = static_cast<std::size_t>(index.row());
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
    default:
        return {};
    }
}

QHash<int, QByteArray> LowerLanes::roleNames() const {
    static const QHash<int, QByteArray> roles{
        {LaneRole, "lane"},        {NameRole, "name"},   {CommandSuffixRole, "commandSuffix"},
        {KindRole, "kind"},        {ShownRole, "shown"}, {SizeRole, "size"},
        {SmallestRole, "smallest"}};
    return roles;
}

QString LowerLanes::state() const {
    QStringList parts;
    const QStringList ids = lanes();
    for (std::size_t index = 0; index < lanes_.size(); ++index) {
        parts.append(QStringLiteral("%1 %2 %3")
                         .arg(ids.at(static_cast<qsizetype>(index)))
                         .arg(lanes_.at(index).shown ? 1 : 0)
                         .arg(lanes_.at(index).height));
    }
    QString encoded = parts.join(QLatin1Char(','));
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
    return encoded;
}

void LowerLanes::setState(const QString& state) {
    std::array<Lane, 4> read{};
    for (std::size_t index = 0; index < read.size(); ++index) {
        read[index] = first(index);
    }
    bool nextPlayedMode = false;
    double nextQuantizeStrength = kDefaultQuantizeStrength;
    double nextQuantizeSwing = kDefaultQuantizeSwing;
    int nextQuantizeGridDen = kDefaultQuantizeGridDen;
    double nextHumanizeAmount = kDefaultHumanizeAmount;
    const auto segments = QStringView(state).split(QLatin1Char(';'));
    const QStringView lanesPart = segments.isEmpty() ? QStringView{} : segments.first();
    for (const QStringView part : lanesPart.split(QLatin1Char(','))) {
        const auto words = part.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.size() != 3) {
            continue;
        }
        const int index = indexOf(words.at(0).toString());
        bool readHeight = false;
        const int height = words.at(2).toInt(&readHeight);
        const bool readShown = words.at(1) == u"0" || words.at(1) == u"1";
        if (index < 0 || !readHeight || !readShown) {
            continue;
        }
        const auto at = static_cast<std::size_t>(index);
        read[at] = {.shown = words.at(1) == u"1",
                    .height = std::clamp(height, smallest(at), kTallest)};
    }
    for (qsizetype i = 1; i < segments.size(); ++i) {
        const QStringView option = segments.at(i).trimmed();
        if (option == u"mode=played") {
            nextPlayedMode = true;
        } else if (option == u"mode=written") {
            nextPlayedMode = false;
        } else if (option.startsWith(u"qstrength=")) {
            parsePercentOption(option, u"qstrength=", nextQuantizeStrength);
        } else if (option.startsWith(u"qswing=")) {
            parsePercentOption(option, u"qswing=", nextQuantizeSwing);
        } else if (option.startsWith(u"qgrid=")) {
            bool ok = false;
            const int den = option.sliced(6).trimmed().toInt(&ok, 10);
            if (ok && isValidQuantizeGridDen(den)) {
                nextQuantizeGridDen = den;
            }
        } else if (option.startsWith(u"hamount=")) {
            parsePercentOption(option, u"hamount=", nextHumanizeAmount);
        }
    }
    bool anyChanged = false;
    for (std::size_t index = 0; index < read.size(); ++index) {
        if (applyLane(index, read.at(index))) {
            anyChanged = true;
        }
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

int LowerLanes::shownHeight() const {
    int height = 0;
    for (const Lane& lane : lanes_) {
        height += lane.shown ? lane.height : 0;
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
    return shown;
}

bool LowerLanes::isShown(const QString& lane) const {
    const int index = indexOf(lane);
    return index >= 0 && lanes_.at(static_cast<std::size_t>(index)).shown;
}

int LowerLanes::height(const QString& lane) const {
    const int index = indexOf(lane);
    return index < 0 ? 0 : lanes_.at(static_cast<std::size_t>(index)).height;
}

void LowerLanes::show(const QString& lane, bool shown) {
    const int index = indexOf(lane);
    if (index < 0) {
        return;
    }
    const auto at = static_cast<std::size_t>(index);
    set(at, {.shown = shown, .height = lanes_.at(at).height});
}

void LowerLanes::resize(const QString& lane, int height) {
    const int index = indexOf(lane);
    if (index < 0) {
        return;
    }
    const auto at = static_cast<std::size_t>(index);
    set(at, {.shown = lanes_.at(at).shown, .height = std::clamp(height, smallest(at), kTallest)});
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
