// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_files.hpp"

#include <ghostnote/audio/cabinet_curve.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include "failure_text.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QStringList>

#include <algorithm>
#include <exception>
#include <limits>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kDefaultRate = 48000.0;

QString shortHash(const core::Sha256& hash) {
    return QString::fromStdString(core::hexOf(hash)).left(12);
}

QString qs(const std::string& text) {
    return QString::fromStdString(text);
}

// "hi_gain" as "hi gain".
QString spoken(const std::string& text) {
    return QString::fromStdString(text).replace(QLatin1Char('_'), QLatin1Char(' '));
}

QString kindName(core::EffectKind kind) {
    return kind == core::EffectKind::Capture ? QStringLiteral("capture")
                                             : QStringLiteral("cabinet");
}

QVariantList numbers(const std::vector<double>& values) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(values.size()));
    for (const double value : values) {
        list.push_back(value);
    }
    return list;
}

bool playsFiles(core::EffectKind kind) {
    return core::blockFiles(kind).most > 0;
}

// The words of core's built-in cabinets and captures (core::builtinCabinets(),
// core::builtinCaptures()), marked for the translation files: core has no Qt, so the app translates
// them as written.
const char* const kBuiltinWords[] = {
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "One 12-inch speaker in a closed box: tight low end with a bump, lively top."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "One 12-inch speaker in an open-backed combo: less bass, airy and bright."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Two 12-inch speakers in a closed box: fuller and wider than a single one."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Two 12-inch speakers in an open back: open and chimey, with some body."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "Four 12-inch speakers in a closed stack: deep and dark with a firm midrange."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Four 12-inch speakers in an open-backed stack: big and airy, less boom."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "A bass cabinet of four 10-inch speakers: low end down to 45 Hz and a clear top."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Four 12-inch speakers in a closed box, measured: even, with forward mids."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Four 12-inch speakers in a closed box, measured: forward mids, a little "
                      "softer than the first."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "Four 12-inch speakers in a closed box, measured: the most bite and the brightest top."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Four 12-inch speakers in a closed box, measured: lean lows and a present "
                      "top, through another microphone."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "Four 12-inch speakers in a closed box, measured: other speakers, dark and smooth."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "Four 12-inch speakers in a closed box, measured: two kinds of speaker "
                      "mixed, soft on top."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "The four 12-inch speakers of a British stack, measured: balanced, with a clear top."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles", "The four 12-inch speakers of a British stack, "
                                                  "measured: balanced, the top a little softer."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "The four 12-inch speakers of a British stack, measured: even mids and a soft top."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "The four 12-inch speakers of a British stack, measured: scooped mids under a bright top."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "The four 12-inch speakers of a British stack, measured: full lows, even all the way up."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles", "The four 12-inch speakers of a British stack, "
                                                  "measured: the fullest lows, scooped and dark."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A bass cabinet, measured: very deep lows, scooped mids and a clear top."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "A transistor combo that stays clean however hard it is played. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A boutique amplifier: clean when played softly, breaking up when played "
                      "hard. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A boutique amplifier at the edge of breakup, smooth and touch sensitive. "
                      "Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A small American combo turned up until it growls. Put a cabinet after it."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "A small British combo driven hard, bright and ringing. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A loud British head of the seventies, thick and fuzzy; more gain with each "
                      "number. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles", "A 100-watt British head of the seventies; more "
                                                  "gain with each number. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A British head of the eighties with its gain up. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A 100-watt lead head, from nearly clean to singing; more gain with each "
                      "number. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles", "A modern German head, tight and heavy; more "
                                                  "gain with each number. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A modern high gain head with a boost in front. Put a cabinet after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A clean valve head for bass. Put a cabinet after it."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "A clean, compressed bass rig with its cabinet in it: put no other after it."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles",
                      "A driven bass rig with its cabinet in it: put no other after it."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "A clear overdrive pedal used as a clean boost, to push the amplifier after it."),
    QT_TRANSLATE_NOOP(
        "ghostnote::app::RigFiles",
        "An overdrive pedal that sounds like a British amplifier; more gain with each number."),
    QT_TRANSLATE_NOOP("ghostnote::app::RigFiles", "A thick, vintage fuzz pedal."),
};

} // namespace

QString RigFiles::builtinDescription(std::string_view words) {
    return QCoreApplication::translate("ghostnote::app::RigFiles", std::string(words).c_str());
}

QString RigFiles::builtinDescription(const core::Asset& file) {
    if (const core::BuiltinCapture* capture = core::builtinCaptureOf(file)) {
        return builtinDescription(capture->description);
    }
    const std::optional<std::size_t> cabinet = core::builtinCabinetOf(file);
    return cabinet ? builtinDescription(core::builtinCabinets()[*cabinet].description) : QString();
}

