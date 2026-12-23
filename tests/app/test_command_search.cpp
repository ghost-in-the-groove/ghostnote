// SPDX-License-Identifier: AGPL-3.0-or-later
// Finding a command of the window by what is typed (ADR-0135): which commands
// a few letters find, in which order, and which letters of a name they lit.
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <command_search.hpp>

#include <vector>

using ghostnote::app::CommandSearch;
using ghostnote::app::PaletteCommand;
using ghostnote::app::PaletteMatch;
using ghostnote::app::searchCommands;

namespace {

// A few commands of the window and of the caret, as the palette lists them.
std::vector<PaletteCommand> commands() {
    return {
        {.id = "file.open", .name = "Open…", .group = "File", .words = {}, .enabled = true},
        {.id = "file.save", .name = "Save", .group = "File", .words = {}, .enabled = true},
        {.id = "edit.paste", .name = "Paste over", .group = "Edit", .words = {}, .enabled = true},
        {.id = "fx.palm",
         .name = "Palm mute",
         .group = "Note effects",
         .words = "P.M.",
         .enabled = true},
        {.id = "fx.harmonic",
         .name = "Natural harmonic",
         .group = "Note effects",
         .words = "N.H.",
         .enabled = true},
        {.id = "bend.bend", .name = "Bend", .group = "Bend", .words = {}, .enabled = true},
        {.id = "bend.release",
         .name = "Bend and release",
         .group = "Bend",
         .words = {},
         .enabled = true},
        {.id = "beat.tremolo",
         .name = "Tremolo picking in eighths",
         .group = "Beat",
         .words = {},
         .enabled = true},
        {.id = "ornament.trill",
         .name = "Trill",
         .group = "Vibrato, accent and ornaments",
         .words = "tr",
         .enabled = true},
        {.id = "edit.measure",
         .name = "Insert a measure",
         .group = "Edit",
         .words = {},
         .enabled = false},
        {.id = "harmonic.es",
         .name = "Armónico artificial",
         .group = "Armónico",
         .words = "A.H.",
         .enabled = true},
        {.id = "ottava.up",
         .name = "Octave line up",
         .group = "Phrasing and lines",
         .words = "8va 15ma",
         .enabled = true},
    };
}

// The ids of what `text` finds, best first.
QStringList found(const QString& text, const QStringList& recent = {}) {
    const std::vector<PaletteCommand> list = commands();
    QStringList ids;
    for (const PaletteMatch& match : searchCommands(text, list, recent)) {
        ids.append(list.at(static_cast<std::size_t>(match.command)).id);
    }
    return ids;
}

// The letters of the first command found that what was typed matched.
QString lit(const QString& text) {
    const std::vector<PaletteCommand> list = commands();
    const QList<PaletteMatch> matches = searchCommands(text, list, {});
    REQUIRE_FALSE(matches.isEmpty());
    const QString& name = list.at(static_cast<std::size_t>(matches.front().command)).name;
    QString letters;
    for (const qsizetype at : matches.front().marks) {
        letters.append(name.at(at));
    }
    return letters;
}

} // namespace

TEST_CASE("Command search: a word's start finds a command, the name before its group",
          "[app][palette]") {
    CHECK(found("palm") == QStringList{"fx.palm"});
    CHECK(found("Sav") == QStringList{"file.save"});
    // "bend" names two commands and is the group of both; the one called
    // just that comes first.
    CHECK(found("bend").mid(0, 2) == QStringList{"bend.bend", "bend.release"});
}

TEST_CASE("Command search: every word typed must be found, in any order", "[app][palette]") {
    CHECK(found("bend rel") == QStringList{"bend.release"});
    CHECK(found("release bend") == QStringList{"bend.release"});
    CHECK(found("bend tremolo").isEmpty());
}

TEST_CASE("Command search: the initials of a name find it", "[app][palette]") {
    CHECK(found("pm").front() == "fx.palm");
    CHECK(found("nh").front() == "fx.harmonic");
    CHECK(lit("pm") == "Pm");
}

TEST_CASE("Command search: the signs the score writes find what writes them", "[app][palette]") {
    CHECK(found("P.M.").front() == "fx.palm");
    CHECK(found("8va") == QStringList{"ottava.up"});
    CHECK(found("tr").front() == "ornament.trill");
}

