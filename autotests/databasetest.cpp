// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"

#include <QSqlQuery>
#include <QTest>

class DatabaseTest : public QObject
{
    Q_OBJECT

    static void run(const char *sql)
    {
        QSqlQuery q;
        QVERIFY2(q.exec(QString::fromLatin1(sql)), sql);
    }

    static QVariant value(const char *sql)
    {
        QSqlQuery q(QString::fromLatin1(sql));
        return q.next() ? q.value(0) : QVariant();
    }

private Q_SLOTS:
    void init()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
    }

    void cleanup()
    {
        QSqlDatabase::database().close();
        QSqlDatabase::removeDatabase(QLatin1String(QSqlDatabase::defaultConnection));
    }

    void testHostMigrationKeepsData()
    {
        const auto db = QSqlDatabase::database();
        QVERIFY(Database::migrate(db, 15));
        QCOMPARE(value("PRAGMA user_version").toInt(), 15);
        run("INSERT INTO repos (id, owner, name, last_sync, last_error, issue_total, pr_total, drafts_done) VALUES (7, 'o', 'r', 11, 'e', 12, 13, 1)");
        run("INSERT INTO sync_state (repo_id, is_pr, cursor, full_done, watermark) VALUES (7, 0, 'c', 1, 5)");
        run("INSERT INTO buckets (id, name) VALUES (1, 'b')");
        run("INSERT INTO bucket_repos VALUES (1, 7)");
        run("INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, updated_at) VALUES (7, 1, 0, 'alice', 0, 1, 1)");
        run("INSERT INTO item_labels VALUES (7, 1, 'bug')");
        run("INSERT INTO participation VALUES (7, 1, 'bob', 'comment', 2)");

        QVERIFY(Database::migrate(db));
        QCOMPARE(value("SELECT host || '/' || owner || '/' || name FROM repos WHERE id = 7").toString(), QStringLiteral("github.com/o/r"));
        QCOMPARE(value("SELECT last_sync || last_error || issue_total || pr_total || drafts_done FROM repos").toString(), QStringLiteral("11e12131"));
        for (const char *table : {"sync_state", "bucket_repos", "items", "item_labels", "participation"}) {
            QCOMPARE(value(qPrintable(QStringLiteral("SELECT COUNT(*) FROM %1").arg(QLatin1String(table)))).toInt(), 1);
        }

        run("INSERT INTO repos (owner, name) VALUES ('o', 'r')");
        QCOMPARE(value("SELECT COUNT(*) FROM repos").toInt(), 1);
        run("INSERT INTO repos (host, owner, name) VALUES ('codeberg.org', 'o', 'r')");
        QCOMPARE(value("SELECT COUNT(*) FROM repos").toInt(), 2);

        QCOMPARE(value("PRAGMA foreign_keys").toInt(), 1);
        run("DELETE FROM repos WHERE id = 7");
        QCOMPARE(value("SELECT COUNT(*) FROM items").toInt(), 0);
        QCOMPARE(value("SELECT COUNT(*) FROM item_labels").toInt(), 0);
    }

    void testNotificationsKeepTheirPlace()
    {
        const auto db = QSqlDatabase::database();
        QVERIFY(Database::migrate(db, 16));
        run("INSERT INTO notifications (thread_id, repo_owner, repo_name, subject_type, title, reason, updated_at) VALUES ('5', 'o', 'r', 'Issue', 't', 'mention', 1)");
        run("INSERT INTO notifications_done VALUES ('5', 1)");
        QVERIFY(Database::migrate(db));
        QCOMPARE(value("SELECT host || thread_id || title FROM notifications").toString(), QStringLiteral("github.com5t"));
        QCOMPARE(value("SELECT COUNT(*) FROM notifications_done").toInt(), 1);
    }

    void testDescriptionsAreFetchedForSyncedItems()
    {
        const auto db = QSqlDatabase::database();
        QVERIFY(Database::migrate(db, 17));
        run("INSERT INTO repos (id, owner, name) VALUES (7, 'o', 'r')");
        run("INSERT INTO sync_state (repo_id, is_pr, cursor, full_done, watermark) VALUES (7, 0, 'c', 1, 5)");
        QVERIFY(Database::migrate(db));
        QCOMPARE(value("SELECT cursor || full_done || watermark || bodies_done FROM sync_state").toString(), QStringLiteral("c150"));
    }

    // a leftover from outside must not lock the user out
    void testOldOrphansDoNotBlock()
    {
        const auto db = QSqlDatabase::database();
        QVERIFY(Database::migrate(db, 15));
        run("PRAGMA foreign_keys = OFF");
        run("INSERT INTO sync_state (repo_id, is_pr) VALUES (99, 0)");
        QVERIFY(Database::migrate(db));
        QCOMPARE(value("SELECT COUNT(*) FROM pragma_table_info('repos') WHERE name = 'host'").toInt(), 1);
    }

    void testNewerSchemaIsRefused()
    {
        const auto db = QSqlDatabase::database();
        QVERIFY(Database::migrate(db));
        run("PRAGMA user_version = 999");
        QVERIFY(!Database::migrate(db));
    }
};

QTEST_GUILESS_MAIN(DatabaseTest)
#include "databasetest.moc"
