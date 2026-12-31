// SPDX-License-Identifier: AGPL-3.0-or-later
// The SoundFont that comes with Ghostnote's packages and the one the app starts
// with (ADR-0069), and the guitar SFZ instrument that comes with them
// (ADR-0072).
#include "included_sound.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <optional>

namespace {

using ghostnote::app::includedCaptures;
using ghostnote::app::includedGuitarSfz;
using ghostnote::app::includedSoundFont;
using ghostnote::app::startingSoundFont;

// An empty file at `path`, with its folders.
QString touch(const QString& path) {
    REQUIRE(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

} // namespace

TEST_CASE("the included SoundFont sits in share/ghostnote/soundfonts next to bin",
          "[app][soundfont]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString bin = root.filePath(QStringLiteral("bin"));
    REQUIRE(QDir().mkpath(bin));
    CHECK(includedSoundFont(bin).isEmpty());

    touch(root.filePath(QStringLiteral("share/ghostnote/soundfonts/README.md")));
    CHECK(includedSoundFont(bin).isEmpty()); // only SF2 and SF3 files count

    const QString font =
        touch(root.filePath(QStringLiteral("share/ghostnote/soundfonts/General.sf3")));
    touch(root.filePath(QStringLiteral("share/ghostnote/soundfonts/Other.sf2")));
    CHECK(includedSoundFont(bin) == font); // the first by name
}

TEST_CASE("the included SoundFont sits in Resources/soundfonts in the macOS bundle",
          "[app][soundfont]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString macos = root.filePath(QStringLiteral("ghostnote.app/Contents/MacOS"));
    REQUIRE(QDir().mkpath(macos));
    const QString font = touch(
        root.filePath(QStringLiteral("ghostnote.app/Contents/Resources/soundfonts/General.SF3")));
    CHECK(includedSoundFont(macos) == font);
}

TEST_CASE("the app starts with the saved SoundFont, or else the included one", "[app][soundfont]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString included = touch(root.filePath(QStringLiteral("included.sf3")));
    const QString chosen = touch(root.filePath(QStringLiteral("chosen.sf2")));

    CHECK(startingSoundFont(std::nullopt, included) == included); // never chosen
    CHECK(startingSoundFont(std::nullopt, QString()).isEmpty());  // a build without one
    CHECK(startingSoundFont(chosen, included) == chosen);
    CHECK(startingSoundFont(QString(), included).isEmpty()); // the built-in synthesizer
    // A chosen file since moved or removed: the included one.
    CHECK(startingSoundFont(root.filePath(QStringLiteral("gone.sf2")), included) == included);
}

TEST_CASE("the included captures sit beside the program, or beside a bundle being built",
          "[app][captures]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QDir dir(root.path());
    REQUIRE(dir.mkpath(QStringLiteral("bin/ghostnote.app/Contents/MacOS")));
    const QString macos = root.filePath(QStringLiteral("bin/ghostnote.app/Contents/MacOS"));
    CHECK(includedCaptures(macos).isEmpty());
    REQUIRE(dir.mkpath(QStringLiteral("bin/captures")));
    const QString captures = QDir::cleanPath(root.filePath(QStringLiteral("bin/captures")));
    CHECK(includedCaptures(root.filePath(QStringLiteral("bin"))) == captures);
    CHECK(includedCaptures(macos) == captures);
}

TEST_CASE("the included guitar sits in a folder of its own under share/ghostnote/sfz",
          "[app][sfz]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString bin = root.filePath(QStringLiteral("bin"));
    REQUIRE(QDir().mkpath(bin));
    CHECK(includedGuitarSfz(bin).isEmpty());

    // Only SFZ files count, in the instrument's folder with its samples.
    touch(root.filePath(QStringLiteral("share/ghostnote/sfz/clean/LICENSE.txt")));
    touch(root.filePath(QStringLiteral("share/ghostnote/sfz/clean/samples/E2.flac")));
    CHECK(includedGuitarSfz(bin).isEmpty());

    const QString guitar =
        touch(root.filePath(QStringLiteral("share/ghostnote/sfz/clean/Clean Guitar.sfz")));
    touch(root.filePath(QStringLiteral("share/ghostnote/sfz/other/Other.sfz")));
    CHECK(includedGuitarSfz(bin) == guitar); // the first folder by name
}

TEST_CASE("the included guitar sits in Resources/sfz in the macOS bundle", "[app][sfz]") {
    const QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString macos = root.filePath(QStringLiteral("ghostnote.app/Contents/MacOS"));
    REQUIRE(QDir().mkpath(macos));
    const QString guitar = touch(
        root.filePath(QStringLiteral("ghostnote.app/Contents/Resources/sfz/clean/Clean.SFZ")));
    CHECK(includedGuitarSfz(macos) == guitar);
}
