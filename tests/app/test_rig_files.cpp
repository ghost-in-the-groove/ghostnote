// SPDX-License-Identifier: AGPL-3.0-or-later
// The files a rig carries as the window loads and shows them (ADR-0441,
// section 7, ADR-0447): a capture or a response chosen or dropped is read on
// the one worker and only a ready asset reaches the interface's thread, which
// puts it in as one undo step; a file that is damaged, too large, of another
// kind or not here says why and changes nothing; a newer file replaces one
// that waits, and the answer for a block that is gone or a song that was
// closed is dropped. The open block says what its files are, a missing one is
// found again by its hash and another is named as different, and nothing is
// read or kept while no capture or cabinet is open.
#include <ghostnote/audio/cabinet_curve.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "asset_loader.hpp"
#include "rig_editor.hpp"
#include "rig_files.hpp"
#include "rig_strip.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace core = ghostnote::core;
namespace audio = ghostnote::audio;
using ghostnote::app::AssetLoader;
using ghostnote::app::BlockReading;
using ghostnote::app::FileReading;
using ghostnote::app::RigEditor;
using ghostnote::app::RigFiles;
using ghostnote::app::ScoreDocument;
using ghostnote::app::StripSection;
using ghostnote::app::testing::SongToEdit;
using std::chrono::milliseconds;

constexpr int kWaitMs = 10000;

template <typename Done>
bool settle(Done done, int ms = kWaitMs) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(milliseconds(1));
    }
    return done();
}

void pumpFor(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(milliseconds(1));
    }
}

QString fixture(const char* relative) {
    return QDir(QStringLiteral(GHOSTNOTE_CORPUS_DIR)).filePath(QString::fromUtf8(relative));
}

QUrl urlOf(const QString& path) {
    return QUrl::fromLocalFile(path);
}

// A response that rings at `hertz`, as a WAV.
std::vector<std::uint8_t> responseBytes(double hertz, std::size_t frames = 4800,
                                        std::uint32_t rate = 48000, std::uint16_t channels = 1) {
    std::vector<float> samples(frames * channels);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto value = static_cast<float>(
            std::sin(2.0 * 3.14159265358979 * hertz * static_cast<double>(i) / rate) *
            std::exp(-static_cast<double>(i) / 1200.0));
        for (std::uint16_t c = 0; c < channels; ++c) {
            samples[(i * channels) + c] = value;
        }
    }
    const std::vector<std::byte> wav = audio::encodeWav(
        samples,
        {.sampleRate = rate, .channels = channels, .encoding = audio::WavEncoding::Float32});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return bytes;
}

QString writeFile(const QTemporaryDir& dir, const QString& name,
                  const std::vector<std::uint8_t>& bytes) {
    const QString path = dir.filePath(name);
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
    return path;
}

// A track with the "crunch" rig, shown by an editor, and the files beside it.
struct WithFiles {
    SongToEdit song{"new"};
    RigEditor editor;
    RigFiles files;
    QTemporaryDir dir;

    WithFiles() {
        editor.setDocument(&song.score);
        files.setEditor(&editor);
        REQUIRE(dir.isValid());
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    }
    ScoreDocument& score() { return song.score; }
    [[nodiscard]] const core::Rig& rig() const {
        return song.score.song()->track(0).rigs().front();
    }

    // A block of `kind` added to its section of the strip and opened.
    int addAndOpen(const char* kind, StripSection part) {
        const auto id = static_cast<int>(rig().nextBlock);
        REQUIRE(editor.add(QString::fromUtf8(kind), static_cast<int>(part)));
        editor.setOpenId(id);
        REQUIRE(editor.openId() == id);
        return id;
    }
    [[nodiscard]] const core::RigBlock& block(int id) const {
        const core::RigBlock* found = rig().find(static_cast<core::RigBlockId>(id));
        REQUIRE(found != nullptr);
        return *found;
    }
    // Waits until nothing is asked of the worker and its answer was used.
    [[nodiscard]] bool idle() {
        return settle([this] { return !files.loading() && !files.describing(); });
    }
    [[nodiscard]] QString undoName() { return song.score.undoName(); }
};

} // namespace