TEST_CASE("Command search: accents and capitals do not matter", "[app][palette]") {
    CHECK(found("armonico art") == QStringList{"harmonic.es"});
    CHECK(found("ARMÓNICO").front() == "harmonic.es");
    CHECK(lit("armonico") == "Armónico");
}

TEST_CASE("Command search: letters in order find a name, after closer matches", "[app][palette]") {
    // t-r-m in "Tremolo": no word starts with "trm".
    CHECK(found("trm").front() == "beat.tremolo");
    CHECK(lit("trm") == "Trm");
    CHECK(found("zzz").isEmpty());
}

TEST_CASE("Command search: what cannot run comes after what can", "[app][palette]") {
    // "Insert a measure" starts with what was typed, the tremolo only has
    // its letters in order; but the measure cannot be inserted: found, last.
    const QStringList ids = found("ins");
    CHECK(ids.size() > 1);
    REQUIRE(ids.contains("edit.measure"));
    CHECK(ids.back() == "edit.measure");
    CHECK(found("a").back() == "edit.measure");
}

TEST_CASE("Command search: the commands used last come first among equals", "[app][palette]") {
    // "p" starts Palm mute and Paste over alike: the one used last wins.
    CHECK(found("p", {"edit.paste"}).front() == "edit.paste");
    CHECK(found("p", {"fx.palm"}).front() == "fx.palm");
    // A better match still beats a recent one.
    CHECK(found("palm", {"edit.paste"}).front() == "fx.palm");
}

TEST_CASE("Command search: with nothing typed, the recent commands, then all in order",
          "[app][palette]") {
    const QStringList ids = found("", {"bend.release", "file.save", "gone.command"});
    REQUIRE(ids.size() == static_cast<qsizetype>(commands().size()));
    CHECK(ids.mid(0, 2) == QStringList{"bend.release", "file.save"});
    CHECK(ids.at(2) == "file.open");
    // What cannot run is listed last.
    CHECK(ids.back() == "edit.measure");

    const std::vector<PaletteCommand> list = commands();
    const QList<PaletteMatch> matches = searchCommands("  ", list, {"file.save"});
    CHECK(matches.front().recent);
    CHECK_FALSE(matches.at(1).recent);
}

TEST_CASE("Command search: the palette's object lists, marks and remembers", "[app][palette]") {
    CommandSearch search;
    search.setCommands(QVariantList{
        QVariantMap{
            {"id", "file.save"}, {"name", "Save <now>"}, {"group", "File"}, {"keys", "Ctrl+S"}},
        QVariantMap{{"id", "fx.palm"},
                    {"name", "Palm mute"},
                    {"group", "Note effects"},
                    {"words", "P.M."},
                    {"enabled", false},
                    {"chosen", true}},
    });
    search.find("sav");
    REQUIRE(search.count() == 1);
    CHECK(search.found() == 1);
    CHECK(search.commandAt(0) == 0);
    const QModelIndex first = search.index(0);
    // The name as rich text, what was typed in bold, the rest escaped.
    CHECK(search.data(first, CommandSearch::MarkedRole).toString() == "<b>Sav</b>e &lt;now&gt;");
    // As written, for what tells a cut name whole.
    CHECK(search.data(first, CommandSearch::NameRole).toString() == "Save <now>");
    CHECK(search.data(first, CommandSearch::GroupRole).toString() == "File");
    CHECK(search.data(first, CommandSearch::KeysRole).toString() == "Ctrl+S");
    CHECK(search.data(first, CommandSearch::RunsRole).toBool());
    CHECK_FALSE(search.data(first, CommandSearch::ChosenRole).toBool());
    CHECK(search.data(first, CommandSearch::HeadingRole).toString().isEmpty());

    search.find("palm");
    REQUIRE(search.count() == 1);
    CHECK_FALSE(search.data(search.index(0), CommandSearch::RunsRole).toBool());
    CHECK(search.data(search.index(0), CommandSearch::ChosenRole).toBool());

    search.used("fx.palm");
    search.used("file.save");
    search.used("fx.palm");
    CHECK(search.recent() == QStringList{"fx.palm", "file.save"});
    for (int i = 0; i < 20; ++i) {
        search.used(QStringLiteral("other.%1").arg(i));
    }
    CHECK(search.recent().size() == CommandSearch::kRecentLimit);
    CHECK(search.recent().front() == "other.19");
}

