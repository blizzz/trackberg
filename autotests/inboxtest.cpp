// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"
#include "inbox.h"

#include <QJsonDocument>
#include <QSqlQuery>
#include <QTest>

using namespace Inbox;

class InboxTest : public QObject
{
    Q_OBJECT

    static Thread thread(const char *owner, const char *repo, const char *type, const char *reason, const char *title = "Fix the thing")
    {
        Thread t;
        t.owner = QString::fromLatin1(owner);
        t.repo = QString::fromLatin1(repo);
        t.type = QString::fromLatin1(type);
        t.reason = QString::fromLatin1(reason);
        t.title = QString::fromLatin1(title);
        return t;
    }

    static bool match(const Thread &t, const char *query)
    {
        const auto q = parse(QString::fromLatin1(query));
        if (q.error != Query::NoError) {
            qWarning() << "parse error" << q.error << q.errorArg << query;
            return false;
        }
        return matches(t, q);
    }

private Q_SLOTS:
    void testParseErrors()
    {
        QCOMPARE(parse(QStringLiteral("foo:bar")).error, Query::UnknownQualifier);
        QCOMPARE(parse(QStringLiteral("foo:bar")).errorArg, QStringLiteral("foo"));
        QCOMPARE(parse(QStringLiteral("repo:")).error, Query::MissingValue);
        QCOMPARE(parse(QStringLiteral("is:done")).error, Query::UnsupportedIs);
        QCOMPARE(parse(QStringLiteral("from:aliens")).error, Query::UnsupportedFrom);
        QCOMPARE(parse(QStringLiteral("from:Partners")).alternatives.first().first().value, QStringLiteral("partner"));
        QCOMPARE(parse(QStringLiteral("from:companies")).alternatives.first().first().value, QStringLiteral("company"));
        QCOMPARE(parse(QStringLiteral("OR reason:mention")).error, Query::DanglingOr);
        QCOMPARE(parse(QStringLiteral("reason:mention OR")).error, Query::DanglingOr);
        QCOMPARE(parse(QStringLiteral("reason:mention OR OR org:x")).error, Query::DanglingOr);
        QCOMPARE(parse(QString()).error, Query::NoError);
        QCOMPARE(parse(QStringLiteral("label:\"needs info\" -author:bob")).alternatives.first().size(), 2);
    }

