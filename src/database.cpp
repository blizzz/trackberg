// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"

#include <QDebug>
#include <QScopeGuard>
#include <QSqlError>
#include <QSqlQuery>

namespace
{
const char *const schemaV1[] = {
    "CREATE TABLE repos (id INTEGER PRIMARY KEY, owner TEXT NOT NULL, name TEXT NOT NULL, UNIQUE(owner, name) ON CONFLICT IGNORE)",
    "CREATE TABLE sync_state (repo_id INTEGER NOT NULL REFERENCES repos(id) ON DELETE CASCADE, is_pr INTEGER NOT NULL,"
    " cursor TEXT, full_done INTEGER NOT NULL DEFAULT 0, watermark INTEGER, PRIMARY KEY(repo_id, is_pr))",
    "CREATE TABLE buckets (id INTEGER PRIMARY KEY, name TEXT NOT NULL, sort INTEGER NOT NULL DEFAULT 0)",
    "CREATE TABLE bucket_repos (bucket_id INTEGER NOT NULL REFERENCES buckets(id) ON DELETE CASCADE,"
    " repo_id INTEGER NOT NULL REFERENCES repos(id) ON DELETE CASCADE, PRIMARY KEY(bucket_id, repo_id))",
    "CREATE TABLE items (repo_id INTEGER NOT NULL REFERENCES repos(id) ON DELETE CASCADE, number INTEGER NOT NULL,"
    " is_pr INTEGER NOT NULL, author TEXT NOT NULL, author_is_bot INTEGER NOT NULL, created_at INTEGER NOT NULL,"
    " closed_at INTEGER, merged_at INTEGER, updated_at INTEGER NOT NULL, first_review_at INTEGER,"
    " PRIMARY KEY(repo_id, number))",
    "CREATE INDEX items_created ON items(created_at)",
    "CREATE INDEX items_closed ON items(closed_at)",
    "CREATE INDEX items_author ON items(author)",
    "CREATE TABLE item_labels (repo_id INTEGER NOT NULL, number INTEGER NOT NULL, label TEXT NOT NULL,"
    " PRIMARY KEY(repo_id, number, label), FOREIGN KEY(repo_id, number) REFERENCES items(repo_id, number) ON DELETE CASCADE)",
    "CREATE TABLE views (id INTEGER PRIMARY KEY, name TEXT NOT NULL, hide_bots INTEGER NOT NULL DEFAULT 0,"
    " excluded_authors TEXT NOT NULL DEFAULT '[]', include_labels TEXT NOT NULL DEFAULT '[]',"
    " exclude_labels TEXT NOT NULL DEFAULT '[]')",
};
}