TEST_CASE("Command search: with nothing typed, the rows are headed; a lead comes first",
          "[app][palette]") {
    CommandSearch search;
    search.setRecentHeading("Used last");
    search.setOtherHeading("All commands");
    QVariantList list;
    for (const PaletteCommand& command : commands()) {
        list.append(QVariantMap{{"id", command.id},
                                {"name", command.name},
                                {"group", command.group},
                                {"words", command.words},
                                {"enabled", command.enabled}});
    }
    search.setCommands(list);
    search.used("bend.release");
    search.find("  ");
    // A heading, the recent command, a heading, then every other command.
    REQUIRE(search.count() == static_cast<int>(commands().size()) + 2);
    CHECK(search.found() == static_cast<int>(commands().size()));
    CHECK(search.data(search.index(0), CommandSearch::HeadingRole).toString() == "Used last");
    CHECK(search.commandAt(0) == CommandSearch::NoCommand);
    CHECK(search.data(search.index(1), CommandSearch::MarkedRole).toString() == "Bend and release");
    CHECK(search.data(search.index(2), CommandSearch::HeadingRole).toString() == "All commands");
    CHECK(search.commandAt(3) == 0);
    CHECK(search.commandAt(search.count()) == CommandSearch::NoCommand);

    // What was typed names a measure: that command leads, its name escaped.
    search.find("12", QVariantMap{{"name", "Measure <12>"}, {"group", "Go to"}});
    REQUIRE(search.count() >= 1);
    CHECK(search.commandAt(0) == CommandSearch::Lead);
    CHECK(search.data(search.index(0), CommandSearch::MarkedRole).toString() ==
          "Measure &lt;12&gt;");
    CHECK(search.data(search.index(0), CommandSearch::RunsRole).toBool());
    CHECK(search.found() == search.count());
}

TEST_CASE("Command search: an unmatched sentence can lead to chat without hiding a command",
          "[app][palette]") {
    CommandSearch search;
    search.setCommands({QVariantMap{{"id", "chat.history"}, {"name", "Chat history"}}});
    const QVariantMap ask{{"name", "Ask in the chat"}, {"group", "Chat"}, {"onlyIfEmpty", true}};
    search.find("chat history", ask);
    REQUIRE(search.found() == 1);
    CHECK(search.commandAt(0) == 0);
    search.find("chat history of this measure", ask);
    REQUIRE(search.found() == 1);
    CHECK(search.commandAt(0) == CommandSearch::Lead);
    CHECK(search.data(search.index(0), CommandSearch::MarkedRole).toString() == "Ask in the chat");
    search.find("chat history", ask);
    REQUIRE(search.found() == 1);
    CHECK(search.commandAt(0) == 0);
}

TEST_CASE("Command search: a new text changes the rows in place", "[app][palette]") {
    CommandSearch search;
    QVariantList list;
    for (const PaletteCommand& command : commands()) {
        list.append(
            QVariantMap{{"id", command.id}, {"name", command.name}, {"group", command.group}});
    }
    search.setCommands(list);
    int inserted = 0;
    int removed = 0;
    int resets = 0;
    int changed = 0;
    QObject::connect(&search, &CommandSearch::rowsInserted,
                     [&](const QModelIndex&, int from, int to) { inserted += to - from + 1; });
    QObject::connect(&search, &CommandSearch::rowsRemoved,
                     [&](const QModelIndex&, int from, int to) { removed += to - from + 1; });
    QObject::connect(&search, &CommandSearch::modelReset, [&] { ++resets; });
    QObject::connect(&search, &CommandSearch::dataChanged,
                     [&](const QModelIndex& from, const QModelIndex& to) {
                         changed += to.row() - from.row() + 1;
                     });

    search.find("b");
    const int many = search.count();
    REQUIRE(many > 2);
    CHECK(inserted == many);
    search.find("be");
    search.find("bend r");
    // The rows both lists have change; only those beyond are taken away.
    CHECK(search.count() == 1);
    CHECK(removed == many - 1);
    CHECK(changed >= 1);
    CHECK(resets == 0);
}