QStringList RigFiles::builtinWords() {
    QStringList list;
    for (const char* words : kBuiltinWords) {
        list.push_back(QString::fromUtf8(words));
    }
    return list;
}

RigFiles::RigFiles(QObject* parent) : QObject(parent) {}

RigFiles::~RigFiles() = default;

const core::Song* RigFiles::song() const {
    return document_ ? document_->editedSong() : nullptr;
}

AssetLoader& RigFiles::worker() {
    if (!loader_) {
        loader_ = std::make_unique<AssetLoader>();
        connect(loader_.get(), &AssetLoader::read, this, &RigFiles::onRead);
        connect(loader_.get(), &AssetLoader::described, this, &RigFiles::onDescribed);
    }
    return *loader_;
}

QString RigFiles::kind() const {
    return active_ && !capture_.isEmpty() ? QStringLiteral("capture")
           : active_                      ? QStringLiteral("cabinet")
                                          : QString();
}

QObject* RigFiles::editor() const noexcept {
    return editor_.data();
}

void RigFiles::setEditor(QObject* object) {
    auto* editor = qobject_cast<RigEditor*>(object);
    if (editor_ == editor) {
        return;
    }
    if (editor_) {
        disconnect(editor_, nullptr, this, nullptr);
    }
    editor_ = editor;
    ++epoch_;
    if (editor_) {
        connect(editor_, &EffectEditor::openChanged, this, &RigFiles::refresh);
        connect(editor_, &RigEditor::placeChanged, this, &RigFiles::refresh);
        connect(editor_, &RigEditor::documentChanged, this, [this] {
            connectDocument();
            refresh();
        });
    }
    connectDocument();
    emit editorChanged();
    refresh();
}

void RigFiles::connectDocument() {
    ScoreDocument* now = editor_ ? editor_->document() : nullptr;
    if (document_ == now) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    ++epoch_;
    document_ = now;
    forgetAnswers();
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &RigFiles::refresh);
        connect(document_, &ScoreDocument::songReplaced, this, [this] {
            ++epoch_; // what was asked for is for a song that is gone
            if (ask_) {
                if (loader_) {
                    loader_->forgetLoads();
                }
                setAsk(std::nullopt);
            }
            forgetAnswers();
            refresh();
        });
    }
}

void RigFiles::forgetAnswers() {
    dismissOffer();
    dismissNotice();
}

void RigFiles::setAudio(AudioController* audio) {
    if (audio_ == audio) {
        return;
    }
    if (audio_ && audio_->rigTimings()) {
        disconnect(audio_->rigTimings(), nullptr, this, nullptr);
    }
    audio_ = audio;
    if (audio_ && audio_->rigTimings()) {
        connect(audio_->rigTimings(), &RigTimings::changed, this, [this] {
            if (active_ && !capture_.isEmpty()) {
                refresh();
            }
        });
    }
    emit editorChanged();
}

std::optional<RigFiles::Open> RigFiles::openBlock() const {
    const core::Song* held = song();
    if (held == nullptr || !editor_ || editor_->openId() <= 0 || editor_->track() < 0) {
        return std::nullopt;
    }
    const auto track = static_cast<std::size_t>(editor_->track());
    if (track >= held->trackCount()) {
        return std::nullopt;
    }
    const core::Rig* rig = core::findRig(held->track(track).rigs(),
                                         static_cast<core::RigId>(std::max(0, editor_->rigId())));
    if (rig == nullptr) {
        return std::nullopt;
    }
    const core::RigBlock* block = rig->find(static_cast<core::RigBlockId>(editor_->openId()));
    if (block == nullptr || !playsFiles(block->effect.kind)) {
        return std::nullopt;
    }
    return Open{.track = track, .rig = rig, .block = block};
}

std::optional<RigFiles::Shown> RigFiles::blockNow() const {
    const std::optional<Open> open = openBlock();
    if (!open) {
        return std::nullopt;
    }
    return Shown{.document = document_,
                 .track = open->track,
                 .rig = open->rig->id,
                 .block = open->block->id,
                 .files = open->block->files};
}

void RigFiles::followOpen() {
    std::optional<Shown> now = blockNow();
    if (shown_ && !leaving_ && (!now || !now->sameBlock(*shown_))) {
        leaving_ = true;
        emit leaving();
        leaving_ = false;
    }
    shown_ = std::move(now);
}

// ---- What the open block shows -------------------------------------------------

