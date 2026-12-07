// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's check for a newer Ghostnote (ADR-0192) against a web server on this
// machine that answers as GitHub's API does: no test goes online.
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <updates.hpp>

#include <functional>
#include <utility>

using ghostnote::app::Updates;
using ghostnote::update::Build;

namespace {

const Build kBuild{.version = "0.2.0",
                   .commit = "1111111111111111111111111111111111111111",
                   .commitTime = 1795166130};

const QByteArray kReleasesPath = "/repos/ghost-in-the-groove/ghostnote/releases";
const QByteArray kCommitsPath = "/repos/ghost-in-the-groove/ghostnote/commits";

const QByteArray kReleases = R"([
  {"tag_name": "v0.3.0", "draft": false, "prerelease": true,
   "html_url": "https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0",
   "published_at": "2026-12-01T10:00:00Z"}
])";

const QByteArray kCommits = R"([
  {"sha": "2222222222222222222222222222222222222222",
   "commit": {"message": "Keep the caret where it was after an undo\n\nIt jumped.",
              "committer": {"date": "2026-11-28T09:00:00Z"}}}
])";

// Runs the event loop until `done` holds, for at most ten seconds.
bool waitFor(const std::function<bool()>& done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

// A web server on this machine that answers each path with what it was
// given, as GitHub's API would, and 404 for the rest.
class FakeGitHub : public QObject {
public:
    struct Answer {
        int status = 200;
        QByteArray body{};
        QList<std::pair<QByteArray, QByteArray>> headers{};
    };

    FakeGitHub() {
        REQUIRE(server_.listen(QHostAddress::LocalHost));
        connect(&server_, &QTcpServer::newConnection, this, &FakeGitHub::accept);
    }

    [[nodiscard]] QString api() const {
        return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort());
    }

    void answer(const QByteArray& path, Answer answer) { answers_.insert(path, std::move(answer)); }

    /// The targets asked for (path and query), in order.
    QList<QByteArray> requests;
    /// The User-Agent header of the last request.
    QByteArray userAgent;

private:
    void accept() {
        while (QTcpSocket* socket = server_.nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    }

    void read(QTcpSocket* socket) {
        QByteArray& request = buffers_[socket];
        request += socket->readAll();
        const qsizetype end = request.indexOf("\r\n\r\n");
        if (end < 0) {
            return;
        }
        const QList<QByteArray> lines = request.left(end).split('\n');
        const QByteArray target = lines.front().trimmed().split(' ').value(1);
        requests.append(target);
        for (const QByteArray& line : lines) {
            if (line.toLower().startsWith("user-agent:")) {
                userAgent = line.mid(11).trimmed();
            }
        }
        const qsizetype query = target.indexOf('?');
        const QByteArray path = query < 0 ? target : target.left(query);
        const Answer answer =
            answers_.value(path, Answer{.status = 404, .body = R"({"message": "Not Found"})"});
        QByteArray response = "HTTP/1.1 " + QByteArray::number(answer.status) + " Answer\r\n" +
                              "Content-Type: application/json\r\nContent-Length: " +
                              QByteArray::number(answer.body.size()) + "\r\nConnection: close\r\n";
        for (const auto& [name, value] : answer.headers) {
            response += name + ": " + value + "\r\n";
        }
        response += "\r\n" + answer.body;
        buffers_.remove(socket);
        socket->write(response);
        socket->disconnectFromHost();
    }

    QTcpServer server_;
    QHash<QByteArray, Answer> answers_;
    QHash<QTcpSocket*, QByteArray> buffers_;
};

// A check of kBuild against `github`, run to its end; how many times it said
// it was over.
int checkAgainst(Updates& updates, const FakeGitHub& github) {
    int checked = 0;
    const auto connection =
        QObject::connect(&updates, &Updates::checked, [&checked] { ++checked; });
    updates.setApi(github.api());
    updates.setBuild(kBuild);
    updates.check();
    REQUIRE(updates.status() == "checking");
    REQUIRE(waitFor([&checked] { return checked > 0; }));
    QObject::disconnect(connection);
    return checked;
}

} // namespace

