// SPDX-License-Identifier: AGPL-3.0-or-later
// The song exported through the document, each export laid out or written on
// the export queue's worker (ADR-0107): as a PDF of the pages the score shows
// (ADR-0074), and as MusicXML and MIDI files that read back, each telling what
// its format left out, and as audio (ADR-0210), its progress shown and
// stoppable. Each suggests the song's file with its own extension, writes the
// song as it was when asked for, and none changes the song.
#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/compression.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/pdf.hpp>

#include "audio_controller.hpp"
#include "score_document.hpp"
#include "score_style_settings.hpp"
#include "songs_to_edit.hpp"
#include "window_state.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QLocale>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::kSongsToEdit;
using ghostnote::app::testing::SongToEdit;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 30000) {
        QCoreApplication::processEvents();
    }
    return done();
}

std::filesystem::path pathOf(const QString& file) {
    return {file.toStdU16String()};
}

// The PDF the document exports of its song into `folder`, empty if the export
// failed or wrote nothing.
QByteArray exportedPdf(ScoreDocument& score, const QTemporaryDir& folder,
                       const std::function<void()>& afterStart = {}) {
    std::optional<bool> written;
    const auto connection =
        QObject::connect(&score, &ScoreDocument::exportFinished,
                         [&written](const QUrl& /*file*/, bool ok) { written = ok; });
    // ".pdf" is added.
    score.exportPdf(QUrl::fromLocalFile(folder.filePath(QStringLiteral("score"))));
    if (afterStart) {
        afterStart();
    }
    const bool finished = settle([&written] { return written.has_value(); });
    QObject::disconnect(connection);
    if (!finished || !*written) {
        return {};
    }
    QFile file(folder.filePath(QStringLiteral("score.pdf")));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// What the document reports of its exports: how many, and the details of the
// last, what its format left out.
struct Reports {
    int count = 0;
    QStringList last;

    explicit Reports(const ScoreDocument& score) {
        QObject::connect(&score, &ScoreDocument::report,
                         [this](const QString& /*message*/, const QStringList& details) {
                             ++count;
                             last = details;
                         });
    }
};

// What an export started by `start` told once it finished: the file and
// whether it was written, in the order the document told it, after the call
// returned. Empty if it never finished.
struct Finished {
    std::optional<bool> written;
    QUrl file;
    QStringList told; // "report", "notice", "failed" and "finished", in order
};

template <typename Start>
Finished exported(ScoreDocument& score, Start start) {
    Finished finished;
    const auto onReport =
        QObject::connect(&score, &ScoreDocument::report,
                         [&finished](const QString& /*message*/, const QStringList& /*details*/) {
                             finished.told.append(QStringLiteral("report"));
                         });
    const auto onNotice =
        QObject::connect(&score, &ScoreDocument::notice, [&finished](const QString& /*message*/) {
            finished.told.append(QStringLiteral("notice"));
        });
    const auto onFailed =
        QObject::connect(&score, &ScoreDocument::editFailed, [&finished](const QString&) {
            finished.told.append(QStringLiteral("failed"));
        });
    const auto onFinished = QObject::connect(&score, &ScoreDocument::exportFinished,
                                             [&finished](const QUrl& file, bool written) {
                                                 finished.told.append(QStringLiteral("finished"));
                                                 finished.file = file;
                                                 finished.written = written;
                                             });
    start();
    // Nothing is told before the call returns: the work is on a worker.
    const bool toldDuringCall = !finished.told.isEmpty();
    settle([&finished] { return finished.written.has_value(); });
    QObject::disconnect(onReport);
    QObject::disconnect(onNotice);
    QObject::disconnect(onFailed);
    QObject::disconnect(onFinished);
    if (toldDuringCall) {
        finished.told.prepend(QStringLiteral("told during the call"));
    }
    return finished;
}

QByteArray contents(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The WAV file renderInto() writes of `song` as written, at its own tempo and
// without the metronome, through the built-in synthesizer: 16-bit, 48 kHz,
// dithered. What an audio export of the song writes.
QByteArray renderedWav(const ghostnote::core::Song& song, const QString& path) {
    namespace audio = ghostnote::audio;
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(song, sequence, {.sampleRate = 48000.0});
    auto writer = audio::WavFileWriter::create(
        pathOf(path), {.sampleRate = 48000, .channels = 2, .encoding = audio::WavEncoding::Pcm16},
        static_cast<std::uint64_t>(renderer.length()), audio::Dither::Triangular);
    REQUIRE(writer);
    REQUIRE(audio::renderInto(renderer, &*writer));
    REQUIRE(writer->finish());
    return contents(path);
}

QStringList filesIn(const QTemporaryDir& folder) {
    return QDir(folder.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
}

// Output device for testing export concurrently with active audio playback.
class PlaybackDevice final : public ghostnote::audio::OutputDevice {
public:
    [[nodiscard]] bool hasSource() const {
        const std::scoped_lock lock(sourceMutex_);
        return source_ != nullptr;
    }

    float renderBlock(double seconds = 0.01) {
        const std::scoped_lock lock(sourceMutex_);
        if (source_ == nullptr) {
            return 0.0F;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * 48000.0));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0F;
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            for (const float sample : std::span(left).first(count)) {
                peak = std::max(peak, std::abs(sample));
            }
            frames -= count;
        }
        return peak;
    }

    std::expected<void, std::string> open(const ghostnote::audio::OutputDeviceChoice&) override {
        open_ = true;
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? std::string("Test / Playback") : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? 48000.0 : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override {
        const std::scoped_lock lock(sourceMutex_);
        source_ = source;
    }
    void playTone(double, double) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    mutable std::mutex sourceMutex_;
    ghostnote::audio::AudioSource* source_ = nullptr;
    bool open_ = false;
};

} // namespace

TEST_CASE("Score style: desktop PDF snapshots the owning window at export time", "[app][style]") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    QWindow window;
    ghostnote::app::WindowState settings;
    settings.setAppWindow(&window);
    QObject tabs(&window);
    ScoreDocument score(&tabs);
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !score.busy() && score.pageCount() > 0; }));
    const auto original = score.page(0);
    const auto standard = exportedPdf(score, folder);
    REQUIRE(standard.startsWith("%PDF"));
    settings.setScoreStyle(QStringLiteral("Petaluma"));
    const auto jazz =
        exportedPdf(score, folder, [&] { settings.setScoreStyle(QStringLiteral("Bravura")); });
    REQUIRE(jazz.startsWith("%PDF"));
    CHECK(jazz != standard);
    CHECK(exportedPdf(score, folder) == standard);
    settings.setScoreStyle(QStringLiteral("Petaluma"));
    CHECK(exportedPdf(score, folder) == jazz);
    settings.setStaffStroke(QStringLiteral("fine"));
    const auto fine = exportedPdf(score, folder);
    CHECK(fine.startsWith("%PDF"));
    CHECK(fine != jazz);
    CHECK(score.page(0) == original);
    CHECK_FALSE(score.modified());
}

