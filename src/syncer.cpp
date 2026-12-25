// SPDX-License-Identifier: GPL-3.0-or-later
#include "syncer.h"
#include "claudecore.h"
#include "forgejo.h"
#include "inbox.h"

#include <KLocalizedString>
#include <QDeadlineTimer>
#include <QJsonArray>
#include <QSettings>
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
// what a private pull request may send to Claude
constexpr int maxPrFiles = 100;
constexpr qint64 maxPrFileSize = 1024 * 1024;
constexpr qint64 maxPrFilesTotal = 15 * 1024 * 1024;
constexpr int forgejoPageSize = 50;
constexpr int maxReviewPages = 20;

const auto itemFields = QStringLiteral("number title body state createdAt closedAt updatedAt author { __typename login } labels(first: 30) { nodes { name } }");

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
                             " (SELECT COUNT(*) > 0 AND MIN(s.full_done) = 1 FROM sync_state s WHERE s.repo_id = r.id)"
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
        {QStringLiteral("fullDone"), q.value(4).toBool()},
    };
}

QString forgejoTokenKey(const QString &host)
{
    return QStringLiteral("forgejo-token:") + host;
}

const auto tokenHostsSetting = QStringLiteral("Forgejo/tokenHosts");

const auto detailFields = QStringLiteral(
    "title state url body createdAt closedAt author { login } assignees(first: 20) { nodes { login } }"
    " comments(first: 100) { totalCount nodes { author { login } createdAt body } }");

}

Syncer::Syncer(QObject *parent)
    : QObject(parent)
{
    connect(&m_client, &GithubClient::waiting, this, &Syncer::setStatus);
    connect(&m_forgejo, &ForgejoClient::waiting, this, [this](const QString &reason) {
        // also emitted for notifications, nothing would replace the text after those
        if (m_pools[ForgejoPool].workers > 0) {
            setStatus(reason);
        }
    });
    connect(&m_timer, &QTimer::timeout, this, &Syncer::syncNow);
    connect(this, &Syncer::forgejoHostsChanged, this, &Syncer::canSyncChanged);
    connect(this, &Syncer::runningChanged, this, &Syncer::canSyncChanged);
    loadRepoStates();

    auto *job = new QKeychain::ReadPasswordJob(keychainService, this);
    job->setKey(keychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            m_client.setToken(job->textData());
            Q_EMIT hasTokenChanged();
            Q_EMIT forgejoHostsChanged();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setKeychainError(i18n("Cannot read token from the keychain: %1", job->errorString()));
            setStatus(m_keychainError);
        }
        keychainRead();
    });
    const auto hosts = forgejoHostNames();
    m_keychainJobs = 1 + int(hosts.size());
    job->start();
    for (const auto &host : hosts) {
        auto *read = new QKeychain::ReadPasswordJob(keychainService, this);
        read->setKey(forgejoTokenKey(host));
        connect(read, &QKeychain::Job::finished, this, [this, read, host] {
            if (read->error() == QKeychain::NoError) {
                m_forgejo.setToken(host, read->textData());
            } else if (read->error() != QKeychain::EntryNotFound) {
                m_forgejoKeychainError = i18n("Cannot read token from the keychain: %1", read->errorString());
            }
            Q_EMIT forgejoHostsChanged();
            keychainRead();
        });
        read->start();
    }
}

// the first sync waits for all tokens, or private repositories would fail
void Syncer::keychainRead()
{
    if (--m_keychainJobs == 0) {
        syncNow();
    }
}

QStringList Syncer::forgejoHostNames() const
{
    QStringList hosts = QSettings().value(tokenHostsSetting).toStringList();
    QSqlQuery q(QStringLiteral("SELECT DISTINCT host FROM repos WHERE host <> 'github.com' AND id IN (SELECT repo_id FROM bucket_repos)"));
    while (q.next()) {
        hosts << q.value(0).toString();
    }
    hosts.removeDuplicates();
    hosts.sort();
    return hosts;
}

QVariantList Syncer::forgejoHosts() const
{
    QVariantList result;
    for (const auto &host : forgejoHostNames()) {
        result << QVariantMap{{QStringLiteral("host"), host}, {QStringLiteral("hasToken"), m_forgejo.hasToken(host)}};
    }
    return result;
}

bool Syncer::canSync() const
{
    return (m_pools[GithubPool].workers == 0 && hasToken()) || (m_pools[ForgejoPool].workers == 0 && !forgejoHostNames().isEmpty());
}

QString Syncer::forgejoKeychainError() const
{
    return m_forgejoKeychainError;
}

QString Syncer::hostFromAddress(const QString &address)
{
    QString text = address.trimmed();
    if (text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        text = text.mid(8);
    }
    while (text.endsWith(QLatin1Char('/'))) {
        text.chop(1);
    }
    const QString host = Forgejo::normalizeHost(text);
    return host == Forgejo::github ? QString() : host;
}

bool Syncer::setForgejoToken(const QString &address, const QString &token)
{
    const QString host = hostFromAddress(address);
    if (host.isEmpty()) {
        return false;
    }
    storeForgejoToken(host, token);
    syncNow();
    return true;
}

