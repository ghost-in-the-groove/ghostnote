// SPDX-License-Identifier: AGPL-3.0-or-later
#include "eq_editor.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_editor.hpp"
#include <QLocale>
#include <QVariantList>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

using EqP = core::EqParameter;

// The display's frequencies, made once for every view.
const std::vector<double>& displayFrequencies() {
    static const std::vector<double> frequencies = [] {
        std::vector<double> out(EqEditor::kPoints);
        core::logFrequencies(core::kEqLowest, core::kEqHighest, out);
        return out;
    }();
    return frequencies;
}

QString shapeName(core::EqShape shape) {
    const std::string_view name = core::nameOf(shape);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

// How far from an end a cut being added is dragged before it becomes a
// shelf, as a share of the width.
constexpr double kShelfDrag = 0.04;
// A notch of the wheel: an eighth of an octave of Q.
constexpr double kNotchOctaves = 1.0 / 8.0;

// Whether `shape`'s node stands at its gain (a bell, a shelf); the others
// on the 0 dB line.
bool hasGain(core::EqShape shape) noexcept {
    return shape == core::EqShape::Bell || shape == core::EqShape::LowShelf ||
           shape == core::EqShape::HighShelf;
}

core::EqBand clamped(core::EqBand band) {
    band.frequency = std::clamp(band.frequency, 10.0, 22000.0);
    band.gain = std::clamp(band.gain, -30.0, 30.0);
    band.q = std::clamp(band.q, 0.1, 40.0);
    return band;
}

} // namespace

EqEditor::EqEditor(QObject* parent)
    : QAbstractListModel(parent), curve_(kSampleRate, displayFrequencies()), total_(kPoints, 0.0f),
      ghostCurve_(kPoints, 0.0f) {
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

EqEditor::~EqEditor() = default;

EffectEditor* EqEditor::editor() const noexcept {
    return editor_;
}

void EqEditor::setEditor(EffectEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    if (gesture_) {
        cancel(static_cast<int>(gesture_->band));
    }
    editor_ = editor;
    if (editor_) {
        connections_.push_back(connect(editor_, &EffectEditor::openChanged, this, &EqEditor::sync));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &EqEditor::sync));
        connections_.push_back(
            connect(editor_, &EffectEditor::historyStepping, this, &EqEditor::onHistoryStepping));
    }
    emit editorChanged();
    sync();
}

std::span<const double> EqEditor::songValues() const {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || effect->kind != core::EffectKind::Equalizer) {
        return {};
    }
    return effect->values;
}

void EqEditor::sync() {
    const std::span<const double> values = songValues();
    const bool active = !values.empty();
    if (active != active_) {
        active_ = active;
        emit activeChanged();
    }
    // A gesture survives the song changing under it only on its own band's
    // commit; anything else ends it.
    if (gesture_ && !gesture_->settling && !active) {
        gesture_.reset();
    }
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        shown_[b] = active ? core::eqBand(values, b) : core::EqBand{};
    }
    if (gesture_) {
        shown_[gesture_->band] = gesture_->now;
    }
    if (active) {
        static_cast<void>(curve_.take(values));
        if (gesture_) {
            static_cast<void>(curve_.takeBand(gesture_->band, gesture_->now));
        }
    } else {
        for (std::size_t b = 0; b < EqP::kBands; ++b) {
            static_cast<void>(curve_.takeBand(b, core::EqBand{}));
        }
        if (soloed_ >= 0) {
            soloed_ = -1;
            emit soloedChanged();
        }
    }
    if (selected_ >= 0 &&
        shown_[static_cast<std::size_t>(selected_)].shape == core::EqShape::None) {
        selected_ = -1;
        emit selectedChanged();
    }
    rows();
    refit();
    redraw();
}

void EqEditor::rows() {
    std::vector<std::size_t> now;
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        if (shown_[b].shape != core::EqShape::None) {
            now.push_back(b);
        }
    }
    // One band in or out at a time, as gestures go: rows inserted or
    // removed, so that the other nodes, and the focus, stay.
    std::size_t i = 0;
    while (i < std::max(now.size(), rows_.size())) {
        if (i < now.size() && i < rows_.size() && now[i] == rows_[i]) {
            ++i;
            continue;
        }
        const bool gone =
            i < rows_.size() && (i >= now.size() || !std::ranges::contains(now, rows_[i]));
        const int row = static_cast<int>(i);
        if (gone) {
            beginRemoveRows({}, row, row);
            rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(i));
            endRemoveRows();
        } else {
            beginInsertRows({}, row, row);
            rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(i), now[i]);
            endInsertRows();
        }
    }
    if (!rows_.empty()) {
        emit dataChanged(index(0), index(count() - 1));
    }
    emit countChanged();
}