TEST_CASE("exporting: a PDF is a whole document with the pages the score shows") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song(source);

    const QByteArray pdf = exportedPdf(song.score, folder);
    REQUIRE_FALSE(pdf.isEmpty());
    CHECK(pdf.startsWith("%PDF-1.7\n"));
    CHECK(pdf.endsWith("%%EOF\n"));
    CHECK(pdf.count("/Type /Page ") == song.score.pageCount());
    CHECK(song.unchanged());
}

TEST_CASE("exporting: a PDF of a song several pages long has each of them") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    song.score.setMeasureCount(128);
    REQUIRE(song.laidOut());
    REQUIRE(song.score.pageCount() > 1);

    const QByteArray pdf = exportedPdf(song.score, folder);
    REQUIRE_FALSE(pdf.isEmpty());
    CHECK(pdf.count("/Type /Page ") == song.score.pageCount());
}

TEST_CASE("exporting: a PDF holds the very pages the score shows") {
    // ADR-0171: the export lays the song out again, on a worker, and must lay
    // it out as the view did: at the staff space fitted to the staves shown,
    // the same systems on each page. So it writes the PDF the pages on screen
    // make, byte for byte: for one track and for every track at once, after
    // an edit the view laid out again in part, and in another view.
    const auto outlines = ghostnote::notation::FontOutlines::fromFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
    REQUIRE(outlines);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    const auto shown = [&score, &outlines] {
        std::vector<ghostnote::notation::DisplayList> pages;
        for (int i = 0; i < score.pageCount(); ++i) {
            pages.push_back(*score.page(i));
        }
        return QByteArray::fromStdString(
            ghostnote::notation::toPdf(pages, *outlines,
                                       {.staffSpace = score.staffSpace() * 72.0 / 25.4,
                                        .title = score.song()->info().title,
                                        .compress = ghostnote::io::zlibCompress}));
    };
    CHECK(exportedPdf(score, folder) == shown());

    // Enough tracks at once for smaller staves.
    for (int i = 0; i < 4; ++i) {
        score.addTrack(QStringLiteral("electric-guitar"));
    }
    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(song.laidOut());
    REQUIRE(score.staffSpace() < 1.75);
    CHECK(exportedPdf(score, folder) == shown());

    score.setTempoFrom(2, 90);
    REQUIRE(song.laidOut());
    CHECK(exportedPdf(score, folder) == shown());

    score.setView(ScoreDocument::View::Standard);
    REQUIRE(song.laidOut());
    CHECK(exportedPdf(score, folder) == shown());
}