QString RigFiles::descriptionKey(const Open& open) const {
    QString key;
    for (const core::AssetRef& file : open.block->files) {
        key += shortHash(file->hash());
        key += file->missing() ? QLatin1Char('-') : QLatin1Char('+');
    }
    if (open.block->effect.kind == core::EffectKind::Cabinet && open.block->files.size() > 1) {
        key += QString::number(open.block->effect.values[core::CabinetParameter::kBlend]);
    }
    return key;
}

void RigFiles::closeView() {
    const bool was = active_ || describing_;
    active_ = false;
    describing_ = false;
    describeKey_.clear();
    describedKey_.clear();
    described_ = {};
    files_.clear();
    capture_.clear();
    cabinet_.clear();
    missing_ = 0;
    if (loader_) {
        loader_->forgetDescriptions();
    }
    if (was) {
        emit filesChanged();
        emit loadingChanged();
    }
}

void RigFiles::requestDescription(const Open& open) {
    const QString key = descriptionKey(open);
    if (key == describedKey_ || key == describeKey_) {
        return;
    }
    describeKey_ = key;
    describing_ = true;
    const double rate =
        audio_ && audio_->rigTimings() ? audio_->rigTimings()->sampleRate() : kDefaultRate;
    const double blend = open.block->effect.kind == core::EffectKind::Cabinet
                             ? open.block->effect.values[core::CabinetParameter::kBlend]
                             : 0.0;
    describeRequest_ = worker().describe(open.block->files, blend, rate);
    emit loadingChanged();
}

void RigFiles::onDescribed(const BlockReading& reading) {
    if (reading.request != describeRequest_) {
        return;
    }
    described_ = reading;
    describedKey_ = describeKey_;
    describing_ = false;
    emit loadingChanged();
    refresh();
}

QVariantMap RigFiles::fileMap(const Open& open, std::size_t slot) const {
    const core::Asset& file = *open.block->files[slot];
    const core::AssetAbout& about = file.about();
    QVariantMap map;
    map.insert(QStringLiteral("slot"), static_cast<int>(slot));
    map.insert(QStringLiteral("name"), qs(about.name));
    map.insert(QStringLiteral("author"), qs(about.author));
    map.insert(QStringLiteral("licence"), qs(about.licence));
    map.insert(QStringLiteral("licenceStated"), !about.licence.empty());
    map.insert(QStringLiteral("hash"), shortHash(file.hash()));
    map.insert(QStringLiteral("missing"), file.missing());
    map.insert(QStringLiteral("extension"), qs(about.extension));
    const std::optional<std::size_t> cabinet =
        file.missing() ? std::nullopt : core::builtinCabinetOf(file);
    map.insert(QStringLiteral("designed"), cabinet && core::builtinCabinets()[*cabinet].designed());
    map.insert(QStringLiteral("description"), builtinDescription(file));
    const bool ready = describedKey_ == descriptionKey(open) && slot < described_.files.size();
    const FileFacts* facts = ready ? &described_.files[slot] : nullptr;
    QString state = file.missing()     ? QStringLiteral("missing")
                    : facts == nullptr ? QStringLiteral("reading")
                    : facts->read      ? QStringLiteral("ready")
                                       : QStringLiteral("problem");
    map.insert(QStringLiteral("state"), state);
    map.insert(QStringLiteral("problem"), facts != nullptr ? facts->problem : QString());
    if (facts != nullptr && facts->read) {
        if (file.kind() == core::AssetKind::Capture) {
            const audio::CaptureAbout& what = facts->capture;
            QString gear = qs(what.gearMake);
            if (!what.gearModel.empty()) {
                gear += (gear.isEmpty() ? QString() : QStringLiteral(" ")) + qs(what.gearModel);
            }
            map.insert(QStringLiteral("gear"), gear);
            map.insert(QStringLiteral("gearType"), spoken(what.gearType));
            map.insert(QStringLiteral("toneType"), spoken(what.toneType));
            map.insert(QStringLiteral("architecture"), qs(what.architecture));
            map.insert(QStringLiteral("twoSizes"), what.twoSizes);
            map.insert(QStringLiteral("rate"), what.rate);
        } else {
            map.insert(QStringLiteral("seconds"), facts->wav.seconds());
            map.insert(QStringLiteral("rate"), static_cast<int>(facts->wav.sampleRate));
            map.insert(QStringLiteral("channels"), static_cast<int>(facts->wav.channels));
            map.insert(QStringLiteral("bits"), static_cast<int>(facts->wav.bits));
            map.insert(QStringLiteral("curve"), numbers(facts->curve));
        }
    }
    return map;
}

