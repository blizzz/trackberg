// SPDX-License-Identifier: GPL-3.0-or-later
#include "inbox.h"
#include "forgejo.h"
#include "sync.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>

namespace
{
const QStringList qualifiers{QStringLiteral("repo"), QStringLiteral("org"), QStringLiteral("reason"), QStringLiteral("author"), QStringLiteral("from"), QStringLiteral("label"), QStringLiteral("is")};
const QStringList isValues{QStringLiteral("pr"), QStringLiteral("issue"), QStringLiteral("release"), QStringLiteral("open"), QStringLiteral("closed"), QStringLiteral("merged"), QStringLiteral("draft"), QStringLiteral("unread")};

QStringList tokenize(const QString &text)
{
    QStringList tokens;
    QString current;
    bool quoted = false;
    for (const QChar c : text) {
        if (c == QLatin1Char('"')) {
            quoted = !quoted;
        } else if (c.isSpace() && !quoted) {
            if (!current.isEmpty()) {
                tokens << current;
            }
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.isEmpty()) {
        tokens << current;
    }
    return tokens;
}

// from:partners, from:companies, from:bots … mean the same as the singular
QString normalizedCategory(const QString &value)
{
    QString v = value.toLower();
    if (v == QLatin1String("companies")) {
        return QStringLiteral("company");
    }
    if (v.endsWith(QLatin1Char('s'))) {
        v.chop(1);
    }
    return v;
}

// GitHub's web filters write reasons with dashes, the API with underscores
QString normalizedReason(const QString &reason)
{
    return reason.toLower().replace(QLatin1Char('-'), QLatin1Char('_'));
}

bool equal(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

bool termMatches(const Inbox::Thread &t, const Inbox::Term &term)
{
    const QString &v = term.value;
    if (term.key == QLatin1String("repo")) {
        return v.contains(QLatin1Char('/')) ? equal(v, t.owner + QLatin1Char('/') + t.repo) : equal(v, t.repo);
    }
    if (term.key == QLatin1String("org")) {
        return equal(v, t.owner);
    }
    if (term.key == QLatin1String("reason")) {
        return normalizedReason(v) == t.reason;
    }
    if (term.key == QLatin1String("author")) {
        return t.known && equal(v, t.author);
    }
    if (term.key == QLatin1String("from")) {
        return v == t.category;
    }
    if (term.key == QLatin1String("label")) {
        return std::any_of(t.labels.cbegin(), t.labels.cend(), [&v](const QString &l) {
            return equal(l, v);
        });
    }
    if (term.key == QLatin1String("is")) {
        const QString is = v.toLower();
        if (is == QLatin1String("pr")) {
            return t.type == QLatin1String("PullRequest");
        }
        if (is == QLatin1String("issue")) {
            return t.type == QLatin1String("Issue");
        }
        if (is == QLatin1String("release")) {
            return t.type == QLatin1String("Release");
        }
        if (is == QLatin1String("unread")) {
            return t.unread;
        }
        if (is == QLatin1String("open")) {
            return t.known && (t.state == QLatin1String("open") || t.state == QLatin1String("draft"));
        }
        if (is == QLatin1String("draft")) {
            return t.known && t.state == QLatin1String("draft");
        }
        if (is == QLatin1String("closed")) {
            return t.known && (t.state == QLatin1String("closed") || t.state == QLatin1String("merged"));
        }
        return t.known && t.state == QLatin1String("merged");
    }
    return t.title.contains(v, Qt::CaseInsensitive);
}

bool wordMatches(const Inbox::Thread &t, const QString &word)
{
    return t.title.contains(word, Qt::CaseInsensitive) || t.author.contains(word, Qt::CaseInsensitive)
        || (t.number > 0 && QString::number(t.number) == (word.startsWith(QLatin1Char('#')) ? word.mid(1) : word));
}

// quoted, so nothing in it is FTS5 syntax; numbers have to match as a whole
QString ftsPhrase(const QString &word)
{
    static const QRegularExpression number(QStringLiteral("^#?\\d+$"));
    return QLatin1Char('"') + QString(word).replace(QLatin1Char('"'), QLatin1String("\"\"")) + (number.match(word).hasMatch() ? QLatin1String("\"") : QLatin1String("\"*"));
}

QStringList bodyWords(const Inbox::Query &query)
{
    QStringList words;
    for (const auto &terms : query.alternatives) {
        for (const auto &term : terms) {
            if (term.key == QLatin1String("text") && !term.negated && term.value.size() > 1 && !words.contains(term.value)) {
                words << term.value;
            }
        }
    }
    return words;
}

bool alternativeMatches(const Inbox::Thread &t, const QList<Inbox::Term> &terms, const Inbox::Query &query)
{
    QHash<QString, bool> anyOf;
    for (const auto &term : terms) {
        if (query.search && term.key == QLatin1String("text")) {
            const bool inBody = !term.negated && t.repoId > 0 && t.number > 0 && query.bodies.value(term.value).contains(Sync::textKey(t.repoId, t.number));
            if ((inBody || wordMatches(t, term.value)) == term.negated) {
                return false;
            }
            continue;
        }
        if (term.negated) {
            if (termMatches(t, term)) {
                return false;
            }
            continue;
        }
        anyOf[term.key] = anyOf.value(term.key) || termMatches(t, term);
    }
    return std::all_of(anyOf.cbegin(), anyOf.cend(), [](bool b) {
        return b;
    });
}

Inbox::Query parseQuery(const QString &text, bool search)
{
    using namespace Inbox;
    Query query;
    query.search = search;
    QList<Term> current;
    const auto tokens = tokenize(text);
    for (const auto &token : tokens) {
        if (token.compare(QLatin1String("OR"), Qt::CaseInsensitive) == 0) {
            if (current.isEmpty()) {
                query.error = Query::DanglingOr;
                return query;
            }
            query.alternatives << current;
            current.clear();
            continue;
        }
        Term term;
        QString rest = token;
        if (rest.startsWith(QLatin1Char('-')) && rest.size() > 1) {
            term.negated = true;
            rest = rest.mid(1);
        }
        const int colon = rest.indexOf(QLatin1Char(':'));
        if (colon > 0 && (!search || qualifiers.contains(rest.left(colon).toLower()))) {
            term.key = rest.left(colon).toLower();
            term.value = rest.mid(colon + 1);
            if (!qualifiers.contains(term.key)) {
                query.error = Query::UnknownQualifier;
                query.errorArg = term.key;
                return query;
            }
            if (term.value.isEmpty()) {
                query.error = Query::MissingValue;
                query.errorArg = term.key;
                return query;
            }
            if (term.key == QLatin1String("is") && !isValues.contains(term.value.toLower())) {
                query.error = Query::UnsupportedIs;
                query.errorArg = term.value;
                return query;
            }
            if (term.key == QLatin1String("from")) {
                const QString category = normalizedCategory(term.value);
                if (!Stats::categories().contains(category)) {
                    query.error = Query::UnsupportedFrom;
                    query.errorArg = term.value;
                    return query;
                }
                term.value = category;
            }
        } else {
            term.key = QStringLiteral("text");
            term.value = rest;
        }
        current << term;
    }
    if (!current.isEmpty()) {
        query.alternatives << current;
    } else if (!query.alternatives.isEmpty()) {
        query.error = Query::DanglingOr;
    }
    return query;
}

QString stateName(bool open, bool draft, bool merged)
{
    return open ? (draft ? QStringLiteral("draft") : QStringLiteral("open")) : merged ? QStringLiteral("merged") : QStringLiteral("closed");
}
}

Inbox::Query Inbox::parse(const QString &text)
{
    return parseQuery(text, false);
}

Inbox::Query Inbox::parseSearch(const QString &text)
{
    return parseQuery(text, true);
}

void Inbox::findInBodies(const QSqlDatabase &db, Query &query)
{
    query.bodies.clear();
    QSqlQuery q(db);
    q.setForwardOnly(true);
    for (const auto &word : bodyWords(query)) {
        q.prepare(QStringLiteral("SELECT rowid FROM item_text WHERE item_text MATCH ?"));
        q.addBindValue(ftsPhrase(word));
        if (!q.exec()) {
            qWarning() << "Searching descriptions failed:" << q.lastError().text();
            return;
        }
        auto &found = query.bodies[word];
        while (q.next()) {
            found.insert(q.value(0).toLongLong());
        }
    }
}

QString Inbox::snippet(const QSqlDatabase &db, const Thread &thread, const Query &query)
{
    QStringList phrases;
    for (const auto &word : bodyWords(query)) {
        phrases << ftsPhrase(word);
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT snippet(item_text, 0, char(1), char(2), '…', 24) FROM item_text WHERE item_text MATCH ? AND rowid = ?"));
    q.addBindValue(phrases.join(QLatin1String(" OR ")));
    q.addBindValue(Sync::textKey(thread.repoId, thread.number));
    if (phrases.isEmpty() || !q.exec() || !q.next()) {
        return {};
    }
    return q.value(0).toString().simplified().toHtmlEscaped().replace(QChar(1), QLatin1String("<b>")).replace(QChar(2), QLatin1String("</b>"));
}

bool Inbox::matches(const Thread &thread, const Query &query)
{
    if (query.alternatives.isEmpty()) {
        return true;
    }
    return std::any_of(query.alternatives.cbegin(), query.alternatives.cend(), [&](const QList<Term> &terms) {
        return alternativeMatches(thread, terms, query);
    });
}

bool Inbox::usesItemData(const Query &query)
{
    for (const auto &terms : query.alternatives) {
        for (const auto &term : terms) {
            if (term.key == QLatin1String("author") || term.key == QLatin1String("from") || term.key == QLatin1String("label")
                || (term.key == QLatin1String("is") && QStringList{QStringLiteral("open"), QStringLiteral("closed"), QStringLiteral("merged"), QStringLiteral("draft")}.contains(term.value.toLower()))) {
                return true;
            }
        }
    }
    return false;
}

bool Inbox::inScope(const Thread &t, const Stats::Filter &f)
{
    if (!f.repoIds.isEmpty() && !f.repoIds.contains(t.repoId)) {
        return false;
    }
    if (f.hideBots && t.isBot) {
        return false;
    }
    if (f.hideDrafts && t.state == QLatin1String("draft")) {
        return false;
    }
    if (t.known && f.excludedAuthors.contains(t.author, Qt::CaseInsensitive)) {
        return false;
    }
    if (!t.category.isEmpty() && f.hiddenCategories.contains(t.category)) {
        return false;
    }
    const auto hasAny = [&t](const QStringList &labels) {
        return std::any_of(labels.cbegin(), labels.cend(), [&t](const QString &l) {
            return t.labels.contains(l, Qt::CaseInsensitive);
        });
    };
    if (!f.includeLabels.isEmpty() && !hasAny(f.includeLabels)) {
        return false;
    }
    return !hasAny(f.excludeLabels);
}

bool Inbox::allowedUrl(const QUrl &url)
{
    static const QRegularExpression path(QStringLiteral("^/notifications(/threads/\\d+(/subscription)?)?$"));
    return url.isValid() && url.scheme() == QLatin1String("https") && url.host() == QLatin1String("api.github.com") && url.port(443) == 443
        && url.userInfo().isEmpty() && !url.hasFragment() && path.match(url.path(QUrl::FullyEncoded)).hasMatch();
}

int Inbox::subjectNumber(const QString &apiUrl)
{
    static const QRegularExpression re(QStringLiteral("^https://api\\.github\\.com/repos/[^/]+/[^/]+/(?:issues|pulls)/(\\d+)$"));
    const auto m = re.match(apiUrl);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

QString Inbox::htmlUrl(const Thread &t)
{
    if (t.host != Forgejo::github) {
        const bool isPr = t.type == QLatin1String("PullRequest");
        return t.number > 0 && (isPr || t.type == QLatin1String("Issue")) ? Forgejo::itemUrl({t.host, t.owner, t.repo}, isPr, t.number)
                                                                         : QStringLiteral("https://%1/%2/%3").arg(t.host, t.owner, t.repo);
    }
    const QString repo = QStringLiteral("https://github.com/%1/%2").arg(t.owner, t.repo);
    if (t.number > 0 && t.type == QLatin1String("Issue")) {
        return repo + QStringLiteral("/issues/%1").arg(t.number);
    }
    if (t.number > 0 && t.type == QLatin1String("PullRequest")) {
        return repo + QStringLiteral("/pull/%1").arg(t.number);
    }
    if (t.type == QLatin1String("Release")) {
        return repo + QStringLiteral("/releases");
    }
    if (t.type == QLatin1String("RepositoryDependabotAlertsThread")) {
        return repo + QStringLiteral("/security/dependabot");
    }
    if (t.type == QLatin1String("RepositoryAdvisory")) {
        return repo + QStringLiteral("/security/advisories");
    }
    if (t.type == QLatin1String("Discussion")) {
        return repo + QStringLiteral("/discussions");
    }
    return repo;
}

Inbox::Thread Inbox::fromJson(const QJsonObject &json)
{
    const auto repository = json.value(QStringLiteral("repository")).toObject();
    const auto subject = json.value(QStringLiteral("subject")).toObject();
    Thread t;
    t.id = json.value(QStringLiteral("id")).toString();
    t.owner = repository.value(QStringLiteral("owner")).toObject().value(QStringLiteral("login")).toString();
    t.repo = repository.value(QStringLiteral("name")).toString();
    t.type = subject.value(QStringLiteral("type")).toString();
    t.title = subject.value(QStringLiteral("title")).toString();
    t.number = subjectNumber(subject.value(QStringLiteral("url")).toString());
    t.reason = json.value(QStringLiteral("reason")).toString();
    t.unread = json.value(QStringLiteral("unread")).toBool(true);
    t.updated = QDateTime::fromString(json.value(QStringLiteral("updated_at")).toString(), Qt::ISODate).toSecsSinceEpoch();
    return t;
}

std::optional<Inbox::Thread> Inbox::fromForgejo(const QString &host, const QJsonObject &json)
{
    const auto repository = json.value(QStringLiteral("repository")).toObject();
    const auto subject = json.value(QStringLiteral("subject")).toObject();
    const qint64 id = json.value(QStringLiteral("id")).toInteger();
    Thread t;
    t.host = host;
    t.id = host + QLatin1Char('/') + QString::number(id);
    t.owner = repository.value(QStringLiteral("owner")).toObject().value(QStringLiteral("login")).toString();
    t.repo = repository.value(QStringLiteral("name")).toString();
    // the names end up in addresses
    if (id <= 0 || t.owner.size() > 255 || t.repo.size() > 255 || !Forgejo::validName(t.owner) || !Forgejo::validName(t.repo)
        || !Forgejo::apiUrl(host, {QStringLiteral("repos"), t.owner, t.repo}).isValid()) {
        return {};
    }
    t.type = subject.value(QStringLiteral("type")).toString(QStringLiteral("")).left(100);
    if (t.type == QLatin1String("Pull")) {
        t.type = QStringLiteral("PullRequest");
    }
    static const QRegularExpression number(QStringLiteral("/(?:issues|pulls)/(\\d+)$"));
    t.number = number.match(subject.value(QStringLiteral("url")).toString()).captured(1).toInt();
    t.title = subject.value(QStringLiteral("title")).toString(QStringLiteral("")).left(500);
    t.unread = json.value(QStringLiteral("unread")).toBool(true);
    t.updated = Sync::ts(json.value(QStringLiteral("updated_at")));
    return t;
}

QString Inbox::threadHost(const QString &threadId)
{
    const auto slash = threadId.indexOf(QLatin1Char('/'));
    return slash < 0 ? Forgejo::github : threadId.left(slash);
}

qint64 Inbox::threadNumber(const QString &threadId)
{
    return std::max(threadId.section(QLatin1Char('/'), -1).toLongLong(), 0LL);
}

QHash<QString, Inbox::RemoteItem> &Inbox::remoteItems()
{
    static QHash<QString, RemoteItem> items;
    return items;
}

QString Inbox::remoteKey(const Thread &t)
{
    return QStringLiteral("%1/%2/%3#%4/%5@%6").arg(t.host, t.owner, t.repo).arg(t.number).arg(t.id).arg(t.updated).toLower();
}

void Inbox::storeRemote(const QString &key, const RemoteItem &item)
{
    const QString prefix = key.left(key.lastIndexOf(QLatin1Char('@')) + 1);
    remoteItems().removeIf([&prefix](const auto &entry) {
        return entry.key().startsWith(prefix);
    });
    remoteItems().insert(key, item);
}

bool Inbox::needsRemote(const Thread &t)
{
    return !t.known && t.number > 0 && (t.type == QLatin1String("PullRequest") || t.type == QLatin1String("Issue")) && !remoteItems().contains(remoteKey(t));
}

void Inbox::enrich(QList<Thread> &threads)
{
    for (auto &t : threads) {
        if (t.known) {
            continue;
        }
        const auto it = remoteItems().constFind(remoteKey(t));
        if (it != remoteItems().cend() && it->found) {
            t.known = true;
            t.state = it->state;
            t.author = it->author;
            t.isBot = it->isBot;
            t.labels = it->labels;
        }
    }
}

void Inbox::categorize(QList<Thread> &threads, const QHash<QString, QString> &people)
{
    for (auto &t : threads) {
        if (t.known) {
            t.category = Stats::category(people, t.author, t.isBot);
        }
    }
}

Inbox::Diff Inbox::diff(const QStringList &from, const QStringList &to)
{
    Diff d;
    const QSet<QString> toSet(to.cbegin(), to.cend());
    const QSet<QString> fromSet(from.cbegin(), from.cend());
    QStringList kept;
    for (int i = from.size() - 1; i >= 0; --i) {
        if (!toSet.contains(from[i])) {
            d.removals << i;
        }
    }
    for (const auto &id : from) {
        if (toSet.contains(id)) {
            kept << id;
        }
    }
    QStringList keptInTo;
    for (int i = 0; i < to.size(); ++i) {
        if (fromSet.contains(to[i])) {
            keptInTo << to[i];
        } else {
            d.insertions << i;
        }
    }
    d.reordered = kept != keptInTo;
    return d;
}

namespace
{
bool insertThreads(QSqlQuery &q, const QList<Inbox::Thread> &threads)
{
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO notifications (thread_id, repo_owner, repo_name, subject_type, number, title, reason, updated_at, unread, host) VALUES (?,?,?,?,?,?,?,?,?,?)"));
    for (const auto &t : threads) {
        q.addBindValue(t.id);
        q.addBindValue(t.owner);
        q.addBindValue(t.repo);
        q.addBindValue(t.type);
        q.addBindValue(t.number > 0 ? QVariant(t.number) : QVariant(QMetaType::fromType<int>()));
        q.addBindValue(t.title);
        // a null string would violate NOT NULL
        q.addBindValue(t.reason.isNull() ? QStringLiteral("") : t.reason);
        q.addBindValue(t.updated);
        q.addBindValue(t.unread);
        q.addBindValue(t.host);
        if (!q.exec()) {
            return false;
        }
    }
    return true;
}

bool runForHost(QSqlQuery &q, const char *sql, const QString &host)
{
    q.prepare(QString::fromLatin1(sql));
    q.addBindValue(host);
    return q.exec();
}

// records what was seen unread and forgets threads that are no longer listed
bool finishStoring(QSqlDatabase &db, QSqlQuery &q, bool ok)
{
    ok = ok && q.exec(QStringLiteral("INSERT OR REPLACE INTO notifications_seen (thread_id, updated_at) SELECT thread_id, updated_at FROM notifications WHERE unread"));
    ok = ok && q.exec(QStringLiteral("DELETE FROM notifications_done WHERE thread_id NOT IN (SELECT thread_id FROM notifications)"));
    ok = ok && q.exec(QStringLiteral("DELETE FROM notifications_seen WHERE thread_id NOT IN (SELECT thread_id FROM notifications)"));
    if (!ok) {
        qWarning() << "Storing notifications failed:" << q.lastError().text();
        db.rollback();
        return false;
    }
    return db.commit();
}
}

bool Inbox::replaceAll(const QSqlDatabase &db, const QList<Thread> &threads)
{
    QSqlDatabase conn = db;
    conn.transaction();
    QSqlQuery q(conn);
    const bool ok = runForHost(q, "DELETE FROM notifications WHERE host = ?", Forgejo::github) && insertThreads(q, threads);
    return finishStoring(conn, q, ok);
}

bool Inbox::storeUnread(const QSqlDatabase &db, const QString &host, const QList<Thread> &threads)
{
    QSqlDatabase conn = db;
    conn.transaction();
    QSqlQuery q(conn);
    const bool ok = runForHost(q, "UPDATE notifications SET unread = 0 WHERE host = ?", host) && insertThreads(q, threads)
        && runForHost(q, "DELETE FROM notifications WHERE host = ? AND NOT unread AND updated_at < CAST(strftime('%s', 'now') AS INTEGER) - 90 * 86400", host);
    return finishStoring(conn, q, ok);
}

bool Inbox::removeHost(const QSqlDatabase &db, const QString &host)
{
    QSqlDatabase conn = db;
    conn.transaction();
    QSqlQuery q(conn);
    return finishStoring(conn, q, runForHost(q, "DELETE FROM notifications WHERE host = ?", host));
}

bool Inbox::markDone(const QSqlDatabase &db, const QStringList &threadIds)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO notifications_done (thread_id, updated_at) SELECT thread_id, updated_at FROM notifications WHERE thread_id = ?"));
    for (const auto &id : threadIds) {
        q.addBindValue(id);
        if (!q.exec()) {
            return false;
        }
    }
    return true;
}

QList<Inbox::Thread> Inbox::load(const QSqlDatabase &db)
{
    QList<Thread> result;
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT n.thread_id, n.repo_owner, n.repo_name, n.subject_type, n.number, n.title, n.reason, n.updated_at,"
                               " r.id, i.number IS NOT NULL, i.closed_at IS NULL, i.merged_at IS NOT NULL, i.author, i.author_is_bot, i.is_draft,"
                               " (SELECT group_concat(l.label, char(31)) FROM item_labels l WHERE l.repo_id = i.repo_id AND l.number = i.number),"
                               " n.unread, s.updated_at, n.host"
                               " FROM notifications n"
                               " JOIN notifications_seen s ON s.thread_id = n.thread_id"
                               " LEFT JOIN repos r ON r.host = n.host AND r.owner = n.repo_owner COLLATE NOCASE AND r.name = n.repo_name COLLATE NOCASE"
                               " AND r.id IN (SELECT repo_id FROM bucket_repos)"
                               " LEFT JOIN items i ON i.repo_id = r.id AND i.number = n.number"
                               " WHERE NOT EXISTS (SELECT 1 FROM notifications_done d WHERE d.thread_id = n.thread_id AND d.updated_at >= s.updated_at)"
                               " ORDER BY s.updated_at DESC, n.updated_at DESC, n.thread_id DESC"))) {
        qWarning() << "Loading notifications failed:" << q.lastError().text();
        return result;
    }
    while (q.next()) {
        Thread t;
        t.id = q.value(0).toString();
        t.owner = q.value(1).toString();
        t.repo = q.value(2).toString();
        t.type = q.value(3).toString();
        t.number = q.value(4).toInt();
        t.title = q.value(5).toString();
        t.reason = q.value(6).toString();
        t.updated = q.value(7).toLongLong();
        t.unread = q.value(16).toBool();
        t.activity = q.value(17).toLongLong();
        t.host = q.value(18).toString();
        t.repoId = q.value(8).toInt();
        t.known = q.value(9).toBool();
        if (t.known) {
            t.state = stateName(q.value(10).toBool(), q.value(14).toBool(), q.value(11).toBool());
            t.author = q.value(12).toString();
            t.isBot = q.value(13).toBool();
            const QString labels = q.value(15).toString();
            if (!labels.isEmpty()) {
                t.labels = labels.split(QChar(31));
            }
        }
        result << t;
    }
    return result;
}

