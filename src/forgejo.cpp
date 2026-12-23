// SPDX-License-Identifier: GPL-3.0-or-later
#include "forgejo.h"
#include "sync.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>

#include <algorithm>

namespace
{
const auto namePattern = QStringLiteral("[A-Za-z0-9_.-]+");

bool validName(const QString &name)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(namePattern));
    return re.match(name).hasMatch() && name != QLatin1String(".") && name != QLatin1String("..");
}

QJsonObject nodes(QJsonArray entries, const QString &dateField)
{
    QList<QJsonValue> sorted(entries.cbegin(), entries.cend());
    std::stable_sort(sorted.begin(), sorted.end(), [&dateField](const QJsonValue &a, const QJsonValue &b) {
        return Sync::ts(a.toObject().value(dateField)) < Sync::ts(b.toObject().value(dateField));
    });
    QJsonArray result;
    for (const auto &entry : std::as_const(sorted)) {
        result << entry;
    }
    return {{QStringLiteral("nodes"), result}};
}
}

QString Forgejo::normalizeHost(const QString &input)
{
    static const QRegularExpression re(QStringLiteral("^([a-z0-9]([a-z0-9-]*[a-z0-9])?(\\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)*)(?::(\\d{1,5}))?$"));
    const auto m = re.match(input.trimmed().toLower());
    if (!m.hasMatch()) {
        return {};
    }
    const QString port = m.captured(5);
    if (port.isEmpty() || port.toInt() == 443) {
        return m.captured(1);
    }
    return port.toInt() > 0 && port.toInt() <= 65535 ? m.captured(1) + QLatin1Char(':') + QString::number(port.toInt()) : QString();
}

std::optional<Forgejo::RepoRef> Forgejo::parseRepo(const QString &input)
{
    const QString text = input.trimmed();
    if (!text.contains(QLatin1String("://"))) {
        const auto parts = text.split(QLatin1Char('/'));
        if (parts.size() != 2 || !validName(parts[0]) || !validName(parts[1])) {
            return {};
        }
        return RepoRef{github, parts[0], parts[1]};
    }
    const QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != QLatin1String("https") || !url.userInfo().isEmpty()) {
        return {};
    }
    QString host = normalizeHost(url.port() != -1 ? QStringLiteral("%1:%2").arg(url.host(QUrl::FullyEncoded)).arg(url.port()) : url.host(QUrl::FullyEncoded));
    if (host == QLatin1String("www.github.com")) {
        host = github;
    }
    const auto parts = url.path(QUrl::FullyEncoded).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (host.isEmpty() || parts.size() < 2) {
        return {};
    }
    QString name = parts[1];
    if (name.endsWith(QLatin1String(".git"))) {
        name.chop(4);
    }
    if (!validName(parts[0]) || !validName(name)) {
        return {};
    }
    return RepoRef{host, parts[0], name};
}

QString Forgejo::qualifiedLogin(const QString &host, const QString &login)
{
    return host == github || login.isEmpty() ? login : login + QLatin1Char('@') + host;
}

QString Forgejo::loginHost(const QString &login)
{
    const auto at = login.lastIndexOf(QLatin1Char('@'));
    return at < 0 ? github : login.mid(at + 1);
}

QString Forgejo::bareLogin(const QString &login)
{
    return login.left(login.lastIndexOf(QLatin1Char('@')));
}

QString Forgejo::normalizeLogin(const QString &input)
{
    static const QRegularExpression githubLogin(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9-]{0,38}$"));
    QString login = input.trimmed();
    if (login.startsWith(QLatin1Char('@'))) {
        login.remove(0, 1);
    }
    if (login.contains(QLatin1Char('@'))) {
        const QString host = normalizeHost(loginHost(login));
        login = bareLogin(login);
        if (host.isEmpty() || !validName(login)) {
            return {};
        }
        if (host != github) {
            return qualifiedLogin(host, login);
        }
    }
    return githubLogin.match(login).hasMatch() ? login : QString();
}

QUrl Forgejo::apiUrl(const QString &host, const QStringList &path, const QUrlQuery &query)
{
    if (host == github || host.isEmpty() || normalizeHost(host) != host) {
        return {};
    }
    QString full = QStringLiteral("https://%1/api/v1").arg(host);
    for (const auto &segment : path) {
        if (!validName(segment)) {
            return {};
        }
        full += QLatin1Char('/') + segment;
    }
    QUrl url(full, QUrl::StrictMode);
    url.setQuery(query);
    return url;
}