// The key of what the size playing reads: the capture's place, and of every
// block of the rigs the song plays its kind, state, quality, blend and files.
QString RigFiles::sizeKey(const Open& open, double rate, const audio::CostStore* store) const {
    QString key = QString::number(open.track) + QLatin1Char('.') + QString::number(open.rig->id) +
                  QLatin1Char('.') + QString::number(open.block->id) + QLatin1Char('@') +
                  QString::number(rate) + QLatin1Char('#') +
                  QString::number(reinterpret_cast<quintptr>(store));
    const core::Song* held = song();
    if (held == nullptr) {
        return key;
    }
    for (std::size_t t = 0; t < held->trackCount(); ++t) {
        const core::Track& track = held->track(t);
        for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
            for (const core::RigBlock& block : track.rigs()[r].blocks) {
                key += QLatin1Char('|');
                key += QString::number(static_cast<int>(block.effect.kind));
                key += block.effect.bypassed ? QLatin1Char('b') : QLatin1Char('p');
                for (const core::AssetRef& file : block.files) {
                    key += shortHash(file->hash());
                    key += file->missing() ? QLatin1Char('-') : QLatin1Char('+');
                }
                if (block.effect.kind == core::EffectKind::Capture) {
                    key += QString::number(
                        static_cast<int>(block.effect.values[core::CaptureParameter::kQuality]));
                } else if (block.effect.kind == core::EffectKind::Cabinet) {
                    key += QString::number(block.effect.values[core::CabinetParameter::kBlend]);
                }
            }
        }
    }
    return key;
}

std::pair<QString, QString> RigFiles::sizeOf(const core::Song& held, const Open& open, double rate,
                                             const audio::CostStore* store) const {
    QString size = tr("Light");
    QString why;
    bool found = false;
    const audio::CaptureChoices choices =
        audio::chooseCaptureSizes(held, rate, store, audio::kRigBudget, false);
    for (const audio::CaptureChoice& choice : choices.choices) {
        if (choice.track != open.track || choice.rig != open.rig->id ||
            choice.block != open.block->id) {
            continue;
        }
        found = true;
        size = choice.size == audio::CaptureSize::Full ? tr("Full") : tr("Light");
        switch (choice.why) {
        case audio::CaptureWhy::Chosen:
            why = tr("The Quality control says so.");
            break;
        case audio::CaptureWhy::Exporting:
            why = tr("Exporting to a file plays the larger size.");
            break;
        case audio::CaptureWhy::Unmeasured:
            why = tr("This computer has not timed it yet, so the smaller size plays.");
            break;
        case audio::CaptureWhy::Fits:
            why = tr("The song's rigs fit this computer's budget at the larger size.");
            break;
        case audio::CaptureWhy::OverBudget:
            why = tr("The larger size would pass this computer's budget.");
            break;
        }
        break;
    }
    if (!found) {
        why = tr("The song does not play this rig yet; the size is chosen when it does.");
    }
    return {size, why};
}

QVariantMap RigFiles::captureMap(const Open& open) const {
    QVariantMap map;
    const auto quality = static_cast<core::CaptureQuality>(
        static_cast<int>(open.block->effect.values[core::CaptureParameter::kQuality]));
    map.insert(QStringLiteral("quality"), qs(std::string(core::nameOf(quality))));
    const core::Song* held = song();
    QString size = tr("Light");
    QString why;
    bool twoSizes = false;
    bool known = false;
    if (!open.block->files.empty() && !open.block->files.front()->missing() &&
        describedKey_ == descriptionKey(open) && !described_.files.empty() &&
        described_.files.front().read) {
        known = true;
        twoSizes = described_.files.front().capture.twoSizes;
    }
    const std::shared_ptr<const audio::CostStore> store =
        audio_ && audio_->rigTimings() ? audio_->rigTimings()->store() : nullptr;
    const double rate =
        audio_ && audio_->rigTimings() ? audio_->rigTimings()->sampleRate() : kDefaultRate;
    // The size playing depends on every rig the song plays and costs a pass over
    // them (a cabinet not held by the player is read again to be measured), so it
    // is worked out again only when something it reads has changed.
    const QString key = sizeKey(open, rate, store.get());
    if (held != nullptr && !open.block->files.empty() && !open.block->files.front()->missing()) {
        if (key != sizeKey_) {
            sizeKey_ = key;
            sizeShown_ = sizeOf(*held, open, rate, store.get());
        }
        size = sizeShown_.first;
        why = sizeShown_.second;
    } else {
        sizeKey_.clear();
        why = tr("It plays nothing until its file is here.");
    }
    map.insert(QStringLiteral("size"), size);
    map.insert(QStringLiteral("why"), why);
    map.insert(QStringLiteral("twoSizes"), twoSizes);
    map.insert(QStringLiteral("known"), known);
    return map;
}