bool Database::migrate(QSqlDatabase db, int upTo)
{
    const QList<QList<const char *>> steps{
        QList<const char *>(std::begin(schemaV1), std::end(schemaV1)),
        {
            "ALTER TABLE repos ADD COLUMN last_sync INTEGER",
            "ALTER TABLE repos ADD COLUMN last_error TEXT",
            "ALTER TABLE repos ADD COLUMN issue_total INTEGER",
            "ALTER TABLE repos ADD COLUMN pr_total INTEGER",
        },
        {
            "ALTER TABLE items ADD COLUMN title TEXT",
        },
        {
            "ALTER TABLE items ADD COLUMN first_reply_at INTEGER",
            "UPDATE sync_state SET full_done = 0, cursor = NULL, watermark = CAST(strftime('%s', 'now') AS INTEGER) - 600 WHERE is_pr = 0",
        },
        {
            "CREATE TABLE notifications (thread_id TEXT PRIMARY KEY, repo_owner TEXT NOT NULL, repo_name TEXT NOT NULL,"
            " subject_type TEXT NOT NULL, number INTEGER, title TEXT NOT NULL, reason TEXT NOT NULL, updated_at INTEGER NOT NULL)",
            "CREATE TABLE inbox_filters (id INTEGER PRIMARY KEY, name TEXT NOT NULL, query TEXT NOT NULL DEFAULT '')",
        },
        {
            "CREATE TABLE people (login TEXT PRIMARY KEY COLLATE NOCASE, category TEXT NOT NULL CHECK (category IN ('team', 'company', 'partner')))",
            "ALTER TABLE views ADD COLUMN hidden_categories TEXT NOT NULL DEFAULT '[]'",
        },
        {
            "UPDATE sync_state SET full_done = 0, cursor = NULL, watermark = CAST(strftime('%s', 'now') AS INTEGER) - 600 WHERE is_pr = 1",
        },
        {
            "CREATE TABLE analyses (repo_owner TEXT NOT NULL COLLATE NOCASE, repo_name TEXT NOT NULL COLLATE NOCASE, number INTEGER NOT NULL,"
            " kind TEXT NOT NULL, created_at INTEGER NOT NULL, head_oid TEXT NOT NULL DEFAULT '', text TEXT NOT NULL,"
            " warnings TEXT NOT NULL DEFAULT '[]', PRIMARY KEY(repo_owner, repo_name, number))",
        },
        {
            "ALTER TABLE items ADD COLUMN is_draft INTEGER NOT NULL DEFAULT 0",
            "ALTER TABLE repos ADD COLUMN drafts_done INTEGER NOT NULL DEFAULT 0",
            "ALTER TABLE views ADD COLUMN hide_drafts INTEGER NOT NULL DEFAULT 0",
        },
        {
            "CREATE TABLE analysis_followups (repo_owner TEXT NOT NULL COLLATE NOCASE, repo_name TEXT NOT NULL COLLATE NOCASE, number INTEGER NOT NULL,"
            " seq INTEGER NOT NULL, created_at INTEGER NOT NULL, head_oid TEXT NOT NULL DEFAULT '', question TEXT NOT NULL, answer TEXT NOT NULL,"
            " warnings TEXT NOT NULL DEFAULT '[]', PRIMARY KEY(repo_owner, repo_name, number, seq))",
        },
        {
            "ALTER TABLE analyses ADD COLUMN instructions TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE analyses ADD COLUMN custom INTEGER NOT NULL DEFAULT 0",
        },
        {
            "ALTER TABLE notifications ADD COLUMN unread INTEGER NOT NULL DEFAULT 1",
            "CREATE TABLE notifications_done (thread_id TEXT PRIMARY KEY, updated_at INTEGER NOT NULL)",
        },
        {
            "CREATE TABLE notifications_seen (thread_id TEXT PRIMARY KEY, updated_at INTEGER NOT NULL)",
            "INSERT INTO notifications_seen (thread_id, updated_at) SELECT thread_id, updated_at FROM notifications",
        },
        {
            "CREATE TABLE participation (repo_id INTEGER NOT NULL, number INTEGER NOT NULL, login TEXT NOT NULL COLLATE NOCASE,"
            " kind TEXT NOT NULL, at INTEGER NOT NULL, PRIMARY KEY(repo_id, number, kind, login, at)) WITHOUT ROWID",
            "CREATE INDEX participation_login ON participation(login, at)",
            "CREATE INDEX participation_at ON participation(at)",
            "UPDATE sync_state SET full_done = 0, cursor = NULL, watermark = CAST(strftime('%s', 'now') AS INTEGER) - 600",
        },
        {
            "CREATE TRIGGER participation_dismissed AFTER INSERT ON participation WHEN NEW.kind = 'DISMISSED' BEGIN"
            " DELETE FROM participation WHERE repo_id = NEW.repo_id AND number = NEW.number AND login = NEW.login AND at = NEW.at"
            " AND kind IN ('APPROVED', 'CHANGES_REQUESTED'); END",
            "DELETE FROM participation WHERE kind IN ('APPROVED', 'CHANGES_REQUESTED') AND EXISTS (SELECT 1 FROM participation d"
            " WHERE d.repo_id = participation.repo_id AND d.number = participation.number AND d.login = participation.login"
            " AND d.at = participation.at AND d.kind = 'DISMISSED')",
        },
        {
            "CREATE TABLE repos_new (id INTEGER PRIMARY KEY, host TEXT NOT NULL DEFAULT 'github.com', owner TEXT NOT NULL, name TEXT NOT NULL,"
            " last_sync INTEGER, last_error TEXT, issue_total INTEGER, pr_total INTEGER, drafts_done INTEGER NOT NULL DEFAULT 0,"
            " UNIQUE(host, owner, name) ON CONFLICT IGNORE)",
            "INSERT INTO repos_new (id, owner, name, last_sync, last_error, issue_total, pr_total, drafts_done)"
            " SELECT id, owner, name, last_sync, last_error, issue_total, pr_total, drafts_done FROM repos",
            "DROP TABLE repos",
            "ALTER TABLE repos_new RENAME TO repos",
        },
        {
            "ALTER TABLE notifications ADD COLUMN host TEXT NOT NULL DEFAULT 'github.com'",
        },
        {
            "CREATE VIRTUAL TABLE item_text USING fts5(body, tokenize = 'unicode61 remove_diacritics 2')",
            "ALTER TABLE sync_state ADD COLUMN bodies_done INTEGER NOT NULL DEFAULT 0",
            "ALTER TABLE sync_state ADD COLUMN bodies_cursor TEXT",
        },
    };

    QSqlQuery q(db);
    const auto pragma = [&q](const char *name) {
        const int value = q.exec(QStringLiteral("PRAGMA %1").arg(QLatin1String(name))) && q.next() ? q.value(0).toInt() : -1;
        q.finish();
        return value;
    };
    // off while migrating: dropping a table that is being rebuilt would delete everything that references it
    q.exec(QStringLiteral("PRAGMA foreign_keys = OFF"));
    const auto restoreForeignKeys = qScopeGuard([&q] {
        q.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    });
    if (pragma("foreign_keys") != 0) {
        qWarning() << "Cannot disable foreign keys for the migration";
        return false;
    }
    const int version = pragma("user_version");
    if (version < 0) {
        qWarning() << "Cannot read the schema version";
        return false;
    }
    if (version > steps.size()) {
        qWarning() << "The database was written by a newer version of Trackberg (schema" << version << ")";
        return false;
    }
    const auto violations = [&q] {
        int count = 0;
        q.exec(QStringLiteral("PRAGMA foreign_key_check"));
        while (q.next()) {
            ++count;
        }
        q.finish();
        return count;
    };
    const int before = version < steps.size() ? violations() : 0;
    for (int v = version; v < std::min<qsizetype>(steps.size(), upTo); ++v) {
        db.transaction();
        for (const char *stmt : steps[v]) {
            if (!q.exec(QString::fromLatin1(stmt))) {
                qWarning() << "Schema error:" << q.lastError().text() << stmt;
                db.rollback();
                return false;
            }
        }
        if (violations() > before) {
            qWarning() << "Migration to schema" << v + 1 << "would break references";
            db.rollback();
            return false;
        }
        q.exec(QStringLiteral("PRAGMA user_version = %1").arg(v + 1));
        if (!db.commit()) {
            db.rollback();
            return false;
        }
    }
    return true;
}

bool Database::open(const QString &path)
{
    auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
    db.setDatabaseName(path);
    if (!db.open()) {
        qWarning() << "Cannot open database" << path << db.lastError().text();
        return false;
    }
    QSqlQuery q(db);
    q.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    q.exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
    return migrate(db);
}
