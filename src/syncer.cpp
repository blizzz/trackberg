// SPDX-License-Identifier: GPL-3.0-or-later
#include "syncer.h"
#include "forgejo.h"
#include "inbox.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <qt6keychain/keychain.h>

namespace
{
const auto keychainService = QStringLiteral("trackberg");
const auto keychainKey = QStringLiteral("github-token");
constexpr int concurrency = 3;
constexpr qint64 watermarkMargin = 10 * 60;
constexpr int minPageSize = 10;
constexpr int forgejoPageSize = 50;

const auto itemFields = QStringLiteral("number title state createdAt closedAt updatedAt author { __typename login } labels(first: 30) { nodes { name } }");

QString connectionQuery(bool isPr)
{
    const QString connection = isPr ? QStringLiteral("pullRequests(first: $first") : QStringLiteral("issues(first: $first");
    const QString commentFields = QStringLiteral("(%1: 20) { nodes { createdAt author { __typename login } } }");
    const QString reviewFields = QStringLiteral("(%1: 20) { nodes { submittedAt state author { __typename login } } }");
    const QString comments = QStringLiteral(" comments") + commentFields.arg(QStringLiteral("first")) + QStringLiteral(" lastComments: comments") + commentFields.arg(QStringLiteral("last"));
    const QString extra = isPr ? QStringLiteral(" mergedAt isDraft reviews") + reviewFields.arg(QStringLiteral("first")) + QStringLiteral(" lastReviews: reviews") + reviewFields.arg(QStringLiteral("last")) + comments : comments;
    return QStringLiteral(
               "query($owner: String!, $name: String!, $first: Int!, $cursor: String, $field: IssueOrderField!, $dir: OrderDirection!) {"
               " repository(owner: $owner, name: $name) { issueTotal: issues { totalCount } prTotal: pullRequests { totalCount } %1, after: $cursor, orderBy: {field: $field, direction: $dir}) {"
               " pageInfo { hasNextPage endCursor } nodes { %2%3 } } } }")
        .arg(connection, itemFields, extra);
}

QVariantMap readRepoState(int repoId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT r.last_sync, r.last_error,"
                             " (SELECT COUNT(*) FROM items i WHERE i.repo_id = r.id),"
                             " COALESCE(r.issue_total, 0) + COALESCE(r.pr_total, 0),"
                             " (SELECT COUNT(*) FROM sync_state s WHERE s.repo_id = r.id AND s.full_done = 1)"
                             " FROM repos r WHERE r.id = ?"));
    q.addBindValue(repoId);
    if (!q.exec() || !q.next()) {
        return {};
    }
    const QString error = q.value(1).toString();
    return {
        {QStringLiteral("state"), !error.isEmpty() ? QStringLiteral("error") : q.value(0).isNull() ? QStringLiteral("new") : QStringLiteral("ok")},
        {QStringLiteral("lastSync"), q.value(0).isNull() ? QVariant() : QVariant(QDateTime::fromSecsSinceEpoch(q.value(0).toLongLong()))},
        {QStringLiteral("error"), error},
        {QStringLiteral("fetched"), q.value(2).toInt()},
        {QStringLiteral("total"), q.value(3).toInt()},
        {QStringLiteral("fullDone"), q.value(4).toInt() == 2},
    };
}

std::pair<QString, QString> repoName(int repoId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT owner, name FROM repos WHERE id = ?"));
    q.addBindValue(repoId);
    if (q.exec() && q.next()) {
        return {q.value(0).toString(), q.value(1).toString()};
    }
    return {};
}

const auto detailFields = QStringLiteral(
    "title state url body createdAt closedAt author { login } assignees(first: 20) { nodes { login } }"
    " comments(first: 100) { totalCount nodes { author { login } createdAt body } }");

}

Syncer::Syncer(QObject *parent)
    : QObject(parent)
{
    connect(&m_client, &GithubClient::waiting, this, &Syncer::setStatus);
    connect(&m_forgejo, &ForgejoClient::waiting, this, &Syncer::setStatus);
    connect(&m_timer, &QTimer::timeout, this, &Syncer::syncNow);
    loadRepoStates();

    auto *job = new QKeychain::ReadPasswordJob(keychainService, this);
    job->setKey(keychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            m_client.setToken(job->textData());
            Q_EMIT hasTokenChanged();
            syncNow();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setKeychainError(i18n("Cannot read token from the keychain: %1", job->errorString()));
            setStatus(m_keychainError);
        }
    });
    job->start();
}

bool Syncer::running() const
{
    return m_workers > 0;
}

QString Syncer::status() const
{
    return m_status;
}

QString Syncer::keychainError() const
{
    return m_keychainError;
}

