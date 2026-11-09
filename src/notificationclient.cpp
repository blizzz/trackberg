// SPDX-License-Identifier: GPL-3.0-or-later
#include "notificationclient.h"
#include "inbox.h"

#include <KLocalizedString>
#include <QCoroNetworkReply>
#include <QCoroTimer>
#include <QDateTime>
#include <QNetworkReply>
#include <QRegularExpression>

#include <memory>

namespace
{
constexpr int maxAttempts = 4;
}

void NotificationClient::setToken(const QString &token)
{
    m_token = token.trimmed().toUtf8();
}

bool NotificationClient::hasToken() const
{
    return !m_token.isEmpty();
}

QCoro::Task<NotificationClient::Reply> NotificationClient::request(QByteArray verb, QUrl url, QJsonDocument body)
{
    if (!Inbox::allowedUrl(url)) {
        qWarning() << "Refusing to send the notifications token to" << url;
        co_return Reply{0, {}, {}, 0, i18n("Refused request to %1", url.toString())};
    }
    const QByteArray payload = body.isNull() ? QByteArray() : body.toJson(QJsonDocument::Compact);

    for (int attempt = 1;; ++attempt) {
        QNetworkRequest req(url);
        req.setRawHeader("Authorization", "Bearer " + m_token);
        req.setRawHeader("Accept", "application/vnd.github+json");
        req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Trackberg"));
        if (!payload.isEmpty()) {
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        }
        // never follow a redirect with the token attached
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(60000);

        std::unique_ptr<QNetworkReply, void (*)(QNetworkReply *)> reply(m_nam.sendCustomRequest(req, verb, payload), [](QNetworkReply *r) {
            r->deleteLater();
        });
        co_await reply.get();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            co_return Reply{status, {}, {}, 0, i18n("GitHub rejected the notifications token (401).")};
        }
        const QByteArray data = reply->readAll();
        const bool exhausted = reply->rawHeader("x-ratelimit-remaining") == "0";
        const bool limited = status == 429
            || (status == 403 && (reply->hasRawHeader("retry-after") || exhausted || data.contains("secondary rate limit")));
        const bool retryable = limited || status >= 500 || (status == 0 && reply->error() != QNetworkReply::NoError);
        if (retryable && attempt < maxAttempts) {
            // GitHub: honour retry-after, else wait for the reset, else at least a minute when rate limited
            qint64 wait = 5 * attempt;
            if (reply->hasRawHeader("retry-after")) {
                wait = std::max(5, reply->rawHeader("retry-after").toInt());
            } else if (exhausted) {
                wait = std::max<qint64>(reply->rawHeader("x-ratelimit-reset").toLongLong() - QDateTime::currentSecsSinceEpoch() + 5, 5);
            } else if (limited) {
                wait = 60 * attempt;
            }
            co_await QCoro::sleepFor(std::chrono::seconds(wait));
            continue;
        }
        if (status < 200 || status >= 300) {
            co_return Reply{status, {}, {}, 0, status == 0 ? reply->errorString() : i18n("GitHub returned HTTP %1", status)};
        }

        static const QRegularExpression nextLink(QStringLiteral("<([^>]+)>;\\s*rel=\"next\""));
        const auto link = nextLink.match(QString::fromLatin1(reply->rawHeader("link")));
        co_return Reply{status, QJsonDocument::fromJson(data), link.hasMatch() ? QUrl(link.captured(1)) : QUrl(),
                        reply->rawHeader("x-poll-interval").toInt(), {}};
    }
}