double EqEditor::output() const noexcept {
    const std::span<const double> values = songValues();
    return values.empty() ? 0.0 : values[EqP::kOutput];
}

bool EqEditor::autoGainOn() const noexcept {
    const std::span<const double> values = songValues();
    return !values.empty() && values[EqP::kAutoGain] != 0.0;
}

bool EqEditor::room() const noexcept {
    const std::span<const double> values = songValues();
    return !values.empty() && core::firstFreeEqBand(values).has_value();
}

void EqEditor::redraw() {
    const std::span<const float> bands = curve_.bands();
    // The auto gain from the bands drawn: a drag shows the level it keeps.
    autoGain_ = 0.0;
    if (autoGainOn()) {
        std::vector<double> values(songValues().begin(), songValues().end());
        if (gesture_) {
            core::setEqBand(values, gesture_->band, gesture_->now);
        }
        autoGain_ = core::eqAutoGain(values, kSampleRate);
    }
    const auto lift = static_cast<float>(output() + autoGain_);
    for (std::size_t i = 0; i < kPoints; ++i) {
        total_[i] = bands[i] + lift;
    }
    ++version_;
    emit curveChanged();
}

void EqEditor::refit(double extra) {
    double most = std::abs(extra);
    for (const std::size_t b : rows_) {
        if (hasGain(shown_[b].shape)) {
            most = std::max(most, std::abs(shown_[b].gain));
        }
    }
    const double range = EqAxes::rangeFor(most);
    // It grows to show a band and shrinks back only once no gesture runs,
    // so that a node dragged does not jump under the pointer.
    if (range > range_ || (!gesture_ && range != range_)) {
        range_ = range;
        emit rangeChanged();
    }
}

EqAxes EqEditor::axes() const noexcept {
    return {.width = 1.0, .height = 1.0, .range = range_};
}

double EqEditor::nodeY(const core::EqBand& value) const noexcept {
    return axes().y(hasGain(value.shape) ? value.gain : 0.0);
}

void EqEditor::setSelected(int band) {
    const int chosen = band >= 0 && band < static_cast<int>(EqP::kBands) &&
                               shown_[static_cast<std::size_t>(band)].shape != core::EqShape::None
                           ? band
                           : -1;
    if (chosen != selected_) {
        selected_ = chosen;
        emit selectedChanged();
        ++version_;
        emit curveChanged();
    }
}

QVariantMap EqEditor::ghost() const {
    if (!ghost_) {
        return {};
    }
    return {{QStringLiteral("x"), ghost_->x},
            {QStringLiteral("y"), ghost_->y},
            {QStringLiteral("shape"), shapeName(ghost_->band.shape)}};
}

core::EqBand EqEditor::bandValue(int band) const noexcept {
    return band >= 0 && band < static_cast<int>(EqP::kBands)
               ? shown_[static_cast<std::size_t>(band)]
               : core::EqBand{};
}

std::span<const float> EqEditor::bandCurve(int band) const noexcept {
    if (band < 0 || band >= static_cast<int>(EqP::kBands)) {
        return {};
    }
    return curve_.band(static_cast<std::size_t>(band));
}

std::span<const double> EqEditor::frequencies() const noexcept {
    return curve_.frequencies();
}

// ---- Gestures -------------------------------------------------------------

void EqEditor::hear(std::size_t band, const core::EqBand& value) {
    if (!editor_) {
        return;
    }
    const std::array<double, EqP::kPerBand> values{
        static_cast<double>(value.shape), value.frequency,           value.gain, value.q,
        static_cast<double>(value.slope), value.bypassed ? 1.0 : 0.0};
    const core::EqBand& before = gesture_ ? gesture_->from : shown_[band];
    const std::array<double, EqP::kPerBand> was{
        static_cast<double>(before.shape), before.frequency,           before.gain, before.q,
        static_cast<double>(before.slope), before.bypassed ? 1.0 : 0.0};
    // Only what moved: each a store on the player, no song copied.
    for (std::size_t field = 0; field < EqP::kPerBand; ++field) {
        if (values[field] != was[field] || (gesture_ && gesture_->adding)) {
            static_cast<void>(
                editor_->preview(static_cast<int>(EqP::of(band, field)), values[field]));
        }
    }
}

void EqEditor::unhear(std::size_t band) {
    if (!editor_) {
        return;
    }
    for (std::size_t field = 0; field < EqP::kPerBand; ++field) {
        editor_->endPreview(static_cast<int>(EqP::of(band, field)));
    }
}