void Syncer::setKeychainError(const QString &error)
{
    if (m_keychainError != error) {
        m_keychainError = error;
        Q_EMIT keychainErrorChanged();
    }
}

bool Syncer::hasToken() const
{
    return m_client.hasToken();
}

int Syncer::intervalMinutes() const
{
    return m_timer.interval() / 60000;
}

void Syncer::setIntervalMinutes(int minutes)
{
    minutes = std::max(minutes, 1);
    if (m_timer.isActive() && intervalMinutes() == minutes) {
        return;
    }
    m_timer.start(minutes * 60000);
    Q_EMIT intervalMinutesChanged();
}

QVariantMap Syncer::repoStates() const
{
    return m_repoStates;
}

void Syncer::loadRepoStates()
{
    m_repoStates.clear();
    QSqlQuery q(QStringLiteral("SELECT id FROM repos"));
    while (q.next()) {
        m_repoStates.insert(q.value(0).toString(), readRepoState(q.value(0).toInt()));
    }
    Q_EMIT repoStatesChanged();
}

void Syncer::setRepoState(int repoId, const QString &state)
{
    auto map = readRepoState(repoId);
    if (!state.isEmpty()) {
        map.insert(QStringLiteral("state"), state);
    }
    m_repoStates.insert(QString::number(repoId), map);
    Q_EMIT repoStatesChanged();
}

QString Syncer::repoStatusText(int repoId) const
{
    const auto map = m_repoStates.value(QString::number(repoId)).toMap();
    const QString state = map.value(QStringLiteral("state")).toString();
    const int fetched = map.value(QStringLiteral("fetched")).toInt();
    const int total = map.value(QStringLiteral("total")).toInt();
    QStringList parts;
    if (state == QLatin1String("queued")) {
        parts << i18n("Waiting to sync");
    } else if (state == QLatin1String("syncing")) {
        parts << (map.value(QStringLiteral("fullDone")).toBool() ? i18n("Updating…")
                      : total > 0                                 ? i18n("First sync: %1 of %2 items", fetched, total)
                                                                  : i18n("First sync: %1 items", fetched));
    }
    const auto lastSync = map.value(QStringLiteral("lastSync")).toDateTime();
    parts << (lastSync.isValid() ? i18n("Last synced %1", QLocale().toString(lastSync, QLocale::ShortFormat)) : i18n("Not synced yet"));
    const QString error = map.value(QStringLiteral("error")).toString();
    if (!error.isEmpty()) {
        parts << i18n("Error: %1", error);
    }
    return parts.join(QStringLiteral(" · "));
}

bool Syncer::failed() const
{
    return !m_errors.isEmpty();
}

void Syncer::setStatus(const QString &status)
{
    m_status = status;
    Q_EMIT statusChanged();
}

void Syncer::setToken(const QString &token)
{
    m_client.setToken(token);
    Q_EMIT hasTokenChanged();

    auto *job = new QKeychain::WritePasswordJob(keychainService, this);
    job->setKey(keychainKey);
    job->setTextData(token.trimmed());
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() != QKeychain::NoError) {
            setKeychainError(i18n("Cannot store token in the keychain: %1", job->errorString()));
            setStatus(m_keychainError);
        } else {
            setKeychainError({});
        }
    });
    job->start();
    syncNow();
}