// The blocks of the rig shown that miss a file: a walk over its blocks, told
// only when the answer changes.
void RigFiles::refreshMissingNames() {
    QVariantMap names;
    const core::Song* held = song();
    if (held != nullptr && editor_ && editor_->track() >= 0 &&
        static_cast<std::size_t>(editor_->track()) < held->trackCount()) {
        const core::Rig* rig =
            core::findRig(held->track(static_cast<std::size_t>(editor_->track())).rigs(),
                          static_cast<core::RigId>(std::max(0, editor_->rigId())));
        if (rig != nullptr) {
            for (const core::RigBlock& block : rig->blocks) {
                const auto lost = std::ranges::find_if(
                    block.files, [](const core::AssetRef& file) { return file->missing(); });
                if (lost != block.files.end()) {
                    names.insert(QString::number(block.id), qs((*lost)->about().name));
                }
            }
        }
    }
    if (names != missingNames_) {
        missingNames_ = std::move(names);
        emit missingNamesChanged();
    }
}

void RigFiles::refresh() {
    refreshMissingNames();
    followOpen();
    const std::optional<Open> open = openBlock();
    if (!open) {
        closeView();
        return;
    }
    requestDescription(*open);
    const bool capture = open->block->effect.kind == core::EffectKind::Capture;
    QVariantList files;
    for (std::size_t slot = 0; slot < open->block->files.size(); ++slot) {
        files.push_back(fileMap(*open, slot));
    }
    QVariantMap shownCapture = capture ? captureMap(*open) : QVariantMap();
    QVariantMap shownCabinet;
    if (!capture) {
        QVariantMap cabinet;
        cabinet.insert(QStringLiteral("blend"),
                       open->block->effect.values[core::CabinetParameter::kBlend]);
        const bool ready = describedKey_ == descriptionKey(*open);
        cabinet.insert(QStringLiteral("mix"), ready && open->block->files.size() > 1
                                                  ? numbers(described_.mix)
                                                  : QVariantList());
        cabinet.insert(QStringLiteral("first"), audio::CabinetCurve::kFirstHertz);
        cabinet.insert(QStringLiteral("step"), audio::CabinetCurve::kStepOctaves);
        cabinet.insert(QStringLiteral("most"), static_cast<int>(core::kMaxBlockFiles));
        shownCabinet = std::move(cabinet);
    }
    int missing = 0;
    if (std::ranges::any_of(open->block->files,
                            [](const core::AssetRef& file) { return file->missing(); })) {
        missing = static_cast<int>(core::missingFiles(*song()).size());
    }
    // Told only when something shown differs: a knob turned elsewhere in the
    // rig changes the song at every step and must not remake the cards.
    const bool same = active_ && missing_ == missing && files_ == files &&
                      capture_ == shownCapture && cabinet_ == shownCabinet;
    missing_ = missing;
    active_ = true;
    if (!same) {
        files_ = std::move(files);
        capture_ = std::move(shownCapture);
        cabinet_ = std::move(shownCabinet);
        emit filesChanged();
    }
}

// ---- Loading --------------------------------------------------------------------

void RigFiles::setNotice(QString notice) {
    if (notice_ == notice) {
        return;
    }
    notice_ = std::move(notice);
    emit noticeChanged();
}

void RigFiles::setAsk(std::optional<Ask> ask) {
    const bool changed = ask_.has_value() != ask.has_value();
    ask_ = std::move(ask);
    if (changed) {
        emit loadingChanged();
    }
}

RigFiles::Ask RigFiles::askFor(Aim aim, std::size_t track, core::RigId rig, core::RigBlockId block,
                               std::size_t slot, core::EffectKind kind, int part) {
    Ask what;
    what.aim = aim;
    what.track = track;
    what.rig = rig;
    what.block = block;
    what.slot = slot;
    what.kind = kind;
    what.part = part;
    return what;
}

RigFiles::Held RigFiles::heldOf(std::shared_ptr<const core::Asset> asset, const Ask& what,
                                core::EffectKind kind, int part) {
    Held held;
    held.asset = std::move(asset);
    held.track = what.track;
    held.number = what.number;
    held.rig = what.rig;
    held.block = what.block;
    held.slot = what.slot;
    held.kind = kind;
    held.part = part;
    return held;
}

bool RigFiles::ask(Ask what, const QUrl& url, std::optional<core::AssetKind> kind) {
    setNotice({});
    if (!url.isLocalFile()) {
        setNotice(tr("Only a file on this computer can be used."));
        return false;
    }
    what.epoch = epoch_;
    what.number = document_->trackNumbers().of(what.track);
    what.request = worker().load(url.toLocalFile(), kind);
    setAsk(what);
    return true;
}

