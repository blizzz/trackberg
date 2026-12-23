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

    static QJsonObject data(const QJsonArray &nodes, bool hasNext, const char *cursor, bool isPr = false)
    {
        const QJsonObject conn{{QStringLiteral("nodes"), nodes},
                               {QStringLiteral("pageInfo"), QJsonObject{{QStringLiteral("hasNextPage"), hasNext}, {QStringLiteral("endCursor"), QString::fromLatin1(cursor)}}}};
        return {{QStringLiteral("repository"), QJsonObject{{isPr ? QStringLiteral("pullRequests") : QStringLiteral("issues"), conn}}}};
    }

    static QJsonObject comment(const QJsonObject &who, const char *at)
    {
        return {{QStringLiteral("author"), who}, {QStringLiteral("createdAt"), QString::fromLatin1(at)}};
    }

    static QJsonObject nodes(const QJsonArray &entries)
    {
        return {{QStringLiteral("nodes"), entries}};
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

    void testDescriptions()
    {
        const auto db = QSqlDatabase::database();
        const auto found = [](const char *word) {
            return count(qPrintable(QStringLiteral("SELECT COUNT(*) FROM item_text WHERE item_text MATCH '%1'").arg(QLatin1String(word))));
        };
        auto a = issue(1, "2026-01-02T00:00:00Z");
        a.insert(QStringLiteral("body"), QStringLiteral("<!-- template\nhint -->The Kalender crashes"));
        Sync::State state;
        Sync::applyPage(db, 1, false, state, data({a}, false, "c"));
        QCOMPARE(found("kalender"), 1);
        QCOMPARE(found("hint"), 0);
        // edited: replaced, not added
        a.insert(QStringLiteral("body"), QStringLiteral("Something else"));
        Sync::State again;
        Sync::applyPage(db, 1, false, again, data({a}, false, "c"));
        QCOMPARE(found("kalender"), 0);
        QCOMPARE(count("SELECT COUNT(*) FROM item_text"), 1);

        QCOMPARE(count("SELECT bodies_done FROM sync_state"), 0);
        const QJsonArray nodes{QJsonObject{{QStringLiteral("number"), 1}, {QStringLiteral("body"), QStringLiteral("backfilled")}},
                               QJsonObject{{QStringLiteral("number"), 2}, {QStringLiteral("body"), QJsonValue::Null}}};
        QVERIFY(Sync::applyBodies(db, 1, false, nodes, QStringLiteral("x"), false));
        QCOMPARE(count("SELECT COUNT(*) FROM sync_state WHERE bodies_cursor = 'x' AND NOT bodies_done"), 1);
        QVERIFY(Sync::applyBodies(db, 1, false, {}, QStringLiteral("y"), true));
        QCOMPARE(count("SELECT bodies_done FROM sync_state"), 1);
        QCOMPARE(found("backfilled"), 1);
        QCOMPARE(count("SELECT rowid = (1 << 32) + 1 FROM item_text WHERE item_text MATCH 'backfilled'"), 1);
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
        const QJsonArray comments{comment(actor("alice"), "2026-01-02T00:00:00Z"), comment(actor("renovate[bot]"), "2026-01-03T00:00:00Z"),
                                  comment(actor("github-actions", true), "2026-01-04T00:00:00Z"), comment(actor("bob"), "2026-01-05T00:00:00Z")};
        Sync::State state;
        Sync::applyPage(QSqlDatabase::database(), 1, false, state, data({issue(1, "2026-01-06T00:00:00Z", comments)}, false, "c"));
        QCOMPARE(count("SELECT first_reply_at FROM items WHERE number = 1"), Sync::ts(QStringLiteral("2026-01-05T00:00:00Z")));
    }

    void testParticipation()
    {
        QJsonObject n = issue(1, "2026-01-06T00:00:00Z",
                              {comment(actor("alice"), "2026-01-02T00:00:00Z"), comment(actor("renovate[bot]"), "2026-01-03T00:00:00Z"),
                               comment(QJsonObject{}, "2026-01-03T00:00:00Z"), comment(actor("bob"), "2026-01-04T00:00:00Z")});
        n.insert(QStringLiteral("lastComments"), nodes({comment(actor("bob"), "2026-01-04T00:00:00Z"), comment(actor("carol"), "2026-01-05T00:00:00Z")}));
        Sync::State state;
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(Sync::applyPage(QSqlDatabase::database(), 1, false, state, data({n}, false, "c")).result, Sync::Page::Ok);
        }
        QCOMPARE(count("SELECT COUNT(*) FROM participation"), 2);
        QCOMPARE(count("SELECT COUNT(*) FROM participation WHERE number = 1 AND kind = 'comment' AND login IN ('bob', 'carol')"), 2);

        const auto review = [](const char *login, const char *state, QJsonValue at) {
            return QJsonObject{{QStringLiteral("author"), actor(login)}, {QStringLiteral("state"), QString::fromLatin1(state)}, {QStringLiteral("submittedAt"), at}};
        };
        QJsonObject pr = issue(2, "2026-01-06T00:00:00Z");
        pr.insert(QStringLiteral("reviews"), nodes({review("alice", "COMMENTED", QStringLiteral("2026-01-02T00:00:00Z")),
                                                    review("dave", "CHANGES_REQUESTED", QStringLiteral("2026-01-03T00:00:00Z")),
                                                    review("erin", "PENDING", QJsonValue::Null)}));
        pr.insert(QStringLiteral("lastReviews"), nodes({review("dave", "APPROVED", QStringLiteral("2026-01-04T00:00:00Z"))}));
        QSqlQuery q;
        QVERIFY(q.exec(QStringLiteral("INSERT INTO sync_state (repo_id, is_pr) VALUES (1, 1)")));
        Sync::State prState;
        QCOMPARE(Sync::applyPage(QSqlDatabase::database(), 1, true, prState, data({pr}, false, "c", true)).result, Sync::Page::Ok);
        QCOMPARE(count("SELECT COUNT(*) FROM participation WHERE number = 2"), 2);
        QCOMPARE(count("SELECT COUNT(*) FROM participation WHERE number = 2 AND login = 'DAVE' AND kind IN ('CHANGES_REQUESTED', 'APPROVED')"), 2);

        pr.insert(QStringLiteral("lastReviews"), nodes({review("dave", "DISMISSED", QStringLiteral("2026-01-04T00:00:00Z"))}));
        QCOMPARE(Sync::applyPage(QSqlDatabase::database(), 1, true, prState, data({pr}, false, "c", true)).result, Sync::Page::Ok);
        QCOMPARE(count("SELECT COUNT(*) FROM participation WHERE number = 2 AND login = 'dave' AND kind = 'APPROVED'"), 0);
        QCOMPARE(count("SELECT COUNT(*) FROM participation WHERE number = 2 AND login = 'dave' AND kind = 'DISMISSED'"), 1);
    }
};

QTEST_GUILESS_MAIN(SyncTest)
#include "synctest.moc"