void Syncer::syncNow()
{
    if (running()) {
        return;
    }
    m_queue.clear();
    m_errors.clear();
    QSqlQuery q(QStringLiteral("SELECT DISTINCT r.id, r.host, r.owner, r.name FROM repos r JOIN bucket_repos b ON b.repo_id = r.id ORDER BY r.id"));
    while (q.next()) {
        const Repo repo{q.value(0).toInt(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString()};
        if (repo.host != Forgejo::github || hasToken()) {
            m_queue << repo;
        }
    }
    m_total = m_queue.size();
    m_done = 0;
    if (m_queue.isEmpty()) {
        return;
    }
    loadRepoStates();
    for (const auto &repo : std::as_const(m_queue)) {
        auto map = m_repoStates.value(QString::number(repo.id)).toMap();
        map.insert(QStringLiteral("state"), QStringLiteral("queued"));
        m_repoStates.insert(QString::number(repo.id), map);
    }
    Q_EMIT repoStatesChanged();
    setStatus(i18n("Syncing… %1 of %2 repositories done", 0, m_total));
    m_workers = std::min<int>(concurrency, m_queue.size());
    Q_EMIT runningChanged();
    for (int i = 0; i < m_workers; ++i) {
        worker();
    }
}

QCoro::Task<> Syncer::worker()
{
    while (!m_queue.isEmpty()) {
        const Repo repo = m_queue.takeFirst();
        setRepoState(repo.id, QStringLiteral("syncing"));
        QString error;
        for (bool isPr : {false, true}) {
            error = co_await (repo.host == Forgejo::github ? syncConnection(repo, isPr) : syncForgejo(repo, isPr));
            if (!error.isEmpty()) {
                m_errors << QStringLiteral("%1/%2: %3").arg(repo.owner, repo.name, error);
                break;
            }
        }
        if (error.isEmpty() && repo.host == Forgejo::github) {
            error = co_await syncDrafts(repo);
            if (!error.isEmpty()) {
                m_errors << QStringLiteral("%1/%2: %3").arg(repo.owner, repo.name, error);
            }
        }
        QSqlQuery result;
        if (error.isEmpty()) {
            result.prepare(QStringLiteral("UPDATE repos SET last_sync = ?, last_error = NULL WHERE id = ?"));
            result.addBindValue(QDateTime::currentSecsSinceEpoch());
        } else {
            result.prepare(QStringLiteral("UPDATE repos SET last_error = ? WHERE id = ?"));
            result.addBindValue(error);
        }
        result.addBindValue(repo.id);
        result.exec();
        setRepoState(repo.id);
        ++m_done;
        if (m_done < m_total) {
            setStatus(i18n("Syncing… %1 of %2 repositories done", m_done, m_total));
        }
        if (std::exchange(m_dirty, false)) {
            Q_EMIT dataChanged();
        }
    }

    if (--m_workers == 0) {
        const auto time = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
        setStatus(m_errors.isEmpty() ? i18n("Last sync at %1", time)
                                     : i18np("Last sync at %2 · %1 repository failed", "Last sync at %2 · %1 repositories failed", m_errors.size(), time));
        Q_EMIT runningChanged();
    }
}

Sync::State Syncer::readState(int repoId, bool isPr)
{
    QSqlQuery state;
    state.prepare(QStringLiteral("SELECT cursor, full_done, watermark FROM sync_state WHERE repo_id = ? AND is_pr = ?"));
    state.addBindValue(repoId);
    state.addBindValue(isPr);
    state.exec();
    Sync::State sync;
    if (state.next()) {
        sync.cursor = state.value(0).toString();
        sync.fullDone = state.value(1).toBool();
        sync.watermark = state.value(2).toLongLong();
    } else {
        // everything updated after the full sync started is picked up by the next incremental run
        sync.watermark = QDateTime::currentSecsSinceEpoch() - watermarkMargin;
        QSqlQuery ins;
        ins.prepare(QStringLiteral("INSERT INTO sync_state (repo_id, is_pr, watermark) VALUES (?, ?, ?)"));
        ins.addBindValue(repoId);
        ins.addBindValue(isPr);
        ins.addBindValue(sync.watermark);
        ins.exec();
    }
    return sync;
}

void Syncer::pageStored(int repoId, bool stored, int pages)
{
    m_dirty = m_dirty || stored;
    if (pages % 10 == 0 && std::exchange(m_dirty, false)) {
        Q_EMIT dataChanged();
    }
    setRepoState(repoId, QStringLiteral("syncing"));
    setStatus(i18n("Syncing… %1 of %2 repositories done", m_done, m_total));
}

QCoro::Task<QString> Syncer::syncForgejo(Repo repo, bool isPr)
{
    const auto db = QSqlDatabase::database();
    auto sync = readState(repo.id, isPr);
    const QStringList base{QStringLiteral("repos"), repo.owner, repo.name};
    const auto listQuery = [](bool pulls, int limit) {
        return QUrlQuery{{QStringLiteral("type"), pulls ? QStringLiteral("pulls") : QStringLiteral("issues")},
                         {QStringLiteral("state"), QStringLiteral("all")},
                         {QStringLiteral("limit"), QString::number(limit)}};
    };

    const auto info = co_await m_forgejo.get(repo.host, base);
    if (!info.error.isEmpty()) {
        co_return info.error;
    }
    const auto enabled = [&info](bool pulls) {
        return info.data.toObject().value(pulls ? QStringLiteral("has_pull_requests") : QStringLiteral("has_issues")).toBool();
    };
    // switched off in the repository: the listing would be a 404; not marked as synced, it may be switched on later
    if (!enabled(isPr)) {
        co_return QString();
    }

    QJsonObject totals;
    if (!sync.fullDone && !isPr) {
        for (bool pulls : {false, true}) {
            if (!enabled(pulls)) {
                continue;
            }
            const auto reply = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("issues")}, listQuery(pulls, 1));
            if (!reply.error.isEmpty()) {
                co_return reply.error;
            }
            totals.insert(pulls ? QStringLiteral("prTotal") : QStringLiteral("issueTotal"), QJsonObject{{QStringLiteral("totalCount"), reply.total}});
        }
    }

    Forgejo::Position position;
    position.since = sync.fullDone ? sync.watermark : sync.cursor.isEmpty() ? 0 : Sync::ts(sync.cursor);
    for (int pages = 1;; ++pages) {
        auto query = listQuery(isPr, forgejoPageSize);
        query.addQueryItem(QStringLiteral("sort"), QStringLiteral("leastupdate"));
        query.addQueryItem(QStringLiteral("since"), Forgejo::cursor(position.since));
        query.addQueryItem(QStringLiteral("page"), QString::number(position.page));
        const auto list = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("issues")}, query);
        if (!list.error.isEmpty()) {
            co_return list.error;
        }
        if (!list.data.isArray()) {
            co_return i18n("Unexpected reply from %1", repo.host);
        }
        const auto items = list.data.toArray();
        if (!Forgejo::sortedByUpdate(items)) {
            co_return i18n("The Forgejo version on %1 is too old: it cannot sort issues by update time", repo.host);
        }
        QJsonArray nodes;
        for (const auto &v : items) {
            const auto item = v.toObject();
            const QString number = QString::number(item.value(QStringLiteral("number")).toInt());
            QJsonArray comments, reviews;
            if (item.value(QStringLiteral("comments")).toInt() > 0) {
                const auto reply = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("issues"), number, QStringLiteral("comments")});
                if (!reply.error.isEmpty()) {
                    co_return reply.error;
                }
                comments = reply.data.toArray();
            }
            bool reviewed = false;
            if (isPr) {
                // the timeline tells whether there are reviews: asking for them has a small rate limit on Codeberg
                const auto reply = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("issues"), number, QStringLiteral("timeline")},
                                                          {{QStringLiteral("limit"), QString::number(forgejoPageSize)}});
                if (!reply.error.isEmpty()) {
                    co_return reply.error;
                }
                const auto events = reply.data.toArray();
                reviewed = reply.hasNext || reply.total > events.size() || Forgejo::hasReview(events);
            }
            for (int page = 1; reviewed; ++page) {
                const auto reply = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("pulls"), number, QStringLiteral("reviews")},
                                                          {{QStringLiteral("limit"), QString::number(forgejoPageSize)}, {QStringLiteral("page"), QString::number(page)}});
                if (!reply.error.isEmpty()) {
                    co_return reply.error;
                }
                const auto entries = reply.data.toArray();
                for (const auto &entry : entries) {
                    reviews << entry;
                }
                if (entries.isEmpty() || reviews.size() >= reply.total) {
                    break;
                }
            }
            nodes << Forgejo::itemNode(repo.host, item, comments, reviews);
        }
        const bool hasNext = list.hasNext && !items.isEmpty();
        if (!items.isEmpty()) {
            position = Forgejo::next(position, Sync::ts(items.last().toObject().value(QStringLiteral("updated_at"))));
        }
        auto repository = totals;
        repository.insert(isPr ? QStringLiteral("pullRequests") : QStringLiteral("issues"),
                          QJsonObject{{QStringLiteral("nodes"), nodes},
                                      {QStringLiteral("pageInfo"), QJsonObject{{QStringLiteral("hasNextPage"), hasNext}, {QStringLiteral("endCursor"), Forgejo::cursor(position.since)}}}});
        const auto page = Sync::applyPage(db, repo.id, isPr, sync, {{QStringLiteral("repository"), repository}});
        if (page.result != Sync::Page::Ok) {
            co_return i18n("Storing items failed");
        }
        pageStored(repo.id, page.stored, pages);
        if (!page.hasNext) {
            co_return QString();
        }
    }
}

