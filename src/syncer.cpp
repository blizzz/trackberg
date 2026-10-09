// SPDX-License-Identifier: GPL-3.0-or-later
#include "syncer.h"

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

const auto itemFields = QStringLiteral("number state createdAt closedAt updatedAt author { __typename login } labels(first: 30) { nodes { name } }");

QString connectionQuery(bool isPr)
{
    const QString connection = isPr ? QStringLiteral("pullRequests(first: 50") : QStringLiteral("issues(first: 100");
    const QString extra = isPr ? QStringLiteral(" mergedAt reviews(first: 20) { nodes { submittedAt author { __typename login } } }") : QString();
    return QStringLiteral(
               "query($owner: String!, $name: String!, $cursor: String, $field: IssueOrderField!, $dir: OrderDirection!) {"
               " repository(owner: $owner, name: $name) { %1, after: $cursor, orderBy: {field: $field, direction: $dir}) {"
               " pageInfo { hasNextPage endCursor } nodes { %2%3 } } } }")
        .arg(connection, itemFields, extra);
}

qint64 ts(const QJsonValue &v)
{
    return QDateTime::fromString(v.toString(), Qt::ISODate).toSecsSinceEpoch();
}

QVariant tsOrNull(const QJsonValue &v)
{
    return v.isString() ? QVariant(ts(v)) : QVariant(QMetaType::fromType<qint64>());
}

bool isBot(const QJsonObject &actor)
{
    return actor.value(QStringLiteral("__typename")).toString() == QLatin1String("Bot")
        || actor.value(QStringLiteral("login")).toString().endsWith(QLatin1String("[bot]"));
}

bool storeNode(QSqlQuery &item, QSqlQuery &delLabels, QSqlQuery &label, int repoId, bool isPr, const QJsonObject &n)
{
    const auto authorObj = n.value(QStringLiteral("author")).toObject();
    const QString author = authorObj.isEmpty() ? QStringLiteral("ghost") : authorObj.value(QStringLiteral("login")).toString();
    const bool open = n.value(QStringLiteral("state")).toString() == QLatin1String("OPEN");

    QVariant firstReview(QMetaType::fromType<qint64>());
    if (isPr) {
        const auto reviews = n.value(QStringLiteral("reviews")).toObject().value(QStringLiteral("nodes")).toArray();
        for (const auto &r : reviews) {
            const auto review = r.toObject();
            const auto reviewer = review.value(QStringLiteral("author")).toObject();
            if (review.value(QStringLiteral("submittedAt")).isString() && !isBot(reviewer)
                && reviewer.value(QStringLiteral("login")).toString() != author) {
                firstReview = ts(review.value(QStringLiteral("submittedAt")));
                break;
            }
        }
    }

    const int number = n.value(QStringLiteral("number")).toInt();
    item.addBindValue(repoId);
    item.addBindValue(number);
    item.addBindValue(isPr);
    item.addBindValue(author);
    item.addBindValue(!authorObj.isEmpty() && isBot(authorObj));
    item.addBindValue(ts(n.value(QStringLiteral("createdAt"))));
    item.addBindValue(open ? QVariant(QMetaType::fromType<qint64>()) : tsOrNull(n.value(QStringLiteral("closedAt"))));
    item.addBindValue(tsOrNull(n.value(QStringLiteral("mergedAt"))));
    item.addBindValue(ts(n.value(QStringLiteral("updatedAt"))));
    item.addBindValue(firstReview);
    if (!item.exec()) {
        qWarning() << "Storing item failed:" << item.lastError().text();
        return false;
    }

    delLabels.addBindValue(repoId);
    delLabels.addBindValue(number);
    delLabels.exec();
    const auto labels = n.value(QStringLiteral("labels")).toObject().value(QStringLiteral("nodes")).toArray();
    for (const auto &l : labels) {
        label.addBindValue(repoId);
        label.addBindValue(number);
        label.addBindValue(l.toObject().value(QStringLiteral("name")).toString());
        label.exec();
    }
    return true;
}
}

Syncer::Syncer(QObject *parent)
    : QObject(parent)
{
    connect(&m_client, &GithubClient::waiting, this, &Syncer::setStatus);
    connect(&m_timer, &QTimer::timeout, this, &Syncer::syncNow);

    auto *job = new QKeychain::ReadPasswordJob(keychainService, this);
    job->setKey(keychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            m_client.setToken(job->textData());
            Q_EMIT hasTokenChanged();
            syncNow();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setStatus(i18n("Cannot read token from the keychain: %1", job->errorString()));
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
            setStatus(i18n("Cannot store token in the keychain: %1", job->errorString()));
        }
    });
    job->start();
    syncNow();
}

void Syncer::syncNow()
{
    if (running() || !hasToken()) {
        return;
    }
    m_queue.clear();
    m_errors.clear();
    QSqlQuery q(QStringLiteral("SELECT DISTINCT r.id, r.owner, r.name FROM repos r JOIN bucket_repos b ON b.repo_id = r.id ORDER BY r.id"));
    while (q.next()) {
        m_queue << Repo{q.value(0).toInt(), q.value(1).toString(), q.value(2).toString()};
    }
    m_total = m_queue.size();
    m_done = 0;
    if (m_queue.isEmpty()) {
        return;
    }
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
        for (bool isPr : {false, true}) {
            const QString error = co_await syncConnection(repo, isPr);
            if (!error.isEmpty()) {
                m_errors << QStringLiteral("%1/%2: %3").arg(repo.owner, repo.name, error);
                break;
            }
        }
        ++m_done;
        Q_EMIT dataChanged();
    }

    if (--m_workers == 0) {
        const auto time = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
        setStatus(m_errors.isEmpty() ? i18n("Last sync at %1", time) : i18n("Sync at %1 had errors: %2", time, m_errors.join(QStringLiteral("; "))));
        Q_EMIT runningChanged();
    }
}