TEST_CASE("Updates: a newer release, read from GitHub's API", "[app][updates]") {
    FakeGitHub github;
    github.answer(kReleasesPath, {.body = kReleases});
    Updates updates;
    CHECK(updates.status().isEmpty());
    CHECK(checkAgainst(updates, github) == 1);
    CHECK(updates.status() == "new-release");
    CHECK(updates.version() == "0.2.0");
    CHECK(updates.newVersion() == "0.3.0");
    CHECK(updates.date() == "2026-12-01");
    CHECK(updates.page() ==
          QUrl("https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0"));
    CHECK(updates.download() == updates.page());
    CHECK(updates.error().isEmpty());
    // One request, which says who asks.
    CHECK(github.requests == QList<QByteArray>{kReleasesPath + "?per_page=30"});
    CHECK(github.userAgent == "Ghostnote/0.2.0");
}

TEST_CASE("Updates: nothing released, main's changes counted from the Link header",
          "[app][updates]") {
    FakeGitHub github;
    github.answer(kReleasesPath, {.body = "[]"});
    github.answer(kCommitsPath,
                  {.body = kCommits,
                   .headers = {{"Link", "<" + github.api().toUtf8() + kCommitsPath +
                                            "?sha=main&per_page=1&page=2>; rel=\"next\", <" +
                                            github.api().toUtf8() + kCommitsPath +
                                            "?sha=main&per_page=1&page=5>; rel=\"last\""}}});
    Updates updates;
    checkAgainst(updates, github);
    CHECK(updates.status() == "new-on-main");
    CHECK(updates.changes() == 5);
    CHECK(updates.summary() == "Keep the caret where it was after an undo");
    CHECK(updates.date() == "2026-11-28");
    CHECK(updates.page() == QUrl("https://github.com/ghost-in-the-groove/ghostnote/compare/"
                                 "1111111111111111111111111111111111111111..."
                                 "2222222222222222222222222222222222222222"));
    CHECK(updates.download() ==
          QUrl("https://github.com/ghost-in-the-groove/ghostnote/actions/workflows/"
               "package.yml?query=branch%3Amain+event%3Apush"));
    REQUIRE(github.requests.size() == 2);
    CHECK(github.requests[1] == kCommitsPath + "?sha=main&per_page=1&since=2026-11-20T09:15:31Z");
}

TEST_CASE("Updates: GitHub's limit reached, a server error, an unreadable answer",
          "[app][updates]") {
    FakeGitHub github;
    Updates updates;

    github.answer(kReleasesPath, {.status = 403,
                                  .body = R"({"message": "API rate limit exceeded"})",
                                  .headers = {{"X-RateLimit-Remaining", "0"}}});
    checkAgainst(updates, github);
    CHECK(updates.status() == "failed");
    CHECK(updates.error().contains("wait"));

    github.answer(kReleasesPath, {.status = 500, .body = "{}"});
    checkAgainst(updates, github);
    CHECK(updates.status() == "failed");
    CHECK(updates.error() == "GitHub answered with an error (500).");

    github.answer(kReleasesPath, {.body = "<html>Unicorn!</html>"});
    checkAgainst(updates, github);
    CHECK(updates.status() == "failed");
    CHECK(updates.error() == "GitHub's answer could not be read.");
    CHECK(updates.newVersion().isEmpty());
}

TEST_CASE("Updates: no server to answer, no connection", "[app][updates]") {
    // A port that was free a moment ago and has nobody listening now.
    quint16 port = 0;
    {
        QTcpServer probe;
        REQUIRE(probe.listen(QHostAddress::LocalHost));
        port = probe.serverPort();
    }
    Updates updates;
    int checked = 0;
    QObject::connect(&updates, &Updates::checked, [&checked] { ++checked; });
    updates.setApi(QStringLiteral("http://127.0.0.1:%1").arg(port));
    updates.check();
    REQUIRE(waitFor([&checked] { return checked > 0; }));
    CHECK(updates.status() == "failed");
    CHECK(updates.error() == "No connection to GitHub.");
}