QCoro::Task<QString> Syncer::syncConnection(Repo repo, bool isPr)
{
    auto db = QSqlDatabase::database();
    auto sync = readState(repo.id, isPr);
    const QString query = connectionQuery(isPr);
    int pages = 0;
    if (sync.fullDone) {
        sync.cursor.clear();
    }

    int pageSize = isPr ? 50 : 100;
    for (;;) {
        const QJsonObject vars{
            {QStringLiteral("owner"), repo.owner},
            {QStringLiteral("name"), repo.name},
            {QStringLiteral("first"), pageSize},
            {QStringLiteral("cursor"), sync.cursor.isEmpty() ? QJsonValue() : QJsonValue(sync.cursor)},
            {QStringLiteral("field"), sync.fullDone ? QStringLiteral("UPDATED_AT") : QStringLiteral("CREATED_AT")},
            {QStringLiteral("dir"), sync.fullDone ? QStringLiteral("DESC") : QStringLiteral("ASC")},
        };
        const auto reply = co_await m_client.query(query, vars, pageSize <= minPageSize);
        if (reply.timedOut && pageSize > minPageSize) {
            pageSize = std::max(minPageSize, pageSize / 2);
            setStatus(i18n("GitHub timed out on %1/%2, retrying with %3 items per page", repo.owner, repo.name, pageSize));
            continue;
        }
        if (!reply.error.isEmpty()) {
            co_return reply.error;
        }
        const auto page = Sync::applyPage(db, repo.id, isPr, sync, reply.data);
        if (page.result == Sync::Page::NotFound) {
            co_return i18n("Repository not found");
        }
        if (page.result == Sync::Page::StoreFailed) {
            co_return i18n("Storing items failed");
        }
        pageStored(repo.id, page.stored, ++pages);
        if (!page.hasNext) {
            co_return QString();
        }
    }
}