bool RigFiles::choose(int slot, const QUrl& url) {
    const std::optional<Open> open = openBlock();
    if (!open || slot < 0 || static_cast<std::size_t>(slot) > open->block->files.size() ||
        static_cast<std::size_t>(slot) >= core::kMaxBlockFiles) {
        return false;
    }
    const auto place = static_cast<std::size_t>(slot);
    if (place < open->block->files.size() && open->block->files[place]->missing()) {
        return find(slot, url);
    }
    const core::BlockFiles plays = core::blockFiles(open->block->effect.kind);
    return ask(askFor(Aim::Slot, open->track, open->rig->id, open->block->id, place,
                      open->block->effect.kind, 0),
               url, plays.kind);
}

bool RigFiles::find(int slot, const QUrl& url) {
    const std::optional<Open> open = openBlock();
    if (!open || slot < 0 || static_cast<std::size_t>(slot) >= open->block->files.size()) {
        return false;
    }
    const auto place = static_cast<std::size_t>(slot);
    return ask(askFor(Aim::Find, open->track, open->rig->id, open->block->id, place,
                      open->block->effect.kind, 0),
               url, open->block->files[place]->kind());
}

bool RigFiles::drop(const QList<QUrl>& urls, int block) {
    if (urls.isEmpty()) {
        return false;
    }
    const QUrl& url = urls.front();
    if (block > 0) {
        const std::optional<Open> open = openBlock();
        if (open && open->block->id == static_cast<core::RigBlockId>(block)) {
            const auto& files = open->block->files;
            const auto missing = std::ranges::find_if(
                files, [](const core::AssetRef& file) { return file->missing(); });
            if (missing != files.end()) {
                return find(static_cast<int>(missing - files.begin()), url);
            }
            const std::size_t most = core::blockFiles(open->block->effect.kind).most;
            const std::size_t slot = files.size() < most ? files.size() : (most > 0 ? most - 1 : 0);
            return choose(static_cast<int>(slot), url);
        }
        return false;
    }
    // Elsewhere on the tab: a block of its kind, offered where it belongs.
    const core::Song* held = song();
    if (held == nullptr || !editor_ || !editor_->hasRig() || editor_->track() < 0) {
        return false;
    }
    return ask(askFor(Aim::OfferBlock, static_cast<std::size_t>(editor_->track()),
                      static_cast<core::RigId>(std::max(0, editor_->rigId())), 0, 0,
                      core::EffectKind::Cabinet, 0),
               url, std::nullopt);
}

bool RigFiles::chooseNew(int part, const QUrl& url) {
    const core::Song* held = song();
    if (held == nullptr || !editor_ || !editor_->hasRig() || editor_->track() < 0) {
        return false;
    }
    const bool cabinet = part == static_cast<int>(StripSection::Cabinet);
    return ask(askFor(Aim::NewBlock, static_cast<std::size_t>(editor_->track()),
                      static_cast<core::RigId>(std::max(0, editor_->rigId())), 0, 0,
                      cabinet ? core::EffectKind::Cabinet : core::EffectKind::Capture, part),
               url, cabinet ? core::AssetKind::ImpulseResponse : core::AssetKind::Capture);
}

std::size_t RigFiles::trackNow(std::uint64_t number) const {
    const std::optional<std::size_t> at =
        document_ ? document_->trackNumbers().at(number) : std::nullopt;
    return at.value_or(std::numeric_limits<std::size_t>::max());
}

bool RigFiles::run(std::unique_ptr<core::Command> command) {
    return command && document_ && document_->executeEdit(std::move(command));
}

const core::RigBlock* RigFiles::blockOf(const Ask& what, const core::Rig** rig) const {
    const core::Song* held = song();
    *rig = nullptr;
    if (held == nullptr || what.track >= held->trackCount()) {
        return nullptr;
    }
    *rig = core::findRig(held->track(what.track).rigs(), what.rig);
    return *rig != nullptr && what.block != 0 ? (*rig)->find(what.block) : nullptr;
}

std::optional<core::RigBlockId> RigFiles::blockBefore(const core::Rig& rig,
                                                      core::EffectKind kind) const {
    const StripSection next =
        kind == core::EffectKind::Capture ? StripSection::Cabinet : StripSection::AfterAmp;
    const std::optional<std::size_t> place = rigStrip(rig).firstFrom(next);
    if (place && *place < rig.blocks.size()) {
        return rig.blocks[*place].id;
    }
    return std::nullopt;
}

bool RigFiles::addBlockWith(const Held& held) {
    const core::Song* now = song();
    if (now == nullptr) {
        return false;
    }
    const core::Rig* rig = held.track < now->trackCount()
                               ? core::findRig(now->track(held.track).rigs(), held.rig)
                               : nullptr;
    if (rig == nullptr) {
        setNotice(tr("The rig is gone, so %1 was not used.").arg(qs(held.asset->about().name)));
        return false;
    }
    try {
        return run(core::addRigBlock(*now, held.track, held.rig, held.kind,
                                     blockBefore(*rig, held.kind), held.asset));
    } catch (const std::exception& refused) {
        setNotice(failureText(refused));
        return false;
    }
}