void EqEditor::show(const core::EqBand& value) {
    if (!gesture_) {
        return;
    }
    gesture_->now = clamped(value);
    shown_[gesture_->band] = gesture_->now;
    hear(gesture_->band, gesture_->now);
    static_cast<void>(curve_.takeBand(gesture_->band, gesture_->now));
    const auto row = std::ranges::find(rows_, gesture_->band);
    if (row != rows_.end()) {
        const QModelIndex at = index(static_cast<int>(row - rows_.begin()));
        emit dataChanged(at, at);
    }
    refit(hasGain(gesture_->now.shape) ? gesture_->now.gain : 0.0);
    redraw();
}

int EqEditor::press(double x, double y) {
    const std::span<const double> values = songValues();
    if (values.empty()) {
        return -1;
    }
    if (gesture_) {
        cancel(static_cast<int>(gesture_->band));
    }
    const std::optional<std::size_t> free = core::firstFreeEqBand(values);
    if (!free) {
        return -1;
    }
    const EqAxes a = axes();
    core::EqBand band;
    band.frequency = a.frequencyAt(x);
    band.shape = core::eqShapeAt(band.frequency);
    band.gain = hasGain(band.shape) ? a.decibelsAt(y) : 0.0;
    gesture_ =
        Gesture{.band = *free, .from = shown_[*free], .now = band, .adding = true, .startX = x};
    ghost_.reset();
    emit ghostChanged();
    // The band shows as a node of its own while it is being added.
    shown_[*free] = band;
    rows();
    setSelected(static_cast<int>(*free));
    show(band);
    return static_cast<int>(*free);
}

void EqEditor::grab(int band, bool solo) {
    if (band < 0 || band >= static_cast<int>(EqP::kBands)) {
        return;
    }
    const auto b = static_cast<std::size_t>(band);
    if (shown_[b].shape == core::EqShape::None) {
        return;
    }
    if (gesture_ && gesture_->band != b) {
        commit();
    }
    if (!gesture_) {
        gesture_ = Gesture{.band = b, .from = shown_[b], .now = shown_[b]};
    }
    gesture_->settling = false;
    settle_.stop();
    setSelected(band);
    if (solo) {
        this->solo(band);
    }
}

void EqEditor::move(int band, double x, double y) {
    if (!gesture_ || static_cast<int>(gesture_->band) != band) {
        return;
    }
    const EqAxes a = axes();
    core::EqBand value = gesture_->now;
    value.frequency = a.frequencyAt(x);
    if (gesture_->adding) {
        // A cut added at an end and dragged away from it is a shelf.
        const core::EqShape atPress = core::eqShapeAt(a.frequencyAt(gesture_->startX));
        if (const std::optional<core::EqShape> shelf = core::eqShelfOf(atPress)) {
            value.shape = std::abs(x - gesture_->startX) > kShelfDrag ? *shelf : atPress;
        }
    }
    if (hasGain(value.shape)) {
        value.gain = a.decibelsAt(y);
    } else {
        value.gain = 0.0;
    }
    show(value);
}

void EqEditor::commit() {
    if (!gesture_ || !editor_) {
        gesture_.reset();
        return;
    }
    const Gesture done = *gesture_;
    gesture_.reset();
    settle_.stop();
    using Kind = EffectEditor::BandEdit::Kind;
    bool changed = false;
    if (done.adding) {
        changed = editor_->editBand({.kind = Kind::Add, .value = done.now});
    } else if (!(done.now == done.from)) {
        changed = editor_->editBand({.kind = Kind::Change, .band = done.band, .value = done.now});
    }
    if (!changed) {
        // Nothing changed, or it was refused: the song's band heard again.
        unhear(done.band);
        sync();
        return;
    }
    // The edit is made: what was heard of the band is over.
    for (std::size_t field = 0; field < EqP::kPerBand; ++field) {
        editor_->gestureDone(static_cast<int>(EqP::of(done.band, field)));
    }
}

// What has not rested is kept first, so that it is what an undo takes back.
void EqEditor::onHistoryStepping() {
    if (!gesture_) {
        return;
    }
    if (gesture_->settling) {
        commit();
    } else {
        cancel(static_cast<int>(gesture_->band));
    }
}

void EqEditor::release(int band) {
    if (soloed_ >= 0) {
        solo(-1);
    }
    if (!gesture_ || static_cast<int>(gesture_->band) != band) {
        return;
    }
    commit();
    refit();
}