QCoro::Task<QString> Syncer::syncConnection(Repo repo, bool isPr)
{
    auto db = QSqlDatabase::database();
    QSqlQuery state(db);
    state.prepare(QStringLiteral("SELECT cursor, full_done, watermark FROM sync_state WHERE repo_id = ? AND is_pr = ?"));
    state.addBindValue(repo.id);
    state.addBindValue(isPr);
    state.exec();
    QString cursor;
    bool fullDone = false;
    qint64 watermark = 0;
    if (state.next()) {
        cursor = state.value(0).toString();
        fullDone = state.value(1).toBool();
        watermark = state.value(2).toLongLong();
    } else {
        // everything updated after the full sync started is picked up by the next incremental run
        watermark = QDateTime::currentSecsSinceEpoch() - watermarkMargin;
        QSqlQuery ins(db);
        ins.prepare(QStringLiteral("INSERT INTO sync_state (repo_id, is_pr, watermark) VALUES (?, ?, ?)"));
        ins.addBindValue(repo.id);
        ins.addBindValue(isPr);
        ins.addBindValue(watermark);
        ins.exec();
    }

    const QString query = connectionQuery(isPr);
    const QString kind = isPr ? i18n("pull requests") : i18n("issues");
    qint64 newest = 0;
    int fetched = 0;
    int pages = 0;
    if (fullDone) {
        cursor.clear();
    }

    for (;;) {
        const QJsonObject vars{
            {QStringLiteral("owner"), repo.owner},
            {QStringLiteral("name"), repo.name},
            {QStringLiteral("cursor"), cursor.isEmpty() ? QJsonValue() : QJsonValue(cursor)},
            {QStringLiteral("field"), fullDone ? QStringLiteral("UPDATED_AT") : QStringLiteral("CREATED_AT")},
            {QStringLiteral("dir"), fullDone ? QStringLiteral("DESC") : QStringLiteral("ASC")},
        };
        const auto reply = co_await m_client.query(query, vars);
        if (!reply.error.isEmpty()) {
            co_return reply.error;
        }
        const auto repository = reply.data.value(QStringLiteral("repository"));
        if (!repository.isObject()) {
            co_return i18n("Repository not found");
        }
        const auto conn = repository.toObject().value(isPr ? QStringLiteral("pullRequests") : QStringLiteral("issues")).toObject();
        const auto nodes = conn.value(QStringLiteral("nodes")).toArray();
        const auto pageInfo = conn.value(QStringLiteral("pageInfo")).toObject();

        db.transaction();
        QSqlQuery item(db), delLabels(db), label(db);
        item.prepare(QStringLiteral("INSERT OR REPLACE INTO items VALUES (?,?,?,?,?,?,?,?,?,?)"));
        delLabels.prepare(QStringLiteral("DELETE FROM item_labels WHERE repo_id = ? AND number = ?"));
        label.prepare(QStringLiteral("INSERT OR IGNORE INTO item_labels VALUES (?,?,?)"));
        bool reachedWatermark = false;
        for (const auto &v : nodes) {
            const auto n = v.toObject();
            const qint64 updated = ts(n.value(QStringLiteral("updatedAt")));
            if (fullDone && updated < watermark) {
                reachedWatermark = true;
                break;
            }
            newest = std::max(newest, updated);
            storeNode(item, delLabels, label, repo.id, isPr, n);
            ++fetched;
        }

        const bool hasNext = pageInfo.value(QStringLiteral("hasNextPage")).toBool() && !reachedWatermark;
        cursor = pageInfo.value(QStringLiteral("endCursor")).toString();
        QSqlQuery save(db);
        if (!fullDone) {
            save.prepare(QStringLiteral("UPDATE sync_state SET cursor = ?, full_done = ? WHERE repo_id = ? AND is_pr = ?"));
            save.addBindValue(cursor);
            save.addBindValue(!hasNext);
        } else if (!hasNext && newest > 0) {
            save.prepare(QStringLiteral("UPDATE sync_state SET watermark = ? WHERE repo_id = ? AND is_pr = ?"));
            save.addBindValue(newest);
        }
        if (!save.lastQuery().isEmpty()) {
            save.addBindValue(repo.id);
            save.addBindValue(isPr);
            save.exec();
        }
        db.commit();

        if (++pages % 10 == 0) {
            Q_EMIT dataChanged();
        }
        setStatus(i18n("Syncing %1 of %2 repositories · %3/%4 %5: %6", m_done + 1, m_total, repo.owner, repo.name, kind, fetched));
        if (!hasNext) {
            co_return QString();
        }
    }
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
                                               {{QStringLiteral("owner"), parts[0]}, {QStringLiteral("name"), parts[1]}});
    const auto canonical = reply.data.value(QStringLiteral("repository")).toObject().value(QStringLiteral("nameWithOwner")).toString();
    Q_EMIT repoValidated(fullName, !canonical.isEmpty(), canonical, reply.error);
}