TEST_CASE("Updates: a check under way goes on instead of starting again", "[app][updates]") {
    FakeGitHub github;
    github.answer(kReleasesPath, {.body = kReleases});
    Updates updates;
    updates.setApi(github.api());
    updates.setBuild(kBuild);
    int checked = 0;
    QObject::connect(&updates, &Updates::checked, [&checked] { ++checked; });
    updates.check();
    updates.check();
    REQUIRE(waitFor([&checked] { return checked > 0; }));
    // Nothing more comes.
    QElapsedTimer clock;
    clock.start();
    waitFor([&clock] { return clock.elapsed() > 300; });
    CHECK(checked == 1);
    CHECK(github.requests.size() == 1);
}

TEST_CASE("Updates: news is told once, until newer news", "[app][updates]") {
    FakeGitHub github;
    Updates updates;
    // Nothing found yet: nothing to tell.
    CHECK_FALSE(updates.tell());

    github.answer(kReleasesPath, {.body = kReleases});
    checkAgainst(updates, github);
    CHECK(updates.tell());
    CHECK_FALSE(updates.tell());
    // The same release found again is not news.
    checkAgainst(updates, github);
    CHECK_FALSE(updates.tell());
    // A newer one is.
    github.answer(kReleasesPath, {.body = QByteArray(kReleases).replace("0.3.0", "0.4.0")});
    checkAgainst(updates, github);
    CHECK(updates.newVersion() == "0.4.0");
    CHECK(updates.tell());
    // Up to date: nothing to tell.
    github.answer(kReleasesPath, {.body = QByteArray(kReleases).replace("0.3.0", "0.1.0")});
    checkAgainst(updates, github);
    CHECK(updates.status() == "up-to-date");
    CHECK_FALSE(updates.tell());
}

TEST_CASE("Updates: whether to check at start and the news told, kept while remembering",
          "[app][updates]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath("settings.ini");
    FakeGitHub github;
    github.answer(kReleasesPath, {.body = kReleases});

    {
        // Without remembering, choices stay in memory.
        Updates updates;
        updates.setSettingsFile(file);
        CHECK(updates.checkAtStart());
        updates.setCheckAtStart(false);
        CHECK_FALSE(updates.checkAtStart());
        CHECK_FALSE(QFile::exists(file));
    }
    {
        Updates updates;
        updates.setSettingsFile(file);
        updates.setRemember(true);
        CHECK(updates.checkAtStart());
        updates.setCheckAtStart(false);
        checkAgainst(updates, github);
        CHECK(updates.tell());
    }
    {
        Updates updates;
        updates.setSettingsFile(file);
        updates.setRemember(true);
        CHECK_FALSE(updates.checkAtStart());
        // The release was told at the last start.
        checkAgainst(updates, github);
        CHECK_FALSE(updates.tell());
    }
    const QSettings settings(file, QSettings::IniFormat);
    CHECK(settings.value("updates/checkAtStart").toBool() == false);
    CHECK(settings.value("updates/told").toString() == "release 0.3.0");
}

TEST_CASE("Updates: ignores hostile html_url and rejects malformed commit hashes",
          "[app][updates]") {
    FakeGitHub github;
    Updates updates;

    github.answer(kReleasesPath, {.body = R"([{"tag_name": "v0.3.0", "draft": false,
                                "html_url": "https://evil.example/phish",
                                "published_at": "2026-12-01T10:00:00Z"}])"});
    checkAgainst(updates, github);
    CHECK(updates.status() == "new-release");
    CHECK(updates.page() ==
          QUrl("https://github.com/ghost-in-the-groove/ghostnote/releases/tag/v0.3.0"));
    CHECK(updates.download() == updates.page());

    github.answer(kReleasesPath, {.body = "[]"});
    github.answer(kCommitsPath, {.body = R"([{"sha": "../../evil",
                                "commit": {"message": "Bad",
                                           "committer": {"date": "2026-11-28T09:00:00Z"}}}])"});
    checkAgainst(updates, github);
    CHECK(updates.status() == "failed");
    CHECK(updates.page().isEmpty());
    CHECK(updates.download().isEmpty());
}