QCoro::Task<QString> Syncer::syncDrafts(Repo repo)
{
    auto db = QSqlDatabase::database();
    QSqlQuery done(db);
    done.prepare(QStringLiteral("SELECT drafts_done FROM repos WHERE id = ?"));
    done.addBindValue(repo.id);
    if (!done.exec() || !done.next() || done.value(0).toBool()) {
        co_return QString();
    }
    QString cursor;
    for (;;) {
        const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!, $cursor: String) { repository(owner: $owner, name: $name) {"
                                                                  " pullRequests(states: OPEN, first: 100, after: $cursor) { pageInfo { hasNextPage endCursor } nodes { number isDraft } } } }"),
                                                   {{QStringLiteral("owner"), repo.owner},
                                                    {QStringLiteral("name"), repo.name},
                                                    {QStringLiteral("cursor"), cursor.isEmpty() ? QJsonValue() : QJsonValue(cursor)}});
        if (!reply.error.isEmpty()) {
            co_return reply.error;
        }
        const auto conn = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("pullRequests")).toObject();
        if (conn.isEmpty()) {
            co_return i18n("Repository not found");
        }
        db.transaction();
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE items SET is_draft = ? WHERE repo_id = ? AND number = ?"));
        for (const auto &v : conn.value(QStringLiteral("nodes")).toArray()) {
            const auto n = v.toObject();
            update.addBindValue(n.value(QStringLiteral("isDraft")).toBool());
            update.addBindValue(repo.id);
            update.addBindValue(n.value(QStringLiteral("number")).toInt());
            update.exec();
            m_dirty = true;
        }
        db.commit();
        const auto pageInfo = conn.value(QStringLiteral("pageInfo")).toObject();
        if (!pageInfo.value(QStringLiteral("hasNextPage")).toBool()) {
            break;
        }
        cursor = pageInfo.value(QStringLiteral("endCursor")).toString();
    }
    done.prepare(QStringLiteral("UPDATE repos SET drafts_done = 1 WHERE id = ?"));
    done.addBindValue(repo.id);
    done.exec();
    co_return QString();
}

void Syncer::validateRepo(const QString &fullName)
{
    doValidate(fullName);
}

QCoro::Task<> Syncer::doValidate(QString fullName)
{
    const auto parts = fullName.trimmed().split(QLatin1Char('/'));
    if (parts.size() != 2 || parts[0].isEmpty() || parts[1].isEmpty()) {
        Q_EMIT repoValidated(fullName, false, {}, i18n("Use the form owner/name"));
        co_return;
    }
    if (!hasToken()) {
        Q_EMIT repoValidated(fullName, false, {}, i18n("Set a GitHub token first"));
        co_return;
    }
    const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { nameWithOwner } }"),
                                               {{QStringLiteral("owner"), parts[0]}, {QStringLiteral("name"), parts[1]}}, true, true);
    const auto canonical = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("nameWithOwner")).toString();
    Q_EMIT repoValidated(fullName, !canonical.isEmpty(), canonical, reply.error);
}

int Syncer::fetchTitles(const QVariantList &items)
{
    const int request = ++m_titlesRequest;
    // deferred: an early result would arrive before the caller knows the request id
    QTimer::singleShot(0, this, [this, request, items] {
        doFetchTitles(request, items);
    });
    return request;
}

