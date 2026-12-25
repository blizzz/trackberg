// SPDX-License-Identifier: GPL-3.0-or-later
#include "forgejo.h"
#include "sync.h"

#include <QStringDecoder>
#include <QDateTime>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>

#include <algorithm>

namespace
{
const auto namePattern = QStringLiteral("[A-Za-z0-9_.-]+");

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

bool Forgejo::validName(const QString &name)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(namePattern));
    return re.match(name).hasMatch() && name != QLatin1String(".") && name != QLatin1String("..");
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

QString Forgejo::repoAddress(const RepoRef &repo)
{
    return repo.host == github ? repoLabel(repo) : QStringLiteral("https://") + repoLabel(repo);
}

QString Forgejo::repoLabel(const RepoRef &repo)
{
    const QString name = repo.owner + QLatin1Char('/') + repo.name;
    return repo.host == github ? name : repo.host + QLatin1Char('/') + name;
}

QString Forgejo::itemUrl(const RepoRef &repo, bool isPr, int number)
{
    const QString kind = !isPr ? QStringLiteral("issues") : repo.host == github ? QStringLiteral("pull") : QStringLiteral("pulls");
    return QStringLiteral("https://%1/%2/%3/%4/%5").arg(repo.host, repo.owner, repo.name, kind).arg(number);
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

std::optional<QJsonValue> Forgejo::parseBody(const QByteArray &body)
{
    if (body.trimmed() == "null") {
        return QJsonArray();
    }
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError) {
        return {};
    }
    return doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object());
}

QUrl Forgejo::apiUrl(const QString &host, const QStringList &path, const QUrlQuery &query)
{
    if (host == github || host.isEmpty() || normalizeHost(host) != host) {
        return {};
    }
    QString full = QStringLiteral("https://%1/api/v1").arg(host);
    for (const auto &segment : path) {
        if (segment.isEmpty() || segment == QLatin1String(".") || segment == QLatin1String("..") || segment.contains(QLatin1Char('/'))) {
            return {};
        }
        full += QLatin1Char('/') + QString::fromLatin1(QUrl::toPercentEncoding(segment));
    }
    QUrl url(full, QUrl::StrictMode);
    url.setQuery(query);
    return url;
}

Forgejo::Source Forgejo::source(const QString &host, const QJsonObject &repo)
{
    const QUrl url(repo.value(QStringLiteral("original_url")).toString());
    const QString origin = normalizeHost(url.port() == -1 ? url.host() : QStringLiteral("%1:%2").arg(url.host()).arg(url.port()));
    return {host, origin.isEmpty() ? host : origin};
}

QJsonValue Forgejo::actor(const Source &source, const QJsonObject &entry)
{
    // migrated from elsewhere: `user` is whoever ran the migration
    const QString original = entry.value(QStringLiteral("original_author")).toString();
    const auto user = entry.value(QStringLiteral("user")).toObject();
    QString login = original.isEmpty() ? user.value(QStringLiteral("login")).toString() : original;
    // free text from the server: nothing that could be taken for markup
    static const QRegularExpression unsafe(QStringLiteral("[<>&\"'\\x00-\\x1f]"));
    login = login.remove(unsafe).trimmed();
    // built-in accounts: -1 is the deleted user, -2 Forgejo Actions
    const int id = original.isEmpty() ? user.value(QStringLiteral("id")).toInt() : 0;
    if (login.isEmpty() || id == -1) {
        return QJsonValue::Null;
    }
    // a name GitHub does not allow is no GitHub account
    const QString account = original.isEmpty() || (source.origin == github && normalizeLogin(login) != login) ? source.host : source.origin;
    const bool bot = id < -1 || login == QLatin1String("forgejo-actions") || login.endsWith(QLatin1String("[bot]"));
    return QJsonObject{{QStringLiteral("login"), qualifiedLogin(account, login)}, {QStringLiteral("__typename"), bot ? QStringLiteral("Bot") : QStringLiteral("User")}};
}

QJsonObject Forgejo::commentNode(const Source &source, const QJsonObject &comment, bool withBody)
{
    QJsonObject node{{QStringLiteral("author"), actor(source, comment)},
            {QStringLiteral("createdAt"), comment.value(QStringLiteral("created_at"))}};
    if (withBody) {
        node.insert(QStringLiteral("body"), comment.value(QStringLiteral("body")).toString());
    }
    return node;
}