void EqEditor::cancel(int band) {
    if (soloed_ >= 0) {
        solo(-1);
    }
    if (!gesture_ || static_cast<int>(gesture_->band) != band) {
        return;
    }
    const std::size_t b = gesture_->band;
    gesture_.reset();
    settle_.stop();
    unhear(b);
    sync();
}

void EqEditor::turn(int band, double notches, bool fine) {
    grab(band, false);
    if (!gesture_ || static_cast<int>(gesture_->band) != band) {
        return;
    }
    core::EqBand value = gesture_->now;
    value.q *= std::pow(2.0, notches * kNotchOctaves * (fine ? 0.1 : 1.0));
    gesture_->settling = true;
    show(value);
    settle_.start();
}

void EqEditor::nudge(int band, int across, int up, bool fine) {
    grab(band, false);
    if (!gesture_ || static_cast<int>(gesture_->band) != band) {
        return;
    }
    core::EqBand value = gesture_->now;
    value.frequency *= std::pow(2.0, across * (fine ? 0.25 : 1.0) / 12.0);
    if (hasGain(value.shape)) {
        value.gain += up * (fine ? 0.1 : 0.5);
    }
    gesture_->settling = true;
    show(value);
    settle_.start();
}

void EqEditor::remove(int band) {
    if (band < 0 || band >= static_cast<int>(EqP::kBands) || !editor_) {
        return;
    }
    if (gesture_) {
        cancel(static_cast<int>(gesture_->band));
    }
    const auto b = static_cast<std::size_t>(band);
    if (shown_[b].shape == core::EqShape::None) {
        return;
    }
    static_cast<void>(editor_->editBand({.kind = EffectEditor::BandEdit::Kind::Remove, .band = b}));
}

void EqEditor::solo(int band) {
    const int now = band >= 0 && band < static_cast<int>(EqP::kBands) ? band : -1;
    if (now == soloed_ || !editor_) {
        return;
    }
    soloed_ = now;
    editor_->soloOpen(now >= 0 ? std::optional<std::size_t>(static_cast<std::size_t>(now))
                               : std::nullopt);
    emit soloedChanged();
}

void EqEditor::hover(double x, double y, bool over) {
    const std::span<const double> values = songValues();
    if (!over || values.empty() || gesture_ || !core::firstFreeEqBand(values)) {
        if (ghost_) {
            ghost_.reset();
            emit ghostChanged();
            ++version_;
            emit curveChanged();
        }
        return;
    }
    const EqAxes a = axes();
    core::EqBand band;
    band.frequency = a.frequencyAt(x);
    band.shape = core::eqShapeAt(band.frequency);
    band.gain = hasGain(band.shape) ? a.decibelsAt(y) : 0.0;
    ghost_ = Ghost{.x = x, .y = nodeY(band), .band = band};
    core::eqBandResponse(band, kSampleRate, frequencies(), ghostCurve_);
    emit ghostChanged();
    ++version_;
    emit curveChanged();
}

bool EqEditor::typeFrequency(int band, const QString& text) {
    const double frequency = frequencyOf(text);
    if (band < 0 || band >= static_cast<int>(EqP::kBands) || std::isnan(frequency) ||
        frequency < 10.0 || frequency > 22000.0) {
        return false;
    }
    const auto b = static_cast<std::size_t>(band);
    if (shown_[b].shape == core::EqShape::None) {
        return false;
    }
    if (gesture_) {
        commit();
    }
    grab(band, false);
    core::EqBand value = gesture_->now;
    value.frequency = frequency;
    show(value);
    commit();
    return true;
}

// ---- Mapping ----------------------------------------------------------------

double EqEditor::xOf(double frequency) const {
    return axes().x(frequency);
}

double EqEditor::yOf(double decibels) const {
    return axes().y(decibels);
}

double EqEditor::frequencyAt(double x) const {
    return axes().frequencyAt(x);
}

QString EqEditor::frequencyText(double frequency) {
    const QLocale locale;
    if (frequency >= 1000.0) {
        const double k = frequency / 1000.0;
        return locale.toString(k, 'g', 3) + QStringLiteral("k");
    }
    return locale.toString(std::round(frequency), 'f', 0);
}

QString EqEditor::noteText(double frequency) {
    if (!(frequency > 0.0)) {
        return {};
    }
    constexpr std::string_view kLetters = "CCDDEFFGGAAB";
    constexpr std::array<bool, 12> kSharp{false, true,  false, true,  false, false,
                                          true,  false, true,  false, true,  false};
    const auto key = static_cast<int>(std::lround(69.0 + (12.0 * std::log2(frequency / 440.0))));
    const auto step = static_cast<std::size_t>(((key % 12) + 12) % 12);
    QString text(QChar::fromLatin1(kLetters[step]));
    if (kSharp[step]) {
        text += QChar(0x266F);
    }
    return text + QString::number((key / 12) - 1);
}