QCoro::Task<> Syncer::doFetchTitles(int request, QVariantList items)
{
    if (!hasToken()) {
        Q_EMIT titlesFetched(request, i18n("Set a GitHub token first"));
        co_return;
    }
    QMap<int, QList<int>> byRepo;
    for (const auto &v : std::as_const(items)) {
        const auto map = v.toMap();
        byRepo[map.value(QStringLiteral("repoId")).toInt()] << map.value(QStringLiteral("number")).toInt();
    }
    QString error;
    for (auto it = byRepo.cbegin(); it != byRepo.cend(); ++it) {
        const auto [owner, name] = repoName(it.key());
        for (qsizetype offset = 0; offset < it.value().size(); offset += 100) {
            QStringList aliases;
            for (int number : it.value().mid(offset, 100)) {
                aliases << QStringLiteral("n%1: issueOrPullRequest(number: %1) { ... on Issue { title } ... on PullRequest { title } }").arg(number);
            }
            const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { %1 } }")
                                                           .arg(aliases.join(QLatin1Char(' '))),
                                                       {{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}}, true, true);
            if (!reply.error.isEmpty()) {
                error = reply.error;
            }
            const auto repository = reply.data.value(QStringLiteral("repository")).toObject();
            QSqlQuery update;
            update.prepare(QStringLiteral("UPDATE items SET title = ? WHERE repo_id = ? AND number = ?"));
            for (auto node = repository.constBegin(); node != repository.constEnd(); ++node) {
                const QString title = node.value().toObject().value(QStringLiteral("title")).toString();
                if (title.isEmpty()) {
                    continue;
                }
                update.addBindValue(title);
                update.addBindValue(it.key());
                update.addBindValue(node.key().mid(1).toInt());
                update.exec();
            }
        }
    }
    Q_EMIT titlesFetched(request, error);
}

void Syncer::fetchDetails(int repoId, int number)
{
    doFetchDetails(repoId, number);
}

QCoro::Task<> Syncer::doFetchDetails(int repoId, int number)
{
    if (!hasToken()) {
        Q_EMIT detailsLoaded(repoId, number, {}, i18n("Set a GitHub token first"));
        co_return;
    }
    const auto [owner, name] = repoName(repoId);
    const auto reply = co_await m_client.query(
        QStringLiteral("query($owner: String!, $name: String!, $number: Int!) { repository(owner: $owner, name: $name) { isPrivate"
                       " issueOrPullRequest(number: $number) { ... on Issue { %1 }"
                       " ... on PullRequest { %1 mergedAt isDraft baseRefName baseRefOid headRefOid reviews(first: 50) { nodes { author { login } state submittedAt body } } } } } }")
            .arg(detailFields),
        {{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}, {QStringLiteral("number"), number}}, true, true);
    const auto repository = reply.data.value(QStringLiteral("repository")).toObject();
    const auto details = repository.value(QStringLiteral("issueOrPullRequest")).toObject();
    auto map = details.toVariantMap();
    if (!details.isEmpty()) {
        map.insert({{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}, {QStringLiteral("isPrivate"), repository.value(QStringLiteral("isPrivate")).toBool()}});
    }
    Q_EMIT detailsLoaded(repoId, number, map, details.isEmpty() && reply.error.isEmpty() ? i18n("Not found on GitHub") : reply.error);
}

void Syncer::fetchPrFiles(const QString &owner, const QString &name, int number, const QString &baseOid, const QString &headOid)
{
    doFetchPrFiles(owner, name, number, baseOid, headOid);
}