QJsonObject Forgejo::reviewNode(const Source &source, const QJsonObject &review, bool withBody)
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
    QJsonObject node{{QStringLiteral("author"), actor(source, review)},
            {QStringLiteral("submittedAt"), review.value(QStringLiteral("submitted_at"))},
            {QStringLiteral("state"), state}};
    if (withBody) {
        node.insert(QStringLiteral("body"), review.value(QStringLiteral("body")).toString());
    }
    return node;
}

bool Forgejo::hasReview(const QJsonArray &timeline)
{
    return std::any_of(timeline.cbegin(), timeline.cend(), [](const QJsonValue &event) {
        return event.toObject().value(QStringLiteral("type")).toString() == QLatin1String("review");
    });
}

QJsonObject Forgejo::itemNode(const Source &source, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews, bool withBodies)
{
    QJsonArray labels, commentNodes, reviewNodes;
    for (const auto &l : item.value(QStringLiteral("labels")).toArray()) {
        labels << QJsonObject{{QStringLiteral("name"), l.toObject().value(QStringLiteral("name"))}};
    }
    for (const auto &c : comments) {
        commentNodes << commentNode(source, c.toObject(), withBodies);
    }
    for (const auto &r : reviews) {
        const auto node = reviewNode(source, r.toObject(), withBodies);
        if (!node.isEmpty()) {
            reviewNodes << node;
        }
    }
    const auto pr = item.value(QStringLiteral("pull_request")).toObject();
    const bool merged = pr.value(QStringLiteral("merged")).toBool();
    const bool open = item.value(QStringLiteral("state")).toString() == QLatin1String("open");
    return {{QStringLiteral("number"), item.value(QStringLiteral("number"))},
            {QStringLiteral("title"), item.value(QStringLiteral("title"))},
            {QStringLiteral("body"), item.value(QStringLiteral("body")).toString()},
            {QStringLiteral("state"), open ? QStringLiteral("OPEN") : merged ? QStringLiteral("MERGED") : QStringLiteral("CLOSED")},
            {QStringLiteral("createdAt"), item.value(QStringLiteral("created_at"))},
            {QStringLiteral("updatedAt"), item.value(QStringLiteral("updated_at"))},
            {QStringLiteral("closedAt"), item.value(QStringLiteral("closed_at"))},
            {QStringLiteral("mergedAt"), merged ? pr.value(QStringLiteral("merged_at")) : QJsonValue()},
            {QStringLiteral("isDraft"), pr.value(QStringLiteral("draft")).toBool()},
            {QStringLiteral("author"), actor(source, item)},
            {QStringLiteral("labels"), QJsonObject{{QStringLiteral("nodes"), labels}}},
            {QStringLiteral("comments"), nodes(commentNodes, QStringLiteral("createdAt"))},
            {QStringLiteral("reviews"), nodes(reviewNodes, QStringLiteral("submittedAt"))}};
}

QJsonArray Forgejo::reviewThreads(const Source &source, const QJsonArray &comments)
{
    struct Thread {
        QJsonObject node;
        QJsonArray comments;
        bool resolved = false;
    };
    // answers belong to the same review and line as the comment they answer
    QList<QString> order;
    QHash<QString, Thread> threads;
    for (const auto &v : comments) {
        const auto c = v.toObject();
        const QString path = c.value(QStringLiteral("path")).toString();
        const int line = c.value(QStringLiteral("position")).toInt();
        const int oldLine = c.value(QStringLiteral("original_position")).toInt();
        const QString key = QStringLiteral("%1 %2 %3").arg(line).arg(oldLine).arg(path);
        if (!threads.contains(key)) {
            order << key;
            threads[key].node = {{QStringLiteral("path"), path}, {QStringLiteral("line"), line > 0 ? line : oldLine}};
        }
        auto &thread = threads[key];
        thread.resolved = thread.resolved || c.value(QStringLiteral("resolver")).isObject();
        auto node = commentNode(source, c, true);
        node.insert(QStringLiteral("url"), c.value(QStringLiteral("html_url")));
        node.insert(QStringLiteral("diffHunk"), c.value(QStringLiteral("diff_hunk")));
        thread.comments << node;
    }
    QJsonArray result;
    for (const auto &key : std::as_const(order)) {
        auto node = threads[key].node;
        node.insert(QStringLiteral("isResolved"), threads[key].resolved);
        node.insert(QStringLiteral("comments"), QJsonObject{{QStringLiteral("nodes"), threads[key].comments}});
        result << node;
    }
    return result;
}

