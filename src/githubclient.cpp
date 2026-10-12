// SPDX-License-Identifier: GPL-3.0-or-later
#include "githubclient.h"

#include <KLocalizedString>
#include <QCoroNetworkReply>
#include <QCoroTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QTimeZone>

#include <chrono>
#include <memory>

using namespace std::chrono_literals;

namespace
{
constexpr int minRateBudget = 200;
constexpr int maxAttempts = 4;
}

void GithubClient::setToken(const QString &token)
{
    m_token = token.trimmed().toUtf8();
}

bool GithubClient::hasToken() const
{
    return !m_token.isEmpty();
}

QCoro::Task<GithubClient::Reply> GithubClient::query(QString query, QJsonObject variables, bool retryTimeouts)
{
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("query"), query}, {QStringLiteral("variables"), variables}}).toJson(QJsonDocument::Compact);

    for (int attempt = 1;; ++attempt) {
        const auto now = QDateTime::currentDateTimeUtc();
        if (m_remaining >= 0 && m_remaining < minRateBudget && m_reset > now) {
            Q_EMIT waiting(i18n("Rate limit nearly exhausted, waiting until %1", QLocale().toString(m_reset.toLocalTime().time(), QLocale::ShortFormat)));
            co_await QCoro::sleepFor(std::chrono::seconds(now.secsTo(m_reset) + 5));
            m_remaining = -1;
        }

        QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/graphql")));
        req.setRawHeader("Authorization", "bearer " + m_token);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Trackberg"));
        req.setTransferTimeout(60000);

        std::unique_ptr<QNetworkReply, void (*)(QNetworkReply *)> reply(m_nam.post(req, body), [](QNetworkReply *r) {
            r->deleteLater();
        });
        co_await reply.get();

        if (reply->hasRawHeader("x-ratelimit-remaining")) {
            m_remaining = reply->rawHeader("x-ratelimit-remaining").toInt();
            m_reset = QDateTime::fromSecsSinceEpoch(reply->rawHeader("x-ratelimit-reset").toLongLong(), QTimeZone::UTC);
        }

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            co_return Reply{{}, i18n("GitHub rejected the token (401).")};
        }

        const bool retryable = status == 403 || status == 429 || status >= 500 || reply->error() != QNetworkReply::NoError;
        if (retryable) {
            if (!retryTimeouts && (status == 502 || status == 504)) {
                co_return Reply{{}, i18n("GitHub timed out (HTTP %1)", status), true};
            }
            if (attempt >= maxAttempts) {
                co_return Reply{{}, i18n("Request failed after %1 attempts: HTTP %2 %3", attempt, status, reply->errorString())};
            }
            auto wait = std::chrono::seconds(5 * attempt);
            if (reply->hasRawHeader("retry-after")) {
                wait = std::chrono::seconds(reply->rawHeader("retry-after").toInt());
            } else if (m_remaining == 0 && m_reset.isValid()) {
                wait = std::chrono::seconds(std::max<qint64>(QDateTime::currentDateTimeUtc().secsTo(m_reset) + 5, 5));
            }
            Q_EMIT waiting(i18n("GitHub returned HTTP %1, retrying in %2 s", status, qint64(wait.count())));
            co_await QCoro::sleepFor(wait);
            continue;
        }

        if (status != 200) {
            co_return Reply{{}, i18n("Unexpected HTTP status %1", status)};
        }
        const auto doc = QJsonDocument::fromJson(reply->readAll()).object();
        const auto errors = doc.value(QStringLiteral("errors")).toArray();
        if (!errors.isEmpty()) {
            const QString message = errors.first().toObject().value(QStringLiteral("message")).toString();
            co_return Reply{doc.value(QStringLiteral("data")).toObject(), message, message.contains(QLatin1String("timeout"), Qt::CaseInsensitive)};
        }
        co_return Reply{doc.value(QStringLiteral("data")).toObject(), {}};
    }
}
