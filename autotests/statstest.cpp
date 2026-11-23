// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"
#include "stats.h"

#include <QDateTime>
#include <QSqlQuery>
#include <QTest>
#include <QTimeZone>

using namespace Stats;

class StatsTest : public QObject
{
    Q_OBJECT

    static qint64 ts(const char *iso)
    {
        return QDateTime::fromString(QString::fromLatin1(iso), Qt::ISODate).toSecsSinceEpoch();
    }

    void item(int repo, int number, bool pr, const char *author, bool bot, const char *created, const char *closed = nullptr,
              const char *merged = nullptr, const char *review = nullptr, QStringList labels = {}, const char *reply = nullptr)
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("INSERT INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, closed_at, merged_at, updated_at, first_review_at, first_reply_at) VALUES (?,?,?,?,?,?,?,?,?,?,?)"));
        q.addBindValue(repo);
        q.addBindValue(number);
        q.addBindValue(pr);
        q.addBindValue(QString::fromLatin1(author));
        q.addBindValue(bot);
        q.addBindValue(ts(created));
        q.addBindValue(closed ? QVariant(ts(closed)) : QVariant(QMetaType::fromType<qint64>()));
        q.addBindValue(merged ? QVariant(ts(merged)) : QVariant(QMetaType::fromType<qint64>()));
        q.addBindValue(ts(created));
        q.addBindValue(review ? QVariant(ts(review)) : QVariant(QMetaType::fromType<qint64>()));
        q.addBindValue(reply ? QVariant(ts(reply)) : QVariant(QMetaType::fromType<qint64>()));
        QVERIFY(q.exec());
        for (const auto &l : labels) {
            q.prepare(QStringLiteral("INSERT INTO item_labels VALUES (?,?,?)"));
            q.addBindValue(repo);
            q.addBindValue(number);
            q.addBindValue(l);
            QVERIFY(q.exec());
        }
    }

    void participation(int repo, int number, const char *login, const char *kind, const char *at)
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("INSERT INTO participation (repo_id, number, login, kind, at) VALUES (?,?,?,?,?)"));
        q.addBindValue(repo);
        q.addBindValue(number);
        q.addBindValue(QString::fromLatin1(login));
        q.addBindValue(QString::fromLatin1(kind));
        q.addBindValue(ts(at));
        QVERIFY(q.exec());
    }

    Filter all() const
    {
        Filter f;
        f.repoIds = {1, 2};
        return f;
    }