QJsonValue Forgejo::actor(const QString &host, const QJsonObject &entry)
{
    // migrated from elsewhere: `user` is whoever ran the migration
    const QString original = entry.value(QStringLiteral("original_author")).toString();
    const auto user = entry.value(QStringLiteral("user")).toObject();
    const QString login = original.isEmpty() ? user.value(QStringLiteral("login")).toString() : original;
    // built-in accounts: -1 is the deleted user, -2 Forgejo Actions
    const int id = original.isEmpty() ? user.value(QStringLiteral("id")).toInt() : 0;
    if (login.isEmpty() || id == -1) {
        return QJsonValue::Null;
    }
    const bool bot = id < -1 || login == QLatin1String("forgejo-actions") || login.endsWith(QLatin1String("[bot]"));
    return QJsonObject{{QStringLiteral("login"), qualifiedLogin(host, login)}, {QStringLiteral("__typename"), bot ? QStringLiteral("Bot") : QStringLiteral("User")}};
}

QJsonObject Forgejo::commentNode(const QString &host, const QJsonObject &comment)
{
    return {{QStringLiteral("author"), actor(host, comment)},
            {QStringLiteral("createdAt"), comment.value(QStringLiteral("created_at"))},
            {QStringLiteral("body"), comment.value(QStringLiteral("body")).toString()}};
}

QJsonObject Forgejo::reviewNode(const QString &host, const QJsonObject &review)
{
    static const QHash<QString, QString> states{{QStringLiteral("APPROVED"), QStringLiteral("APPROVED")},
                                                {QStringLiteral("REQUEST_CHANGES"), QStringLiteral("CHANGES_REQUESTED")},
                                                {QStringLiteral("COMMENT"), QStringLiteral("COMMENTED")}};
    QString state = states.value(review.value(QStringLiteral("state")).toString());
    if (state.isEmpty()) {
        return {};
    }
    if (review.value(QStringLiteral("dismissed")).toBool()) {
        state = QStringLiteral("DISMISSED");
    }
    return {{QStringLiteral("author"), actor(host, review)},
            {QStringLiteral("submittedAt"), review.value(QStringLiteral("submitted_at"))},
            {QStringLiteral("state"), state},
            {QStringLiteral("body"), review.value(QStringLiteral("body")).toString()}};
}

bool Forgejo::hasReview(const QJsonArray &timeline)
{
    return std::any_of(timeline.cbegin(), timeline.cend(), [](const QJsonValue &event) {
        return event.toObject().value(QStringLiteral("type")).toString() == QLatin1String("review");
    });
}

QJsonObject Forgejo::itemNode(const QString &host, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews)
{
    QJsonArray labels, commentNodes, reviewNodes;
    for (const auto &l : item.value(QStringLiteral("labels")).toArray()) {
        labels << QJsonObject{{QStringLiteral("name"), l.toObject().value(QStringLiteral("name"))}};
    }
    for (const auto &c : comments) {
        commentNodes << commentNode(host, c.toObject());
    }
    for (const auto &r : reviews) {
        const auto node = reviewNode(host, r.toObject());
        if (!node.isEmpty()) {
            reviewNodes << node;
        }
    }
    const auto pr = item.value(QStringLiteral("pull_request")).toObject();
    const bool merged = pr.value(QStringLiteral("merged")).toBool();
    const bool open = item.value(QStringLiteral("state")).toString() == QLatin1String("open");
    return {{QStringLiteral("number"), item.value(QStringLiteral("number"))},
            {QStringLiteral("title"), item.value(QStringLiteral("title"))},
            {QStringLiteral("state"), open ? QStringLiteral("OPEN") : merged ? QStringLiteral("MERGED") : QStringLiteral("CLOSED")},
            {QStringLiteral("createdAt"), item.value(QStringLiteral("created_at"))},
            {QStringLiteral("updatedAt"), item.value(QStringLiteral("updated_at"))},
            {QStringLiteral("closedAt"), item.value(QStringLiteral("closed_at"))},
            {QStringLiteral("mergedAt"), merged ? pr.value(QStringLiteral("merged_at")) : QJsonValue()},
            {QStringLiteral("isDraft"), pr.value(QStringLiteral("draft")).toBool()},
            {QStringLiteral("author"), actor(host, item)},
            {QStringLiteral("labels"), QJsonObject{{QStringLiteral("nodes"), labels}}},
            {QStringLiteral("comments"), nodes(commentNodes, QStringLiteral("createdAt"))},
            {QStringLiteral("reviews"), nodes(reviewNodes, QStringLiteral("submittedAt"))}};
}

QString Forgejo::cursor(qint64 since)
{
    return QDateTime::fromSecsSinceEpoch(since, QTimeZone::UTC).toString(Qt::ISODate);
}

Forgejo::Position Forgejo::next(const Position &current, qint64 last)
{
    return last > current.since ? Position{last, 1} : Position{current.since, current.page + 1};
}

bool Forgejo::sortedByUpdate(const QJsonArray &items)
{
    return std::is_sorted(items.cbegin(), items.cend(), [](const QJsonValue &a, const QJsonValue &b) {
        return Sync::ts(a.toObject().value(QStringLiteral("updated_at"))) < Sync::ts(b.toObject().value(QStringLiteral("updated_at")));
    });
}
