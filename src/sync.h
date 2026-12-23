// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>

namespace Sync
{
// sync progress of one connection (issues or pull requests) of one repository
struct State {
    QString cursor;
    bool fullDone = false;
    qint64 watermark = 0;
    qint64 newest = 0;
};

struct Page {
    enum Result { Ok, NotFound, StoreFailed };
    Result result = Ok;
    bool hasNext = false;
    bool stored = false;
};

qint64 ts(const QJsonValue &v);
bool isBot(const QJsonObject &actor);

// saves how far an oldest-first incremental listing got; a newest-first one only knows at its end
void saveWatermark(QSqlDatabase db, int repoId, bool isPr, qint64 watermark);

// stores one page of a successful GraphQL reply (`data`) and advances `state` and sync_state in one transaction;
// anything that is not a repository object is an error and must never count as an empty final page
Page applyPage(QSqlDatabase db, int repoId, bool isPr, State &state, const QJsonObject &data);

// rowid of an item's description in the full-text table item_text
qint64 textKey(int repoId, int number);
// one page ({ number, body }) of the one-off download of descriptions synced before item_text existed
bool applyBodies(QSqlDatabase db, int repoId, bool isPr, const QJsonArray &nodes, const QString &cursor, bool done);
}