private Q_SLOTS:
    void initTestCase()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QSqlQuery q;
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
        QCOMPARE(q.value(0).toInt(), 14);
        QVERIFY(q.exec(QStringLiteral("SELECT is_draft FROM items")));
        QVERIFY(q.exec(QStringLiteral("SELECT drafts_done FROM repos")));
        QVERIFY(q.exec(QStringLiteral("SELECT hide_drafts FROM views")));
        QVERIFY(q.exec(QStringLiteral("SELECT hidden_categories FROM views")));
        QVERIFY(q.exec(QStringLiteral("SELECT first_reply_at FROM items")));
        QVERIFY(q.exec(QStringLiteral("SELECT title FROM items")));
        QVERIFY(q.exec(QStringLiteral("SELECT last_sync, last_error, issue_total, pr_total FROM repos")));
        QVERIFY(Database::migrate(db));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO repos (id, owner, name) VALUES (1,'o','a'),(2,'o','b'),(3,'o','c'),(4,'o','d')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO people VALUES ('Alice', 'team'), ('carol', 'company'), ('erin', 'partner')")));
        QVERIFY(!q.exec(QStringLiteral("INSERT INTO people VALUES ('zoe', 'contributor')")));

        // before the range, still open in it
        item(1, 1, false, "alice", false, "2025-12-01T00:00:00Z");
        // before the range, closed in January
        item(1, 2, false, "bob", false, "2025-12-15T00:00:00Z", "2026-01-10T00:00:00Z");
        // before the range, closed before it: never counted
        item(1, 3, false, "bob", false, "2025-11-01T00:00:00Z", "2025-11-02T00:00:00Z");
        // January issues
        item(1, 4, false, "carol", false, "2026-01-05T00:00:00Z", nullptr, nullptr, nullptr, {QStringLiteral("bug")});
        // answered after 10h; #4 stays open and unanswered
        item(2, 5, false, "dave", false, "2026-01-20T00:00:00Z", "2026-02-03T00:00:00Z", nullptr, nullptr, {}, "2026-01-20T10:00:00Z");
        // PRs: merged after 48h with first review after 10h
        item(1, 10, true, "alice", false, "2026-01-02T00:00:00Z", "2026-01-04T00:00:00Z", "2026-01-04T00:00:00Z", "2026-01-02T10:00:00Z");
        // merged in February after 24h, reviewed after 2h
        item(2, 11, true, "erin", false, "2026-02-01T00:00:00Z", "2026-02-02T00:00:00Z", "2026-02-02T00:00:00Z", "2026-02-01T02:00:00Z",
             {QStringLiteral("dependencies")});
        // closed unmerged
        item(2, 12, true, "alice", false, "2026-02-10T00:00:00Z", "2026-02-11T00:00:00Z");
        // bot PR, merged after 1h, labelled
        item(1, 13, true, "dependabot", true, "2026-02-15T00:00:00Z", "2026-02-15T01:00:00Z", "2026-02-15T01:00:00Z", nullptr,
             {QStringLiteral("dependencies")});
        // open PR in March
        item(1, 14, true, "frank", false, "2026-03-03T00:00:00Z");
        // after the range: never counted
        item(1, 15, false, "gina", false, "2026-05-01T00:00:00Z");
        // other repo, not in filter
        item(3, 16, false, "henry", false, "2026-01-05T00:00:00Z");

        // repo 4, responses: commented on Jan 20, reviewed Feb 10 -> answered since Jan 20
        item(4, 20, true, "ivan", false, "2026-01-10T00:00:00Z", nullptr, nullptr, "2026-02-10T00:00:00Z", {}, "2026-01-20T00:00:00Z");
        // open PR, nobody responded
        item(4, 21, true, "ivan", false, "2026-01-15T00:00:00Z");
        // open issue answered in March, open issue never answered, closed issue never answered
        item(4, 22, false, "judy", false, "2026-01-05T00:00:00Z", nullptr, nullptr, nullptr, {}, "2026-03-02T00:00:00Z");
        item(4, 23, false, "judy", false, "2026-02-03T00:00:00Z");
        item(4, 24, false, "judy", false, "2026-01-07T00:00:00Z", "2026-02-20T00:00:00Z");

        // two comments on one issue in one week, a different-case login, approval wins over changes requested
        participation(1, 4, "bob", "comment", "2026-01-06T00:00:00Z");
        participation(1, 4, "bob", "comment", "2026-01-07T00:00:00Z");
        participation(2, 5, "Bob", "comment", "2026-02-04T00:00:00Z");
        participation(1, 10, "bob", "CHANGES_REQUESTED", "2026-01-02T00:00:00Z");
        participation(1, 10, "bob", "APPROVED", "2026-01-03T00:00:00Z");
        participation(2, 11, "bob", "COMMENTED", "2026-02-01T00:00:00Z");
        // on a bot's PR, on another repo
        participation(1, 13, "bob", "COMMENTED", "2026-02-15T00:00:00Z");
        participation(3, 16, "bob", "comment", "2026-01-06T00:00:00Z");
        participation(2, 12, "carol", "CHANGES_REQUESTED", "2026-02-10T00:00:00Z");
        participation(2, 12, "carol", "comment", "2026-02-10T00:00:00Z");
        participation(1, 14, "dave", "DISMISSED", "2026-03-04T00:00:00Z");
    }

    void testMonthlyCounts()
    {
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 15), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.periods.size(), 3);
        QCOMPARE(r.periods[0].start, QDate(2026, 1, 1));

        QCOMPARE(r.periods[0].issuesOpened, 2);
        QCOMPARE(r.periods[0].issuesClosed, 1);
        QCOMPARE(r.periods[0].prsOpened, 1);
        QCOMPARE(r.periods[0].prsMerged, 1);

        QCOMPARE(r.periods[1].issuesOpened, 0);
        QCOMPARE(r.periods[1].issuesClosed, 1);
        QCOMPARE(r.periods[1].prsOpened, 3);
        QCOMPARE(r.periods[1].prsMerged, 2);
        QCOMPARE(r.periods[1].prsClosed, 1);

        QCOMPARE(r.periods[2].prsOpened, 1);
    }

    void testBacklog()
    {
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        // end of Jan: #1, #4, #5 open; end of Feb: #5 closed
        QCOMPARE(r.periods[0].openIssues, 3);
        QCOMPARE(r.periods[1].openIssues, 2);
        QCOMPARE(r.periods[2].openIssues, 2);
        QCOMPARE(r.periods[0].openPrs, 0);
        QCOMPARE(r.periods[1].openPrs, 0);
        QCOMPARE(r.periods[2].openPrs, 1);
    }

    void testWeekly()
    {
        // 2026-01-07 is a Wednesday, so the first week starts Monday 2026-01-05
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 7), QDate(2026, 1, 18), Granularity::Week);
        QCOMPARE(r.periods.size(), 2);
        QCOMPARE(r.periods[0].start, QDate(2026, 1, 5));
        QCOMPARE(r.periods[0].issuesOpened, 1);
        QCOMPARE(r.periods[0].issuesClosed, 1);
        QCOMPARE(r.periods[1].issuesOpened, 0);
    }

    void testDurations()
    {
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.mergeHours.count, 3);
        QCOMPARE(r.mergeHours.median, 24.0);
        QCOMPARE(r.reviewHours.count, 2);
        QCOMPARE(r.reviewHours.median, 6.0);

        const auto d = durations({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
        QCOMPARE(d.median, 6.0);
        QCOMPARE(d.p90, 10.0);
        QCOMPARE(durations({}).median, -1.0);
    }

    void testReplies()
    {
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.replyHours.count, 1);
        QCOMPARE(r.replyHours.median, 10.0);
        QCOMPARE(r.periods[0].replyHours.median, 10.0);
        QCOMPARE(r.periods[1].replyHours.count, 0);
        // #4: opened in range, open, no reply. #1 is open without reply but opened before the range.
        QCOMPARE(r.waitingForReply, 1);

        auto f = all();
        f.includeLabels = {QStringLiteral("bug")};
        QCOMPARE(compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month).replyHours.count, 0);
    }

    void testContributors()
    {
        const auto r = compute(QSqlDatabase::database(), all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.contributors.first().author, QStringLiteral("alice"));
        QCOMPARE(r.contributors.first().prsMerged, 1);
        QCOMPARE(r.contributors.first().prsOpened, 2);
        // alice and bob have items before the range
        QVERIFY(!r.newContributors.contains(QStringLiteral("alice")));
        QVERIFY(!r.newContributors.contains(QStringLiteral("bob")));
        QVERIFY(r.newContributors.contains(QStringLiteral("carol")));
        QVERIFY(!r.newContributors.contains(QStringLiteral("gina")));
        QVERIFY(!r.newContributors.contains(QStringLiteral("henry")));
    }

    void testParticipation()
    {
        const auto db = QSqlDatabase::database();
        const auto counts = [](const Period &p) {
            return QList<int>{p.issuesCommented, p.prsCommented, p.prsApproved, p.prsChangesRequested, p.prsReviewComment};
        };
        auto bob = all();
        bob.participant = QStringLiteral("bob");
        auto r = compute(db, bob, QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(counts(r.periods[0]), (QList<int>{1, 0, 1, 0, 0}));
        QCOMPARE(counts(r.periods[1]), (QList<int>{1, 0, 0, 0, 2}));
        QCOMPARE(counts(r.periods[2]), (QList<int>{0, 0, 0, 0, 0}));

        bob.hideBots = true;
        r = compute(db, bob, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(counts(r.periods[0]), (QList<int>{1, 0, 0, 0, 1}));

        r = compute(db, all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(counts(r.periods[0]), (QList<int>{1, 0, 1, 0, 0}));
        QCOMPARE(counts(r.periods[1]), (QList<int>{1, 1, 0, 1, 2}));
        QCOMPARE(counts(r.periods[2]), (QList<int>{0, 0, 0, 0, 1}));

        // same week: the approval wins
        r = compute(db, bob, QDate(2025, 12, 29), QDate(2026, 1, 4), Granularity::Week);
        QCOMPARE(counts(r.periods[0]), (QList<int>{0, 0, 1, 0, 0}));
    }

    void testItemsMatchCounts()
    {
        auto bots = all();
        bots.hideBots = true;
        auto authors = all();
        authors.excludedAuthors = {QStringLiteral("alice")};
        auto excluded = all();
        excluded.excludeLabels = {QStringLiteral("dependencies")};
        auto included = all();
        included.includeLabels = {QStringLiteral("bug")};
        auto categories = all();
        categories.hiddenCategories = {QStringLiteral("team"), QStringLiteral("partner")};
        auto author = all();
        author.author = QStringLiteral("alice");
        auto withResponses = all();
        withResponses.repoIds = {1, 2, 4};
        auto participant = all();
        participant.participant = QStringLiteral("bob");
        auto participantFiltered = bots;
        participantFiltered.participant = QStringLiteral("BOB");
        participantFiltered.author = QStringLiteral("alice");
        participantFiltered.excludeLabels = {QStringLiteral("bug")};
        const auto db = QSqlDatabase::database();
        const auto utc = [](QDate d) {
            return QDateTime(d, QTime(0, 0), QTimeZone::UTC).toSecsSinceEpoch();
        };
        for (const auto &f : {all(), bots, authors, excluded, included, categories, author, withResponses, participant, participantFiltered}) {
            for (auto g : {Granularity::Week, Granularity::Month}) {
                const auto r = compute(db, f, QDate(2025, 12, 1), QDate(2026, 3, 31), g);
                for (qsizetype k = 0; k < r.periods.size(); ++k) {
                    const auto &p = r.periods[k];
                    const qint64 start = utc(p.start);
                    const qint64 end = utc(g == Granularity::Week ? p.start.addDays(7) : p.start.addMonths(1));
                    QCOMPARE(items(db, f, start, end, Kind::IssuesOpened).size(), p.issuesOpened);
                    QCOMPARE(items(db, f, start, end, Kind::IssuesClosed).size(), p.issuesClosed);
                    QCOMPARE(items(db, f, start, end, Kind::PrsOpened).size(), p.prsOpened);
                    QCOMPARE(items(db, f, start, end, Kind::PrsMerged).size(), p.prsMerged);
                    QCOMPARE(items(db, f, start, end, Kind::PrsClosed).size(), p.prsClosed);
                    QCOMPARE(items(db, f, start, end, Kind::IssuesOpenAt).size(), p.openIssues);
                    QCOMPARE(items(db, f, start, end, Kind::PrsOpenAt).size(), p.openPrs);
                    QCOMPARE(items(db, f, start, end, Kind::ItemsOpenAt).size(), p.openIssues + p.openPrs);
                    QCOMPARE(items(db, f, start, end, Kind::IssuesUnanswered).size(), p.issuesUnanswered);
                    QCOMPARE(items(db, f, start, end, Kind::PrsUnanswered).size(), p.prsUnanswered);
                    QCOMPARE(items(db, f, start, end, Kind::IssuesUnansweredAt).size(), p.unansweredIssuesAt);
                    QCOMPARE(items(db, f, start, end, Kind::PrsUnansweredAt).size(), p.unansweredPrsAt);
                    QCOMPARE(items(db, f, start, end, Kind::IssuesCommented).size(), p.issuesCommented);
                    QCOMPARE(items(db, f, start, end, Kind::PrsCommented).size(), p.prsCommented);
                    QCOMPARE(items(db, f, start, end, Kind::PrsApproved).size(), p.prsApproved);
                    QCOMPARE(items(db, f, start, end, Kind::PrsChangesRequested).size(), p.prsChangesRequested);
                    QCOMPARE(items(db, f, start, end, Kind::PrsReviewComment).size(), p.prsReviewComment);
                }
            }
        }

        const qint64 from = utc(QDate(2026, 2, 2));
        const qint64 to = utc(QDate(2026, 3, 30));
        const auto r = compute(db, all(), QDate(2026, 2, 2), QDate(2026, 3, 29), Granularity::Week);
        const auto activity = items(db, all(), from, to, Kind::AuthorActivity);
        const auto merged = items(db, all(), from, to, Kind::PrsMerged);
        QVERIFY(!r.contributors.isEmpty());
        for (const auto &c : r.contributors) {
            const auto mine = [&](const QList<Item> &list) {
                return std::count_if(list.cbegin(), list.cend(), [&](const Item &it) {
                    return it.author == c.author;
                });
            };
            const auto mergedOlder = std::count_if(merged.cbegin(), merged.cend(), [&](const Item &it) {
                return it.author == c.author && it.created < from;
            });
            QCOMPARE(mine(activity), c.issuesOpened + c.prsOpened + mergedOlder);
            QCOMPARE(mine(merged), c.prsMerged);
        }
        QVERIFY(std::any_of(activity.cbegin(), activity.cend(), [&](const Item &it) {
            return it.number == 11 && it.created < from;
        }));

        const auto jan = items(db, all(), utc(QDate(2026, 1, 1)), utc(QDate(2026, 2, 1)), Kind::IssuesOpened);
        QCOMPARE(jan.size(), 2);
        QCOMPARE(jan[0].number, 5);
        QCOMPARE(jan[0].name, QStringLiteral("b"));
        QCOMPARE(jan[1].number, 4);
        QCOMPARE(jan[1].labels, QStringList{QStringLiteral("bug")});
        QVERIFY(items(db, Filter{}, 0, utc(QDate(2030, 1, 1)), Kind::IssuesOpened).isEmpty());
    }

    void testListFilter()
    {
        Item issue;
        issue.number = 42;
        issue.title = QStringLiteral("Crash when saving");
        issue.author = QStringLiteral("alice");
        issue.labels = {QStringLiteral("bug"), QStringLiteral("regression")};
        Item pr = issue;
        pr.isPr = true;
        pr.firstReview = 100;

        QVERIFY(matches(issue, {}));
        QVERIFY(matches(issue, {.text = QStringLiteral("crash")}));
        QVERIFY(matches(issue, {.text = QStringLiteral("ALI")}));
        QVERIFY(matches(issue, {.text = QStringLiteral("#42")}));
        QVERIFY(matches(issue, {.text = QStringLiteral("42")}));
        QVERIFY(!matches(issue, {.text = QStringLiteral("4")}));
        QVERIFY(!matches(issue, {.text = QStringLiteral("nothing")}));

        QVERIFY(matches(issue, {.author = QStringLiteral("alice")}));
        QVERIFY(!matches(issue, {.author = QStringLiteral("bob")}));

        QVERIFY(matches(issue, {.requiredLabels = {QStringLiteral("bug"), QStringLiteral("regression")}}));
        QVERIFY(!matches(issue, {.requiredLabels = {QStringLiteral("bug"), QStringLiteral("ui")}}));
        QVERIFY(!matches(issue, {.excludedLabels = {QStringLiteral("regression")}}));
        QVERIFY(matches(issue, {.excludedLabels = {QStringLiteral("ui")}}));

        QVERIFY(matches(issue, {.withoutResponse = true}));
        issue.firstReply = 100;
        QVERIFY(!matches(issue, {.withoutResponse = true}));
        QVERIFY(!matches(pr, {.withoutResponse = true}));
        pr.firstReview = 0;
        QVERIFY(matches(pr, {.withoutResponse = true}));

        QVERIFY(matches(issue, {.type = QStringLiteral("issue")}));
        QVERIFY(!matches(issue, {.type = QStringLiteral("pr")}));
        QVERIFY(matches(pr, {.type = QStringLiteral("pr")}));
        QCOMPARE(state(issue), QStringLiteral("open"));
        QVERIFY(matches(issue, {.state = QStringLiteral("open")}));
        issue.closed = 200;
        QVERIFY(matches(issue, {.state = QStringLiteral("closed")}));
        QVERIFY(!matches(issue, {.state = QStringLiteral("open")}));
        pr.closed = 200;
        pr.merged = 200;
        QVERIFY(matches(pr, {.state = QStringLiteral("merged")}));
        QVERIFY(!matches(pr, {.state = QStringLiteral("closed")}));
        QVERIFY(!matches(pr, {.type = QStringLiteral("pr"), .state = QStringLiteral("open")}));
    }

    void testFilters()
    {
        auto f = all();
        f.hideBots = true;
        auto r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsMerged, 1);

        f = all();
        f.excludedAuthors = {QStringLiteral("alice"), QStringLiteral("erin")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 1);
        f.excludedAuthors = {QStringLiteral("Alice"), QStringLiteral("ERIN")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 1);

        f = all();
        f.excludeLabels = {QStringLiteral("dependencies")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 1);
        f.excludeLabels = {QStringLiteral("Dependencies")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 1);

        f = all();
        f.includeLabels = {QStringLiteral("bug")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 1, 31), Granularity::Month);
        QCOMPARE(r.periods[0].issuesOpened, 1);
        QCOMPARE(r.periods[0].prsOpened, 0);
        f.includeLabels = {QStringLiteral("BUG")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 1, 31), Granularity::Month);
        QCOMPARE(r.periods[0].issuesOpened, 1);

        f = all();
        f.author = QStringLiteral("alice");
        r = compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 1);
        QCOMPARE(r.periods[0].prsMerged, 1);
        QCOMPARE(r.periods[1].prsOpened, 1);
        QCOMPARE(r.periods[0].issuesOpened, 0);

        f = all();
        f.hiddenCategories = {QStringLiteral("team")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 2, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].prsOpened, 2);

        // carol (company) stays, dave (contributor) goes; bots are only hidden by hideBots
        f = all();
        f.hiddenCategories = {QStringLiteral("contributor")};
        r = compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 2, 28), Granularity::Month);
        QCOMPARE(r.periods[0].issuesOpened, 1);
        QCOMPARE(r.periods[1].prsMerged, 2);
    }

    void testUnanswered()
    {
        Filter f;
        f.repoIds = {4};
        const auto r = compute(QSqlDatabase::database(), f, QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.periods.size(), 3);
        // opened in January, still open, no response today: only PR #21 (#22 got its reply in March)
        QCOMPARE(r.periods[0].prsUnanswered, 1);
        QCOMPARE(r.periods[0].issuesUnanswered, 0);
        QCOMPARE(r.periods[1].issuesUnanswered, 1);
        // end of January: PR #21 (#20 was commented on Jan 20); issues #22, #24
        QCOMPARE(r.periods[0].unansweredPrsAt, 1);
        QCOMPARE(r.periods[0].unansweredIssuesAt, 2);
        // end of February: #24 closed, #23 added
        QCOMPARE(r.periods[1].unansweredIssuesAt, 2);
        // end of March: #22 answered
        QCOMPARE(r.periods[2].unansweredIssuesAt, 1);
        QCOMPARE(r.periods[2].unansweredPrsAt, 1);

        Item pr;
        pr.isPr = true;
        pr.firstReply = 100;
        QVERIFY(!matches(pr, {.withoutResponse = true}));
    }

    void testCategories()
    {
        const auto db = QSqlDatabase::database();
        const auto people = Stats::people(db);
        QCOMPARE(category(people, QStringLiteral("alice"), false), QStringLiteral("team"));
        QCOMPARE(category(people, QStringLiteral("ERIN"), false), QStringLiteral("partner"));
        QCOMPARE(category(people, QStringLiteral("frank"), false), QStringLiteral("contributor"));
        QCOMPARE(category(people, QStringLiteral("alice"), true), QStringLiteral("bot"));

        const auto r = compute(db, all(), QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.byCategory.size(), Stats::categories().size());
        int issues = 0, prs = 0, merged = 0;
        for (const auto &p : r.periods) {
            issues += p.issuesOpened;
            prs += p.prsOpened;
            merged += p.prsMerged;
        }
        int catIssues = 0, catPrs = 0, catMerged = 0;
        for (const auto &c : r.byCategory) {
            catIssues += c.issuesOpened;
            catPrs += c.prsOpened;
            catMerged += c.prsMerged;
        }
        QCOMPARE(catIssues, issues);
        QCOMPARE(catPrs, prs);
        QCOMPARE(catMerged, merged);

        const auto &team = r.byCategory[0];
        QCOMPARE(team.category, QStringLiteral("team"));
        QCOMPARE(team.prsOpened, 2);
        QCOMPARE(team.prsMerged, 1);
        QCOMPARE(team.reviewHours.median, 10.0);
        QCOMPARE(r.byCategory[1].issuesOpened, 1);
        QCOMPARE(r.byCategory[2].reviewHours.median, 2.0);
        QCOMPARE(r.byCategory[3].issuesOpened, 1);
        QCOMPARE(r.byCategory[3].replyHours.median, 10.0);
        QCOMPARE(r.byCategory[3].prsOpened, 1);
        QCOMPARE(r.byCategory[4].prsMerged, 1);
    }

    void testDrafts()
    {
        const auto db = QSqlDatabase::database();
        QSqlQuery q(db);
        // open drafts #14 and #21; #10 is merged, a leftover draft flag must not count
        QVERIFY(q.exec(QStringLiteral("UPDATE items SET is_draft = 1 WHERE number IN (10, 14, 21)")));
        Filter f;
        f.repoIds = {1, 2, 4};
        const auto r = compute(db, f, QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(r.draftPrs, 2);

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        int drafts = 0;
        for (const auto &it : items(db, f, now, now, Kind::ItemsOpenAt)) {
            if (state(it) == QLatin1String("draft")) {
                ++drafts;
                QVERIFY(it.isPr);
            }
        }
        QCOMPARE(drafts, r.draftPrs);
        ListFilter lf;
        lf.state = QStringLiteral("open");
        for (const auto &it : items(db, f, now, now, Kind::ItemsOpenAt)) {
            QCOMPARE(matches(it, lf), state(it) == QLatin1String("open"));
        }

        f.hideDrafts = true;
        const auto hidden = compute(db, f, QDate(2026, 1, 1), QDate(2026, 3, 31), Granularity::Month);
        QCOMPARE(hidden.draftPrs, 0);
        QCOMPARE(hidden.periods[2].openPrs, r.periods[2].openPrs - 2);
        QCOMPARE(hidden.periods[0].prsMerged, r.periods[0].prsMerged);
        QVERIFY(q.exec(QStringLiteral("UPDATE items SET is_draft = 0")));
    }
};

QTEST_GUILESS_MAIN(StatsTest)
#include "statstest.moc"
