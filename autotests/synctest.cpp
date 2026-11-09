// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"
#include "sync.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QTest>

class SyncTest : public QObject
{
    Q_OBJECT

    static QJsonObject actor(const char *login, bool bot = false)
    {
        return {{QStringLiteral("login"), QString::fromLatin1(login)}, {QStringLiteral("__typename"), bot ? QStringLiteral("Bot") : QStringLiteral("User")}};
    }

    static QJsonObject issue(int number, const char *updated, QJsonArray comments = {})
    {
        return {{QStringLiteral("number"), number},
                {QStringLiteral("title"), QStringLiteral("Issue %1").arg(number)},
                {QStringLiteral("state"), QStringLiteral("OPEN")},
                {QStringLiteral("createdAt"), QStringLiteral("2026-01-01T00:00:00Z")},
                {QStringLiteral("updatedAt"), QString::fromLatin1(updated)},
                {QStringLiteral("author"), actor("alice")},
                {QStringLiteral("labels"), QJsonObject{{QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("bug")}}}}}},
                {QStringLiteral("comments"), QJsonObject{{QStringLiteral("nodes"), comments}}}};
    }

    static QJsonObject data(const QJsonArray &nodes, bool hasNext, const char *cursor)
    {
        const QJsonObject conn{{QStringLiteral("nodes"), nodes},
                               {QStringLiteral("pageInfo"), QJsonObject{{QStringLiteral("hasNextPage"), hasNext}, {QStringLiteral("endCursor"), QString::fromLatin1(cursor)}}}};
        return {{QStringLiteral("repository"), QJsonObject{{QStringLiteral("issues"), conn}}}};
    }

    static QVariantList syncState()
    {
        QSqlQuery q(QStringLiteral("SELECT cursor, full_done, watermark FROM sync_state WHERE repo_id = 1 AND is_pr = 0"));
        return q.next() ? QVariantList{q.value(0), q.value(1).toInt(), q.value(2).toLongLong()} : QVariantList{};
    }

    static int count(const char *sql)
    {
        QSqlQuery q(QString::fromLatin1(sql));
        return q.next() ? q.value(0).toInt() : -1;
    }

private Q_SLOTS:
    void init()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q;
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, owner, name) VALUES (1, 'o', 'r')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO sync_state (repo_id, is_pr, watermark) VALUES (1, 0, 1000)")));
    }

    void cleanup()
    {
        QSqlDatabase::database().close();
        QSqlDatabase::removeDatabase(QLatin1String(QSqlDatabase::defaultConnection));
    }

    void testMissingRepositoryIsNoFinalPage()
    {
        const auto before = syncState();
        for (const auto &d : {QJsonObject{{QStringLiteral("repository"), QJsonValue::Null}}, QJsonObject{}}) {
            Sync::State state;
            state.watermark = 1000;
            const auto page = Sync::applyPage(QSqlDatabase::database(), 1, false, state, d);
            QCOMPARE(page.result, Sync::Page::NotFound);
            QVERIFY(!page.stored);
            QCOMPARE(syncState(), before);
        }
        QCOMPARE(syncState()[1].toInt(), 0);
    }

    void testFullSync()
    {
        Sync::State state;
        state.watermark = 1000;
        auto page = Sync::applyPage(QSqlDatabase::database(), 1, false, state,
                                    data({issue(1, "2026-01-02T00:00:00Z"), issue(2, "2026-01-03T00:00:00Z")}, true, "c1"));
        QCOMPARE(page.result, Sync::Page::Ok);
        QVERIFY(page.hasNext);
        QCOMPARE(syncState(), (QVariantList{QStringLiteral("c1"), 0, 1000}));
        page = Sync::applyPage(QSqlDatabase::database(), 1, false, state, data({issue(3, "2026-01-04T00:00:00Z")}, false, "c2"));
        QVERIFY(!page.hasNext);
        QCOMPARE(syncState(), (QVariantList{QStringLiteral("c2"), 1, 1000}));
        QCOMPARE(count("SELECT COUNT(*) FROM items"), 3);
        QCOMPARE(count("SELECT COUNT(*) FROM item_labels WHERE label = 'bug'"), 3);
    }

    void testIncrementalStopsAtWatermark()
    {
        const qint64 watermark = Sync::ts(QStringLiteral("2026-02-01T00:00:00Z"));
        QSqlQuery q;
        QVERIFY(q.exec(QStringLiteral("UPDATE sync_state SET full_done = 1, watermark = %1").arg(watermark)));
        Sync::State state;
        state.fullDone = true;
        state.watermark = watermark;
        const auto page = Sync::applyPage(QSqlDatabase::database(), 1, false, state,
                                          data({issue(7, "2026-03-01T00:00:00Z"), issue(8, "2026-01-15T00:00:00Z")}, true, "c"));
        QVERIFY(!page.hasNext);
        QCOMPARE(count("SELECT COUNT(*) FROM items"), 1);
        QCOMPARE(syncState()[2].toLongLong(), Sync::ts(QStringLiteral("2026-03-01T00:00:00Z")));
    }

    void testFirstReplyIgnoresAuthorAndBots()
    {
        const auto comment = [](QJsonObject who, const char *at) {
            return QJsonObject{{QStringLiteral("author"), who}, {QStringLiteral("createdAt"), QString::fromLatin1(at)}};
        };
        const QJsonArray comments{comment(actor("alice"), "2026-01-02T00:00:00Z"), comment(actor("renovate[bot]"), "2026-01-03T00:00:00Z"),
                                  comment(actor("github-actions", true), "2026-01-04T00:00:00Z"), comment(actor("bob"), "2026-01-05T00:00:00Z")};
        Sync::State state;
        Sync::applyPage(QSqlDatabase::database(), 1, false, state, data({issue(1, "2026-01-06T00:00:00Z", comments)}, false, "c"));
        QCOMPARE(count("SELECT first_reply_at FROM items WHERE number = 1"), Sync::ts(QStringLiteral("2026-01-05T00:00:00Z")));
    }
};

QTEST_GUILESS_MAIN(SyncTest)
#include "synctest.moc"