    void testMatching()
    {
        auto pr = thread("nextcloud", "server", "PullRequest", "review_requested");
        QVERIFY(match(pr, ""));
        QVERIFY(match(pr, "repo:nextcloud/server"));
        QVERIFY(match(pr, "repo:Nextcloud/Server"));
        QVERIFY(match(pr, "repo:server"));
        QVERIFY(!match(pr, "repo:nextcloud/spreed"));
        QVERIFY(match(pr, "org:nextcloud"));
        QVERIFY(match(pr, "reason:review-requested"));
        QVERIFY(match(pr, "reason:review_requested"));
        QVERIFY(!match(pr, "reason:mention"));
        QVERIFY(match(pr, "is:pr is:unread"));
        pr.unread = false;
        QVERIFY(!match(pr, "is:unread"));
        QVERIFY(match(pr, "-is:unread"));
        pr.unread = true;
        QVERIFY(!match(pr, "is:issue"));
        QVERIFY(match(pr, "thing"));
        QVERIFY(!match(pr, "other"));

        // same qualifier ORed, different ones ANDed
        QVERIFY(match(pr, "reason:mention reason:review-requested org:nextcloud"));
        QVERIFY(!match(pr, "reason:mention reason:assign org:nextcloud"));
        QVERIFY(!match(pr, "reason:review-requested org:other"));
        // negation
        QVERIFY(!match(pr, "org:nextcloud -repo:nextcloud/server"));
        QVERIFY(match(pr, "-reason:subscribed"));
        // explicit OR between alternatives
        QVERIFY(match(pr, "org:other OR reason:review-requested"));
        QVERIFY(!match(pr, "org:other OR reason:mention"));
        QVERIFY(match(pr, "org:other or reason:review-requested"));
        QVERIFY(usesItemData(parse(QStringLiteral("org:x OR author:bob"))));
        QVERIFY(usesItemData(parse(QStringLiteral("-label:bug"))));
        QVERIFY(usesItemData(parse(QStringLiteral("is:merged"))));
        QVERIFY(usesItemData(parse(QStringLiteral("from:team"))));
        QVERIFY(!usesItemData(parse(QStringLiteral("is:pr reason:mention repo:o/r words"))));

        // item data is unknown: author/state never match, negations pass
        QVERIFY(!match(pr, "author:alice"));
        QVERIFY(match(pr, "-author:alice"));
        QVERIFY(!match(pr, "is:open"));
        QVERIFY(!match(pr, "from:contributor"));
        QVERIFY(match(pr, "-from:team"));

        pr.known = true;
        pr.author = QStringLiteral("alice");
        pr.state = QStringLiteral("merged");
        pr.labels = {QStringLiteral("needs info")};
        QVERIFY(match(pr, "author:Alice"));
        QVERIFY(match(pr, "is:closed is:merged"));
        QVERIFY(!match(pr, "is:open"));
        QVERIFY(match(pr, "label:\"needs info\""));
        QVERIFY(!match(pr, "-label:\"Needs Info\""));
        QVERIFY(match(pr, "author:bob OR is:merged label:\"needs info\""));

        QList<Thread> list{pr};
        categorize(list, {{QStringLiteral("alice"), QStringLiteral("team")}});
        pr = list.first();
        QVERIFY(match(pr, "from:team"));
        QVERIFY(match(pr, "from:teams -from:contributor"));
        QVERIFY(!match(pr, "-from:team"));
        categorize(list, {});
        QVERIFY(match(list.first(), "from:contributors"));

        pr.state = QStringLiteral("draft");
        QVERIFY(match(pr, "is:open"));
        QVERIFY(match(pr, "is:draft"));
        QVERIFY(!match(pr, "is:closed"));
        QVERIFY(!match(pr, "is:open -is:draft"));
        QVERIFY(usesItemData(parse(QStringLiteral("-is:draft"))));
    }

    void testScope()
    {
        auto t = thread("o", "a", "Issue", "mention");
        Stats::Filter f;
        QVERIFY(inScope(t, f));
        f.repoIds = {1};
        QVERIFY(!inScope(t, f));
        t.repoId = 1;
        QVERIFY(inScope(t, f));
        f.hideBots = true;
        t.isBot = true;
        QVERIFY(!inScope(t, f));
        t.isBot = false;
        f.includeLabels = {QStringLiteral("bug")};
        QVERIFY(!inScope(t, f));
        t.labels = {QStringLiteral("bug")};
        QVERIFY(inScope(t, f));
        f.includeLabels = {QStringLiteral("Bug")};
        QVERIFY(inScope(t, f));
        f.excludeLabels = {QStringLiteral("BUG")};
        QVERIFY(!inScope(t, f));
        f.excludeLabels.clear();
        t.known = true;
        t.author = QStringLiteral("Nextcloud-Command");
        f.excludedAuthors = {QStringLiteral("nextcloud-command")};
        QVERIFY(!inScope(t, f));
        f.excludedAuthors.clear();
        t.known = false;
        f.hiddenCategories = {QStringLiteral("team")};
        QVERIFY(inScope(t, f));
        t.category = QStringLiteral("team");
        QVERIFY(!inScope(t, f));
        f.hiddenCategories.clear();
        f.hideDrafts = true;
        QVERIFY(inScope(t, f));
        t.state = QStringLiteral("draft");
        QVERIFY(!inScope(t, f));
    }