void RigFiles::onRead(const FileReading& reading) {
    if (!ask_ || reading.request != ask_->request) {
        return; // a newer file was asked for: this one is not wanted
    }
    Ask what = *ask_;
    what.track = trackNow(what.number);
    setAsk(std::nullopt);
    if (!reading.asset) {
        setNotice(reading.problem);
        return;
    }
    const QString name = qs(reading.asset->about().name);
    if (what.epoch != epoch_ || song() == nullptr) {
        setNotice(tr("The song was closed before %1 was read, so it was not used.").arg(name));
        return;
    }
    const core::Rig* rig = nullptr;
    const core::RigBlock* block = blockOf(what, &rig);
    if (rig == nullptr || ((what.aim == Aim::Slot || what.aim == Aim::Find) && block == nullptr)) {
        setNotice(tr("The block was gone before %1 was read, so it was not used.").arg(name));
        return;
    }
    const core::Song& held = *song();
    try {
        switch (what.aim) {
        case Aim::Slot:
            if (what.slot > block->files.size()) {
                setNotice(
                    tr("The block changed before %1 was read, so it was not used.").arg(name));
                return;
            }
            static_cast<void>(run(core::setRigBlockFile(held, what.track, what.rig, what.block,
                                                        what.slot, reading.asset)));
            break;
        case Aim::Find: {
            if (what.slot >= block->files.size()) {
                setNotice(
                    tr("The block changed before %1 was read, so it was not used.").arg(name));
                return;
            }
            const core::AssetRef wanted = block->files[what.slot];
            if (run(core::findRigFile(held, *reading.asset))) {
                break;
            }
            if (!wanted->missing() || wanted->hash() == reading.asset->hash()) {
                break; // found already, or the same file: nothing to say
            }
            // Another file: said so, and used only if the player says.
            different_ = heldOf(reading.asset, what, what.kind, 0);
            differentWanted_ = qs(wanted->about().name);
            differentWantedHash_ = shortHash(wanted->hash());
            emit offerChanged();
            break;
        }
        case Aim::NewBlock:
            if (rig->blocks.size() >= core::kMaxRigBlocks) {
                setNotice(tr("A rig holds %n blocks at most.", "",
                             static_cast<int>(core::kMaxRigBlocks)));
                return;
            }
            addBlockWith(heldOf(reading.asset, what, what.kind, what.part));
            break;
        case Aim::OfferBlock: {
            if (rig->blocks.size() >= core::kMaxRigBlocks) {
                setNotice(tr("A rig holds %n blocks at most.", "",
                             static_cast<int>(core::kMaxRigBlocks)));
                return;
            }
            const bool capture = reading.asset->kind() == core::AssetKind::Capture;
            offered_ = heldOf(reading.asset, what,
                              capture ? core::EffectKind::Capture : core::EffectKind::Cabinet,
                              capture ? static_cast<int>(StripSection::Amp)
                                      : static_cast<int>(StripSection::Cabinet));
            emit offerChanged();
            break;
        }
        }
    } catch (const std::exception& refused) {
        setNotice(failureText(refused));
    }
}

QVariantMap RigFiles::offer() const {
    QVariantMap map;
    if (offered_) {
        map.insert(QStringLiteral("kind"), kindName(offered_->kind));
        map.insert(QStringLiteral("name"), qs(offered_->asset->about().name));
        map.insert(QStringLiteral("where"), offered_->kind == core::EffectKind::Capture
                                                ? tr("the amp's place")
                                                : tr("the cabinet's place"));
    }
    return map;
}

QVariantMap RigFiles::difference() const {
    QVariantMap map;
    if (different_) {
        map.insert(QStringLiteral("name"), qs(different_->asset->about().name));
        map.insert(QStringLiteral("hash"), shortHash(different_->asset->hash()));
        map.insert(QStringLiteral("wantedName"), differentWanted_);
        map.insert(QStringLiteral("wantedHash"), differentWantedHash_);
    }
    return map;
}

void RigFiles::acceptOffer() {
    if (!offered_) {
        return;
    }
    Held held = std::move(*offered_);
    held.track = trackNow(held.number);
    offered_.reset();
    emit offerChanged();
    addBlockWith(held);
}

