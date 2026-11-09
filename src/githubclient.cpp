// SPDX-License-Identifier: GPL-3.0-or-later
#include "githubclient.h"

#include <KLocalizedString>
#include <QCoroNetworkReply>
#include <QCoroTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QTimeZone>

#include <algorithm>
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

QCoro::Task<GithubClient::Reply> GithubClient::query(QString query, QJsonObject variables, bool retryTimeouts, bool interactive)
{
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("query"), query}, {QStringLiteral("variables"), variables}}).toJson(QJsonDocument::Compact);

    for (int attempt = 1;; ++attempt) {
        const auto now = QDateTime::currentDateTimeUtc();
        if (!interactive && m_remaining >= 0 && m_remaining < minRateBudget && m_reset > now) {
            Q_EMIT waiting(i18n("Rate limit nearly exhausted, waiting until %1", QLocale().toString(m_reset.toLocalTime().time(), QLocale::ShortFormat)));
            co_await QCoro::sleepFor(std::chrono::seconds(now.secsTo(m_reset) + 5));
            m_remaining = -1;
        }

        QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/graphql")));
        req.setRawHeader("Authorization", "bearer " + m_token);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Trackberg"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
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

        if (!retryTimeouts && (status == 502 || status == 504)) {
            co_return Reply{{}, i18n("GitHub timed out (HTTP %1)", status), true};
        }
        const QByteArray data = reply->readAll();
        const auto doc = QJsonDocument::fromJson(data).object();
        const auto errors = doc.value(QStringLiteral("errors")).toArray();
        const bool exhausted = reply->rawHeader("x-ratelimit-remaining") == "0";
        const bool limited = status == 429
            || (status == 403 && (reply->hasRawHeader("retry-after") || exhausted || data.contains("secondary rate limit")))
            || std::any_of(errors.cbegin(), errors.cend(), [](const QJsonValue &e) {
                   return e.toObject().value(QStringLiteral("type")).toString() == QLatin1String("RATE_LIMITED");
               });
        const bool retryable = limited || status >= 500 || (status == 0 && reply->error() != QNetworkReply::NoError);
        if (retryable) {
            if (attempt >= maxAttempts) {
                co_return Reply{{}, i18n("Request failed after %1 attempts: HTTP %2 %3", attempt, status, reply->errorString())};
            }
            auto wait = std::chrono::seconds(5 * attempt);
            if (reply->hasRawHeader("retry-after")) {
                wait = std::chrono::seconds(std::max(5, reply->rawHeader("retry-after").toInt()));
            } else if (exhausted && m_reset.isValid()) {
                wait = std::chrono::seconds(std::max<qint64>(QDateTime::currentDateTimeUtc().secsTo(m_reset) + 5, 5));
            } else if (limited) {
                wait = std::chrono::seconds(60 * attempt);
            }
            Q_EMIT waiting(i18n("GitHub returned HTTP %1, retrying in %2 s", status, qint64(wait.count())));
            co_await QCoro::sleepFor(wait);
            continue;
        }

        if (status != 200) {
            co_return Reply{{}, status == 0 ? reply->errorString() : i18n("Unexpected HTTP status %1", status)};
        }
        if (!errors.isEmpty()) {
            const QString message = errors.first().toObject().value(QStringLiteral("message")).toString();
            co_return Reply{doc.value(QStringLiteral("data")).toObject(), message, message.contains(QLatin1String("timeout"), Qt::CaseInsensitive)};
        }
        co_return Reply{doc.value(QStringLiteral("data")).toObject(), {}};
    }
}