TEST_CASE("rig files: a capture is read on the worker and put in as one step", "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("capture", StripSection::Amp);
    CHECK(with.files.active());
    CHECK(with.files.kind() == QStringLiteral("capture"));
    CHECK(with.files.files().isEmpty());

    REQUIRE(with.files.choose(0, urlOf(fixture("../fuzz/corpus/fuzz_nam/one-size.nam"))));
    CHECK(with.files.loading());
    // Nothing changed yet: the interface's thread only receives a ready asset.
    CHECK(with.block(id).files.empty());
    REQUIRE(with.idle());
    REQUIRE(with.block(id).files.size() == 1);
    CHECK(with.undoName() == ScoreDocument::tr("Set block file"));
    const core::Asset& file = *with.block(id).files.front();
    CHECK(file.kind() == core::AssetKind::Capture);
    CHECK(file.about().name == "Seed"); // the file says its name and its maker
    CHECK(file.about().author == "Ghostnote contributors");
    CHECK(file.about().licence.empty()); // no capture states one
    CHECK(file.about().extension == "nam");

    // What it is, read on the worker: its gear and the sizes it plays.
    REQUIRE(with.files.files().size() == 1);
    QVariantMap shown = with.files.files().front().toMap();
    CHECK(shown.value("name").toString() == QStringLiteral("Seed"));
    CHECK(shown.value("licenceStated").toBool() == false);
    CHECK(shown.value("state").toString() == QStringLiteral("ready"));
    CHECK(shown.value("twoSizes").toBool() == false);
    CHECK(shown.value("gearType").toString() == QStringLiteral("amp"));
    CHECK(shown.value("toneType").toString() == QStringLiteral("clean"));
    CHECK(shown.value("architecture").toString() == QStringLiteral("LSTM"));
    QVariantMap capture = with.files.capture();
    CHECK_FALSE(capture.value("size").toString().isEmpty());
    CHECK_FALSE(capture.value("why").toString().isEmpty());
    CHECK(capture.value("quality").toString() == QStringLiteral("automatic"));
    CHECK(capture.value("known").toBool());

    // Another file in its place: a file of two sizes, named after the file.
    REQUIRE(with.files.choose(0, urlOf(fixture("../cli/fixtures/two-size.nam"))));
    REQUIRE(with.idle());
    REQUIRE(with.block(id).files.size() == 1);
    CHECK(with.block(id).files.front()->about().name == "two-size");
    shown = with.files.files().front().toMap();
    CHECK(shown.value("twoSizes").toBool());
    CHECK(with.files.capture().value("twoSizes").toBool());
    with.score().undo();
    CHECK(with.block(id).files.front()->about().name == "Seed");
    with.score().undo();
    CHECK(with.block(id).files.empty());
}

