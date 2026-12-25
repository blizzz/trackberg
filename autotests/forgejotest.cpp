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

    static Forgejo::Source source()
    {
        return {u"codeberg.org"_s, u"codeberg.org"_s};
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

    void testParseBody()
    {
        QVERIFY(Forgejo::parseBody("null\n") && Forgejo::parseBody("null\n")->isArray());
        QVERIFY(Forgejo::parseBody("[]")->isArray());
        QCOMPARE(Forgejo::parseBody(R"({"a": 1})")->toObject().value(u"a"_s).toInt(), 1);
        QVERIFY(!Forgejo::parseBody("<html></html>"));
        QVERIFY(!Forgejo::parseBody(""));
    }

    void testApiUrl()
    {
        QCOMPARE(Forgejo::apiUrl(u"git.example.com:3000"_s, {u"repos"_s, u"a"_s, u"b"_s}), QUrl(u"https://git.example.com:3000/api/v1/repos/a/b"_s));
        QCOMPARE(Forgejo::apiUrl(u"codeberg.org"_s, {u"\u00fc"_s, u"a #1%2F?@&.txt"_s}, {{u"ref"_s, u"x"_s}}).toEncoded(),
                 "https://codeberg.org/api/v1/%C3%BC/a%20%231%252F%3F%40%26.txt?ref=x"_ba);
        QVERIFY(Forgejo::apiUrl(u"codeberg.org"_s, {u"repos"_s, u".."_s}).isEmpty());
        QVERIFY(Forgejo::apiUrl(u"codeberg.org"_s, {u"repos"_s, QString()}).isEmpty());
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
            return Forgejo::actor(source(), json(text)).toObject();
        };
        QVERIFY(login(R"({"user": {"id": -1, "login": "Ghost"}})").isEmpty());
        QVERIFY(login(R"({"user": null, "team": {"name": "x"}})").isEmpty());
        QVERIFY(Sync::isBot(login(R"({"user": {"id": -2, "login": "forgejo-actions"}})")));
        QVERIFY(!Sync::isBot(login(R"({"user": {"id": 3, "login": "alice"}})")));
        const auto imported = json(R"({"user": {"id": 3, "login": "importer"}, "original_author": "bob"})");
        QCOMPARE(Forgejo::actor(Forgejo::source(u"codeberg.org"_s, {}), imported).toObject().value(u"login"_s).toString(), u"bob@codeberg.org"_s);
        const auto from = [&](const QString &url) {
            return Forgejo::actor(Forgejo::source(u"codeberg.org"_s, {{u"original_url"_s, url}}), imported).toObject().value(u"login"_s).toString();
        };
        QCOMPARE(from(u"https://github.com/o/r"_s), u"bob"_s);
        const auto odd = json(R"({"original_author": "<img src='x'> B&b"})");
        QCOMPARE(Forgejo::actor(Forgejo::source(u"codeberg.org"_s, {{u"original_url"_s, u"https://github.com/o/r"_s}}), odd).toObject().value(u"login"_s).toString(), u"img src=x Bb@codeberg.org"_s);
        QCOMPARE(from(u"https://gitlab.com/o/r.git"_s), u"bob@gitlab.com"_s);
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
            const QJsonObject conn{{u"nodes"_s, QJsonArray{Forgejo::itemNode(source(), pr, comments, r)}}, {u"pageInfo"_s, QJsonObject{{u"hasNextPage"_s, false}}}};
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
        const auto node = Forgejo::itemNode(source(), json(R"({"number": 1, "state": "open", "closed_at": null, "pull_request": {"merged": false, "merged_at": null, "draft": true}})"), {}, {});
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
                nodes << Forgejo::itemNode(source(), matching[i].toObject(), {}, {});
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

    void testRenameHost()
    {
        const auto db = QSqlDatabase::database();
        QSqlQuery q;
        QVERIFY(q.exec(u"INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, updated_at)"
                       " VALUES (1, 1, 0, 'a_l@codeberg.org', 0, 1, 1), (1, 2, 0, 'ghost', 0, 1, 1), (2, 1, 0, 'alice', 0, 1, 1), (2, 2, 0, 'x@notcodeberg.org', 0, 1, 1)"_s));
        QVERIFY(q.exec(u"INSERT INTO participation VALUES (1, 1, 'bob@codeberg.org', 'comment', 2)"_s));
        QVERIFY(q.exec(u"INSERT INTO people VALUES ('bob@codeberg.org', 'team'), ('bob', 'partner')"_s));
        QVERIFY(q.exec(u"INSERT INTO views (id, name, excluded_authors) VALUES (1, 'v', '[\"bob\",\"Bob@Codeberg.org\"]')"_s));
        QVERIFY(q.exec(u"INSERT INTO notifications (thread_id, host, repo_owner, repo_name, subject_type, title, reason, updated_at) VALUES"
                       " ('5', 'github.com', 'o', 'r', 'Issue', '', '', 1), ('codeberg.org/5', 'codeberg.org', 'o', 'r', 'Issue', '', '', 1)"_s));
        QVERIFY(q.exec(u"INSERT INTO notifications_done VALUES ('codeberg.org/5', 1), ('5', 1)"_s));
        QVERIFY(q.exec(u"INSERT INTO notifications_seen VALUES ('codeberg.org/5', 1), ('5', 1)"_s));
        QVERIFY(q.exec(u"INSERT INTO analyses (repo_owner, repo_name, number, kind, created_at, text) VALUES ('o', 'r', 1, 'review', 1, 'gh'), ('codeberg.org/o', 'r', 1, 'review', 1, 'cb')"_s));
        QVERIFY(q.exec(u"INSERT INTO analysis_followups (repo_owner, repo_name, number, seq, created_at, question, answer) VALUES ('codeberg.org/o', 'r', 1, 1, 1, '', '')"_s));
        const auto snapshot = [] {
            return QStringList{value(u"SELECT group_concat(host || id) FROM (SELECT * FROM repos ORDER BY id)"_s).toString(),
                               value(u"SELECT group_concat(author) FROM (SELECT * FROM items ORDER BY repo_id, number)"_s).toString(),
                               value(u"SELECT login FROM participation"_s).toString(),
                               value(u"SELECT group_concat(login || category) FROM (SELECT * FROM people ORDER BY category)"_s).toString(),
                               value(u"SELECT excluded_authors FROM views"_s).toString(),
                               value(u"SELECT group_concat(host || ' ' || thread_id) FROM (SELECT * FROM notifications ORDER BY thread_id)"_s).toString(),
                               value(u"SELECT group_concat(thread_id) FROM (SELECT * FROM notifications_done ORDER BY thread_id)"_s).toString(),
                               value(u"SELECT group_concat(thread_id) FROM (SELECT * FROM notifications_seen ORDER BY thread_id)"_s).toString(),
                               value(u"SELECT group_concat(repo_owner || ' ' || text) FROM (SELECT * FROM analyses ORDER BY text)"_s).toString(),
                               value(u"SELECT repo_owner FROM analysis_followups"_s).toString()};
        };
        QCOMPARE(Forgejo::renameHost(db, u"codeberg.org"_s, u"github.com"_s), Forgejo::Rename::Failed);
        QCOMPARE(Forgejo::renameHost(db, u"codeberg.org"_s, u"Bad Host"_s), Forgejo::Rename::Failed);
        QCOMPARE(Forgejo::renameHost(db, u"codeberg.org"_s, u"git.example.com:3000"_s), Forgejo::Rename::Ok);
        const QStringList expected{u"git.example.com:30001,github.com2"_s, u"a_l@git.example.com:3000,ghost,alice,x@notcodeberg.org"_s, u"bob@git.example.com:3000"_s,
                                   u"bobpartner,bob@git.example.com:3000team"_s, u"[\"bob\",\"Bob@git.example.com:3000\"]"_s,
                                   u"github.com 5,git.example.com:3000 git.example.com:3000/5"_s, u"5,git.example.com:3000/5"_s, u"5,git.example.com:3000/5"_s,
                                   u"git.example.com:3000/o cb,o gh"_s, u"git.example.com:3000/o"_s};
        QCOMPARE(snapshot(), expected);

        QVERIFY(q.exec(u"INSERT INTO repos (id, host, owner, name) VALUES (3, 'codeberg.org', 'O', 'r')"_s));
        const auto before = snapshot();
        QCOMPARE(Forgejo::renameHost(db, u"git.example.com:3000"_s, u"codeberg.org"_s), Forgejo::Rename::Conflict);
        QCOMPARE(snapshot(), before);
    }

    void testChangedFiles()
    {
        const auto file = [](const char *text) {
            const auto f = Forgejo::changedFile(json(text));
            return QStringList{f.base, f.head};
        };
        QCOMPARE(file(R"({"filename": "a", "status": "added"})"), (QStringList{QString(), u"a"_s}));
        QCOMPARE(file(R"({"filename": "a", "status": "deleted"})"), (QStringList{u"a"_s, QString()}));
        QCOMPARE(file(R"({"filename": "a", "status": "changed"})"), (QStringList{u"a"_s, u"a"_s}));
        QCOMPARE(file(R"({"filename": "b", "status": "renamed", "previous_filename": "a"})"), (QStringList{u"a"_s, u"b"_s}));

        QCOMPARE(Forgejo::fileText(json(R"({"type": "file", "encoding": "base64", "size": 3, "content": "w7wK"})")), u"\u00fc\n"_s);
        QCOMPARE(Forgejo::fileText(json(R"({"type": "file", "encoding": "base64", "size": 0, "content": ""})")), QString());
        for (const char *none : {R"({"type": "file", "encoding": "base64", "size": 3, "content": "YQBj"})", R"({"type": "file", "encoding": "base64", "size": 1, "content": "/w=="})",
                                 R"({"type": "file", "encoding": "base64", "size": 99, "content": ""})", R"({"type": "file", "encoding": null, "size": 9, "content": null})",
                                 R"({"type": "symlink", "size": 7, "content": null, "target": "x"})", R"({})"}) {
            QVERIFY2(!Forgejo::fileText(json(none)), none);
        }
        const auto checks = Forgejo::checks({json(R"({"context": "ci", "status": "failure", "description": "broke", "target_url": "/x"})")});
        QCOMPARE(checks, (QJsonArray{json(R"({"name": "ci", "result": "failure", "details": "broke"})")}));
    }

    void testIsPublic()
    {
        QVERIFY(Forgejo::isPublic(json(R"({"private": false, "internal": false, "owner": {"visibility": "public"}})")));
        QVERIFY(Forgejo::isPublic(json(R"({"private": false})")));
        QVERIFY(!Forgejo::isPublic({}));
        QVERIFY(!Forgejo::isPublic(json(R"({"private": true, "owner": {"visibility": "public"}})")));
        QVERIFY(!Forgejo::isPublic(json(R"({"private": false, "internal": true})")));
        QVERIFY(!Forgejo::isPublic(json(R"({"private": false, "internal": false, "owner": {"visibility": "limited"}})")));
    }

    void testDetailAndUser()
    {
        const auto issue = json(R"({"number": 1, "state": "open", "body": "B", "user": {"id": 1, "login": "alice"}, "assignees": [{"id": 2, "login": "bob"}]})");
        const QJsonArray comments(json(R"({"c": [{"body": "x"}, {"body": "y"}]})").value(u"c"_s).toArray());
        auto node = Forgejo::detailNode(source(), issue, comments, {}, {});
        QVERIFY(!node.contains(u"reviews"_s));
        QCOMPARE(node.value(u"comments"_s).toObject().value(u"totalCount"_s).toInt(), 2);
        QCOMPARE(node.value(u"assignees"_s).toObject().value(u"nodes"_s).toArray().first().toObject().value(u"login"_s).toString(), u"bob@codeberg.org"_s);
        auto pr = issue;
        pr.insert(u"pull_request"_s, QJsonObject{});
        node = Forgejo::detailNode(source(), pr, {}, {}, json(R"({"base": {"ref": "main", "sha": "b"}, "head": {"sha": "h"}, "merge_base": "m"})"));
        QCOMPARE(node.value(u"headRefOid"_s).toString(), u"h"_s);
        QCOMPARE(node.value(u"baseRefOid"_s).toString(), u"m"_s);
        QVERIFY(node.contains(u"reviews"_s));
        QCOMPARE(node.value(u"baseRefName"_s).toString(), u"main"_s);

        const auto avatar = [](const char *url) {
            return Forgejo::userNode(u"codeberg.org"_s, {{u"avatar_url"_s, QString::fromLatin1(url)}}).value(u"avatarUrl"_s).toString();
        };
        QCOMPARE(avatar("https://codeberg.org/avatars/x"), u"https://codeberg.org/avatars/x"_s);
        QCOMPARE(avatar("https://tracker.example.com/x"), QString());
        QCOMPARE(avatar("http://codeberg.org/avatars/x"), QString());
    }

    void testReviewThreads()
    {
        // as Forgejo 15 sends them: an answer has the review and line of the comment it answers
        const auto comments = json(R"({"c": [
            {"id": 2, "body": "Use Ten", "user": {"id": 2, "login": "maint"}, "resolver": null, "path": "a.txt", "position": 10, "original_position": 0, "diff_hunk": "+ten", "html_url": "u"},
            {"id": 5, "body": "reply", "user": {"id": 1, "login": "dev"}, "resolver": null, "path": "a.txt", "position": 10, "original_position": 0},
            {"id": 3, "body": "old side", "user": {"id": 2, "login": "maint"}, "resolver": {"id": 1, "login": "dev"}, "path": "a.txt", "position": 0, "original_position": 20}]})").value(u"c"_s).toArray();
        const auto threads = Forgejo::reviewThreads(source(), comments);
        QCOMPARE(threads.size(), 2);
        const auto first = threads.at(0).toObject();
        QCOMPARE(first.value(u"line"_s).toInt(), 10);
        QVERIFY(!first.value(u"isResolved"_s).toBool());
        const auto nodes = first.value(u"comments"_s).toObject().value(u"nodes"_s).toArray();
        QCOMPARE(nodes.size(), 2);
        QCOMPARE(nodes.first().toObject().value(u"author"_s).toObject().value(u"login"_s).toString(), u"maint@codeberg.org"_s);
        QCOMPARE(nodes.first().toObject().value(u"diffHunk"_s).toString(), u"+ten"_s);
        QCOMPARE(threads.at(1).toObject().value(u"line"_s).toInt(), 20);
        QVERIFY(threads.at(1).toObject().value(u"isResolved"_s).toBool());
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
