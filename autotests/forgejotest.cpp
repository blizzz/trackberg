// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"
#include "forgejo.h"
#include "stats.h"
#include "sync.h"

#include <QJsonDocument>
#include <QSqlQuery>
#include <QTest>

using namespace Qt::StringLiterals;

class ForgejoTest : public QObject
{
    Q_OBJECT

    static QJsonObject json(const char *text)
    {
        const auto doc = QJsonDocument::fromJson(text);
        Q_ASSERT(doc.isObject());
        return doc.object();
    }

    static QVariant value(const QString &sql)
    {
        QSqlQuery q(sql);
        return q.next() ? q.value(0) : QVariant();
    }

    static QJsonObject item(int number, const QString &updated)
    {
        return {{u"number"_s, number}, {u"title"_s, u"t"_s}, {u"state"_s, u"open"_s}, {u"created_at"_s, u"2026-01-01T00:00:00Z"_s}, {u"updated_at"_s, updated},
                {u"user"_s, QJsonObject{{u"id"_s, 5}, {u"login"_s, u"alice"_s}}}};
    }

private Q_SLOTS:
    void init()
    {
        auto db = QSqlDatabase::addDatabase(u"QSQLITE"_s);
        db.setDatabaseName(u":memory:"_s);
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q;
        QVERIFY(q.exec(u"INSERT INTO repos (id, host, owner, name) VALUES (1, 'codeberg.org', 'o', 'r'), (2, 'github.com', 'o', 'r')"_s));
        QVERIFY(q.exec(u"INSERT INTO sync_state (repo_id, is_pr, watermark) VALUES (1, 0, 1000), (1, 1, 1000)"_s));
    }

    void cleanup()
    {
        QSqlDatabase::database().close();
        QSqlDatabase::removeDatabase(QLatin1String(QSqlDatabase::defaultConnection));
    }