TEST_CASE("rig files: a file that is damaged, too large, of another kind or not there is refused",
          "[app][rig]") {
    WithFiles with;
    const int amp = with.addAndOpen("capture", StripSection::Amp);
    const std::size_t steps = with.score().canUndo() ? 1 : 0;
    static_cast<void>(steps);
    const QString before = with.undoName();

    // Damaged: says what is wrong with it, by its name.
    REQUIRE(with.files.choose(0, urlOf(fixture("../cli/fixtures/not-a-capture.nam"))));
    REQUIRE(with.idle());
    CHECK(with.files.notice().contains(QStringLiteral("not-a-capture")));
    CHECK(with.block(amp).files.empty());
    CHECK(with.undoName() == before);

    // Too large: refused before it is read.
    std::vector<std::uint8_t> big(core::kMaxAssetBytes + 1, 0x20);
    const QString large = writeFile(with.dir, QStringLiteral("big.nam"), big);
    REQUIRE(with.files.choose(0, urlOf(large)));
    REQUIRE(with.idle());
    CHECK(with.files.notice().contains(QStringLiteral("8 MiB")));
    CHECK(with.block(amp).files.empty());

    // Another kind: a response for a capture, and a capture for a cabinet.
    const QString wav = writeFile(with.dir, QStringLiteral("room.wav"), responseBytes(1000.0));
    REQUIRE(with.files.choose(0, urlOf(wav)));
    REQUIRE(with.idle());
    CHECK(with.files.notice().contains(QStringLiteral(".nam")));
    CHECK(with.block(amp).files.empty());

    // Not there, a folder, empty, and not a file of this computer.
    REQUIRE(with.files.choose(0, urlOf(with.dir.filePath(QStringLiteral("gone.nam")))));
    REQUIRE(with.idle());
    CHECK_FALSE(with.files.notice().isEmpty());
    REQUIRE(with.files.choose(0, urlOf(with.dir.path() + QStringLiteral("/folder.nam"))));
    REQUIRE(with.idle());
    CHECK_FALSE(with.files.notice().isEmpty());
    const QString empty = writeFile(with.dir, QStringLiteral("empty.nam"), {});
    REQUIRE(with.files.choose(0, urlOf(empty)));
    REQUIRE(with.idle());
    CHECK(with.files.notice().contains(QStringLiteral("empty")));
    CHECK_FALSE(with.files.choose(0, QUrl(QStringLiteral("https://example.com/x.nam"))));
    CHECK_FALSE(with.files.notice().isEmpty());
    with.files.dismissNotice();
    CHECK(with.files.notice().isEmpty());
    CHECK(with.block(amp).files.empty());
    CHECK(with.undoName() == before);

    // A WAV that holds no sound, and a header that lies.
    const int cabinet = with.addAndOpen("cabinet", StripSection::Cabinet);
    const QString silent = writeFile(with.dir, QStringLiteral("silent.wav"), [] {
        std::vector<float> none(480, 0.0f);
        const auto encoded = audio::encodeWav(
            none, {.sampleRate = 48000, .channels = 1, .encoding = audio::WavEncoding::Float32});
        std::vector<std::uint8_t> bytes(encoded.size());
        std::memcpy(bytes.data(), encoded.data(), encoded.size());
        return bytes;
    }());
    REQUIRE(with.files.choose(0, urlOf(silent)));
    REQUIRE(with.idle());
    CHECK(with.files.notice().contains(QStringLiteral("silent")));
    const QString lies =
        writeFile(with.dir, QStringLiteral("lies.wav"), std::vector<std::uint8_t>(200, 0x41));
    REQUIRE(with.files.choose(0, urlOf(lies)));
    REQUIRE(with.idle());
    CHECK_FALSE(with.files.notice().isEmpty());
    CHECK(with.block(cabinet).files.empty());
}

TEST_CASE("rig files: a cabinet takes two responses, then replaces the second", "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    const QString a = writeFile(with.dir, QStringLiteral("close.wav"), responseBytes(800.0));
    const QString b =
        writeFile(with.dir, QStringLiteral("far.wav"), responseBytes(2500.0, 6000, 44100, 2));
    const QString c = writeFile(with.dir, QStringLiteral("room.wav"), responseBytes(300.0));

    REQUIRE(with.files.drop({urlOf(a)}, id));
    REQUIRE(with.idle());
    REQUIRE(with.block(id).files.size() == 1);
    REQUIRE(with.files.drop({urlOf(b)}, id)); // a second one beside it
    REQUIRE(with.idle());
    REQUIRE(with.block(id).files.size() == 2);
    CHECK(with.block(id).files[1]->about().name == "far");
    REQUIRE(with.files.drop({urlOf(c)}, id)); // replaces the second
    REQUIRE(with.idle());
    REQUIRE(with.block(id).files.size() == 2);
    CHECK(with.block(id).files[0]->about().name == "close");
    CHECK(with.block(id).files[1]->about().name == "room");

    // What each is, and the mix of the two.
    const QVariantList shown = with.files.files();
    REQUIRE(shown.size() == 2);
    const QVariantMap first = shown[0].toMap();
    CHECK(first.value("state").toString() == QStringLiteral("ready"));
    CHECK(first.value("rate").toInt() == 48000);
    CHECK(first.value("channels").toInt() == 1);
    CHECK(first.value("seconds").toDouble() == Catch::Approx(0.1));
    CHECK(first.value("curve").toList().size() > 30);
    CHECK(with.files.cabinet().value("mix").toList().size() > 30);
    CHECK(with.files.cabinet().value("blend").toDouble() == Catch::Approx(50.0));

    // A third response does not fit: the cabinet takes two.
    CHECK_FALSE(with.files.choose(3, urlOf(a)));

    // Taking one away is one step too.
    REQUIRE(with.files.remove(0));
    CHECK(with.block(id).files.size() == 1);
    CHECK(with.undoName() == ScoreDocument::tr("Remove block file"));
}