TEST_CASE("exporting: a PDF of a song on Letter paper has Letter pages") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    REQUIRE(song.score.setLayoutSettings(
        {{QStringLiteral("paperWidth"), 215.9}, {QStringLiteral("paperHeight"), 279.4}}));
    REQUIRE(song.laidOut());

    const QByteArray pdf = exportedPdf(song.score, folder);
    REQUIRE_FALSE(pdf.isEmpty());
    // 8.5 by 11 inches, in points.
    CHECK(pdf.count("/MediaBox [0 0 612 792]") == song.score.pageCount());
}

TEST_CASE("exporting: a PDF exported while the song plays finishes whole without stopping "
          "playback") {
    const auto outlines = ghostnote::notation::FontOutlines::fromFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
    REQUIRE(outlines);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());

    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    auto made = std::make_unique<PlaybackDevice>();
    PlaybackDevice& device = *made;
    AudioController audio([&made] { return std::move(made); });
    audio.setDocument(&score);

    audio.togglePlayback();
    REQUIRE(settle([&] { return !audio.openingDevice() && audio.playingSong(); }));
    REQUIRE(device.hasSource());

    // Pull audio blocks continuously on a background thread while the export
    // runs on the export worker and the event loop drives the transport.
    std::atomic<bool> keepPlaying{true};
    std::atomic<bool> renderedAudio{false};
    std::thread audioThread([&] {
        while (keepPlaying.load()) {
            if (device.renderBlock(0.01) > 0.0F) {
                renderedAudio.store(true);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    REQUIRE(settle([&] { return renderedAudio.load() && audio.position() > 0.0; }));
    const double positionBeforeExport = audio.position();

    const QString path = folder.filePath(QStringLiteral("while-playing.pdf"));
    const Finished done = exported(score, [&] { score.exportPdf(QUrl::fromLocalFile(path)); });

    CHECK(done.told == QStringList{QStringLiteral("notice"), QStringLiteral("finished")});
    REQUIRE(done.written == true);
    CHECK(done.file == QUrl::fromLocalFile(path));
    CHECK(audio.playingSong());
    CHECK(settle([&] { return audio.position() > positionBeforeExport; }));

    keepPlaying.store(false);
    audioThread.join();

    audio.togglePlayback();
    REQUIRE(settle([&] { return !audio.playingSong(); }));
    audio.setDocument(nullptr);

    const QByteArray pdf = contents(path);
    REQUIRE_FALSE(pdf.isEmpty());
    CHECK(pdf.startsWith("%PDF-1.7\n"));
    CHECK(pdf.endsWith("%%EOF\n"));
    CHECK(pdf.count("/Type /Page ") == score.pageCount());

    std::vector<ghostnote::notation::DisplayList> pages;
    for (int i = 0; i < score.pageCount(); ++i) {
        pages.push_back(*score.page(i));
    }
    const QByteArray expected = QByteArray::fromStdString(
        ghostnote::notation::toPdf(pages, *outlines,
                                   {.staffSpace = score.staffSpace() * 72.0 / 25.4,
                                    .title = score.song()->info().title,
                                    .compress = ghostnote::io::zlibCompress}));
    CHECK(pdf == expected);
    CHECK(song.unchanged());
}

TEST_CASE("exporting: MusicXML and MIDI read back, each telling what its format left out") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    const Reports reports(score);

    // ".musicxml" and ".mid" are added. Each is written on a worker, like the
    // PDF (ADR-0107): the report, then exportFinished(), once it is on the
    // disk.
    const Finished xmlDone = exported(score, [&] {
        score.exportMusicXml(QUrl::fromLocalFile(folder.filePath(QStringLiteral("xml"))));
    });
    CHECK(xmlDone.told == QStringList{QStringLiteral("report"), QStringLiteral("finished")});
    REQUIRE(xmlDone.written == true);
    CHECK(xmlDone.file == QUrl::fromLocalFile(folder.filePath(QStringLiteral("xml.musicxml"))));
    REQUIRE(reports.count == 1);
    const QStringList xmlLeftOut = reports.last;
    const Finished midiDone = exported(score, [&] {
        score.exportMidi(QUrl::fromLocalFile(folder.filePath(QStringLiteral("midi"))));
    });
    CHECK(midiDone.told == QStringList{QStringLiteral("report"), QStringLiteral("finished")});
    REQUIRE(midiDone.written == true);
    CHECK(midiDone.file == QUrl::fromLocalFile(folder.filePath(QStringLiteral("midi.mid"))));
    REQUIRE(reports.count == 2);
    const QStringList midiLeftOut = reports.last;

    const auto xml =
        ghostnote::io::importMusicXmlFile(pathOf(folder.filePath(QStringLiteral("xml.musicxml"))));
    const auto midi =
        ghostnote::io::importMidiFile(pathOf(folder.filePath(QStringLiteral("midi.mid"))));
    REQUIRE(xml);
    REQUIRE(midi);
    CHECK(xml->song.trackCount() == score.song()->trackCount());
    CHECK(song.unchanged());

    // What each format leaves out of a GP4 file of four tracks.
    if (std::string_view(source) == "quartet.gp4") {
        CHECK(xml->song.trackCount() == 4);
        CHECK(xmlLeftOut.size() == 4);
        CHECK_FALSE(midiLeftOut.isEmpty());
    }
}

TEST_CASE("exporting: MusicXML and MIDI hold the song as it was asked for, while edits go on") {
    // The worker writes the song shown when the export was asked for, shared
    // rather than copied: an edit made while it is written is not in the file.
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    const ghostnote::core::Song asked = *score.song();
    const QString xml = folder.filePath(QStringLiteral("band.musicxml"));
    const QString mxl = folder.filePath(QStringLiteral("band.mxl"));
    const QString mid = folder.filePath(QStringLiteral("band.mid"));
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    const Finished xmlDone = exported(score, [&] {
        score.exportMusicXml(QUrl::fromLocalFile(xml));
        score.setSongTitle(QStringLiteral("Edited while written"));
    });
    REQUIRE(xmlDone.written == true);
    CHECK(read(xml) == QByteArray::fromStdString(ghostnote::io::exportMusicXml(asked).data));
    REQUIRE(score.canUndo());
    score.undo();

    const Finished mxlDone = exported(score, [&] {
        score.exportMusicXml(QUrl::fromLocalFile(mxl));
        score.addTrack(QStringLiteral("electric-guitar"));
    });
    REQUIRE(mxlDone.written == true);
    const auto mxlBack = ghostnote::io::importMusicXmlFile(pathOf(mxl));
    REQUIRE(mxlBack);
    CHECK(mxlBack->song.trackCount() == asked.trackCount());
    score.undo();

    const Finished midDone = exported(score, [&] {
        score.exportMidi(QUrl::fromLocalFile(mid));
        score.setTempoFrom(0, 77);
    });
    REQUIRE(midDone.written == true);
    CHECK(read(mid) == QByteArray::fromStdString(ghostnote::io::exportMidi(asked).data));
    score.undo();

    // A channel a string (ADR-0258).
    const QString strings = folder.filePath(QStringLiteral("band-strings.mid"));
    const Finished stringsDone = exported(score, [&] {
        score.exportMidi(QUrl::fromLocalFile(strings), true);
        score.setTempoFrom(0, 77);
    });
    REQUIRE(stringsDone.written == true);
    CHECK(read(strings) == QByteArray::fromStdString(
                               ghostnote::io::exportMidi(asked, {.stringChannels = true}).data));
    CHECK(read(strings) != read(mid));
    score.undo();

    // As it sounds (ADR-0440): the notes playback plays.
    const QString sounds = folder.filePath(QStringLiteral("band-sounds.mid"));
    const Finished soundsDone = exported(score, [&] {
        score.exportMidi(QUrl::fromLocalFile(sounds), false, true);
        score.setTempoFrom(0, 77);
    });
    REQUIRE(soundsDone.written == true);
    CHECK(read(sounds) ==
          QByteArray::fromStdString(ghostnote::io::exportMidiAsPlayed(
                                        asked, ghostnote::audio::Sequence(asked).performance())
                                        .data));
    score.undo();

    // And a channel a string (ADR-0443): with the pitch events of the sequence.
    const QString soundsStrings = folder.filePath(QStringLiteral("band-sounds-strings.mid"));
    const Finished soundsStringsDone = exported(score, [&] {
        score.exportMidi(QUrl::fromLocalFile(soundsStrings), true, true);
        score.setTempoFrom(0, 77);
    });
    REQUIRE(soundsStringsDone.written == true);
    const ghostnote::audio::Sequence pitched(asked, {.keepPitch = true});
    CHECK(read(soundsStrings) ==
          QByteArray::fromStdString(ghostnote::io::exportMidiAsPlayed(asked, pitched.performance(),
                                                                      pitched.performedPitch(),
                                                                      {.stringChannels = true})
                                        .data));
    CHECK(read(soundsStrings) != read(sounds));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(*score.song() == asked);
}

TEST_CASE("exporting: MIDI as it sounds writes the keyswitches of the instruments the window "
          "plays the song through") {
    // ADR-0445: the guitars' library, chosen for the window's audio controller,
    // is read on the worker, without its samples, for the keyswitches of the
    // techniques the song has.
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString library = folder.filePath(QStringLiteral("techniques.sfz"));
    {
        QFile file(library);
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("<global> sw_lokey=24 sw_hikey=30 sw_default=24 lokey=40 hikey=88\n"
                   "<group> sw_last=24 sw_label=Sustain\n<region> sample=*sine\n"
                   "<group> sw_last=25 sw_label=Palm Mute\n<region> sample=*sine\n"
                   "<group> sw_last=26 sw_label=Dead Notes\n<region> sample=*sine\n"
                   "<group> sw_last=27 sw_label=Harmonics\n<region> sample=*sine\n");
    }
    // The window holds the document and its audio controller, as Main.qml does.
    QObject window;
    AudioController audio(&window);
    SongToEdit song("guitar-techniques.gp");
    ScoreDocument& score = song.score;
    score.setParent(&window);
    audio.setSfz(QStringLiteral("guitars"), library);
    REQUIRE(settle([&audio] { return !audio.guitarSfz().isEmpty(); }));
    const ghostnote::core::Song asked = *score.song();

    const std::vector<ghostnote::audio::SfzLayerSpec> layers{
        {.path = pathOf(library), .tracks = ghostnote::audio::SfzTracks::Guitars}};
    const auto libraries = ghostnote::audio::readSfzLibraries(layers);
    REQUIRE(libraries);
    const ghostnote::io::MidiOptions options{
        .techniques = ghostnote::audio::trackTechniques(asked, *libraries)};
    const std::vector<ghostnote::core::PerformedNote> performance =
        ghostnote::audio::Sequence(asked).performance();
    REQUIRE(std::ranges::any_of(performance, [&](const ghostnote::core::PerformedNote& note) {
        return note.touch() != ghostnote::core::Technique::Plain &&
               options.techniques[note.track].carries(note.touch());
    }));
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const QString keyed = folder.filePath(QStringLiteral("keyed.mid"));
    const Finished done =
        exported(score, [&] { score.exportMidi(QUrl::fromLocalFile(keyed), false, true); });
    REQUIRE(done.written == true);
    CHECK(read(keyed) == QByteArray::fromStdString(
                             ghostnote::io::exportMidiAsPlayed(asked, performance, options).data));
    // Not what a document with no library writes: the programs.
    CHECK(read(keyed) !=
          QByteArray::fromStdString(ghostnote::io::exportMidiAsPlayed(asked, performance).data));
    // The same with a channel a string.
    const QString strung = folder.filePath(QStringLiteral("keyed-strings.mid"));
    const Finished strungDone =
        exported(score, [&] { score.exportMidi(QUrl::fromLocalFile(strung), true, true); });
    REQUIRE(strungDone.written == true);
    const ghostnote::audio::Sequence pitched(asked, {.keepPitch = true});
    const ghostnote::io::MidiOptions strungOptions{.stringChannels = true,
                                                   .techniques = options.techniques};
    CHECK(read(strung) == QByteArray::fromStdString(ghostnote::io::exportMidiAsPlayed(
                                                        asked, pitched.performance(),
                                                        pitched.performedPitch(), strungOptions)
                                                        .data));
}

TEST_CASE("exporting: the audio preview follows the draft without starting an export", "[app]") {
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    REQUIRE(settle([&] { return !score.busy() && score.duration() > 2.0; }));
    score.clearSelection();
    AudioController audio([] { return std::make_unique<PlaybackDevice>(); });
    audio.setDocument(&score);
    audio.setAudioFormat(QStringLiteral("wav16"));
    audio.setLoop(0.5, 1.5);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 800
            height: 720
            visible: true
            required property ScoreDocument document
            required property AudioController playback

            AudioExportDialog {
                document: win.document
                playback: win.playback
                parent: win.contentItem
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> window(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("playback"), QVariant::fromValue(&audio)}}));
    REQUIRE(window);
    auto* dialog = window->findChild<QObject*>(QStringLiteral("audioExportDialog"));
    REQUIRE(dialog);
    REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    auto* preview = dialog->findChild<QObject*>(QStringLiteral("audioExportPreview"));
    auto* format = dialog->findChild<QObject*>(QStringLiteral("audioFormatPicker"));
    auto* range = dialog->findChild<QObject*>(QStringLiteral("audioRangePicker"));
    REQUIRE(preview);
    REQUIRE(format);
    REQUIRE(range);
    CHECK(preview->property("title").toString().endsWith(QStringLiteral(".wav")));
    CHECK(preview->property("end").toDouble() == score.duration());
    REQUIRE(QMetaObject::invokeMethod(format, "activated", Q_ARG(int, 3)));
    CHECK(preview->property("title").toString().endsWith(QStringLiteral(".flac")));
    REQUIRE(QMetaObject::invokeMethod(range, "activated", Q_ARG(int, 1)));
    CHECK(preview->property("start").toDouble() == 0.5);
    CHECK(preview->property("end").toDouble() == 1.5);
    CHECK(preview->property("seconds").toInt() == 1);
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    CHECK(audio.audioFormat() == QStringLiteral("wav16"));
    CHECK_FALSE(score.audioExporting());
}