void Syncer::changeForgejoHost(const QString &from, const QString &address)
{
    doChangeForgejoHost(from, address);
}

QCoro::Task<> Syncer::doChangeForgejoHost(QString from, QString address)
{
    const QString to = hostFromAddress(address);
    if (to.isEmpty() || to == from) {
        Q_EMIT forgejoHostMoved(from, i18n("Enter another server name like codeberg.org, with a port if it is not 443"));
        co_return;
    }
    // a running sync still stores logins with the old address
    const QString busy = i18n("A sync is running, try again when it is done");
    if (m_pools[ForgejoPool].workers > 0) {
        Q_EMIT forgejoHostMoved(from, busy);
        co_return;
    }
    const QString token = m_forgejo.token(from);
    const QString previous = m_forgejo.token(to);
    if (previous.isEmpty()) {
        m_forgejo.setToken(to, token);
    }
    QStringList path{QStringLiteral("version")};
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT owner, name FROM repos WHERE host = ? AND id IN (SELECT repo_id FROM bucket_repos) LIMIT 1"));
    q.addBindValue(from);
    if (q.exec() && q.next()) {
        path = {QStringLiteral("repos"), q.value(0).toString(), q.value(1).toString()};
    }
    q.finish();
    const auto reply = co_await m_forgejo.get(to, path, {}, true);
    QString error = reply.error;
    if (error.isEmpty() && !reply.data.toObject().contains(path.size() == 1 ? QStringLiteral("version") : QStringLiteral("full_name"))) {
        error = i18n("%1 did not answer like a Forgejo server", to);
    }
    if (error.isEmpty() && m_pools[ForgejoPool].workers > 0) {
        error = busy;
    }
    if (error.isEmpty()) {
        const auto result = Forgejo::renameHost(QSqlDatabase::database(), from, to);
        if (result == Forgejo::Rename::Conflict) {
            error = i18n("%1 already has some of these repositories in Trackberg", to);
        } else if (result != Forgejo::Rename::Ok) {
            error = i18n("Storing the new address failed");
        }
    }
    if (!error.isEmpty()) {
        m_forgejo.setToken(to, previous);
        Q_EMIT forgejoHostMoved(from, error);
        co_return;
    }
    if (!token.isEmpty()) {
        // not asked any more, even if the keychain fails below
        m_forgejo.setToken(from, {});
        storeForgejoToken(to, m_forgejo.token(to), from);
    }
    m_users.clear();
    loadRepoStates();
    Q_EMIT forgejoHostMoved(from, {});
    Q_EMIT forgejoHostsChanged();
    Q_EMIT dataChanged();
}

void Syncer::storeForgejoToken(const QString &host, const QString &token, const QString &replaces)
{
    m_forgejo.setToken(host, token);
    QSettings settings;
    auto hosts = settings.value(tokenHostsSetting).toStringList();
    hosts.removeAll(host);
    QKeychain::Job *job = nullptr;
    if (token.trimmed().isEmpty()) {
        job = new QKeychain::DeletePasswordJob(keychainService, this);
    } else {
        hosts << host;
        auto *write = new QKeychain::WritePasswordJob(keychainService, this);
        write->setTextData(token.trimmed());
        job = write;
    }
    settings.setValue(tokenHostsSetting, hosts);
    job->setKey(forgejoTokenKey(host));
    connect(job, &QKeychain::Job::finished, this, [this, job, replaces] {
        if (job->error() == QKeychain::NoError && !replaces.isEmpty()) {
            storeForgejoToken(replaces, {});
        }
        m_forgejoKeychainError = job->error() == QKeychain::NoError || job->error() == QKeychain::EntryNotFound
            ? QString()
            : i18n("Cannot store token in the keychain: %1", job->errorString());
        Q_EMIT forgejoHostsChanged();
    });
    job->start();
    Q_EMIT forgejoHostsChanged();
}