TEST_CASE("rig files: a designed cabinet says it is designed", "[app][rig]") {
    WithFiles with;
    int cabinet = 0;
    for (const core::RigBlock& block : with.rig().blocks) {
        if (block.effect.kind == core::EffectKind::Cabinet) {
            cabinet = static_cast<int>(block.id);
        }
    }
    REQUIRE(cabinet > 0);
    with.editor.setOpenId(cabinet);
    REQUIRE(with.idle());
    const QVariantList shown = with.files.files();
    REQUIRE_FALSE(shown.isEmpty());
    const QVariantMap file = shown.front().toMap();
    CHECK(file.value("designed").toBool());
    CHECK_FALSE(file.value("description").toString().isEmpty());
    CHECK(file.value("licence").toString() == QStringLiteral("CC0-1.0"));
}

TEST_CASE("rig files: every built-in file's words are marked for translation", "[app][rig]") {
    const QStringList marked = RigFiles::builtinWords();
    for (const core::BuiltinCapture& capture : core::builtinCaptures()) {
        CHECK(marked.contains(QString::fromStdString(std::string(capture.description))));
    }
    for (const core::BuiltinCabinet& cabinet : core::builtinCabinets()) {
        CHECK(marked.contains(QString::fromStdString(std::string(cabinet.description))));
    }
}

TEST_CASE("rig files: the name, the author and the licence are the player's, one step each",
          "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    REQUIRE(with.files.choose(
        0, urlOf(writeFile(with.dir, QStringLiteral("room.wav"), responseBytes(900.0)))));
    REQUIRE(with.idle());
    REQUIRE(with.files.describe(0, QStringLiteral("name"), QStringLiteral("  Garage  ")));
    CHECK(with.undoName() == ScoreDocument::tr("Name file"));
    REQUIRE(with.files.describe(0, QStringLiteral("author"), QStringLiteral("Ana")));
    CHECK(with.undoName() == ScoreDocument::tr("Credit file"));
    REQUIRE(with.files.describe(0, QStringLiteral("licence"), QStringLiteral("CC0-1.0")));
    CHECK(with.undoName() == ScoreDocument::tr("Set file licence"));
    CHECK_FALSE(with.files.describe(0, QStringLiteral("licence"), QStringLiteral("CC0-1.0")));
    CHECK_FALSE(with.files.describe(0, QStringLiteral("size"), QStringLiteral("x")));
    CHECK_FALSE(with.files.describe(2, QStringLiteral("name"), QStringLiteral("x")));
    const core::AssetAbout& about = with.block(id).files.front()->about();
    CHECK(about.name == "Garage");
    CHECK(about.author == "Ana");
    CHECK(about.licence == "CC0-1.0");
    const QVariantMap shown = with.files.files().front().toMap();
    CHECK(shown.value("licenceStated").toBool());
    // A text too long is cut where a file may hold it.
    REQUIRE(with.files.describe(0, QStringLiteral("name"), QString(2000, QLatin1Char('n'))));
    CHECK(with.block(id).files.front()->about().name.size() == core::kMaxAssetText);
    with.score().undo();
    with.score().undo();
    with.score().undo();
    with.score().undo();
    CHECK(with.block(id).files.front()->about().name == "room");
}

TEST_CASE("rig files: what is said of a file as another block or song is shown stays its own",
          "[app][rig]") {
    SongToEdit other("new");
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    REQUIRE(with.files.choose(
        0, urlOf(writeFile(with.dir, QStringLiteral("room.wav"), responseBytes(900.0)))));
    REQUIRE(with.idle());
    // What a field does with what was typed in it.
    QString typed;
    QObject::connect(&with.files, &RigFiles::leaving, &with.files,
                     [&] { with.files.describe(0, QStringLiteral("name"), typed); });

    typed = QStringLiteral("Garage");
    with.editor.setOpenId(static_cast<int>(with.rig().blocks.front().id));
    CHECK(settle([&] { return with.block(id).files.front()->about().name == "Garage"; }));

    with.editor.setOpenId(id);
    REQUIRE(with.idle());
    typed = QStringLiteral("Hall");
    with.editor.setDocument(&other.score);
    CHECK(settle([&] { return with.block(id).files.front()->about().name == "Hall"; }));
    CHECK_FALSE(other.score.canUndo());
    // Nothing is shown any more, so there is nothing to say it of.
    CHECK_FALSE(with.files.describe(0, QStringLiteral("name"), QStringLiteral("Attic")));
}