void RigFiles::useDifferent() {
    if (!different_) {
        return;
    }
    Held held = std::move(*different_);
    held.track = trackNow(held.number);
    different_.reset();
    emit offerChanged();
    const core::Song* now = song();
    if (now == nullptr) {
        return;
    }
    const core::Rig* rig = held.track < now->trackCount()
                               ? core::findRig(now->track(held.track).rigs(), held.rig)
                               : nullptr;
    const core::RigBlock* block = rig != nullptr ? rig->find(held.block) : nullptr;
    if (block == nullptr || held.slot >= block->files.size()) {
        setNotice(tr("The block was gone, so %1 was not used.").arg(qs(held.asset->about().name)));
        return;
    }
    try {
        static_cast<void>(run(
            core::setRigBlockFile(*now, held.track, held.rig, held.block, held.slot, held.asset)));
    } catch (const std::exception& refused) {
        setNotice(failureText(refused));
    }
}

void RigFiles::dismissOffer() {
    if (offered_ || different_) {
        offered_.reset();
        different_.reset();
        emit offerChanged();
    }
}

void RigFiles::dismissNotice() {
    setNotice({});
}

bool RigFiles::describe(int slot, const QString& field, const QString& text) {
    if (!shown_) {
        return false;
    }
    if (const std::optional<Shown> now = blockNow(); now && now->sameBlock(*shown_)) {
        return describeFile(*shown_, slot, field, text);
    }
    // The editor is on its way to another block: not in the middle of it.
    QMetaObject::invokeMethod(
        this,
        [this, shown = *shown_, slot, field, text] { describeFile(shown, slot, field, text); },
        Qt::QueuedConnection);
    return true;
}

bool RigFiles::describeFile(const Shown& shown, int slot, const QString& field,
                            const QString& text) {
    const core::Song* held = shown.document ? shown.document->editedSong() : nullptr;
    const auto at = static_cast<std::size_t>(std::max(0, slot));
    if (held == nullptr || slot < 0 || at >= shown.files.size() ||
        shown.track >= held->trackCount()) {
        return false;
    }
    const core::Rig* rig = core::findRig(held->track(shown.track).rigs(), shown.rig);
    const core::RigBlock* block = rig != nullptr ? rig->find(shown.block) : nullptr;
    // The very file that was shown, not one put in its place since.
    if (block == nullptr || at >= block->files.size() || block->files[at] != shown.files[at]) {
        return false;
    }
    core::AssetAbout about = block->files[at]->about();
    const std::string cut(core::assetText(text.trimmed().toStdString()));
    if (field == QLatin1String("name")) {
        about.name = cut;
    } else if (field == QLatin1String("author")) {
        about.author = cut;
    } else if (field == QLatin1String("licence")) {
        about.licence = cut;
    } else {
        return false;
    }
    try {
        std::unique_ptr<core::Command> command = core::describeRigBlockFile(
            *held, shown.track, shown.rig, shown.block, at, std::move(about));
        return command && shown.document->executeEdit(std::move(command));
    } catch (const std::exception& refused) {
        setNotice(failureText(refused));
        return false;
    }
}

QString RigFiles::carriedText() const {
    const core::Song* held = song();
    if (held == nullptr || !editor_ || editor_->track() < 0 ||
        static_cast<std::size_t>(editor_->track()) >= held->trackCount()) {
        return {};
    }
    const core::Rig* rig =
        core::findRig(held->track(static_cast<std::size_t>(editor_->track())).rigs(),
                      static_cast<core::RigId>(std::max(0, editor_->rigId())));
    if (rig == nullptr) {
        return {};
    }
    QStringList names;
    std::vector<core::Sha256> seen;
    for (const core::RigBlock& block : rig->blocks) {
        for (const core::AssetRef& file : block.files) {
            // One that comes with the program is not carried; a missing file has no bytes.
            if (file->missing() || !core::builtinNameOf(*file).empty() ||
                std::ranges::find(seen, file->hash()) != seen.end()) {
                continue;
            }
            seen.push_back(file->hash());
            const core::AssetAbout& about = file->about();
            names.push_back(tr("%1 (%2)").arg(qs(about.name), about.licence.empty()
                                                                  ? tr("Licence not stated")
                                                                  : qs(about.licence)));
        }
    }
    return names.isEmpty() ? QString()
                           : tr("Its files go with it: %1.").arg(names.join(QStringLiteral("; ")));
}

bool RigFiles::remove(int slot) {
    const std::optional<Open> open = openBlock();
    if (!open || slot < 0 || static_cast<std::size_t>(slot) >= open->block->files.size()) {
        return false;
    }
    try {
        return run(core::setRigBlockFile(*song(), open->track, open->rig->id, open->block->id,
                                         static_cast<std::size_t>(slot), nullptr));
    } catch (const std::exception& refused) {
        setNotice(failureText(refused));
        return false;
    }
}

} // namespace ghostnote::app