Syncer::Repo Syncer::repoById(int repoId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT id, host, owner, name FROM repos WHERE id = ?"));
    q.addBindValue(repoId);
    if (q.exec() && q.next()) {
        return {q.value(0).toInt(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString()};
    }
    return {};
}

bool Syncer::running() const
{
    return m_pools[GithubPool].workers > 0 || m_pools[ForgejoPool].workers > 0;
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
    return !m_pools[GithubPool].errors.isEmpty() || !m_pools[ForgejoPool].errors.isEmpty();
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
    Q_EMIT forgejoHostsChanged();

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
    Q_EMIT forgejoHostsChanged();
    std::array<int, 2> start{};
    for (PoolKind kind : {GithubPool, ForgejoPool}) {
        auto &pool = m_pools[kind];
        if (pool.workers == 0) {
            pool = {};
        }
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT DISTINCT r.id, r.host, r.owner, r.name FROM repos r JOIN bucket_repos b ON b.repo_id = r.id WHERE (r.host = 'github.com') = ? ORDER BY r.id"));
        q.addBindValue(kind == GithubPool);
        q.exec();
        QList<Repo> repos;
        while (q.next() && (kind == ForgejoPool || hasToken())) {
            repos << Repo{q.value(0).toInt(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString()};
        }
        q.finish();
        for (const auto &repo : std::as_const(repos)) {
            // a long sync goes on while the others are updated next to it
            const auto state = m_repoStates.value(QString::number(repo.id)).toMap().value(QStringLiteral("state")).toString();
            if (state == QLatin1String("queued") || state == QLatin1String("syncing")) {
                continue;
            }
            pool.queue << repo;
            ++pool.total;
            setRepoState(repo.id, QStringLiteral("queued"));
        }
        start[kind] = std::min(concurrency - pool.workers, int(pool.queue.size()));
        pool.workers += start[kind];
    }
    if (start[GithubPool] == 0 && start[ForgejoPool] == 0) {
        return;
    }
    showProgress();
    Q_EMIT runningChanged();
    for (PoolKind kind : {GithubPool, ForgejoPool}) {
        for (int i = start[kind]; i > 0; --i) {
            worker(kind);
        }
    }
}

void Syncer::showProgress()
{
    setStatus(i18n("Syncing… %1 of %2 repositories done", m_pools[GithubPool].done + m_pools[ForgejoPool].done, m_pools[GithubPool].total + m_pools[ForgejoPool].total));
}

QCoro::Task<> Syncer::worker(PoolKind kind)
{
    auto &pool = m_pools[kind];
    while (!pool.queue.isEmpty()) {
        const Repo repo = pool.queue.takeFirst();
        setRepoState(repo.id, QStringLiteral("syncing"));
        QString error;
        pool.errors.remove(repo.id);
        if (repo.host == Forgejo::github) {
            readState(repo.id, false);
            readState(repo.id, true);
        }
        for (bool isPr : {false, true}) {
            error = co_await (repo.host == Forgejo::github ? syncConnection(repo, isPr) : syncForgejo(repo, isPr));
            if (!error.isEmpty()) {
                pool.errors << repo.id;
                break;
            }
        }
        if (error.isEmpty() && repo.host == Forgejo::github) {
            error = co_await syncDrafts(repo);
            if (!error.isEmpty()) {
                pool.errors << repo.id;
            }
        }
        if (error.isEmpty()) {
            error = co_await syncBodies(repo);
            if (!error.isEmpty()) {
                pool.errors << repo.id;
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
        ++pool.done;
        showProgress();
        if (std::exchange(m_dirty, false)) {
            Q_EMIT dataChanged();
        }
    }

    --pool.workers;
    if (!running()) {
        const auto failures = m_pools[GithubPool].errors.size() + m_pools[ForgejoPool].errors.size();
        const auto time = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
        setStatus(failures == 0 ? i18n("Last sync at %1", time)
                                     : i18np("Last sync at %2 · %1 repository failed", "Last sync at %2 · %1 repositories failed", failures, time));
    }
    if (pool.workers == 0) {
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
        ins.prepare(QStringLiteral("INSERT INTO sync_state (repo_id, is_pr, watermark, bodies_done) VALUES (?, ?, ?, 1)"));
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
    showProgress();
}

QCoro::Task<QString> Syncer::syncForgejo(Repo repo, bool isPr)
{
    const auto db = QSqlDatabase::database();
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
    // both states exist from the start, "fully synced" means neither is unfinished
    if (enabled(!isPr)) {
        readState(repo.id, !isPr);
    }
    auto sync = readState(repo.id, isPr);
    const auto source = Forgejo::source(repo.host, info.data.toObject());

    QJsonObject totals;
    if (!sync.fullDone && (!isPr || !enabled(false))) {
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
    QJsonArray previous;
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
        if (position.page > 1 && items == previous) {
            co_return i18n("%1 repeats the same page of results", repo.host);
        }
        previous = items;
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
            for (int page = 1; reviewed && page <= maxReviewPages; ++page) {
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
            nodes << Forgejo::itemNode(source, item, comments, reviews);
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
        // oldest first: everything up to here is stored, also at the end of a full sync;
        // the server may still have been storing changes of the last moments
        if ((sync.fullDone || !page.hasNext) && !items.isEmpty()) {
            Sync::saveWatermark(db, repo.id, isPr, page.hasNext ? position.since : std::max<qint64>(position.since - 60, 0));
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

QCoro::Task<QString> Syncer::syncBodies(Repo repo)
{
    const auto db = QSqlDatabase::database();
    const bool github = repo.host == Forgejo::github;
    QList<std::pair<bool, QString>> open;
    {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT is_pr, bodies_cursor FROM sync_state WHERE repo_id = ? AND NOT bodies_done ORDER BY is_pr"));
        q.addBindValue(repo.id);
        q.exec();
        while (q.next()) {
            open << std::pair{q.value(0).toBool(), q.value(1).toString()};
        }
    }
    if (open.isEmpty()) {
        co_return QString();
    }
    const QStringList base{QStringLiteral("repos"), repo.owner, repo.name};
    QJsonObject info;
    if (!github) {
        const auto reply = co_await m_forgejo.get(repo.host, base);
        if (!reply.error.isEmpty()) {
            co_return reply.error;
        }
        info = reply.data.toObject();
    }
    for (auto [isPr, cursor] : std::as_const(open)) {
        // switched off in the repository: the listing would be a 404
        if (!github && !info.value(isPr ? QStringLiteral("has_pull_requests") : QStringLiteral("has_issues")).toBool()) {
            continue;
        }
        int pageSize = 100;
        for (bool done = false; !done;) {
            setStatus(i18n("Fetching descriptions of %1/%2…", repo.owner, repo.name));
            QJsonArray nodes;
            if (github) {
                const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!, $first: Int!, $cursor: String) { repository(owner: $owner, name: $name) {"
                                                                          " items: %1(first: $first, after: $cursor, orderBy: {field: CREATED_AT, direction: ASC}) { pageInfo { hasNextPage endCursor } nodes { number body } } } }")
                                                               .arg(isPr ? QStringLiteral("pullRequests") : QStringLiteral("issues")),
                                                           {{QStringLiteral("owner"), repo.owner},
                                                            {QStringLiteral("name"), repo.name},
                                                            {QStringLiteral("first"), pageSize},
                                                            {QStringLiteral("cursor"), cursor.isEmpty() ? QJsonValue() : QJsonValue(cursor)}},
                                                           pageSize <= minPageSize);
                if (reply.timedOut && pageSize > minPageSize) {
                    pageSize = std::max(minPageSize, pageSize / 2);
                    continue;
                }
                if (!reply.error.isEmpty()) {
                    co_return reply.error;
                }
                const auto conn = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("items")).toObject();
                if (conn.isEmpty()) {
                    co_return i18n("Repository not found");
                }
                nodes = conn.value(QStringLiteral("nodes")).toArray();
                const auto pageInfo = conn.value(QStringLiteral("pageInfo")).toObject();
                cursor = pageInfo.value(QStringLiteral("endCursor")).toString();
                done = !pageInfo.value(QStringLiteral("hasNextPage")).toBool();
            } else {
                const int page = std::max(cursor.toInt(), 1);
                const auto reply = co_await m_forgejo.get(repo.host, base + QStringList{QStringLiteral("issues")},
                                                          {{QStringLiteral("type"), isPr ? QStringLiteral("pulls") : QStringLiteral("issues")},
                                                           {QStringLiteral("state"), QStringLiteral("all")},
                                                           {QStringLiteral("sort"), QStringLiteral("oldest")},
                                                           {QStringLiteral("limit"), QString::number(forgejoPageSize)},
                                                           {QStringLiteral("page"), QString::number(page)}});
                if (!reply.error.isEmpty()) {
                    co_return reply.error;
                }
                if (!reply.data.isArray()) {
                    co_return i18n("Unexpected reply from %1", repo.host);
                }
                nodes = reply.data.toArray();
                cursor = QString::number(page + 1);
                done = nodes.isEmpty() || !reply.hasNext;
            }
            if (!Sync::applyBodies(db, repo.id, isPr, nodes, cursor, done)) {
                co_return i18n("Storing items failed");
            }
        }
    }
    co_return QString();
}

void Syncer::validateRepo(const QString &fullName)
{
    doValidate(fullName);
}

QCoro::Task<> Syncer::doValidate(QString fullName)
{
    auto repo = Forgejo::parseRepo(fullName);
    if (!repo) {
        Q_EMIT repoValidated(fullName, false, {}, i18n("Use the form owner/name for GitHub, or the https address of a repository on a Forgejo server"));
        co_return;
    }
    if (repo->host != Forgejo::github) {
        const auto reply = co_await m_forgejo.get(repo->host, {QStringLiteral("repos"), repo->owner, repo->name}, {}, true);
        // the spelling the server uses
        const auto canonical = Forgejo::parseRepo(QStringLiteral("https://%1/%2").arg(repo->host, reply.data.toObject().value(QStringLiteral("full_name")).toString()));
        QString error = reply.error;
        if (error.isEmpty() && !canonical) {
            error = i18n("%1 did not answer like a Forgejo server", repo->host);
        }
        Q_EMIT repoValidated(fullName, error.isEmpty(), error.isEmpty() ? Forgejo::repoAddress(*canonical) : QString(), error);
        co_return;
    }
    if (!hasToken()) {
        Q_EMIT repoValidated(fullName, false, {}, i18n("Set a GitHub token first"));
        co_return;
    }
    const auto reply = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { nameWithOwner } }"),
                                               {{QStringLiteral("owner"), repo->owner}, {QStringLiteral("name"), repo->name}}, true, true);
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
    QMap<int, QList<int>> byRepo;
    for (const auto &v : std::as_const(items)) {
        const auto map = v.toMap();
        byRepo[map.value(QStringLiteral("repoId")).toInt()] << map.value(QStringLiteral("number")).toInt();
    }
    // Forgejo items always have their title from the sync
    byRepo.removeIf([](const auto &entry) {
        return repoById(entry.key()).host != Forgejo::github;
    });
    if (!byRepo.isEmpty() && !hasToken()) {
        Q_EMIT titlesFetched(request, i18n("Set a GitHub token first"));
        co_return;
    }
    QString error;
    for (auto it = byRepo.cbegin(); it != byRepo.cend(); ++it) {
        const auto repo = repoById(it.key());
        const QString owner = repo.owner, name = repo.name;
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

QCoro::Task<> Syncer::doFetchForgejoDetails(Repo repo, int number)
{
    const QStringList base{QStringLiteral("repos"), repo.owner, repo.name};
    const auto pullPath = base + QStringList{QStringLiteral("pulls"), QString::number(number)};
    const auto issuePath = base + QStringList{QStringLiteral("issues"), QString::number(number)};
    const auto item = co_await m_forgejo.get(repo.host, issuePath, {}, true);
    if (!item.error.isEmpty()) {
        Q_EMIT detailsLoaded(repo.id, number, {}, item.error);
        co_return;
    }
    const auto object = item.data.toObject();
    const auto info = co_await m_forgejo.get(repo.host, base, {}, true);
    QString error;
    const auto comments = co_await m_forgejo.get(repo.host, issuePath + QStringList{QStringLiteral("comments")}, {}, true);
    error = comments.error;
    QJsonArray reviews;
    QJsonObject pull;
    if (object.value(QStringLiteral("pull_request")).isObject()) {
        const auto reply = co_await m_forgejo.get(repo.host, pullPath + QStringList{QStringLiteral("reviews")}, {{QStringLiteral("limit"), QString::number(forgejoPageSize)}}, true);
        reviews = reply.data.toArray();
        if (error.isEmpty()) {
            error = reply.error;
        }
        const auto details = co_await m_forgejo.get(repo.host, pullPath, {}, true);
        pull = details.data.toObject();
        if (error.isEmpty()) {
            error = details.error;
        }
    }
    const auto repository = info.data.toObject();
    auto map = Forgejo::detailNode(Forgejo::source(repo.host, repository), object, comments.data.toArray(), reviews, pull).toVariantMap();
    if (error.isEmpty()) {
        error = info.error;
    }
    // Claude clones public repositories without an account, for others the changed files travel with the request
    map.insert({{QStringLiteral("host"), repo.host}, {QStringLiteral("owner"), repo.owner}, {QStringLiteral("name"), repo.name}});
    if (info.error.isEmpty()) {
        map.insert(QStringLiteral("isPrivate"), !Forgejo::isPublic(repository));
    }
    Q_EMIT detailsLoaded(repo.id, number, map, error);
}

QCoro::Task<> Syncer::doFetchDetails(int repoId, int number)
{
    const auto repo = repoById(repoId);
    if (repo.host != Forgejo::github) {
        co_await doFetchForgejoDetails(repo, number);
        co_return;
    }
    if (!hasToken()) {
        Q_EMIT detailsLoaded(repoId, number, {}, i18n("Set a GitHub token first"));
        co_return;
    }
    const QString owner = repo.owner, name = repo.name;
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

void Syncer::fetchPrFiles(const QString &host, const QString &owner, const QString &name, int number, const QString &baseOid, const QString &headOid)
{
    if (host != Forgejo::github) {
        doFetchForgejoPrFiles(host, owner, name, number, baseOid, headOid);
        return;
    }
    doFetchPrFiles(owner, name, number, baseOid, headOid);
}

QCoro::Task<> Syncer::doFetchForgejoPrFiles(QString host, QString owner, QString name, int number, QString baseOid, QString headOid)
{
    const QString key = ClaudeCore::ownerKey(host, owner);
    const QStringList base{QStringLiteral("repos"), owner, name};
    const auto fail = [&](const QString &error) {
        Q_EMIT prFilesLoaded(key, name, number, headOid, {}, false, error);
    };
    // up to 200 requests one after another
    const QDeadlineTimer deadline(std::chrono::minutes(5));
    const auto pull = co_await m_forgejo.get(host, base + QStringList{QStringLiteral("pulls"), QString::number(number)}, {}, true);
    if (!pull.error.isEmpty()) {
        fail(pull.error);
        co_return;
    }
    // the file list is always the current one, the contents would be from the older commits
    const auto current = pull.data.toObject();
    if (current.value(QStringLiteral("head")).toObject().value(QStringLiteral("sha")).toString() != headOid || current.value(QStringLiteral("merge_base")).toString() != baseOid) {
        fail(i18n("The pull request has changed since this page was opened. Open it again."));
        co_return;
    }
    QList<Forgejo::ChangedFile> files;
    bool truncated = false;
    for (int page = 1;; ++page) {
        const auto list = co_await m_forgejo.get(host, base + QStringList{QStringLiteral("pulls"), QString::number(number), QStringLiteral("files")},
                                                 {{QStringLiteral("limit"), QString::number(forgejoPageSize)}, {QStringLiteral("page"), QString::number(page)}}, true);
        if (!list.error.isEmpty()) {
            fail(list.error);
            co_return;
        }
        const auto entries = list.data.toArray();
        for (qsizetype i = 0; i < entries.size() && files.size() <= maxPrFiles; ++i) {
            files << Forgejo::changedFile(entries.at(i).toObject());
        }
        if (files.size() > maxPrFiles || (list.hasNext && page == maxPrFiles)) {
            truncated = true;
            files.resize(std::min<qsizetype>(files.size(), maxPrFiles));
            break;
        }
        if (!list.hasNext || entries.isEmpty()) {
            break;
        }
    }
    QVariantList result;
    qint64 total = 0;
    for (const auto &file : std::as_const(files)) {
        QVariantList sides;
        bool skip = false;
        for (const auto &[path, oid, field] : {std::tuple{file.base, baseOid, QStringLiteral("base")}, std::tuple{file.head, headOid, QStringLiteral("head")}}) {
            if (path.isEmpty()) {
                continue;
            }
            if (deadline.hasExpired()) {
                fail(i18n("%1 answers too slowly to fetch the changed files", host));
                co_return;
            }
            const auto reply = co_await m_forgejo.get(host, base + QStringList{QStringLiteral("contents")} + path.split(QLatin1Char('/')), {{QStringLiteral("ref"), oid}}, true);
            if (!reply.error.isEmpty() && !reply.tooLarge) {
                fail(reply.error);
                co_return;
            }
            const auto text = Forgejo::fileText(reply.data.toObject());
            const qint64 size = reply.data.toObject().value(QStringLiteral("size")).toInteger();
            if (!text || size > maxPrFileSize) {
                skip = true;
                break;
            }
            total += size;
            // a renamed file is two entries, git finds the rename again
            if (field == QLatin1String("head") && file.base == file.head && !sides.isEmpty()) {
                auto both = sides.takeLast().toMap();
                both.insert(field, *text);
                sides << both;
            } else {
                sides << QVariantMap{{QStringLiteral("path"), path}, {field, *text}};
            }
        }
        if (total > maxPrFilesTotal) {
            truncated = true;
            break;
        }
        if (skip) {
            // without contents: Claude is told that it is missing
            result << QVariantMap{{QStringLiteral("path"), file.head.isEmpty() ? file.base : file.head}};
        } else {
            result << sides;
        }
    }
    Q_EMIT prFilesLoaded(key, name, number, headOid, result, truncated, {});
}

QCoro::Task<> Syncer::doFetchPrFiles(QString owner, QString name, int number, QString baseOid, QString headOid)
{
    constexpr int maxFiles = maxPrFiles;
    constexpr qint64 maxFileSize = maxPrFileSize;
    constexpr qint64 maxTotal = maxPrFilesTotal;
    const QJsonObject repoVars{{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}};
    auto vars = repoVars;
    vars.insert(QStringLiteral("number"), number);
    const auto list = co_await m_client.query(QStringLiteral("query($owner: String!, $name: String!, $number: Int!) { repository(owner: $owner, name: $name) {"
                                                             " pullRequest(number: $number) { files(first: %1) { totalCount nodes { path changeType } } } } }")
                                                  .arg(maxFiles),
                                              vars, true, true);
    const auto files = list.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("pullRequest")).toObject().value(QStringLiteral("files")).toObject();
    if (!list.error.isEmpty() || files.isEmpty()) {
        Q_EMIT prFilesLoaded(owner, name, number, headOid, {}, false, list.error.isEmpty() ? i18n("Not found on GitHub") : list.error);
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
            Q_EMIT prFilesLoaded(owner, name, number, headOid, {}, false, reply.error);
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
            if (skip) {
                // without contents: Claude is told that it is missing
                file.remove(QStringLiteral("base"));
            }
            result << file;
        }
    }
    Q_EMIT prFilesLoaded(owner, name, number, headOid, result, truncated, {});
}

void Syncer::fetchChecks(const QString &host, const QString &owner, const QString &name, int number, const QString &headOid)
{
    if (host != Forgejo::github) {
        doFetchForgejoChecks(host, owner, name, number, headOid);
        return;
    }
    doFetchChecks(owner, name, number, headOid);
}

QCoro::Task<> Syncer::doFetchForgejoChecks(QString host, QString owner, QString name, int number, QString headOid)
{
    const QString key = ClaudeCore::ownerKey(host, owner);
    QJsonArray statuses;
    // at most 100 checks like on GitHub; the reply has no link to the next page, only a total
    for (int page = 1; page <= 100 / forgejoPageSize; ++page) {
        const auto reply = co_await m_forgejo.get(host, {QStringLiteral("repos"), owner, name, QStringLiteral("commits"), headOid, QStringLiteral("status")},
                                                  {{QStringLiteral("limit"), QString::number(forgejoPageSize)}, {QStringLiteral("page"), QString::number(page)}}, true);
        if (!reply.error.isEmpty()) {
            Q_EMIT checksLoaded(key, name, number, headOid, {}, reply.error);
            co_return;
        }
        const auto entries = reply.data.toObject().value(QStringLiteral("statuses")).toArray();
        for (const auto &v : entries) {
            statuses << v;
        }
        if (entries.isEmpty() || statuses.size() >= reply.total) {
            break;
        }
    }
    Q_EMIT checksLoaded(key, name, number, headOid, Forgejo::checks(statuses).toVariantList(), {});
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
        Q_EMIT checksLoaded(owner, name, number, headOid, {}, reply.error);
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
    Q_EMIT checksLoaded(owner, name, number, headOid, checks, {});
}

void Syncer::fetchFollowUp(const QString &host, const QString &owner, const QString &name, int number)
{
    if (host != Forgejo::github) {
        doFetchForgejoFollowUp(host, owner, name, number);
        return;
    }
    doFetchFollowUp(owner, name, number);
}

QCoro::Task<> Syncer::doFetchFollowUp(QString owner, QString name, int number)
{
    const QString comment = QStringLiteral("author { login } authorAssociation createdAt url body isMinimized");
    QJsonObject pull;
    QJsonArray threads;
    QJsonValue cursor;
    do {
        const auto reply = co_await m_client.query(
            QStringLiteral("query($owner: String!, $name: String!, $number: Int!, $cursor: String) { repository(owner: $owner, name: $name) { pullRequest(number: $number) {"
                           " title body state baseRefName headRefOid comments(last: 100) { nodes { %1 } } reviews(last: 100) { nodes { %1 state } }"
                           " reviewThreads(first: 50, after: $cursor) { pageInfo { hasNextPage endCursor }"
                           " nodes { isResolved isOutdated path line originalLine comments(first: 50) { nodes { %1 diffHunk } } } } } } }")
                .arg(comment),
            {{QStringLiteral("owner"), owner}, {QStringLiteral("name"), name}, {QStringLiteral("number"), number}, {QStringLiteral("cursor"), cursor}}, true, true);
        const auto page = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("pullRequest")).toObject();
        if (!reply.error.isEmpty() || page.isEmpty()) {
            Q_EMIT followUpLoaded(owner, name, number, {}, reply.error.isEmpty() ? i18n("Not found on GitHub") : reply.error);
            co_return;
        }
        pull = page;
        const auto connection = page.value(QStringLiteral("reviewThreads")).toObject();
        for (const auto &thread : connection.value(QStringLiteral("nodes")).toArray()) {
            threads << thread;
        }
        const auto info = connection.value(QStringLiteral("pageInfo")).toObject();
        cursor = info.value(QStringLiteral("hasNextPage")).toBool() ? info.value(QStringLiteral("endCursor")) : QJsonValue();
    } while (cursor.isString());
    const bool open = pull.value(QStringLiteral("state")).toString() == QLatin1String("OPEN");
    Q_EMIT followUpLoaded(owner, name, number, ClaudeCore::followUpItem(pull, threads), open ? QString() : i18n("The pull request is no longer open"));
}

QCoro::Task<> Syncer::doFetchForgejoFollowUp(QString host, QString owner, QString name, int number)
{
    const QString key = ClaudeCore::ownerKey(host, owner);
    const QStringList base{QStringLiteral("repos"), owner, name};
    const auto pullPath = base + QStringList{QStringLiteral("pulls"), QString::number(number)};
    const auto pull = co_await m_forgejo.get(host, pullPath, {}, true);
    const auto info = co_await m_forgejo.get(host, base, {}, true);
    const auto comments = co_await m_forgejo.get(host, base + QStringList{QStringLiteral("issues"), QString::number(number), QStringLiteral("comments")}, {}, true);
    QString error = !pull.error.isEmpty() ? pull.error : !info.error.isEmpty() ? info.error : comments.error;
    const auto source = Forgejo::source(host, info.data.toObject());
    QJsonArray reviews, threads;
    bool more = error.isEmpty();
    for (int page = 1; more; ++page) {
        const auto list = co_await m_forgejo.get(host, pullPath + QStringList{QStringLiteral("reviews")},
                                                 {{QStringLiteral("limit"), QString::number(forgejoPageSize)}, {QStringLiteral("page"), QString::number(page)}}, true);
        error = list.error;
        const auto entries = list.data.toArray();
        for (const auto &v : entries) {
            const auto review = v.toObject();
            if (!error.isEmpty() || Forgejo::reviewNode(source, review).isEmpty()) {
                continue;
            }
            reviews << review;
            if (review.value(QStringLiteral("comments_count")).toInt() == 0) {
                continue;
            }
            const auto code = co_await m_forgejo.get(
                host, pullPath + QStringList{QStringLiteral("reviews"), QString::number(review.value(QStringLiteral("id")).toInteger()), QStringLiteral("comments")}, {}, true);
            error = code.error;
            for (const auto &thread : Forgejo::reviewThreads(source, code.data.toArray())) {
                threads << thread;
            }
        }
        more = error.isEmpty() && list.hasNext && !entries.isEmpty();
    }
    if (!error.isEmpty()) {
        Q_EMIT followUpLoaded(key, name, number, {}, error);
        co_return;
    }
    auto item = pull.data.toObject();
    const bool open = item.value(QStringLiteral("state")).toString() == QLatin1String("open");
    item.insert(QStringLiteral("pull_request"), QJsonObject{});
    const auto node = Forgejo::detailNode(source, item, comments.data.toArray(), reviews, pull.data.toObject());
    Q_EMIT followUpLoaded(key, name, number, ClaudeCore::followUpItem(node, threads), open ? QString() : i18n("The pull request is no longer open"));
}

void Syncer::fetchUser(const QString &login)
{
    doFetchUser(login);
}

QCoro::Task<> Syncer::doFetchUser(QString login)
{
    const auto cached = m_users.constFind(login.toLower());
    if (cached != m_users.cend()) {
        const auto user = *cached;
        Q_EMIT userLoaded(login, user, {});
        co_return;
    }
    const QString host = Forgejo::loginHost(login);
    if (host != Forgejo::github) {
        // authors of imported items may live on servers that were never added: those are not contacted
        if (!forgejoHostNames().contains(host)) {
            Q_EMIT userLoaded(login, {}, {});
            co_return;
        }
        const auto reply = co_await m_forgejo.get(host, {QStringLiteral("users"), Forgejo::bareLogin(login)}, {}, true);
        QVariantMap user;
        if (reply.error.isEmpty()) {
            user = Forgejo::userNode(host, reply.data.toObject()).toVariantMap();
            m_users.insert(login.toLower(), user);
        }
        Q_EMIT userLoaded(login, user, reply.error);
        co_return;
    }
    if (!hasToken()) {
        Q_EMIT userLoaded(login, {}, i18n("Set a GitHub token first"));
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
    QVariantList github, forgejo;
    for (const auto &item : items) {
        const QString host = item.toMap().value(QStringLiteral("host")).toString();
        if (host == Forgejo::github) {
            github << item;
        } else if (m_forgejo.hasToken(host)) {
            forgejo << item;
        }
    }
    if (!m_fetchingInboxItems && hasToken() && !github.isEmpty()) {
        doFetchInboxItems(github);
    }
    if (!m_fetchingForgejoInboxItems && !forgejo.isEmpty()) {
        doFetchForgejoInboxItems(forgejo);
    }
}

Inbox::RemoteItem Syncer::remoteItem(const QJsonObject &node)
{
    Inbox::RemoteItem item;
    if (node.isEmpty()) {
        return item;
    }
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
    return item;
}

QCoro::Task<> Syncer::doFetchForgejoInboxItems(QVariantList items)
{
    m_fetchingForgejoInboxItems = true;
    // repository info by address, needed to tell where imported authors belong
    QHash<QString, QJsonObject> repos;
    QSet<QString> unreachable;
    bool stored = false;
    int requested = 0;
    for (const auto &v : std::as_const(items)) {
        // the inbox asks again for what is left after each batch
        if (requested >= 50) {
            break;
        }
        const auto map = v.toMap();
        const QString host = map.value(QStringLiteral("host")).toString();
        const QStringList base{QStringLiteral("repos"), map.value(QStringLiteral("owner")).toString(), map.value(QStringLiteral("repo")).toString()};
        if (unreachable.contains(host)) {
            continue;
        }
        const auto missing = [](const ForgejoClient::Reply &reply) {
            return reply.status == 403 || reply.status == 404;
        };
        // other HTTP errors concern this item only
        const auto hostFailed = [](const ForgejoClient::Reply &reply) {
            return reply.status == 0 || reply.status == 401 || reply.status == 429;
        };
        ++requested;
        const auto issue = co_await m_forgejo.get(host, base + QStringList{QStringLiteral("issues"), map.value(QStringLiteral("number")).toString()});
        if (!issue.error.isEmpty() && !missing(issue)) {
            if (hostFailed(issue)) {
                unreachable << host;
            }
            continue;
        }
        const QString address = host + QLatin1Char('/') + base.mid(1).join(QLatin1Char('/'));
        if (issue.error.isEmpty() && !repos.contains(address)) {
            const auto info = co_await m_forgejo.get(host, base);
            if (!info.error.isEmpty() && !missing(info)) {
                if (hostFailed(info)) {
                    unreachable << host;
                }
                continue;
            }
            repos.insert(address, info.data.toObject());
        }
        const auto data = issue.data.toObject();
        Inbox::storeRemote(map.value(QStringLiteral("key")).toString(),
                           data.isEmpty() ? Inbox::RemoteItem{} : remoteItem(Forgejo::itemNode(Forgejo::source(host, repos.value(address)), data, {}, {})));
        stored = true;
    }
    m_fetchingForgejoInboxItems = false;
    if (stored) {
        Q_EMIT inboxItemsFetched();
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
                // not found or no access (e.g. private repository): remembered, so it is not asked for again
                Inbox::storeRemote(map.value(QStringLiteral("key")).toString(), remoteItem(node));
            }
        }
    }
    m_fetchingInboxItems = false;
    if (stored) {
        Q_EMIT inboxItemsFetched();
    }
}
