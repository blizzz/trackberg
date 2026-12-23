// SPDX-License-Identifier: GPL-3.0-or-later
#include "forgejoclient.h"
#include "forgejo.h"

#include <KLocalizedString>
#include <QCoreApplication>
#include <QCoroNetworkReply>
#include <QCoroTimer>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <memory>

namespace
{
constexpr int minRateBudget = 20;
constexpr int maxAttempts = 4;
constexpr qint64 maxReplySize = 16 * 1024 * 1024;
constexpr int maxWait = 300;
constexpr std::chrono::seconds maxDuration{180};
// limits are sliding windows: some budget is back long before the announced reset
constexpr int maxBudgetWait = 60;
}

ForgejoClient *ForgejoClient::shared()
{
    static auto *client = new ForgejoClient(QCoreApplication::instance());
    return client;
}

void ForgejoClient::setToken(const QString &host, const QString &token)
{
    const QByteArray value = token.trimmed().toUtf8();
    if (m_tokens.value(host) != value) {
        m_tokens.insert(host, value);
        Q_EMIT tokenChanged(host);
    }
}

QStringList ForgejoClient::hosts() const
{
    auto hosts = m_tokens.keys();
    hosts.removeIf([this](const QString &host) {
        return !hasToken(host);
    });
    return hosts;
}

QString ForgejoClient::token(const QString &host) const
{
    return QString::fromUtf8(m_tokens.value(host));
}

bool ForgejoClient::hasToken(const QString &host) const
{
    return !m_tokens.value(host).isEmpty();
}

QCoro::Task<ForgejoClient::Reply> ForgejoClient::get(QString host, QStringList path, QUrlQuery query, bool interactive)
{
    return request("GET", host, path, query, interactive);
}

QCoro::Task<ForgejoClient::Reply> ForgejoClient::markRead(QString host, qint64 thread)
{
    return request("PATCH", host, {QStringLiteral("notifications"), QStringLiteral("threads"), QString::number(thread)}, {}, true);
}

QCoro::Task<ForgejoClient::Reply> ForgejoClient::request(QByteArray verb, QString host, QStringList path, QUrlQuery query, bool interactive)
{
    const bool write = verb != "GET";
    const QUrl url = Forgejo::apiUrl(host, path, query);
    if (!url.isValid()) {
        co_return Reply{{}, i18n("Invalid address")};
    }
    // Codeberg counts /pulls/ requests against a much smaller limit (250 instead of 2000 per 10 minutes, 2026-12)
    const QString budgetKey = path.contains(QLatin1String("pulls")) ? host + QStringLiteral("/pulls") : host;
    for (int attempt = 1;; ++attempt) {
        for (;;) {
            const auto now = QDateTime::currentDateTimeUtc();
            const auto budget = m_budgets.value(budgetKey);
            if (interactive || budget.remaining < 0 || budget.remaining >= minRateBudget || budget.reset <= now) {
                break;
            }
            const auto wait = std::clamp<qint64>(now.secsTo(budget.reset), 1, maxBudgetWait);
            Q_EMIT waiting(i18n("Rate limit of %1 nearly exhausted, continuing at %2", host, QLocale().toString(QTime::currentTime().addSecs(int(wait)), QLocale::ShortFormat)));
            co_await QCoro::sleepFor(std::chrono::seconds(wait));
            m_budgets[budgetKey].remaining = -1;
        }

        QNetworkRequest req(url);
        const QByteArray token = m_tokens.value(host);
        if (!token.isEmpty()) {
            req.setRawHeader("Authorization", "token " + token);
        }
        req.setRawHeader("Accept", "application/json");
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Trackberg"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        req.setTransferTimeout(60000);

        std::unique_ptr<QNetworkReply, void (*)(QNetworkReply *)> reply(m_nam.sendCustomRequest(req, verb), [](QNetworkReply *r) {
            r->deleteLater();
        });
        auto *raw = reply.get();
        bool tooLarge = false;
        connect(raw, &QNetworkReply::downloadProgress, raw, [raw, &tooLarge](qint64 received) {
            if (received > maxReplySize) {
                tooLarge = true;
                raw->abort();
            }
        });
        // the transfer timeout only counts silence, a trickling reply could go on for hours
        QTimer::singleShot(maxDuration, raw, &QNetworkReply::abort);
        co_await raw;

        static const QRegularExpression limitHeader(QStringLiteral(";\\s*r=(\\d+);\\s*t=(\\d+)"));
        const auto limit = limitHeader.match(QString::fromLatin1(reply->rawHeader("ratelimit")));
        if (limit.hasMatch()) {
            auto &state = m_budgets[budgetKey];
            state.remaining = limit.captured(1).toInt();
            state.reset = QDateTime::currentDateTimeUtc().addSecs(std::min(limit.captured(2).toInt(), maxWait));
        }

        Reply result;
        result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const int status = result.status;
        const bool failed = reply->error() != QNetworkReply::NoError;
        // the progress signal is throttled and may miss a fast reply
        if (tooLarge || reply->bytesAvailable() > maxReplySize) {
            result.error = i18n("The reply of %1 is too large", host);
            result.tooLarge = true;
            co_return result;
        }
        if (reply->error() == QNetworkReply::SslHandshakeFailedError) {
            result.error = i18n("No secure connection to %1: %2", host, reply->errorString());
            co_return result;
        }
        if (status == 401 || status == 403) {
            result.error = hasToken(host) ? i18n("%1 rejected the token or it lacks a permission (HTTP %2)", host, status)
                                          : i18n("%1 requires a token (HTTP %2)", host, status);
            co_return result;
        }
        if (status == 404) {
            result.error = hasToken(host) ? i18n("Not found on %1, or its token has no access", host)
                                          : i18n("Not found on %1, or it is private and needs a token", host);
            co_return result;
        }
        if (status >= 300 && status < 400) {
            result.error = i18n("%1 redirects this request, the repository or the server may have moved", host);
            co_return result;
        }
        // a 2xx whose transfer broke off is a transport error too
        if (status == 429 || status >= 500 || (failed && (status == 0 || status == 200))) {
            // someone waits for a write and can repeat it; retrying would hold up GitHub's actions too
            if (write || attempt >= maxAttempts) {
                // errorString() would repeat text the server chose
                result.error = i18np("Request to %2 failed after %1 attempt: %3", "Request to %2 failed after %1 attempts: %3", attempt, host,
                                     status == 0 ? reply->errorString() : QStringLiteral("HTTP %1").arg(status));
                co_return result;
            }
            int wait = status == 429 ? 60 * attempt : 5 * attempt;
            if (reply->hasRawHeader("retry-after")) {
                wait = std::clamp(reply->rawHeader("retry-after").toInt(), 5, maxWait);
            }
            Q_EMIT waiting(i18n("%1 returned HTTP %2, retrying in %3 s", host, status, wait));
            co_await QCoro::sleepFor(std::chrono::seconds(wait));
            continue;
        }
        if (write && status >= 200 && status < 300) {
            co_return result;
        }
        if (status != 200) {
            result.error = i18n("Unexpected HTTP status %1", status);
            co_return result;
        }
        const auto body = Forgejo::parseBody(reply->readAll());
        if (!body) {
            result.error = i18n("%1 did not answer like a Forgejo server", host);
            co_return result;
        }
        result.data = *body;
        result.hasNext = reply->rawHeader("link").contains("rel=\"next\"");
        result.total = reply->rawHeader("x-total-count").toInt();
        co_return result;
    }
}