TEST_CASE("Command search: a growing text finds what a search from scratch finds",
          "[app][palette]") {
    const std::vector<PaletteCommand> list = commands();
    CommandSearch search;
    QVariantList given;
    for (const PaletteCommand& command : list) {
        given.append(QVariantMap{{"id", command.id},
                                 {"name", command.name},
                                 {"group", command.group},
                                 {"words", command.words},
                                 {"enabled", command.enabled}});
    }
    search.setCommands(given);
    search.used("fx.palm");
    const QStringList recent = search.recent();

    // What the rows list, as ids, and their names as rich text.
    const auto shown = [&search, &list] {
        QStringList rows;
        for (int row = 0; row < search.count(); ++row) {
            const int command = search.commandAt(row);
            if (command >= 0) {
                rows.append(list.at(static_cast<std::size_t>(command)).id + " " +
                            search.data(search.index(row), CommandSearch::MarkedRole).toString());
            }
        }
        return rows;
    };
    const auto fresh = [&list, &recent](const QString& text) {
        QStringList rows;
        for (const PaletteMatch& match : searchCommands(text, list, recent)) {
            const PaletteCommand& command = list.at(static_cast<std::size_t>(match.command));
            rows.append(command.id + " " + ghostnote::app::markedName(command.name, match.marks));
        }
        return rows;
    };
    for (const QString& text :
         {QStringLiteral("palm mute"), QStringLiteral("bend rel"), QStringLiteral("Armónico art"),
          QStringLiteral("P.M. palm"), QStringLiteral("tremolo picking"), QStringLiteral("8va"),
          QStringLiteral("ins a"), QStringLiteral("trmlo")}) {
        // Typed a letter at a time, then taken back a letter at a time.
        for (qsizetype length = 1; length <= text.size(); ++length) {
            search.find(text.first(length));
            CHECK(shown() == fresh(text.first(length)));
        }
        for (qsizetype length = text.size() - 1; length >= 0; --length) {
            search.find(text.first(length));
            CHECK(shown() == fresh(text.first(length)));
        }
    }
}

TEST_CASE("Command search: the recent commands are kept only while remembering", "[app][palette]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath("settings.ini");
    {
        CommandSearch search;
        search.setSettingsFile(file);
        search.used("file.save"); // a check: nothing is written
        search.setRemember(true);
        CHECK(search.recent().isEmpty());
        search.used("fx.palm");
        search.used("bend.bend");
    }
    CommandSearch again;
    again.setSettingsFile(file);
    again.setRemember(true);
    CHECK(again.recent() == QStringList{"bend.bend", "fx.palm"});
}

TEST_CASE("Command search: typed values are read with core's limits", "[app][palette]") {
    const CommandSearch search;
    const auto typed = [&](const char* text) {
        return search.typed(QString::fromUtf8(text));
    };

    SECTION("a measure number") {
        for (const char* text : {"m12", " 12 ", "b 12", "C12"}) {
            const auto value = typed(text);
            CHECK(value.value("kind") == "measure");
            CHECK(value.value("number") == 12);
        }
        CHECK(typed("12345").isEmpty());
    }
    SECTION("a tempo, valid within core's range") {
        for (const char* text : {"120 bpm", "bpm 120", "tempo 120", "q=120"}) {
            const auto value = typed(text);
            CHECK(value.value("kind") == "tempo");
            CHECK(value.value("bpm") == 120);
            CHECK(value.value("valid") == true);
        }
        CHECK(typed("999 bpm").value("valid") == true);
        CHECK(typed("9 bpm").value("valid") == false);
        CHECK(typed("10 bpm").value("valid") == true);
        CHECK(typed("1000 bpm").isEmpty()); // four digits are not read as a tempo
        CHECK(typed("120 bpm").value("minBpm") == 10);
        CHECK(typed("120 bpm").value("maxBpm") == 999);
    }
    SECTION("a time signature, valid as core accepts it") {
        const auto three = typed("3/4");
        CHECK(three.value("kind") == "timeSignature");
        CHECK(three.value("numerator") == 3);
        CHECK(three.value("denominator") == 4);
        CHECK(three.value("valid") == true);
        CHECK(typed("5/64").value("valid") == true); // core accepts denominators up to 64
        CHECK(typed("5/128").value("valid") == false);
        CHECK(typed("33/4").value("valid") == false);
        CHECK(typed("3/6").value("valid") == false);
        CHECK(typed("0/4").value("valid") == false);
    }
    SECTION("anything else is not a value") {
        CHECK(typed("").isEmpty());
        CHECK(typed("palm").isEmpty());
    }
}