double EqEditor::frequencyOf(const QString& typed) {
    constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
    QString text = typed.trimmed();
    if (text.isEmpty()) {
        return kNone;
    }
    // A note: a letter, sharps or flats, an octave.
    const QChar first = text.front().toUpper();
    if (first >= QLatin1Char('A') && first <= QLatin1Char('G')) {
        static constexpr std::array<int, 7> kSteps{9, 11, 0, 2, 4, 5, 7}; // A to G from C
        int key = kSteps[static_cast<std::size_t>(first.unicode() - u'A')];
        qsizetype at = 1;
        for (; at < text.size(); ++at) {
            const QChar c = text[at];
            if (c == QLatin1Char('#') || c == QChar(0x266F)) {
                ++key;
            } else if (c == QLatin1Char('b') || c == QChar(0x266D)) {
                --key;
            } else {
                break;
            }
        }
        bool ok = false;
        const int octave = text.mid(at).toInt(&ok);
        if (!ok || octave < -1 || octave > 10) {
            return kNone;
        }
        return 440.0 * std::pow(2.0, (((octave + 1) * 12) + key - 69) / 12.0);
    }
    // A number of Hz or kHz.
    double scale = 1.0;
    if (text.endsWith(QLatin1StringView("hz"), Qt::CaseInsensitive)) {
        text.chop(2);
        text = text.trimmed();
    }
    if (text.endsWith(QLatin1Char('k'), Qt::CaseInsensitive)) {
        text.chop(1);
        scale = 1000.0;
    }
    bool ok = false;
    double number = QLocale().toDouble(text.trimmed(), &ok);
    if (!ok) {
        number = QLocale::c().toDouble(text.trimmed(), &ok);
    }
    return ok && number > 0.0 ? number * scale : kNone;
}

QVariantList EqEditor::gridGains() const {
    QVariantList out;
    for (const double gain : eqGridGains(range_)) {
        out.push_back(gain);
    }
    return out;
}

QVariantList EqEditor::gridFrequencies() {
    QVariantList out;
    for (const double f : eqGridFrequencies()) {
        out.push_back(f);
    }
    return out;
}

// ---- The model --------------------------------------------------------------

QString EqEditor::describe(std::size_t band, const core::EqBand& value) const {
    const auto text = [this, band](std::size_t field, double v) {
        return editor_ ? editor_->formatValue(static_cast<int>(EqP::of(band, field)), v)
                       : QString::number(v);
    };
    QString out = tr("Band %1: %2, %3")
                      .arg(band + 1)
                      .arg(text(EqP::kShape, static_cast<double>(value.shape)),
                           text(EqP::kFrequency, value.frequency));
    if (hasGain(value.shape)) {
        out += QStringLiteral(", ") + text(EqP::kGain, value.gain);
    }
    if (value.shape != core::EqShape::LowShelf && value.shape != core::EqShape::HighShelf) {
        out += QStringLiteral(", ") + text(EqP::kQ, value.q); // written as "Q 0.71"
    }
    if (value.bypassed) {
        out += QStringLiteral(", ") + tr("off");
    }
    return out;
}

int EqEditor::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant EqEditor::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const std::size_t band = rows_[static_cast<std::size_t>(index.row())];
    const core::EqBand& value = shown_[band];
    switch (role) {
    case BandRole:
        return static_cast<int>(band);
    case ShapeRole:
        return shapeName(value.shape);
    case FrequencyRole:
        return value.frequency;
    case GainRole:
        return value.gain;
    case QRole:
        return value.q;
    case BypassedRole:
        return value.bypassed;
    case XRole:
        return axes().x(value.frequency);
    case YRole:
        return nodeY(value);
    case TextRole:
        return describe(band, value);
    case ShapedRole:
        return hasGain(value.shape);
    default:
        return {};
    }
}

QHash<int, QByteArray> EqEditor::roleNames() const {
    return {{BandRole, "band"},    {ShapeRole, "shape"}, {FrequencyRole, "frequency"},
            {GainRole, "gain"},    {QRole, "q"},         {BypassedRole, "bypassed"},
            {XRole, "nodeX"},      {YRole, "nodeY"},     {TextRole, "text"},
            {ShapedRole, "shaped"}};
}

} // namespace ghostnote::app