TEST_CASE("rig files: a missing file is found by its hash, and another is named as different",
          "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    const std::vector<std::uint8_t> wanted = responseBytes(700.0);
    const auto here = core::Asset::make(wanted, {.kind = core::AssetKind::ImpulseResponse,
                                                 .extension = "wav",
                                                 .name = "Studio",
                                                 .author = "Ana",
                                                 .licence = "CC0-1.0"});
    const auto missing = core::Asset::withoutBytes(here->hash(), here->about());
    REQUIRE(with.score().executeEdit(core::setRigBlockFile(
        *with.score().song(), 0, with.rig().id, static_cast<core::RigBlockId>(id), 0, missing)));
    REQUIRE(with.block(id).files.front()->missing());
    REQUIRE(with.idle());
    CHECK(with.files.missing() == 1);
    const QVariantMap card = with.files.files().front().toMap();
    CHECK(card.value("state").toString() == QStringLiteral("missing"));
    CHECK(card.value("name").toString() == QStringLiteral("Studio"));
    CHECK(card.value("hash").toString().size() == 12);

    // Another file: said to be another, held, and not used by itself.
    const QString other = writeFile(with.dir, QStringLiteral("other.wav"), responseBytes(1500.0));
    const QString steps = with.undoName();
    REQUIRE(with.files.find(0, urlOf(other)));
    REQUIRE(with.idle());
    CHECK(with.block(id).files.front()->missing());
    CHECK(with.undoName() == steps);
    QVariantMap difference = with.files.difference();
    REQUIRE_FALSE(difference.isEmpty());
    CHECK(difference.value("name").toString() == QStringLiteral("other"));
    CHECK(difference.value("wantedName").toString() == QStringLiteral("Studio"));
    CHECK(difference.value("hash").toString() != difference.value("wantedHash").toString());
    with.files.dismissOffer();
    CHECK(with.files.difference().isEmpty());
    CHECK(with.block(id).files.front()->missing());

    // Used on purpose, when the player says so.
    REQUIRE(with.files.find(0, urlOf(other)));
    REQUIRE(with.idle());
    with.files.useDifferent();
    CHECK_FALSE(with.block(id).files.front()->missing());
    CHECK(with.block(id).files.front()->about().name == "other");
    with.score().undo();
    CHECK(with.block(id).files.front()->missing());

    // The same file: found, into every block that misses it, one step.
    const int second = with.addAndOpen("cabinet", StripSection::Cabinet);
    REQUIRE(with.score().executeEdit(core::setRigBlockFile(*with.score().song(), 0, with.rig().id,
                                                           static_cast<core::RigBlockId>(second), 0,
                                                           missing)));
    with.editor.setOpenId(id);
    REQUIRE(with.idle());
    CHECK(with.files.missing() == 2);
    const QString same = writeFile(with.dir, QStringLiteral("studio-copy.wav"), wanted);
    REQUIRE(with.files.find(0, urlOf(same)));
    REQUIRE(with.idle());
    CHECK(with.undoName() == ScoreDocument::tr("Find file"));
    CHECK_FALSE(with.block(id).files.front()->missing());
    CHECK_FALSE(with.block(second).files.front()->missing());
    CHECK(with.block(id).files.front()->about().name == "Studio"); // the song's own words
    CHECK(with.files.difference().isEmpty());
    CHECK(with.files.missing() == 0);
    with.score().undo();
    CHECK(with.block(id).files.front()->missing());
    CHECK(with.block(second).files.front()->missing());
}