QCoro::Task<> Syncer::doFetchPrFiles(QString owner, QString name, int number, QString baseOid, QString headOid)
{
    constexpr int maxFiles = 100;
    constexpr qint64 maxFileSize = 1024 * 1024;
    constexpr qint64 maxTotal = 15 * 1024 * 1024;
    const QJsonObject repoVars{{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}};
    auto vars = repoVars;
    vars.insert(QStringLiteral("number"), number);
    const auto list = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!, $number: Int!) { repository(owner: $owner, name: $name) {"
                                                             " pullRequest(number: $number) { files(first: %1) { totalCount nodes { path changeType } } } } }")
                                                  .arg(maxFiles),
                                              vars, true, true);
    const auto files = list.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("pullRequest")).toObject().value(QStringLiteral("files")).toObject();
    if (!list.error.isEmpty() || files.isEmpty()) {
        Q_EMIT prFilesLoaded(owner, name, number, {}, false, list.error.isEmpty() ? i18n("Not found on GitHub") : list.error);
        co_return;
    }
    const auto nodes = files.value(QStringLiteral("nodes")).toArray().toVariantList();
    bool truncated = files.value(QStringLiteral("totalCount")).toInt() > nodes.size();
    QVariantList result;
    qint64 total = 0;
    const auto blobFields = QStringLiteral("{ ... on Blob { text isBinary byteSize } }");
    for (qsizetype offset = 0; offset < nodes.size() && !truncated; offset += 20) {
        QStringList declarations{QStringLiteral("$owner: String!"), QStringLiteral("$name: String!")};
        QStringList aliases;
        auto blobVars = repoVars;
        const auto chunk = nodes.mid(offset, 20);
        for (qsizetype i = 0; i < chunk.size(); ++i) {
            const QString path = chunk[i].toMap().value(QStringLiteral("path")).toString();
            declarations << QStringLiteral("$b%1: String!").arg(i) << QStringLiteral("$h%1: String!").arg(i);
            aliases << QStringLiteral("b%1: object(expression: $b%1) %2 h%1: object(expression: $h%1) %2").arg(i).arg(blobFields);
            blobVars.insert(QStringLiteral("b%1").arg(i), QString(baseOid + QLatin1Char(':') + path));
            blobVars.insert(QStringLiteral("h%1").arg(i), QString(headOid + QLatin1Char(':') + path));
        }
        const auto reply = co_await m_client.query(QStringLiteral("query(%1) { repository(owner: $owner, name: $name) { %2 } }").arg(declarations.join(QStringLiteral(", ")), aliases.join(QLatin1Char(' '))),
                                                   blobVars, true, true);
        if (!reply.error.isEmpty()) {
            Q_EMIT prFilesLoaded(owner, name, number, {}, false, reply.error);
            co_return;
        }
        const auto repository = reply.data.value(QStringLiteral("repository")).toObject();
        for (qsizetype i = 0; i < chunk.size(); ++i) {
            const auto node = chunk[i].toMap();
            const QString changeType = node.value(QStringLiteral("changeType")).toString();
            QVariantMap file{{QStringLiteral("path"), node.value(QStringLiteral("path"))}};
            bool skip = false;
            for (const auto &[alias, field, wanted] : {std::tuple{QStringLiteral("b%1"), QStringLiteral("base"), changeType != QLatin1String("ADDED") && changeType != QLatin1String("RENAMED")},
                                                       std::tuple{QStringLiteral("h%1"), QStringLiteral("head"), changeType != QLatin1String("DELETED")}}) {
                const auto blob = repository.value(alias.arg(i)).toObject();
                if (!wanted || blob.isEmpty()) {
                    continue;
                }
                const qint64 size = blob.value(QStringLiteral("byteSize")).toInteger();
                if (blob.value(QStringLiteral("isBinary")).toBool() || size > maxFileSize || !blob.value(QStringLiteral("text")).isString()) {
                    skip = true;
                    break;
                }
                total += size;
                file.insert(field, blob.value(QStringLiteral("text")).toString());
            }
            if (total > maxTotal) {
                truncated = true;
                break;
            }
            if (!skip) {
                result << file;
            }
        }
    }
    Q_EMIT prFilesLoaded(owner, name, number, result, truncated, {});
}

void Syncer::fetchChecks(const QString &owner, const QString &name, int number, const QString &headOid)
{
    doFetchChecks(owner, name, number, headOid);
}

QCoro::Task<> Syncer::doFetchChecks(QString owner, QString name, int number, QString headOid)
{
    const auto reply = co_await m_client.query(
        QStringLiteral("query($owner: String!, $name: String!, $head: GitObjectID!) { repository(owner: $owner, name: $name) { object(oid: $head) { ... on Commit {"
                       " statusCheckRollup { contexts(first: 100) { nodes {"
                       " ... on CheckRun { name status conclusion annotations(first: 20) { nodes { path location { start { line } } annotationLevel message } } }"
                       " ... on StatusContext { context state description } } } } } } } }"),
        {{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}, {QStringLiteral("head"), headOid}}, true, true);
    if (!reply.error.isEmpty()) {
        Q_EMIT checksLoaded(owner, name, number, {}, reply.error);
        co_return;
    }
    const auto commit = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("object")).toObject();
    QVariantList checks;
    for (const auto &v : commit.value(QStringLiteral("statusCheckRollup")).toObject().value(QStringLiteral("contexts")).toObject().value(QStringLiteral("nodes")).toArray()) {
        const auto node = v.toObject();
        if (node.contains(QStringLiteral("context"))) {
            checks << QVariantMap{{QStringLiteral("name"), node.value(QStringLiteral("context")).toString()},
                                  {QStringLiteral("result"), node.value(QStringLiteral("state")).toString()},
                                  {QStringLiteral("details"), node.value(QStringLiteral("description")).toString()}};
            continue;
        }
        QVariantList annotations;
        for (const auto &a : node.value(QStringLiteral("annotations")).toObject().value(QStringLiteral("nodes")).toArray()) {
            const auto annotation = a.toObject();
            annotations << QVariantMap{{QStringLiteral("path"), annotation.value(QStringLiteral("path")).toString()},
                                       {QStringLiteral("line"), annotation.value(QStringLiteral("location")).toObject().value(QStringLiteral("start")).toObject().value(QStringLiteral("line")).toInt()},
                                       {QStringLiteral("level"), annotation.value(QStringLiteral("annotationLevel")).toString()},
                                       {QStringLiteral("message"), annotation.value(QStringLiteral("message")).toString()}};
        }
        const auto conclusion = node.value(QStringLiteral("conclusion")).toString();
        checks << QVariantMap{{QStringLiteral("name"), node.value(QStringLiteral("name")).toString()},
                              {QStringLiteral("result"), conclusion.isEmpty() ? node.value(QStringLiteral("status")).toString() : conclusion},
                              {QStringLiteral("annotations"), annotations}};
    }
    Q_EMIT checksLoaded(owner, name, number, checks, {});
}

