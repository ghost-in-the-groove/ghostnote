// SPDX-License-Identifier: AGPL-3.0-or-later
// The reasons the rig's board refuses an edit are core's codes, put into words
// by the app: every code has a sentence of its own, and every sentence has a
// finished Spanish translation (the English text of a refusal is never shown
// to a player who reads Spanish).
#include <ghostnote/core/refusal.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/io/result.hpp>

#include "failure_text.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include <QFile>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QXmlStreamReader>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <stdexcept>

namespace {

namespace app = ghostnote::app;
namespace core = ghostnote::core;
namespace io = ghostnote::io;

// The finished translations of the Spanish file, by source text.
QHash<QString, QString> spanish() {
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
    INFO(xml.errorString().toStdString());
    REQUIRE_FALSE(xml.hasError());
    REQUIRE(found.size() > 100);
    return found;
}

} // namespace

TEST_CASE("app.rig_refusals: every refusal of the rig has a sentence and a Spanish one",
          "[app][rig][board]") {
    const QHash<QString, QString> es = spanish();
    std::set<QString> seen;
    for (std::uint8_t code = 0; code <= static_cast<std::uint8_t>(core::kLastRigRefusal); ++code) {
        const QString english = app::RigEditor::refusalText(static_cast<core::RigRefusal>(code));
        CAPTURE(code, english.toStdString());
        REQUIRE_FALSE(english.isEmpty());
        // Distinct codes read distinctly, so none falls through to another's words.
        CHECK(seen.insert(english).second);
        // The source text of the translation holds the figures as %1 (blocks first:
        // 24 holds a 4).
        QString source = english;
        source.replace(QString::number(core::kMaxRigBlocks), QStringLiteral("%1"));
        source.replace(QString::number(core::kMaxRigPaths), QStringLiteral("%1"));
        CHECK(es.contains(source));
        if (es.contains(source)) {
            CHECK(es.value(source) != source);
        }
    }
}

TEST_CASE("app.rig_refusals: an exception reads by its type, or in core's words with none",
          "[app][rig][board]") {
    const core::RigRefused coded(core::RigRefusal::Loop, "a cable would be a loop");
    CHECK(app::failureText(coded) == app::RigEditor::refusalText(core::RigRefusal::Loop));
    const core::Refused refused(core::Refusal::OutOfRange, "measure 1: G9 would leave the range");
    CHECK(app::failureText(refused) == app::ScoreDocument::refusalText(core::Refusal::OutOfRange));
    const QString untyped = app::failureText(std::invalid_argument("the rig is odd"));
    CHECK(untyped.contains(QStringLiteral("(the rig is odd)")));
    for (const QString& said : {app::failureText(std::length_error("Song: too many measures")),
                                app::failureText(std::runtime_error("cannot write x")),
                                app::failureText(io::FormatError{
                                    "unsupported file type", io::FormatProblem::UnknownType})}) {
        CHECK_FALSE(said.isEmpty());
        CHECK_FALSE(said.contains(QStringLiteral("too many measures")));
        CHECK_FALSE(said.contains(QStringLiteral("cannot write")));
        CHECK_FALSE(said.contains(QStringLiteral("unsupported")));
    }
}