TEST_CASE("rig files: a file dropped on the tab offers a new block where it belongs",
          "[app][rig]") {
    WithFiles with;
    const std::size_t blocks = with.rig().blocks.size();
    REQUIRE(with.files.drop({urlOf(fixture("../cli/fixtures/two-size.nam"))}, 0));
    REQUIRE(with.idle());
    REQUIRE_FALSE(with.files.offer().isEmpty());
    CHECK(with.files.offer().value("kind").toString() == QStringLiteral("capture"));
    CHECK(with.rig().blocks.size() == blocks); // offered, not made
    with.files.dismissOffer();
    CHECK(with.files.offer().isEmpty());

    REQUIRE(with.files.drop({urlOf(fixture("../cli/fixtures/two-size.nam"))}, 0));
    REQUIRE(with.idle());
    with.files.acceptOffer();
    REQUIRE(with.rig().blocks.size() == blocks + 1);
    CHECK(with.undoName() == ScoreDocument::tr("Add block"));
    // In the amp's place: before the first block after the amp's section.
    std::size_t at = 0;
    for (std::size_t i = 0; i < with.rig().blocks.size(); ++i) {
        if (with.rig().blocks[i].effect.kind == core::EffectKind::Capture) {
            at = i;
        }
    }
    CHECK(with.rig().blocks[at].files.size() == 1);
    CHECK(ghostnote::app::rigStrip(with.rig()).of(StripSection::Amp).size() >= 1);
    with.score().undo(); // the block and its file are one step
    CHECK(with.rig().blocks.size() == blocks);

    // A file that is neither kind is refused with its reason.
    const QString text = writeFile(with.dir, QStringLiteral("notes.txt"), {65, 66});
    REQUIRE(with.files.drop({urlOf(text)}, 0));
    REQUIRE(with.idle());
    CHECK(with.files.offer().isEmpty());
    CHECK(with.files.notice().contains(QStringLiteral(".wav")));

    // From the strip's empty places: made at once.
    const QString wav = writeFile(with.dir, QStringLiteral("room.wav"), responseBytes(400.0));
    REQUIRE(with.files.chooseNew(static_cast<int>(StripSection::Cabinet), urlOf(wav)));
    REQUIRE(with.idle());
    CHECK(with.rig().blocks.size() == blocks + 1);
    CHECK(with.undoName() == ScoreDocument::tr("Add block"));
}

TEST_CASE("rig files: a file offered in one song is not offered in the next", "[app][rig]") {
    WithFiles with;
    SongToEdit other{"new"};
    REQUIRE(with.files.drop({urlOf(fixture("../cli/fixtures/two-size.nam"))}, 0));
    REQUIRE(with.idle());
    REQUIRE_FALSE(with.files.offer().isEmpty());
    with.editor.setDocument(&other.score);
    CHECK(with.files.offer().isEmpty());
}

TEST_CASE("rig files: an offered file goes to its track after an earlier one is removed",
          "[app][rig]") {
    WithFiles with;
    with.score().addTrack(QStringLiteral("electric-guitar"));
    with.score().setCaretTrack(1);
    REQUIRE(with.editor.loadBuiltin(QStringLiteral("crunch")));
    REQUIRE(with.files.drop({urlOf(fixture("../cli/fixtures/two-size.nam"))}, 0));
    REQUIRE(with.idle());
    REQUIRE_FALSE(with.files.offer().isEmpty());
    const std::size_t blocks = with.rig().blocks.size(); // the same rig on both
    with.score().removeTrack(0);
    with.files.acceptOffer();
    CHECK(with.rig().blocks.size() == blocks + 1);
}

TEST_CASE("rig files: another file accepted after its track is removed says the block is gone",
          "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    const auto here =
        core::Asset::make(responseBytes(700.0), {.kind = core::AssetKind::ImpulseResponse,
                                                 .extension = "wav",
                                                 .name = "Studio",
                                                 .author = {},
                                                 .licence = {}});
    REQUIRE(with.score().executeEdit(core::setRigBlockFile(
        *with.score().song(), 0, with.rig().id, static_cast<core::RigBlockId>(id), 0,
        core::Asset::withoutBytes(here->hash(), here->about()))));
    REQUIRE(with.idle());
    const QString other = writeFile(with.dir, QStringLiteral("other.wav"), responseBytes(1500.0));
    REQUIRE(with.files.find(0, urlOf(other)));
    REQUIRE(with.idle());
    REQUIRE_FALSE(with.files.difference().isEmpty());
    with.score().addTrack(QStringLiteral("electric-guitar"));
    with.score().removeTrack(0);
    with.files.useDifferent();
    CHECK(with.files.notice().contains(QStringLiteral("other")));
}