TEST_CASE("exporting: audio is the song as written, through the mixer, rendered on the worker") {
    // ADR-0210: rendered a second at a time on the export queue's worker and
    // written as it is made. The song plays at its own tempo, without the
    // metronome: the practice speed is for practising. The tracks sound as
    // the mixer has them, the mix being the song's.
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    score.setSpeed(50);
    score.setMetronome(true);
    const ghostnote::core::Song asked = *score.song();
    CHECK_FALSE(score.audioExporting());

    // ".wav" is added.
    const Finished done = exported(score, [&] {
        score.exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("song"))));
        CHECK(score.audioExporting());
        CHECK(score.audioExportName() == QStringLiteral("song.wav"));
        // Edits go on meanwhile, and are not in the file.
        score.setSongTitle(QStringLiteral("Edited while rendered"));
    });
    CHECK(done.told == QStringList{QStringLiteral("report"), QStringLiteral("finished")});
    REQUIRE(done.written == true);
    const QString wav = folder.filePath(QStringLiteral("song.wav"));
    CHECK(done.file == QUrl::fromLocalFile(wav));
    CHECK(contents(wav) == renderedWav(asked, folder.filePath(QStringLiteral("expected.wav"))));
    CHECK_FALSE(score.audioExporting());
    CHECK(score.audioExportProgress() == 0.0);
    // Nothing else is left beside it.
    CHECK(filesIn(folder) ==
          QStringList{QStringLiteral("expected.wav"), QStringLiteral("song.wav")});
    score.undo();
    CHECK(song.unchanged());
}

