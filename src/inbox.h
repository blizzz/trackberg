// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "stats.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace Inbox
{
struct Thread {
    QString id;
    QString owner;
    QString repo;
    QString type;
    int number = 0;
    QString title;
    QString reason;
    qint64 updated = 0;
    qint64 activity = 0;
    bool unread = true;
    // from the synced items, only when the repo is in a bucket
    int repoId = 0;
    bool known = false;
    QString state;
    QString author;
    bool isBot = false;
    QStringList labels;
    // Stats::categories() entry, empty while the author is unknown
    QString category;
};

struct Term {
    QString key;
    QString value;
    bool negated = false;
};

// alternatives joined by OR; inside one: same key ORed, different keys ANDed, negated terms ANDed
struct Query {
    enum Error { NoError, UnknownQualifier, MissingValue, UnsupportedIs, DanglingOr, UnsupportedFrom };
    QList<QList<Term>> alternatives;
    Error error = NoError;
    QString errorArg;
};

Query parse(const QString &text);
bool matches(const Thread &thread, const Query &query);
// author:, from:, label: or is:open/draft/closed/merged need the synced or fetched item
bool usesItemData(const Query &query);
bool inScope(const Thread &thread, const Stats::Filter &filter);

// the only URLs the notifications token may ever be sent to
bool allowedUrl(const QUrl &url);
int subjectNumber(const QString &apiUrl);
QString htmlUrl(const Thread &thread);
Thread fromJson(const QJsonObject &json);

// item data for repositories outside the buckets, fetched on demand and kept in memory only
struct RemoteItem {
    bool found = false;
    QString state;
    QString author;
    bool isBot = false;
    QStringList labels;
};
QHash<QString, RemoteItem> &remoteItems();
// changes whenever GitHub reports activity on the thread, so stale entries are refetched
QString remoteKey(const Thread &thread);
// replaces entries of the same item at older activity
void storeRemote(const QString &key, const RemoteItem &item);
bool needsRemote(const Thread &thread);
void enrich(QList<Thread> &threads);
// sets `category` for every thread with a known author
void categorize(QList<Thread> &threads, const QHash<QString, QString> &people);

// steps that turn the id list `from` into `to` without a model reset:
// remove `removals` (indices into `from`, descending), then insert `insertions` (index in `to`, ascending);
// if `reordered`, the remaining rows also changed their order
struct Diff {
    QList<int> removals;
    QList<int> insertions;
    bool reordered = false;
};
Diff diff(const QStringList &from, const QStringList &to);

bool replaceAll(const QSqlDatabase &db, const QList<Thread> &threads);
// hidden by load() until GitHub reports newer activity on the thread
bool markDone(const QSqlDatabase &db, const QStringList &threadIds);
QList<Thread> load(const QSqlDatabase &db);
}
