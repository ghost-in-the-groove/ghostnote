// SPDX-License-Identifier: AGPL-3.0-or-later
// The names of the strokes and groups of core's table (ADR-0470) each have a
// finished Spanish translation: a stroke added to the table fails here until
// the window can say it. The player never sees the English name of a stroke.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>

#include <QFile>
#include <QHash>
#include <QString>
#include <QXmlStreamReader>
#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

namespace core = ghostnote::core;

// The finished translations of the Spanish file, by source text.
QHash<QString, QString> finishedSpanish() {
    QHash<QString, QString> found;
    QFile file(QStringLiteral(GHOSTNOTE_APP_SPANISH_TS));
    REQUIRE(file.open(QIODevice::ReadOnly));
    QXmlStreamReader xml(&file);
    QString source;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }
        if (xml.name() == u"source") {
            source = xml.readElementText(QXmlStreamReader::SkipChildElements);
        } else if (xml.name() == u"translation" &&
                   xml.attributes().value(QStringLiteral("type")) != u"unfinished") {
            const QString words = xml.readElementText(QXmlStreamReader::SkipChildElements);
            if (!words.isEmpty()) {
                found.insert(source, words);
            }
        }
    }
    REQUIRE_FALSE(xml.hasError());
    REQUIRE(found.size() > 100);
    return found;
}

} // namespace

TEST_CASE("Percussion names: every stroke and group of core's table has a Spanish name",
          "[app][percussion]") {
    const QHash<QString, QString> es = finishedSpanish();
    int strokes = 0;
    for (int id = 0; id < 128; ++id) {
        if (!core::drumKnown(id)) {
            continue;
        }
        ++strokes;
        const QString name =
            QString::fromUtf8(core::drumSound(id).name.data(),
                              static_cast<qsizetype>(core::drumSound(id).name.size()));
        CAPTURE(id, name.toStdString());
        CHECK(es.contains(name));
    }
    CHECK(strokes == 95);
    for (std::size_t g = 0; g < core::kDrumGroups; ++g) {
        const auto words = core::drumGroupName(static_cast<core::DrumGroup>(g));
        const QString name = QString::fromUtf8(words.data(), static_cast<qsizetype>(words.size()));
        CAPTURE(name.toStdString());
        CHECK(es.contains(name));
    }
    CHECK(es.contains(QStringLiteral("Unmapped")));
}

TEST_CASE("Percussion names: a kit piece is named as its stroke, which is translated",
          "[app][percussion]") {
    const QHash<QString, QString> es = finishedSpanish();
    for (const core::DrumPiece& piece : core::drumPieces()) {
        const QString name =
            QString::fromUtf8(piece.name.data(), static_cast<qsizetype>(piece.name.size()));
        CAPTURE(piece.key, name.toStdString());
        CHECK(piece.name == core::drumSound(piece.key).name);
        CHECK(es.contains(name));
    }
}