TEST_CASE("rig files: a second file replaces one that waits, and the block or the song gone "
          "drops the answer",
          "[app][rig]") {
    WithFiles with;
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    const QString a = writeFile(with.dir, QStringLiteral("a.wav"), responseBytes(500.0));
    const QString b = writeFile(with.dir, QStringLiteral("b.wav"), responseBytes(600.0));
    const QString c = writeFile(with.dir, QStringLiteral("c.wav"), responseBytes(700.0));
    REQUIRE(with.files.choose(0, urlOf(a)));
    REQUIRE(with.files.choose(0, urlOf(b)));
    REQUIRE(with.files.choose(0, urlOf(c)));
    REQUIRE(with.idle());
    pumpFor(50);
    REQUIRE(with.block(id).files.size() == 1);
    CHECK(with.block(id).files.front()->about().name == "c");

    // The block goes while its file is read.
    const std::size_t blocks = with.rig().blocks.size();
    const QString before = with.undoName();
    REQUIRE(with.files.choose(0, urlOf(a)));
    REQUIRE(with.score().executeEdit(core::removeRigBlock(*with.score().song(), 0, with.rig().id,
                                                          static_cast<core::RigBlockId>(id))));
    CHECK(with.rig().blocks.size() == blocks - 1);
    const QString removed = with.undoName();
    REQUIRE(with.idle());
    CHECK(with.undoName() == removed); // nothing was made of the answer
    CHECK(with.files.notice().contains(QStringLiteral("gone")));
    with.score().undo();
    CHECK(with.block(id).files.front()->about().name == "c");
    static_cast<void>(before);

    // The song is closed while its file is read.
    with.editor.setOpenId(id);
    with.files.dismissNotice();
    REQUIRE(with.files.choose(0, urlOf(b)));
    with.score().newSong(QStringLiteral("electric-guitar"));
    REQUIRE(with.song.laidOut());
    REQUIRE(with.idle());
    CHECK(with.files.notice().isEmpty()); // for a song that is gone: nothing to say here
    CHECK_FALSE(with.score().modified());
    CHECK_FALSE(with.files.loading());
}

TEST_CASE("rig files: nothing is made, read or kept while no capture or cabinet is open",
          "[app][rig]") {
    WithFiles with;
    // Rigs shown, edited and played with: no worker, nothing described.
    CHECK(with.files.loader() == nullptr);
    CHECK_FALSE(with.files.active());
    CHECK(with.files.files().isEmpty());
    const int id = with.addAndOpen("cabinet", StripSection::Cabinet);
    REQUIRE(with.files.choose(
        0, urlOf(writeFile(with.dir, QStringLiteral("a.wav"), responseBytes(500.0)))));
    REQUIRE(with.idle());
    CHECK(with.files.active());
    REQUIRE(with.files.loader() != nullptr);
    CHECK_FALSE(with.files.cabinet().isEmpty());

    // The view closes: what was read goes, and the worker has nothing to do.
    with.editor.setOpenId(0);
    CHECK_FALSE(with.files.active());
    CHECK(with.files.files().isEmpty());
    CHECK(with.files.cabinet().isEmpty());
    CHECK_FALSE(with.files.describing());
    CHECK_FALSE(with.files.loader()->busy());
    // A block that plays no file does not open it either.
    with.editor.setOpenId(static_cast<int>(with.rig().blocks.front().id));
    CHECK_FALSE(with.files.active());
    static_cast<void>(id);
}

TEST_CASE("asset loader: the worker answers the last file asked for", "[app][rig]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    AssetLoader loader;
    std::vector<std::uint64_t> answers;
    QObject::connect(&loader, &AssetLoader::read,
                     [&](const FileReading& reading) { answers.push_back(reading.request); });
    std::uint64_t last = 0;
    for (int i = 0; i < 5; ++i) {
        const QString path =
            writeFile(dir, QStringLiteral("r%1.wav").arg(i), responseBytes(300.0 + (100.0 * i)));
        last = loader.load(path, std::nullopt);
    }
    CHECK(loader.busy());
    REQUIRE(settle([&] { return !loader.busy(); }));
    REQUIRE_FALSE(answers.empty());
    CHECK(answers.back() == last);
    CHECK(answers.size() <= 5);
    CHECK(std::ranges::is_sorted(answers));

    // forget(): what runs is not answered.
    answers.clear();
    static_cast<void>(loader.load(fixture("../cli/fixtures/two-size.nam"), std::nullopt));
    loader.forget();
    REQUIRE(settle([&] { return !loader.busy(); }));
    pumpFor(30);
    CHECK(answers.empty());

    // The direct reading is the same, on the calling thread, and never throws.
    const FileReading made = ghostnote::app::readAssetFile(fixture("../cli/fixtures/two-size.nam"),
                                                           core::AssetKind::Capture);
    REQUIRE(made.asset != nullptr);
    CHECK(made.facts.capture.twoSizes);
    const FileReading refused = ghostnote::app::readAssetFile(QString(), std::nullopt);
    CHECK(refused.asset == nullptr);
    CHECK_FALSE(refused.problem.isEmpty());
}