Forgejo::ChangedFile Forgejo::changedFile(const QJsonObject &file)
{
    const QString name = file.value(QStringLiteral("filename")).toString();
    const QString status = file.value(QStringLiteral("status")).toString();
    const QString previous = file.value(QStringLiteral("previous_filename")).toString();
    // changed binary files are listed as "unchanged"
    return {status == QLatin1String("added") || status == QLatin1String("copied") ? QString() : previous.isEmpty() ? name : previous,
            status == QLatin1String("deleted") ? QString() : name};
}

std::optional<QString> Forgejo::fileText(const QJsonObject &contents)
{
    const auto content = contents.value(QStringLiteral("content"));
    if (contents.value(QStringLiteral("type")).toString() != QLatin1String("file") || !content.isString()
        || contents.value(QStringLiteral("encoding")).toString() != QLatin1String("base64")) {
        return std::nullopt;
    }
    const auto data = QByteArray::fromBase64Encoding(content.toString().toLatin1());
    if (!data || data.decoded.size() != contents.value(QStringLiteral("size")).toInteger() || data.decoded.contains('\0')) {
        return std::nullopt;
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = decoder.decode(data.decoded);
    return decoder.hasError() ? std::nullopt : std::optional(text);
}

QJsonArray Forgejo::checks(const QJsonArray &statuses)
{
    QJsonArray result;
    for (const auto &v : statuses) {
        const auto status = v.toObject();
        result << QJsonObject{{QStringLiteral("name"), status.value(QStringLiteral("context")).toString()},
                              {QStringLiteral("result"), status.value(QStringLiteral("status")).toString()},
                              {QStringLiteral("details"), status.value(QStringLiteral("description")).toString()}};
    }
    return result;
}

bool Forgejo::isPublic(const QJsonObject &repo)
{
    // "limited" owners are only visible to logged-in users, which neither flag of the repository tells
    const QString visibility = repo.value(QStringLiteral("owner")).toObject().value(QStringLiteral("visibility")).toString();
    return !repo.value(QStringLiteral("private")).toBool(true) && !repo.value(QStringLiteral("internal")).toBool()
        && (visibility.isEmpty() || visibility == QLatin1String("public"));
}

QJsonObject Forgejo::detailNode(const Source &source, const QJsonObject &item, const QJsonArray &comments, const QJsonArray &reviews, const QJsonObject &pull)
{
    constexpr int maxComments = 100;
    auto node = itemNode(source, item, comments, reviews, true);
    auto shown = node.value(QStringLiteral("comments")).toObject().value(QStringLiteral("nodes")).toArray();
    while (shown.size() > maxComments) {
        shown.removeLast();
    }
    node.insert(QStringLiteral("comments"), QJsonObject{{QStringLiteral("totalCount"), comments.size()}, {QStringLiteral("nodes"), shown}});
    QJsonArray assignees;
    for (const auto &a : item.value(QStringLiteral("assignees")).toArray()) {
        assignees << actor(source, {{QStringLiteral("user"), a}});
    }
    node.insert(QStringLiteral("assignees"), QJsonObject{{QStringLiteral("nodes"), assignees}});
    if (!item.value(QStringLiteral("pull_request")).isObject()) {
        // the item page tells pull requests by their reviews
        node.remove(QStringLiteral("reviews"));
        return node;
    }
    node.insert(QStringLiteral("headRefOid"), pull.value(QStringLiteral("head")).toObject().value(QStringLiteral("sha")).toString());
    // the recorded base moves with the branch, the merge base does not
    node.insert(QStringLiteral("baseRefOid"), pull.value(QStringLiteral("merge_base")).toString());
    node.insert(QStringLiteral("baseRefName"), pull.value(QStringLiteral("base")).toObject().value(QStringLiteral("ref")).toString());
    return node;
}

QJsonObject Forgejo::userNode(const QString &host, const QJsonObject &user)
{
    const QUrl avatar(user.value(QStringLiteral("avatar_url")).toString());
    const bool own = avatar.scheme() == QLatin1String("https") && avatar.userInfo().isEmpty()
        && normalizeHost(avatar.port() == -1 ? avatar.host() : QStringLiteral("%1:%2").arg(avatar.host()).arg(avatar.port())) == host;
    return {{QStringLiteral("name"), user.value(QStringLiteral("full_name"))},
            {QStringLiteral("location"), user.value(QStringLiteral("location"))},
            {QStringLiteral("bio"), user.value(QStringLiteral("description"))},
            {QStringLiteral("createdAt"), user.value(QStringLiteral("created"))},
            {QStringLiteral("avatarUrl"), own ? avatar.toString(QUrl::FullyEncoded) : QString()}};
}

Forgejo::Rename Forgejo::renameHost(QSqlDatabase db, const QString &from, const QString &to)
{
    if (from == to || from == github || to == github || normalizeHost(from) != from || normalizeHost(to) != to) {
        return Rename::Failed;
    }
    const QString suffix = QLatin1Char('@') + from;
    const auto run = [&db](const QString &sql, const QVariantList &values) {
        QSqlQuery q(db);
        q.prepare(sql);
        for (const auto &value : values) {
            q.addBindValue(value);
        }
        if (!q.exec()) {
            qWarning() << "Changing the address failed:" << q.lastError().text();
            return false;
        }
        return true;
    };
    if (!db.transaction()) {
        return Rename::Failed;
    }
    {
        // the unique constraint would silently skip such rows
        QSqlQuery conflict(db);
        conflict.prepare(QStringLiteral("SELECT 1 FROM repos a JOIN repos b ON a.owner = b.owner COLLATE NOCASE AND a.name = b.name COLLATE NOCASE WHERE a.host = ? AND b.host = ?"));
        conflict.addBindValue(from);
        conflict.addBindValue(to);
        if (!conflict.exec() || conflict.next()) {
            conflict.finish();
            db.rollback();
            return Rename::Conflict;
        }
    }
    bool ok = run(QStringLiteral("UPDATE repos SET host = ? WHERE host = ?"), {to, from});
    for (const auto &[table, column] : {std::pair{"items", "author"}, std::pair{"participation", "login"}, std::pair{"people", "login"}}) {
        ok = ok
            && run(QStringLiteral("UPDATE OR REPLACE %1 SET %2 = substr(%2, 1, length(%2) - ?) || ? WHERE substr(%2, -?) = ?").arg(QLatin1String(table), QLatin1String(column)),
                   {suffix.size(), QString(QLatin1Char('@') + to), suffix.size(), suffix});
    }
    ok = ok && run(QStringLiteral("UPDATE notifications SET host = ? WHERE host = ?"), {to, from});
    const QString prefix = from + QLatin1Char('/');
    for (const char *table : {"notifications", "notifications_done", "notifications_seen"}) {
        ok = ok
            && run(QStringLiteral("UPDATE OR REPLACE %1 SET thread_id = ? || substr(thread_id, ?) WHERE substr(thread_id, 1, ?) = ?").arg(QLatin1String(table)),
                   {QString(to + QLatin1Char('/')), prefix.size() + 1, prefix.size(), prefix});
    }
    for (const char *table : {"analyses", "analysis_followups"}) {
        ok = ok
            && run(QStringLiteral("UPDATE OR REPLACE %1 SET repo_owner = ? || substr(repo_owner, ?) WHERE substr(repo_owner, 1, ?) = ?").arg(QLatin1String(table)),
                   {QString(to + QLatin1Char('/')), prefix.size() + 1, prefix.size(), prefix});
    }
    QList<std::pair<int, QString>> views;
    QSqlQuery q(db);
    ok = ok && q.exec(QStringLiteral("SELECT id, excluded_authors FROM views"));
    while (ok && q.next()) {
        QJsonArray authors;
        for (const auto &v : QJsonDocument::fromJson(q.value(1).toByteArray()).array()) {
            const QString login = v.toString();
            authors << (login.endsWith(suffix, Qt::CaseInsensitive) ? qualifiedLogin(to, bareLogin(login)) : login);
        }
        views << std::pair{q.value(0).toInt(), QString::fromUtf8(QJsonDocument(authors).toJson(QJsonDocument::Compact))};
    }
    q.finish();
    for (const auto &[id, authors] : std::as_const(views)) {
        ok = ok && run(QStringLiteral("UPDATE views SET excluded_authors = ? WHERE id = ?"), {authors, id});
    }
    if (!ok || !db.commit()) {
        db.rollback();
        return Rename::Failed;
    }
    return Rename::Ok;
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