TEST_CASE("exporting: audio is written in the format its name says") {
    // ADR-0251: FLAC holds the very samples the WAV file holds; MP3 and Ogg
    // Vorbis as many frames, in far fewer bytes.
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    const auto exportAs = [&](const QString& name) {
        const QString path = folder.filePath(name);
        const Finished done =
            exported(score, [&] { score.exportAudio(QUrl::fromLocalFile(path)); });
        CHECK(done.told == QStringList{QStringLiteral("report"), QStringLiteral("finished")});
        REQUIRE(done.written == true);
        CHECK(done.file == QUrl::fromLocalFile(path));
        auto decoded = ghostnote::audio::readRecording(pathOf(path));
        REQUIRE(decoded);
        CHECK(decoded->format.sampleRate == 48000);
        CHECK(decoded->format.channels == 2);
        return std::pair{std::move(*decoded), QFileInfo(path).size()};
    };
    const auto [wav, wavBytes] = exportAs(QStringLiteral("song.wav"));
    const auto [flac, flacBytes] = exportAs(QStringLiteral("song.FLAC"));
    CHECK(flac.samples == wav.samples);
    CHECK(flacBytes < wavBytes);
    for (const QString& name : {QStringLiteral("song.mp3"), QStringLiteral("song.ogg")}) {
        INFO(name.toStdString());
        const auto [lossy, bytes] = exportAs(name);
        CHECK(lossy.frames() == wav.frames());
        CHECK(bytes < wavBytes / 4);
    }
    // Nothing else is left beside them.
    CHECK(filesIn(folder) == QStringList{QStringLiteral("song.FLAC"), QStringLiteral("song.mp3"),
                                         QStringLiteral("song.ogg"), QStringLiteral("song.wav")});
}