void Syncer::fetchUser(const QString &login)
{
    doFetchUser(login);
}

QCoro::Task<> Syncer::doFetchUser(QString login)
{
    if (!hasToken()) {
        Q_EMIT userLoaded(login, {}, i18n("Set a GitHub token first"));
        co_return;
    }
    const auto cached = m_users.constFind(login.toLower());
    if (cached != m_users.cend()) {
        Q_EMIT userLoaded(login, *cached, {});
        co_return;
    }
    const auto reply = co_await m_client.query(QStringLiteral("query($login: String!) { user(login: $login) { name company location bio createdAt avatarUrl(size: 160) } }"),
                                               {{QStringLiteral("login"), login}}, true, true);
    const auto user = reply.data.value(QStringLiteral("user")).toObject();
    if (!user.isEmpty() && reply.error.isEmpty()) {
        m_users.insert(login.toLower(), user.toVariantMap());
    }
    Q_EMIT userLoaded(login, user.toVariantMap(), user.isEmpty() && reply.error.isEmpty() ? i18n("Not found on GitHub") : reply.error);
}

void Syncer::fetchInboxItems(const QVariantList &items)
{
    if (!m_fetchingInboxItems && hasToken() && !items.isEmpty()) {
        doFetchInboxItems(items);
    }
}

QCoro::Task<> Syncer::doFetchInboxItems(QVariantList items)
{
    m_fetchingInboxItems = true;
    QMap<QString, QVariantList> byRepo;
    for (const auto &v : std::as_const(items)) {
        const auto map = v.toMap();
        byRepo[map.value(QStringLiteral("owner")).toString() + QLatin1Char('/') + map.value(QStringLiteral("repo")).toString()] << map;
    }
    const auto fields = QStringLiteral("state author { __typename login } labels(first: 30) { nodes { name } }");
    const auto prFields = fields + QStringLiteral(" isDraft");
    bool stored = false;
    for (auto it = byRepo.cbegin(); it != byRepo.cend(); ++it) {
        const auto [owner, name] = std::pair{it.key().section(QLatin1Char('/'), 0, 0), it.key().section(QLatin1Char('/'), 1)};
        for (qsizetype offset = 0; offset < it.value().size(); offset += 100) {
            const auto chunk = it.value().mid(offset, 100);
            QStringList aliases;
            for (const auto &v : chunk) {
                aliases << QStringLiteral("n%1: issueOrPullRequest(number: %1) { ... on Issue { %2 } ... on PullRequest { %3 } }").arg(v.toMap().value(QStringLiteral("number")).toInt()).arg(fields, prFields);
            }
            const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { %1 } }")
                                                           .arg(aliases.join(QLatin1Char(' '))),
                                                       {{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}});
            // no data at all is a transport problem: try again on a later load instead of remembering a miss
            if (reply.data.isEmpty() && !reply.error.contains(QLatin1String("Could not resolve"))) {
                continue;
            }
            const auto repository = reply.data.value(QStringLiteral("repository")).toObject();
            stored = true;
            for (const auto &v : chunk) {
                const auto map = v.toMap();
                const auto node = repository.value(QStringLiteral("n%1").arg(map.value(QStringLiteral("number")).toInt())).toObject();
                Inbox::RemoteItem item;
                if (!node.isEmpty()) {
                    const auto author = node.value(QStringLiteral("author")).toObject();
                    item.found = true;
                    item.state = node.value(QStringLiteral("state")).toString().toLower();
                    if (item.state == QLatin1String("open") && node.value(QStringLiteral("isDraft")).toBool()) {
                        item.state = QStringLiteral("draft");
                    }
                    item.author = author.isEmpty() ? QStringLiteral("ghost") : author.value(QStringLiteral("login")).toString();
                    item.isBot = !author.isEmpty() && Sync::isBot(author);
                    for (const auto &l : node.value(QStringLiteral("labels")).toObject().value(QStringLiteral("nodes")).toArray()) {
                        item.labels << l.toObject().value(QStringLiteral("name")).toString();
                    }
                }
                // not found or no access (e.g. private repository): remembered, so it is not asked for again
                Inbox::storeRemote(map.value(QStringLiteral("key")).toString(), item);
            }
        }
    }
    m_fetchingInboxItems = false;
    if (stored) {
        Q_EMIT inboxItemsFetched();
    }
}