QList<Inbox::Thread> Inbox::loadEverything(const QSqlDatabase &db)
{
    QList<Thread> result;
    QHash<std::pair<int, int>, qsizetype> notified;
    for (const auto &t : load(db)) {
        const std::pair key(t.repoId, t.number);
        if (t.known && notified.contains(key)) {
            continue;
        }
        if (t.known) {
            notified.insert(key, result.size());
        }
        result << t;
    }
    QSqlQuery q(db);
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT r.id, r.host, r.owner, r.name, i.number, i.is_pr, i.title, i.author, i.author_is_bot, i.updated_at,"
                               " i.closed_at IS NULL, i.is_draft, i.merged_at IS NOT NULL,"
                               " (SELECT group_concat(l.label, char(31)) FROM item_labels l WHERE l.repo_id = i.repo_id AND l.number = i.number)"
                               " FROM items i JOIN repos r ON r.id = i.repo_id WHERE r.id IN (SELECT repo_id FROM bucket_repos)"))) {
        qWarning() << "Loading items failed:" << q.lastError().text();
        return result;
    }
    while (q.next()) {
        const auto it = notified.constFind({q.value(0).toInt(), q.value(4).toInt()});
        if (it != notified.cend()) {
            // the item's time, so marking the notification as done does not move the row
            result[*it].activity = q.value(9).toLongLong();
            continue;
        }
        Thread t;
        t.unread = false;
        t.known = true;
        t.repoId = q.value(0).toInt();
        t.host = q.value(1).toString();
        t.owner = q.value(2).toString();
        t.repo = q.value(3).toString();
        t.number = q.value(4).toInt();
        t.type = q.value(5).toBool() ? QStringLiteral("PullRequest") : QStringLiteral("Issue");
        t.title = q.value(6).toString();
        t.author = q.value(7).toString();
        t.isBot = q.value(8).toBool();
        t.updated = t.activity = q.value(9).toLongLong();
        t.state = stateName(q.value(10).toBool(), q.value(11).toBool(), q.value(12).toBool());
        t.labels = q.value(13).toString().split(QChar(31), Qt::SkipEmptyParts);
        result << t;
    }
    std::stable_sort(result.begin(), result.end(), [](const Thread &a, const Thread &b) {
        return a.activity > b.activity;
    });
    return result;
}