TEST_CASE("exporting: audio in depth: measures, a file a track, without the master, normalised") {
    // ADR-0252: only the measures chosen, as they first play; a file for each
    // track heard, named after the mix's; the tracks summed without the
    // master's limiter; the mix brought to a peak, each stem taking its gain,
    // so that the stems still add up to it.
    namespace audio = ghostnote::audio;
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    const ghostnote::core::Song asked = *score.song();
    const audio::Sequence sequence(asked);
    const auto passage = sequence.passage(1, 1);
    REQUIRE(passage);
    const audio::ExportRequest choice{
        .format = "flac24",
        .range = audio::WrittenMeasures{1, 1},
        .stems = true,
        .master = false,
        .normalisation = {.kind = audio::Normalisation::Kind::Peak, .target = -3.0}};
    Reports reports(score);
    const QString mix = folder.filePath(QStringLiteral("band.flac"));
    // The format's extension is added.
    const Finished done = exported(score, [&] {
        score.exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("band"))), choice);
        CHECK(score.audioExportName() == QStringLiteral("band.flac"));
    });
    CHECK(done.told == QStringList{QStringLiteral("report"), QStringLiteral("finished")});
    REQUIRE(done.written == true);
    CHECK(done.file == QUrl::fromLocalFile(mix));

    QStringList stems;
    for (std::size_t t = 0; t < asked.trackCount(); ++t) {
        if (asked.audible(t)) {
            stems.append(QString::fromStdU16String(
                audio::stemPath(pathOf(mix), t + 1, asked.track(t).name()).filename().u16string()));
        }
    }
    REQUIRE(stems.size() > 1);
    QStringList sorted = stems;
    sorted.sort();
    CHECK(filesIn(folder) == sorted);
    // The report names each file, then the gain and the peak of the mix the
    // stems add up to: the target, not the first stem's.
    CHECK(reports.count == 1);
    CHECK(reports.last.mid(0, stems.size()) == stems);
    REQUIRE(reports.last.size() == stems.size() + 1);
    CHECK(reports.last.back().endsWith(
        QStringLiteral("the peak at %1 dBFS.").arg(QLocale().toString(-3.0, 'f', 1))));

    audio::OfflineRenderer renderer(asked, sequence, {.sampleRate = 48000.0, .range = passage});
    std::vector<double> sum;
    bool finer = false;
    for (const QString& stem : stems) {
        INFO(stem.toStdString());
        auto decoded = audio::readRecording(pathOf(folder.filePath(stem)));
        REQUIRE(decoded);
        CHECK(decoded->format.sampleRate == 48000);
        CHECK(static_cast<std::int64_t>(decoded->frames()) == renderer.length());
        sum.resize(decoded->samples.size());
        for (std::size_t i = 0; i < sum.size(); ++i) {
            const float sample = decoded->samples[i];
            sum[i] += static_cast<double>(sample);
            // 24 bits: samples between the steps of 16.
            finer = finer || std::abs((sample * 32768.0F) - std::round(sample * 32768.0F)) > 0.01F;
        }
    }
    CHECK(finer);
    double peak = 0.0;
    for (const double sample : sum) {
        peak = std::max(peak, std::abs(sample));
    }
    CHECK(std::abs(peak - std::pow(10.0, -3.0 / 20.0)) < 1e-4);
    CHECK(song.unchanged());
}

