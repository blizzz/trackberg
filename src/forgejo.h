// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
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

// letters, digits and ._- as in owners, repositories and logins
bool validName(const QString &name);

// "owner/name" is GitHub, otherwise an https URL of a repository (or a page below it)
std::optional<RepoRef> parseRepo(const QString &input);
// the form parseRepo() reads back: "owner/name" or an URL
QString repoAddress(const RepoRef &repo);
// for display: "owner/name" or "host/owner/name"
QString repoLabel(const RepoRef &repo);
QString itemUrl(const RepoRef &repo, bool isPr, int number);
// lowercased "host" or "host:port", empty when invalid
QString normalizeHost(const QString &input);

// logins outside GitHub are stored as login@host, a login without host is a GitHub one
QString qualifiedLogin(const QString &host, const QString &login);
QString loginHost(const QString &login);
QString bareLogin(const QString &login);
// drops a leading @ and "@github.com"; empty when invalid
QString normalizeLogin(const QString &input);

// body of a reply; empty lists may come as null; nothing when it is no JSON
std::optional<QJsonValue> parseBody(const QByteArray &body);
QUrl apiUrl(const QString &host, const QStringList &path, const QUrlQuery &query = {});

// where a repository's API and its accounts live; `origin` is the service it was imported from (original authors are accounts there)
struct Source {
    QString host;
    QString origin;
};
Source source(const QString &host, const QJsonObject &repo);

// Forgejo's JSON in the shape of the GraphQL replies the rest of Trackberg reads
QJsonValue actor(const Source &source, const QJsonObject &entry);
QJsonObject commentNode(const Source &source, const QJsonObject &comment, bool withBody = false);
// empty for entries that are no submitted review (review requests, pending)
QJsonObject reviewNode(const Source &source, const QJsonObject &review, bool withBody = false);
bool hasReview(const QJsonArray &timeline);
QJsonObject itemNode(const Source &source, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews, bool withBodies = false);
// itemNode() plus what only the item page shows
QJsonObject detailNode(const Source &source, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews, const QJsonObject &pull);
// a review's code comments as GraphQL review threads
QJsonArray reviewThreads(const Source &source, const QJsonArray &comments);
// changed file of a pull request; `base` is where it was before, both empty when it did not exist there
struct ChangedFile {
    QString base;
    QString head;
};
ChangedFile changedFile(const QJsonObject &file);
// text of a /contents reply; nothing for binary or omitted content, links and submodules
std::optional<QString> fileText(const QJsonObject &contents);
// commit statuses as Claude's CI checks
QJsonArray checks(const QJsonArray &statuses);
// readable without an account: neither the repository nor its owner is restricted
bool isPublic(const QJsonObject &repo);
// the avatar is left out unless it comes from the host itself (it is loaded without asking)
QJsonObject userNode(const QString &host, const QJsonObject &user);

// moves an instance to a new address: repositories, stored logins, people, excluded authors of views, notifications and Claude results, all or nothing
enum class Rename { Ok, Conflict, Failed };
Rename renameHost(QSqlDatabase db, const QString &from, const QString &to);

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
