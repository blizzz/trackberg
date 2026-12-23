// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QUrlQuery>

#include <optional>

// repositories outside github.com: Forgejo instances, addressed by "host" or "host:port"
namespace Forgejo
{
inline const QString github = QStringLiteral("github.com");

struct RepoRef {
    QString host;
    QString owner;
    QString name;
};

// "owner/name" is GitHub, otherwise an https URL of a repository (or a page below it)
std::optional<RepoRef> parseRepo(const QString &input);
// lowercased "host" or "host:port", empty when invalid
QString normalizeHost(const QString &input);

// logins outside GitHub are stored as login@host, a login without host is a GitHub one
QString qualifiedLogin(const QString &host, const QString &login);
QString loginHost(const QString &login);
QString bareLogin(const QString &login);
// drops a leading @ and "@github.com"; empty when invalid
QString normalizeLogin(const QString &input);

QUrl apiUrl(const QString &host, const QStringList &path, const QUrlQuery &query = {});

// Forgejo's JSON in the shape of the GraphQL replies the rest of Trackberg reads
QJsonValue actor(const QString &host, const QJsonObject &entry);
QJsonObject commentNode(const QString &host, const QJsonObject &comment);
// empty for entries that are no submitted review (review requests, pending)
QJsonObject reviewNode(const QString &host, const QJsonObject &review);
bool hasReview(const QJsonArray &timeline);
QJsonObject itemNode(const QString &host, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews);

// position in a listing sorted by update time, oldest first
struct Position {
    qint64 since = 0;
    int page = 1;
};
QString cursor(qint64 since);
// position after a page that ends with an item updated at `last`; items sharing one second are paged through
Position next(const Position &current, qint64 last);
// false when the server ignored the requested order (too old), paging by update time would lose items then
bool sortedByUpdate(const QJsonArray &items);
}