TEST_CASE("exporting: audio shows how far it got and stops when asked, leaving no file") {
    // renderInto() asks after each block whether to go on: the stop is heard
    // a block later, and the file, written under another name, is removed.
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    // Long enough to be stopped half-way: an hour and more.
    score.setMeasureCount(2000);
    const QUrl file = QUrl::fromLocalFile(folder.filePath(QStringLiteral("long.wav")));

    std::vector<double> progress;
    const auto onProgress = QObject::connect(&score, &ScoreDocument::audioExportChanged, [&] {
        if (score.audioExporting() && score.audioExportProgress() > 0.0) {
            progress.push_back(score.audioExportProgress());
            score.stopAudioExport();
        }
    });
    const Finished stopped = exported(score, [&] { score.exportAudio(file); });
    QObject::disconnect(onProgress);
    CHECK(stopped.told == QStringList{QStringLiteral("notice"), QStringLiteral("finished")});
    CHECK(stopped.written == false);
    CHECK(stopped.file == file);
    REQUIRE_FALSE(progress.empty());
    CHECK(progress.front() > 0.0);
    CHECK(progress.back() < 1.0);
    CHECK(std::ranges::is_sorted(progress));
    CHECK_FALSE(score.audioExporting());
    CHECK(score.audioExportProgress() == 0.0);
    CHECK(filesIn(folder).isEmpty());

    // Stopped before the worker even started on it.
    const Finished early = exported(score, [&] {
        score.exportAudio(file);
        score.stopAudioExport();
    });
    CHECK(early.told == QStringList{QStringLiteral("notice"), QStringLiteral("finished")});
    CHECK(early.written == false);
    CHECK(filesIn(folder).isEmpty());

    // One at a time: another asked for while one renders is refused.
    QStringList refused;
    const auto onFailed = QObject::connect(&score, &ScoreDocument::editFailed,
                                           [&refused](const QString& why) { refused.append(why); });
    const Finished second = exported(score, [&] {
        score.exportAudio(file);
        score.exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("other.wav"))));
        score.stopAudioExport();
    });
    QObject::disconnect(onFailed);
    // The refusal comes first, from the call itself; then the one stopped.
    CHECK(second.told.startsWith(QStringLiteral("failed")));
    CHECK(refused.size() == 1);
    REQUIRE(settle([&score] { return !score.audioExporting(); }));
    CHECK(filesIn(folder).isEmpty());
}