    void testAllowedUrl()
    {
        QVERIFY(allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications"))));
        QVERIFY(allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications?all=false&per_page=50&page=2"))));
        QVERIFY(allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications/threads/123"))));
        QVERIFY(allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications/threads/123/subscription"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/graphql"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/repos/o/r/notifications"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications/../graphql"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications/threads/1/../../user"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications/threads/abc"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("http://api.github.com/notifications"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com.evil.example/notifications"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://user@api.github.com/notifications"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com:8443/notifications"))));
        QVERIFY(!allowedUrl(QUrl(QStringLiteral("https://api.github.com/notifications%2F..%2Fgraphql"))));
    }

    void testSubject()
    {
        QCOMPARE(subjectNumber(QStringLiteral("https://api.github.com/repos/o/r/pulls/42")), 42);
        QCOMPARE(subjectNumber(QStringLiteral("https://api.github.com/repos/o/r/issues/7")), 7);
        QCOMPARE(subjectNumber(QStringLiteral("https://api.github.com/repos/o/r/releases/99")), 0);
        QCOMPARE(subjectNumber(QString()), 0);

        const auto json = QJsonDocument::fromJson(
                              "{\"id\":\"123\",\"reason\":\"review_requested\",\"updated_at\":\"2026-10-14T12:00:00Z\","
                              "\"repository\":{\"name\":\"server\",\"owner\":{\"login\":\"nextcloud\"}},"
                              "\"subject\":{\"type\":\"PullRequest\",\"title\":\"Fix it\",\"url\":\"https://api.github.com/repos/nextcloud/server/pulls/5\"}}")
                              .object();
        const auto t = fromJson(json);
        QCOMPARE(t.id, QStringLiteral("123"));
        QCOMPARE(t.owner, QStringLiteral("nextcloud"));
        QCOMPARE(t.repo, QStringLiteral("server"));
        QCOMPARE(t.number, 5);
        QCOMPARE(t.updated, QDateTime::fromString(QStringLiteral("2026-10-14T12:00:00Z"), Qt::ISODate).toSecsSinceEpoch());
        QCOMPARE(htmlUrl(t), QStringLiteral("https://github.com/nextcloud/server/pull/5"));
        QCOMPARE(htmlUrl(thread("o", "r", "RepositoryDependabotAlertsThread", "security_alert")), QStringLiteral("https://github.com/o/r/security/dependabot"));
    }

    void testRemoteItems()
    {
        auto pr = thread("other", "repo", "PullRequest", "mention");
        pr.number = 7;
        pr.updated = 100;
        auto release = thread("other", "repo", "Release", "subscribed");
        QVERIFY(needsRemote(pr));
        QVERIFY(!needsRemote(release));

        remoteItems().insert(remoteKey(pr), RemoteItem{true, QStringLiteral("open"), QStringLiteral("carol"), false, {QStringLiteral("feature")}});
        QVERIFY(!needsRemote(pr));
        QList<Thread> threads{pr, release};
        enrich(threads);
        QVERIFY(threads[0].known);
        QCOMPARE(threads[0].author, QStringLiteral("carol"));
        QVERIFY(!threads[1].known);

        // new activity on the thread: fetched again
        pr.updated = 200;
        QVERIFY(needsRemote(pr));
        // a remembered miss is not fetched again and stays unknown
        storeRemote(remoteKey(pr), RemoteItem{});
        QVERIFY(!needsRemote(pr));
        // the entry for the older activity is dropped
        QCOMPARE(remoteItems().size(), 1);
        threads = {pr};
        enrich(threads);
        QVERIFY(!threads[0].known);
        // two threads of one item must not evict each other, that would fetch forever
        auto other = pr;
        other.id = QStringLiteral("other");
        other.updated = 300;
        storeRemote(remoteKey(other), RemoteItem{});
        QVERIFY(!needsRemote(pr));
        QVERIFY(!needsRemote(other));
    }

    static QStringList applied(QStringList from, const QStringList &to, const Diff &d)
    {
        for (int i : d.removals) {
            from.removeAt(i);
        }
        for (int i : d.insertions) {
            from.insert(i, to[i]);
        }
        return from;
    }

    void testDiff_data()
    {
        QTest::addColumn<QStringList>("from");
        QTest::addColumn<QStringList>("to");
        QTest::addColumn<bool>("reordered");
        const auto l = [](const char *s) {
            return QString::fromLatin1(s).split(QLatin1Char(','), Qt::SkipEmptyParts);
        };
        QTest::newRow("same") << l("a,b,c") << l("a,b,c") << false;
        QTest::newRow("remove middle") << l("a,b,c,d") << l("a,c") << false;
        QTest::newRow("remove all") << l("a,b") << l("") << false;
        QTest::newRow("from empty") << l("") << l("a,b") << false;
        QTest::newRow("insert top") << l("b,c") << l("x,b,c") << false;
        QTest::newRow("insert middle and end") << l("a,c") << l("a,x,c,y") << false;
        QTest::newRow("remove and insert") << l("a,b,c") << l("x,a,c") << false;
        QTest::newRow("moved") << l("a,b,c") << l("c,a,b") << true;
    }

    void testDiff()
    {
        QFETCH(QStringList, from);
        QFETCH(QStringList, to);
        QFETCH(bool, reordered);
        const auto d = diff(from, to);
        QCOMPARE(d.reordered, reordered);
        QVERIFY(std::is_sorted(d.removals.crbegin(), d.removals.crend()));
        const auto result = applied(from, to, d);
        if (!reordered) {
            QCOMPARE(result, to);
        } else {
            QCOMPARE(result.size(), to.size());
        }
    }

    void testStorage()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q;
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, owner, name) VALUES (1, 'nextcloud', 'server')")));
        // same name on another host: never matched to GitHub notifications
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, host, owner, name) VALUES (2, 'codeberg.org', 'nextcloud', 'server'), (3, 'codeberg.org', 'other', 'repo')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO buckets (id, name) VALUES (1, 'b')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO bucket_repos VALUES (1, 1), (1, 2), (1, 3)")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, closed_at, merged_at, updated_at)"
                                      " VALUES (1, 5, 1, 'alice', 0, 1, 2, 2, 2), (1, 6, 0, 'bob', 1, 1, NULL, NULL, 1)")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO item_labels VALUES (1, 5, 'a'), (1, 5, 'b')")));

        auto a = thread("Nextcloud", "server", "PullRequest", "mention");
        a.id = QStringLiteral("1");
        a.number = 5;
        a.updated = 10;
        auto b = thread("nextcloud", "server", "Issue", "subscribed");
        b.id = QStringLiteral("2");
        b.number = 6;
        b.updated = 20;
        auto c = thread("other", "repo", "Release", "subscribed");
        c.id = QStringLiteral("3");
        c.updated = 5;
        QVERIFY(replaceAll(db, {a, b, c}));

        auto all = load(db);
        QCOMPARE(all.size(), 3);
        QCOMPARE(all[0].id, QStringLiteral("2"));
        QCOMPARE(all[0].state, QStringLiteral("open"));
        QVERIFY(all[0].isBot);
        QCOMPARE(all[1].repoId, 1);
        QVERIFY(all[1].known);
        QCOMPARE(all[1].state, QStringLiteral("merged"));
        QCOMPARE(all[1].author, QStringLiteral("alice"));
        QCOMPARE(all[1].labels, (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
        QVERIFY(!all[2].known);
        QCOMPARE(all[2].repoId, 0);
        // a leftover draft flag on a closed item does not change its state
        QVERIFY(q.exec(QStringLiteral("UPDATE items SET is_draft = 1")));
        all = load(db);
        QCOMPARE(all[0].state, QStringLiteral("draft"));
        QCOMPARE(all[1].state, QStringLiteral("merged"));
        QVERIFY(q.exec(QStringLiteral("UPDATE items SET is_draft = 0")));

        // a repo in no bucket is not synced any more, its stored items must not be used
        QVERIFY(q.exec(QStringLiteral("DELETE FROM bucket_repos")));
        all = load(db);
        QVERIFY(!all[1].known);
        QCOMPARE(all[1].repoId, 0);

        // a thread missing from the next poll is gone
        QVERIFY(replaceAll(db, {b}));
        QCOMPARE(load(db).size(), 1);
        QVERIFY(load(db).first().unread);

        // done is hidden until newer activity, and survives a poll
        QVERIFY(markDone(db, {QStringLiteral("2")}));
        QVERIFY(load(db).isEmpty());
        b.unread = false;
        QVERIFY(replaceAll(db, {b}));
        QVERIFY(load(db).isEmpty());
        // own activity: newer, but read
        b.updated = 25;
        QVERIFY(replaceAll(db, {b}));
        QVERIFY(load(db).isEmpty());
        b.updated = 30;
        b.unread = true;
        QVERIFY(replaceAll(db, {b}));
        QCOMPARE(load(db).size(), 1);
        // read after coming back stays listed
        b.unread = false;
        QVERIFY(replaceAll(db, {b}));
        QCOMPARE(load(db).size(), 1);
        // own activity on a listed thread keeps its place and time
        auto e = thread("nextcloud", "server", "Issue", "mention");
        e.id = QStringLiteral("5");
        e.updated = 40;
        QVERIFY(replaceAll(db, {b, e}));
        b.updated = 45;
        QVERIFY(replaceAll(db, {b, e}));
        all = load(db);
        QCOMPARE(all.size(), 2);
        QCOMPARE(all[0].id, QStringLiteral("5"));
        QCOMPARE(all[1].activity, qint64(30));
        QCOMPARE(all[1].updated, qint64(45));

        // a thread never seen unread (created by own activity) is not listed until it is
        auto d = thread("nextcloud", "server", "Issue", "author");
        d.id = QStringLiteral("4");
        d.updated = 40;
        d.unread = false;
        QVERIFY(replaceAll(db, {b, d}));
        QCOMPARE(load(db).size(), 1);
        d.updated = 50;
        d.unread = true;
        QVERIFY(replaceAll(db, {b, d}));
        QCOMPARE(load(db).size(), 2);

        // a done thread that left GitHub's list is forgotten
        QVERIFY(markDone(db, {QStringLiteral("2")}));
        QVERIFY(replaceAll(db, {}));
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM notifications_done")) && q.next());
        QCOMPARE(q.value(0).toInt(), 0);
        db.close();
    }

    void testSearch()
    {
        const auto found = [](const Thread &t, const char *query) {
            const auto q = parseSearch(QString::fromUtf8(query));
            return q.error == Query::NoError && matches(t, q);
        };
        auto t = thread("o", "r", "Issue", "", "fix(files): Login loops");
        t.number = 42;
        t.author = QStringLiteral("alice");
        t.known = true;
        t.unread = false;
        QVERIFY(found(t, ""));
        QVERIFY(found(t, "login fix"));
        QVERIFY(!found(t, "login other"));
        QVERIFY(found(t, "login other OR loops"));
        QVERIFY(found(t, "alice loops repo:r"));
        QVERIFY(found(t, "#42"));
        QVERIFY(found(t, "42"));
        QVERIFY(!found(t, "4"));
        QVERIFY(!found(t, "loops -alice"));
        QVERIFY(found(t, "fix(files): login"));
        QVERIFY(!found(t, "is:unread"));
        QCOMPARE(parseSearch(QStringLiteral("label:")).error, Query::MissingValue);
        // the inbox keeps its own rules
        QVERIFY(match(t, "login other"));

        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("search"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, owner, name) VALUES (1, 'o', 'r'), (2, 'o', 'removed')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO buckets (id, name) VALUES (1, 'b'), (2, 'c')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO bucket_repos VALUES (1, 1), (2, 1)")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, closed_at, merged_at, updated_at, title)"
                                      " VALUES (1, 5, 1, 'alice', 0, 1, 2, 2, 100, 'five'), (1, 6, 0, 'bob', 0, 1, NULL, NULL, 200, 'six'), (2, 7, 0, 'bob', 0, 1, NULL, NULL, 300, 'gone')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO item_labels VALUES (1, 6, 'a'), (1, 6, 'b')")));
        auto n = thread("O", "r", "PullRequest", "mention", "five");
        n.id = QStringLiteral("1");
        n.number = 5;
        n.updated = 500;
        auto release = thread("other", "x", "Release", "subscribed", "v1");
        release.id = QStringLiteral("2");
        release.updated = 150;
        QVERIFY(replaceAll(db, {n, release}));
        auto all = loadEverything(db);
        const auto titles = [&all] {
            QStringList list;
            for (const auto &t : std::as_const(all)) {
                list << t.title;
            }
            return list;
        };
        const QStringList order{QStringLiteral("six"), QStringLiteral("v1"), QStringLiteral("five")};
        QCOMPARE(titles(), order);
        QVERIFY(all[0].id.isEmpty() && !all[0].unread);
        QCOMPARE(all[0].state, QStringLiteral("open"));
        QCOMPARE(all[0].labels, (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
        QCOMPARE(all[2].id, QStringLiteral("1"));
        QVERIFY(all[2].unread);

        QVERIFY(q.exec(QStringLiteral("INSERT INTO item_text (rowid, body) VALUES ((1 << 32) + 6, 'The <img src=x> Calendar breaks since v42 \"badly\"')")));
        const auto inBody = [&](const char *text) {
            auto query = parseSearch(QString::fromUtf8(text));
            findInBodies(db, query);
            QStringList list;
            for (const auto &t : std::as_const(all)) {
                if (matches(t, query)) {
                    list << t.title;
                }
            }
            return list;
        };
        const QStringList six{QStringLiteral("six")};
        QCOMPARE(inBody("calen"), six);
        QCOMPARE(inBody("six calendar label:a"), six);
        QCOMPARE(inBody("calendar label:c"), QStringList());
        QCOMPARE(inBody("alendar"), QStringList());
        QCOMPARE(inBody("calendar missing"), QStringList());
        // numbers match as a whole, negated words ignore descriptions
        QCOMPARE(inBody("4"), QStringList());
        QCOMPARE(inBody("-calendar"), order);
        // no FTS5 syntax gets through
        for (const char *odd : {"(calendar", "calendar*", "NEAR(", "^", "calendar)", "body:calendar", "'", "#"}) {
            inBody(odd);
        }
        QCOMPARE(inBody("(calendar)"), six);
        const auto excerpt = snippet(db, all[0], parseSearch(QStringLiteral("calen")));
        QVERIFY2(excerpt.contains(QStringLiteral("<b>Calendar</b>")) && excerpt.contains(QStringLiteral("&lt;img")), qPrintable(excerpt));
        QCOMPARE(all[2].state, QStringLiteral("merged"));
        // done: the item stays where it was, without the notification
        QVERIFY(markDone(db, {QStringLiteral("1")}));
        all = loadEverything(db);
        QCOMPARE(titles(), order);
        QVERIFY(all[2].id.isEmpty());
        db.close();
    }

    void testForgejoThread()
    {
        const auto parse = [](const char *id, const char *owner, const char *type, const char *url) {
            const auto json = QStringLiteral("{\"id\":%1,\"unread\":true,\"updated_at\":\"2026-12-23T15:57:07Z\",\"repository\":{\"name\":\"r\",\"owner\":{\"login\":\"%2\"}},"
                                             "\"subject\":{\"type\":\"%3\",\"title\":\"T\",\"url\":\"%4\"}}")
                                  .arg(QLatin1String(id), QLatin1String(owner), QLatin1String(type), QLatin1String(url));
            return fromForgejo(QStringLiteral("codeberg.org"), QJsonDocument::fromJson(json.toUtf8()).object());
        };
        const auto pr = parse("9007199254740993", "o", "Pull", "https://codeberg.org/api/v1/repos/o/r/pulls/7");
        QVERIFY(pr);
        QCOMPARE(pr->id, QStringLiteral("codeberg.org/9007199254740993"));
        QCOMPARE(pr->type, QStringLiteral("PullRequest"));
        QCOMPARE(pr->number, 7);
        QCOMPARE(htmlUrl(*pr), QStringLiteral("https://codeberg.org/o/r/pulls/7"));
        QCOMPARE(threadHost(pr->id), QStringLiteral("codeberg.org"));
        QCOMPARE(threadNumber(pr->id), 9007199254740993LL);
        // addresses are built from the host asked, never taken from the reply
        const auto commit = parse("1", "o", "Commit", "https://evil.example/x");
        QCOMPARE(htmlUrl(*commit), QStringLiteral("https://codeberg.org/o/r"));
        QVERIFY(!parse("1", "../x", "Issue", ""));
        QVERIFY(!parse("1", "a b?x#y", "Issue", ""));
        QVERIFY(!parse("0", "o", "Issue", ""));
        // null strings would violate NOT NULL and block the whole host
        const auto untitled = fromForgejo(QStringLiteral("codeberg.org"), QJsonDocument::fromJson(R"({"id":1,"repository":{"name":"r","owner":{"login":"o"}},"subject":{"title":null}})").object());
        QVERIFY(untitled && !untitled->title.isNull() && !untitled->type.isNull());
        QCOMPARE(threadHost(QStringLiteral("5")), QStringLiteral("github.com"));
        QCOMPARE(threadNumber(QStringLiteral("h/x")), 0LL);
    }

    void testForgejoStorage()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("forgejo"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, host, owner, name) VALUES (1, 'github.com', 'o', 'r'), (2, 'codeberg.org', 'o', 'r')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO buckets (id, name) VALUES (1, 'b')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO bucket_repos VALUES (1, 1), (1, 2)")));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const auto make = [now](const QString &host, const QString &id) {
            auto t = thread("o", "r", "Issue", "");
            t.host = host;
            t.id = id;
            t.updated = now;
            t.reason = QString();
            return t;
        };
        const auto codeberg = QStringLiteral("codeberg.org");
        const auto a = make(QStringLiteral("github.com"), QStringLiteral("1"));
        auto b = make(codeberg, QStringLiteral("codeberg.org/1"));
        const auto c = make(codeberg, QStringLiteral("codeberg.org/2"));
        const auto d = make(QStringLiteral("git.example.com"), QStringLiteral("git.example.com/1"));
        QVERIFY(replaceAll(db, {a}));
        QVERIFY(storeUnread(db, codeberg, {b, c}));
        QVERIFY(storeUnread(db, d.host, {d}));
        const auto unread = [&db] {
            QMap<QString, bool> result;
            for (const auto &t : load(db)) {
                result.insert(t.id, t.unread);
            }
            return result;
        };
        QCOMPARE(unread(), (QMap<QString, bool>{{a.id, true}, {b.id, true}, {c.id, true}, {d.id, true}}));
        for (const auto &t : load(db)) {
            QCOMPARE(t.repoId, t.host == codeberg ? 2 : t.host == d.host ? 0 : 1);
        }

        // read on the server: listed as read, other hosts untouched, also by GitHub's replacement
        QVERIFY(storeUnread(db, codeberg, {b}));
        QVERIFY(replaceAll(db, {}));
        QCOMPARE(unread(), (QMap<QString, bool>{{b.id, true}, {c.id, false}, {d.id, true}}));

        QVERIFY(markDone(db, {b.id}));
        QVERIFY(storeUnread(db, codeberg, {b}));
        QVERIFY(!unread().contains(b.id));
        b.updated = now + 5;
        QVERIFY(storeUnread(db, codeberg, {b}));
        QVERIFY(unread().value(b.id));

        // old read ones go, old unread ones stay
        QVERIFY(q.exec(QStringLiteral("UPDATE notifications SET updated_at = 1")));
        QVERIFY(q.exec(QStringLiteral("DELETE FROM notifications_done")));
        b.updated = 1;
        QVERIFY(storeUnread(db, codeberg, {b}));
        QCOMPARE(unread().keys(), (QStringList{b.id, d.id}));

        QVERIFY(removeHost(db, codeberg));
        QCOMPARE(unread().keys(), QStringList{d.id});
    }
};

QTEST_GUILESS_MAIN(InboxTest)
#include "inboxtest.moc"