TEST_CASE("rig files: loading an 8 MiB response and a capture [files]", "[.][app][rig][files]") {
    // Figures for docs/performance.md: what the worker does and what is left
    // for the interface's thread. Hidden: run with `ghostnote_app_tests "[files]"`.
    WithFiles with;
    // The largest response: mono 32-bit float, as many frames as 8 MiB holds.
    const std::size_t frames = (core::kMaxAssetBytes - 4096) / 4;
    const QString big =
        writeFile(with.dir, QStringLiteral("big.wav"), responseBytes(1000.0, frames, 48000, 1));
    // The largest capture: the fixture's JSON with its weights padded to 8 MiB.
    QFile source(fixture("../fuzz/corpus/fuzz_nam/one-size.nam"));
    REQUIRE(source.open(QIODevice::ReadOnly));
    QByteArray text = source.readAll();
    const qsizetype weights = text.indexOf("\"weights\":[");
    REQUIRE(weights > 0);
    QByteArray padded = text.left(weights) + "\"weights\":[";
    while (static_cast<std::size_t>(padded.size()) < core::kMaxAssetBytes - 4096) {
        padded += "0.123456,";
    }
    padded += "0.5],\"sample_rate\":44100}";
    const QString capture = writeFile(with.dir, QStringLiteral("big.nam"),
                                      std::vector<std::uint8_t>(padded.begin(), padded.end()));

    const auto since = [](std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    };
    const int cabinet = with.addAndOpen("cabinet", StripSection::Cabinet);
    const int amp = with.addAndOpen("capture", StripSection::Amp);
    for (int run = 0; run < 5; ++run) {
        auto start = std::chrono::steady_clock::now();
        const FileReading response = ghostnote::app::readAssetFile(big, std::nullopt);
        const double responseWorker = since(start);
        REQUIRE(response.asset != nullptr);
        start = std::chrono::steady_clock::now();
        const FileReading net = ghostnote::app::readAssetFile(capture, std::nullopt);
        const double captureWorker = since(start);
        REQUIRE(net.asset != nullptr);
        // On the interface's thread: the edit, and the view's refresh it causes
        // (the block's own view is the one open).
        with.editor.setOpenId(amp);
        start = std::chrono::steady_clock::now();
        REQUIRE(with.score().executeEdit(
            core::setRigBlockFile(*with.score().song(), 0, with.rig().id,
                                  static_cast<core::RigBlockId>(amp), 0, net.asset)));
        const double captureEdit = since(start);
        with.editor.setOpenId(cabinet);
        start = std::chrono::steady_clock::now();
        REQUIRE(with.score().executeEdit(
            core::setRigBlockFile(*with.score().song(), 0, with.rig().id,
                                  static_cast<core::RigBlockId>(cabinet), 0, response.asset)));
        const double responseEdit = since(start);
        std::printf("run %d: 8 MiB response (%zu bytes) %.1f ms on the worker, edit %.2f ms on "
                    "the interface thread; capture (%zu bytes) %.1f ms on the worker, edit "
                    "%.2f ms\n",
                    run, response.asset->bytes().size(), responseWorker, responseEdit,
                    net.asset->bytes().size(), captureWorker, captureEdit);
        const std::array<core::AssetRef, 1> one{response.asset};
        start = std::chrono::steady_clock::now();
        const ghostnote::app::BlockReading described =
            ghostnote::app::describeAssets(one, 0.0, 48000.0);
        std::printf("       describing the response again %.1f ms (curve %zu points)\n",
                    since(start), described.mix.size());
        with.score().undo();
        with.score().undo();
    }
}