    void testParseRepo_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("github") << u" nextcloud/server "_s << u"github.com nextcloud server"_s;
        QTest::newRow("github url") << u"https://www.github.com/nextcloud/server/issues/1"_s << u"github.com nextcloud server"_s;
        QTest::newRow("codeberg") << u"https://Codeberg.org/forgejo/forgejo/pulls?x=1#y"_s << u"codeberg.org forgejo forgejo"_s;
        QTest::newRow("clone url") << u"https://codeberg.org/a/b.git"_s << u"codeberg.org a b"_s;
        QTest::newRow("port") << u"https://git.example.com:3000/a/b/"_s << u"git.example.com:3000 a b"_s;
        QTest::newRow("default port") << u"https://git.example.com:443/a/b"_s << u"git.example.com a b"_s;
        for (const auto &bad : {u"a"_s, u"a/b/c"_s, u"a/.."_s, u"http://codeberg.org/a/b"_s, u"https://codeberg.org/a"_s, u"https://user:pw@codeberg.org/a/b"_s,
                                u"https://codeberg.org/%2e%2e/b"_s, u"https://codeberg.org/a%2Fb/c"_s, u"file:///a/b"_s, u"https:///a/b"_s, u"https://git.example.com:0/a/b"_s}) {
            QTest::newRow(qPrintable(bad)) << bad << QString();
        }
    }

    void testParseRepo()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const auto ref = Forgejo::parseRepo(input);
        QCOMPARE(ref ? QStringList({ref->host, ref->owner, ref->name}).join(u' ') : QString(), expected);
    }

    void testApiUrl()
    {
        QCOMPARE(Forgejo::apiUrl(u"git.example.com:3000"_s, {u"repos"_s, u"a"_s, u"b"_s}), QUrl(u"https://git.example.com:3000/api/v1/repos/a/b"_s));
        QVERIFY(Forgejo::apiUrl(u"codeberg.org"_s, {u"repos"_s, u".."_s}).isEmpty());
        QVERIFY(Forgejo::apiUrl(u"codeberg.org"_s, {u"a/b"_s}).isEmpty());
        QVERIFY(Forgejo::apiUrl(u"codeberg.org/x"_s, {u"a"_s}).isEmpty());
        QVERIFY(Forgejo::apiUrl(u"github.com"_s, {u"a"_s}).isEmpty());
        QVERIFY(Forgejo::apiUrl({}, {u"a"_s}).isEmpty());
    }

    void testLogins()
    {
        QCOMPARE(Forgejo::qualifiedLogin(u"github.com"_s, u"alice"_s), u"alice"_s);
        QCOMPARE(Forgejo::qualifiedLogin(u"codeberg.org"_s, u"alice"_s), u"alice@codeberg.org"_s);
        QCOMPARE(Forgejo::loginHost(u"alice"_s), u"github.com"_s);
        QCOMPARE(Forgejo::bareLogin(u"alice"_s), u"alice"_s);
        QCOMPARE(Forgejo::loginHost(u"alice@git.example.com:3000"_s), u"git.example.com:3000"_s);
        QCOMPARE(Forgejo::bareLogin(u"alice@git.example.com:3000"_s), u"alice"_s);
        QCOMPARE(Forgejo::normalizeLogin(u"@alice"_s), u"alice"_s);
        QCOMPARE(Forgejo::normalizeLogin(u"alice@GitHub.com"_s), u"alice"_s);
        QCOMPARE(Forgejo::normalizeLogin(u"@a_l.ice@Codeberg.org"_s), u"a_l.ice@codeberg.org"_s);
        QCOMPARE(Forgejo::normalizeLogin(u"a_b"_s), QString());
        QCOMPARE(Forgejo::normalizeLogin(u"alice@"_s), QString());
    }

    void testActor()
    {
        const auto login = [](const char *text) {
            return Forgejo::actor(u"codeberg.org"_s, json(text)).toObject();
        };
        QVERIFY(login(R"({"user": {"id": -1, "login": "Ghost"}})").isEmpty());
        QVERIFY(login(R"({"user": null, "team": {"name": "x"}})").isEmpty());
        QVERIFY(Sync::isBot(login(R"({"user": {"id": -2, "login": "forgejo-actions"}})")));
        QVERIFY(!Sync::isBot(login(R"({"user": {"id": 3, "login": "alice"}})")));
        QCOMPARE(login(R"({"user": {"id": 3, "login": "importer"}, "original_author": "bob"})").value(u"login"_s).toString(), u"bob@codeberg.org"_s);
    }

    void testPullRequest()
    {
        const auto pr = json(R"({"number": 5, "title": "T", "state": "closed", "created_at": "2026-01-01T01:00:00+01:00", "updated_at": "2026-01-09T00:00:00Z",
            "closed_at": "2026-01-08T00:00:00Z", "labels": [{"name": "bug"}], "user": {"id": 1, "login": "alice"},
            "pull_request": {"merged": true, "merged_at": "2026-01-08T00:00:00Z", "draft": false}})");
        const QJsonArray comments{json(R"({"user": {"id": -2, "login": "forgejo-actions"}, "created_at": "2026-01-01T02:00:00Z"})"),
                                  json(R"({"user": {"id": 1, "login": "alice"}, "created_at": "2026-01-02T00:00:00Z"})"),
                                  json(R"({"user": {"id": 2, "login": "bob"}, "created_at": "2026-01-03T00:00:00Z"})")};
        const QJsonArray reviews{json(R"({"user": {"id": 3, "login": "carol"}, "state": "REQUEST_REVIEW", "submitted_at": "2026-01-01T03:00:00Z"})"),
                                 json(R"({"user": {"id": 3, "login": "carol"}, "state": "PENDING", "submitted_at": "2026-01-01T03:00:00Z"})"),
                                 json(R"({"user": {"id": 3, "login": "carol"}, "state": "APPROVED", "submitted_at": "2026-01-05T00:00:00Z"})"),
                                 json(R"({"user": {"id": 2, "login": "bob"}, "state": "REQUEST_CHANGES", "submitted_at": "2026-01-04T00:00:00Z"})")};
        const auto store = [&](const QJsonArray &r) {
            Sync::State state;
            const QJsonObject conn{{u"nodes"_s, QJsonArray{Forgejo::itemNode(u"codeberg.org"_s, pr, comments, r)}}, {u"pageInfo"_s, QJsonObject{{u"hasNextPage"_s, false}}}};
            return Sync::applyPage(QSqlDatabase::database(), 1, true, state, {{u"repository"_s, QJsonObject{{u"pullRequests"_s, conn}}}}).result;
        };
        QCOMPARE(store(reviews), Sync::Page::Ok);
        QCOMPARE(value(u"SELECT author FROM items"_s).toString(), u"alice@codeberg.org"_s);
        QCOMPARE(value(u"SELECT created_at FROM items"_s).toLongLong(), Sync::ts(u"2026-01-01T00:00:00Z"_s));
        QCOMPARE(value(u"SELECT merged_at FROM items"_s).toLongLong(), Sync::ts(u"2026-01-08T00:00:00Z"_s));
        QCOMPARE(value(u"SELECT first_reply_at FROM items"_s).toLongLong(), Sync::ts(u"2026-01-03T00:00:00Z"_s));
        QCOMPARE(value(u"SELECT first_review_at FROM items"_s).toLongLong(), Sync::ts(u"2026-01-04T00:00:00Z"_s));
        QCOMPARE(value(u"SELECT label FROM item_labels"_s).toString(), u"bug"_s);
        QCOMPARE(value(u"SELECT group_concat(login || ' ' || kind, ', ') FROM (SELECT * FROM participation ORDER BY at)"_s).toString(),
                 u"bob@codeberg.org comment, bob@codeberg.org CHANGES_REQUESTED, carol@codeberg.org APPROVED"_s);

        auto dismissed = reviews;
        auto approval = dismissed[2].toObject();
        approval.insert(u"dismissed"_s, true);
        dismissed[2] = approval;
        QCOMPARE(store(dismissed), Sync::Page::Ok);
        QCOMPARE(value(u"SELECT group_concat(kind) FROM participation WHERE login = 'carol@codeberg.org'"_s).toString(), u"DISMISSED"_s);
    }

    void testDraftAndReopened()
    {
        const auto node = Forgejo::itemNode(u"codeberg.org"_s, json(R"({"number": 1, "state": "open", "closed_at": null, "pull_request": {"merged": false, "merged_at": null, "draft": true}})"), {}, {});
        QCOMPARE(node.value(u"state"_s).toString(), u"OPEN"_s);
        QVERIFY(node.value(u"isDraft"_s).toBool());
        QVERIFY(node.value(u"mergedAt"_s).isNull());
    }

    // a server that pages like Forgejo: updated_at >= since, oldest first, `limit` per page
    void testPaging_data()
    {
        QTest::addColumn<QList<int>>("seconds");
        QTest::newRow("distinct") << QList<int>{1, 2, 3, 4, 5, 6, 7};
        QTest::newRow("ties fill pages") << QList<int>{1, 2, 2, 2, 2, 2, 2, 2, 3, 4};
        QTest::newRow("ties at the end") << QList<int>{1, 2, 5, 5, 5, 5, 5};
        QTest::newRow("all the same") << QList<int>{3, 3, 3, 3, 3, 3};
        QTest::newRow("empty") << QList<int>{};
    }

    void testPaging()
    {
        QFETCH(QList<int>, seconds);
        constexpr int limit = 3;
        Sync::State state;
        state.watermark = 1000;
        Forgejo::Position position;
        for (int requests = 0;; ++requests) {
            QVERIFY(requests < 20);
            QJsonArray matching;
            for (int i = 0; i < seconds.size(); ++i) {
                if (seconds[i] >= position.since) {
                    matching << item(i + 1, Forgejo::cursor(seconds[i]));
                }
            }
            QJsonArray nodes;
            qint64 last = 0;
            const int offset = (position.page - 1) * limit;
            for (int i = offset; i < std::min<int>(offset + limit, matching.size()); ++i) {
                last = Sync::ts(matching[i].toObject().value(u"updated_at"_s));
                nodes << Forgejo::itemNode(u"codeberg.org"_s, matching[i].toObject(), {}, {});
            }
            if (!nodes.isEmpty()) {
                position = Forgejo::next(position, last);
            }
            const QJsonObject conn{{u"nodes"_s, nodes},
                                   {u"pageInfo"_s, QJsonObject{{u"hasNextPage"_s, offset + limit < matching.size()}, {u"endCursor"_s, Forgejo::cursor(position.since)}}}};
            const auto page = Sync::applyPage(QSqlDatabase::database(), 1, false, state, {{u"repository"_s, QJsonObject{{u"issues"_s, conn}}}});
            QCOMPARE(page.result, Sync::Page::Ok);
            if (!page.hasNext) {
                break;
            }
            // an interrupted sync resumes here
            QCOMPARE(Sync::ts(value(u"SELECT cursor FROM sync_state WHERE is_pr = 0"_s).toString()), position.since);
        }
        QCOMPARE(value(u"SELECT COUNT(*) FROM items"_s).toInt(), seconds.size());
        QCOMPARE(value(u"SELECT full_done FROM sync_state WHERE is_pr = 0"_s).toInt(), 1);
    }

    void testOldServerOrder()
    {
        QVERIFY(Forgejo::sortedByUpdate({item(1, u"2026-01-01T00:00:00Z"_s), item(2, u"2026-01-01T00:30:00Z"_s)}));
        QVERIFY(!Forgejo::sortedByUpdate({item(2, u"2026-01-02T00:00:00Z"_s), item(1, u"2026-01-01T00:00:00Z"_s)}));
        // offsets, not text order
        QVERIFY(Forgejo::sortedByUpdate({item(1, u"2026-01-01T02:00:00+02:00"_s), item(2, u"2026-01-01T01:00:00Z"_s)}));
    }

    void testSameLoginOnTwoHosts()
    {
        QSqlQuery q;
        QVERIFY(q.exec(u"INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, updated_at)"
                       " VALUES (1, 1, 0, 'alice@codeberg.org', 0, 1767225600, 1), (2, 1, 0, 'alice', 0, 1767225600, 1)"_s));
        QVERIFY(q.exec(u"INSERT INTO people VALUES ('alice', 'team')"_s));
        Stats::Filter f;
        f.repoIds = {1, 2};
        f.hiddenCategories = {u"team"_s};
        const auto items = Stats::items(QSqlDatabase::database(), f, 1767225600, 1767225600 + 86400, Stats::Kind::IssuesOpened);
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].author, u"alice@codeberg.org"_s);
    }
};

QTEST_GUILESS_MAIN(ForgejoTest)
#include "forgejotest.moc"