TEST_CASE("exporting: an export that cannot be written says why, then that it finished") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    // A folder that does not exist.
    const QUrl missing = QUrl::fromLocalFile(folder.filePath(QStringLiteral("missing/song")));
    const QUrl missingMxl =
        QUrl::fromLocalFile(folder.filePath(QStringLiteral("missing/song.mxl")));
    const auto failsThenFinishes = [&score](const std::function<void()>& start) {
        const Finished done = exported(score, start);
        CHECK(done.told == QStringList{QStringLiteral("failed"), QStringLiteral("finished")});
        CHECK(done.written == false);
    };
    failsThenFinishes([&] { score.exportMusicXml(missingMxl); });
    failsThenFinishes([&] { score.exportMusicXml(missing); });
    failsThenFinishes([&] { score.exportMidi(missing); });
    failsThenFinishes([&] { score.exportPdf(missing); });
    failsThenFinishes([&] { score.exportAudio(missing); });
    CHECK_FALSE(score.audioExporting());
    CHECK(QDir(folder.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
    CHECK(song.unchanged());
}

TEST_CASE("exporting: without a song, an export says so once the call has returned") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    ScoreDocument score;
    REQUIRE(score.song() == nullptr);
    const QUrl file = QUrl::fromLocalFile(folder.filePath(QStringLiteral("nothing")));
    const auto failsThenFinishes = [&score](const std::function<void()>& start) {
        const Finished done = exported(score, start);
        CHECK(done.told == QStringList{QStringLiteral("failed"), QStringLiteral("finished")});
        CHECK(done.written == false);
    };
    failsThenFinishes([&] { score.exportMusicXml(file); });
    failsThenFinishes([&] { score.exportMidi(file); });
    failsThenFinishes([&] { score.exportPdf(file); });
    failsThenFinishes([&] { score.exportAudio(file); });
    CHECK(QDir(folder.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
}

TEST_CASE("exporting: each export and Save as suggest the song's file with their extension") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    // Beside the song's file, named after it; a song without a file is named
    // after its title, without what no file name may hold, in the documents.
    QDir folder;
    QString name;
    if (score.source().isLocalFile()) {
        const QFileInfo file(score.source().toLocalFile());
        folder = file.dir();
        name = file.completeBaseName();
    } else {
        score.setSongTitle(QStringLiteral("Riff: take 2"));
        folder.setPath(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        name = QStringLiteral("Riff- take 2");
    }

    for (const QString& extension : {QStringLiteral("ghost"), QStringLiteral("pdf"),
                                     QStringLiteral("musicxml"), QStringLiteral("mid")}) {
        INFO(extension.toStdString());
        const QFileInfo suggested(score.exportFile(extension).toLocalFile());
        CHECK(suggested.dir().path().toStdString() == folder.path().toStdString());
        CHECK(suggested.fileName().toStdString() ==
              (name + QLatin1Char('.') + extension).toStdString());
    }
}
