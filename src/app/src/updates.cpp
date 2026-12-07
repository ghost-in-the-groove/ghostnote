// SPDX-License-Identifier: AGPL-3.0-or-later
#include "updates.hpp"

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QVariant>

#include <memory>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

const QString kCheckAtStartKey = QStringLiteral("updates/checkAtStart");
const QString kToldKey = QStringLiteral("updates/told");

// How long a check waits for each of GitHub's answers.
constexpr int kTimeoutMs = 15000;

QString fromStd(const std::string& text) {
    return QString::fromStdString(text);
}

QUrl safeGitHubUrl(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const QUrl url(fromStd(text));
    if (!url.isValid() || url.scheme() != QLatin1StringView("https") ||
        url.host() != QLatin1StringView("github.com") || !url.userInfo().isEmpty()) {
        return {};
    }
    const QString expectedPrefix =
        QStringLiteral("/") +
        QString::fromUtf8(update::kRepository.data(),
                          static_cast<qsizetype>(update::kRepository.size())) +
        QStringLiteral("/");
    if (!url.path().startsWith(expectedPrefix)) {
        return {};
    }
    return url;
}

std::unique_ptr<QSettings> settingsIn(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

// Why a request failed, as the person can act on it.
QString whyFailed(const QNetworkReply& reply) {
    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429 || (status == 403 && reply.rawHeader("X-RateLimit-Remaining") == "0")) {
        return Updates::tr(
            "GitHub asks to wait: this network has checked too often. Try again in an hour.");
    }
    if (status >= 400) {
        return Updates::tr("GitHub answered with an error (%1).").arg(status);
    }
    switch (reply.error()) {
    case QNetworkReply::OperationCanceledError:
    case QNetworkReply::TimeoutError:
        return Updates::tr("GitHub did not answer in time.");
    case QNetworkReply::SslHandshakeFailedError:
    case QNetworkReply::UnknownNetworkError:
        return Updates::tr("No secure connection to GitHub could be made.");
    default:
        return Updates::tr("No connection to GitHub.");
    }
}

} // namespace

Updates::Updates(QObject* parent)
    : QObject(parent), build_(update::thisBuild()), api_(fromStd(std::string(update::kGitHubApi))) {
}

QString Updates::checkAtStartKey() {
    return kCheckAtStartKey;
}

void Updates::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        const auto settings = settingsIn(settingsFile_);
        const bool atStart = settings->value(kCheckAtStartKey, true).toBool();
        told_ = settings->value(kToldKey).toString();
        if (atStart != checkAtStart_) {
            checkAtStart_ = atStart;
            emit checkAtStartChanged();
        }
    }
    emit rememberChanged();
}

void Updates::setSettingsFile(const QString& file) {
    settingsFile_ = file;
}

void Updates::setApi(const QString& api) {
    api_ = api;
}

void Updates::setBuild(update::Build build) {
    build_ = std::move(build);
}

void Updates::setCheckAtStart(bool on) {
    if (on == checkAtStart_) {
        return;
    }
    checkAtStart_ = on;
    save(kCheckAtStartKey, on);
    emit checkAtStartChanged();
}

QString Updates::version() const {
    return fromStd(build_.version);
}

QString Updates::newVersion() const {
    return fromStd(found_.version);
}

QString Updates::summary() const {
    return fromStd(found_.summary);
}

QString Updates::date() const {
    return fromStd(found_.date);
}

QUrl Updates::page() const {
    return safeGitHubUrl(found_.page);
}

QUrl Updates::download() const {
    return safeGitHubUrl(found_.download);
}

void Updates::check() {
    if (reply_ != nullptr) {
        return;
    }
    if (network_ == nullptr) {
        network_ = new QNetworkAccessManager(this);
    }
    check_.emplace(build_, api_.toStdString());
    found_ = {};
    error_.clear();
    status_ = QStringLiteral("checking");
    emit changed();
    fetch(check_->next());
}

bool Updates::tell() {
    QString news;
    if (status_ == QLatin1StringView("new-release")) {
        news = QStringLiteral("release ") + newVersion();
    } else if (status_ == QLatin1StringView("new-on-main")) {
        news = QStringLiteral("main ") + fromStd(found_.head);
    }
    if (news.isEmpty() || news == told_) {
        return false;
    }
    told_ = news;
    save(kToldKey, news);
    return true;
}

void Updates::fetch(const std::string& url) {
    QNetworkRequest request{QUrl(fromStd(url))};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Ghostnote/%1").arg(version()));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    request.setTransferTimeout(kTimeoutMs);
    reply_ = network_->get(request);
    connect(reply_, &QNetworkReply::finished, this, &Updates::received);
}

void Updates::received() {
    QNetworkReply* reply = std::exchange(reply_, nullptr);
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        fail(whyFailed(*reply));
        return;
    }
    const QByteArray body = reply->readAll();
    const QByteArray link = reply->rawHeader("Link");
    check_->answer(std::string_view(body.constData(), static_cast<std::size_t>(body.size())),
                   std::string_view(link.constData(), static_cast<std::size_t>(link.size())));
    if (!check_->next().empty()) {
        fetch(check_->next());
        return;
    }
    if (!check_->result()) {
        fail(tr("GitHub's answer could not be read."));
        return;
    }
    found_ = *check_->result();
    status_ = fromStd(std::string(update::statusName(found_.status)));
    emit changed();
    emit checked();
}

void Updates::fail(const QString& why) {
    found_ = {};
    error_ = why;
    status_ = QStringLiteral("failed");
    emit changed();
    emit checked();
}

void Updates::save(const QString& key, const QVariant& value) const {
    if (remember_) {
        settingsIn(settingsFile_)->setValue(key, value);
    }
}

} // namespace ghostnote::app
