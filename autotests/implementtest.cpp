// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudecore.h"
#include "implement.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using namespace Implement;

class ImplementTest : public QObject
{
    Q_OBJECT

    static Job job()
    {
        Job j;
        j.owner = QStringLiteral("nextcloud");
        j.repo = QStringLiteral("server");
        j.number = 7;
        j.stages = defaultStages();
        return j;
    }

    static Outcome findings(const QStringList &list)
    {
        return {true, list, {}};
    }

private Q_SLOTS:
    void testParseOutcome()
    {
        auto o = parseOutcome(QStringLiteral("Text\n```json\n{\"findings\": [\"old\"]}\n```\nmore\n```json\n{\"findings\": [\"a\", \" \"], \"question\": \" Why? \"}\n```\n"));
        QVERIFY(o.valid);
        QCOMPARE(o.findings, QStringList{QStringLiteral("a")});
        QCOMPARE(o.question, QStringLiteral("Why?"));
        QVERIFY(parseOutcome(QStringLiteral("```json\n{\"findings\": []}\n```")).valid);
        QVERIFY(!parseOutcome(QStringLiteral("no block")).valid);
        QVERIFY(!parseOutcome(QStringLiteral("```json\n{\"question\": \"x\"}\n```")).valid);
        QVERIFY(!parseOutcome(QStringLiteral("```json\nnot json\n```")).valid);
    }

    void testLoop()
    {
        auto j = job();
        const int last = int(j.stages.size()) - 1;
        advance(j, findings({}));
        QCOMPARE(j.stage, 1);
        advance(j, findings({}), QStringLiteral("c1"));
        advance(j, findings({QStringLiteral("too clever")}), QStringLiteral("c1"));
        QCOMPARE(j.stage, 3);
        QCOMPARE(j.round, 0);
        for (int i = 3; i < last - 1; ++i) {
            advance(j, findings({}), QStringLiteral("c1"));
        }
        advance(j, findings({QStringLiteral("useless test")}), QStringLiteral("c1"));
        QCOMPARE(j.stage, 0);
        QCOMPARE(j.round, 1);
        QCOMPARE(j.findings,
                 (QList<Finding>{{j.stages.at(2).name, QStringLiteral("too clever")}, {QStringLiteral("Tests"), QStringLiteral("useless test")}}));
        QVERIFY(j.pending.isEmpty());
        QCOMPARE(j.history.size(), 1);
        QCOMPARE(j.reviews.at(2).findings, QStringList{QStringLiteral("too clever")});

        advance(j, findings({}), QStringLiteral("c2"), QStringLiteral("Simplified it.\n```json\n{\"findings\": []}\n```"));
        QCOMPARE(j.history.first().answer, QStringLiteral("Simplified it."));
        QVERIFY(j.findings.isEmpty());
        QCOMPARE(j.stage, 1);
        QCOMPARE(passedAt(j), QStringLiteral("c1"));
        advance(j, findings({}), QStringLiteral("c2"));
        QVERIFY(passedAt(j).isEmpty());
        for (int i = 2; i < last; ++i) {
            advance(j, findings({}), QStringLiteral("c2"));
        }
        QCOMPARE(j.stage, last);
        QVERIFY(passedAt(j).isEmpty());
        QCOMPARE(j.status, QStringLiteral("running"));
        advance(j, findings({}));
        QCOMPARE(j.status, QStringLiteral("done"));

        const QString md = historyMarkdown(j);
        QVERIFY(md.contains(QStringLiteral("## %1\n\n- too clever").arg(j.stages.at(2).name)));
        QVERIFY(md.contains(QStringLiteral("## The developers' answer\n\nSimplified it.")));
    }

    void testQuestion()
    {
        auto j = job();
        j.stage = 3;
        j.attempts = 2;
        advance(j, {true, {QStringLiteral("ignored")}, QStringLiteral("Which table?")});
        QCOMPARE(j.status, QStringLiteral("waiting-user"));
        QCOMPARE(j.stage, 3);
        QCOMPARE(j.attempts, 0);
        QVERIFY(j.pending.isEmpty());
        QVERIFY(!answer(j, QStringLiteral("  ")));
        QVERIFY(answer(j, QStringLiteral("users")));
        QCOMPARE(j.status, QStringLiteral("running"));
        QCOMPARE(j.stage, 3);
        QCOMPARE(j.answers.size(), 1);
        QCOMPARE(j.answers.first().question, QStringLiteral("Which table?"));
        QVERIFY(j.question.isEmpty());
        QVERIFY(!answer(j, QStringLiteral("again")));
    }

    void testRoundLimit()
    {
        auto j = job();
        j.maxRounds = 1;
        j.stage = int(j.stages.size()) - 2;
        advance(j, findings({QStringLiteral("b")}));
        QCOMPARE(j.status, QStringLiteral("waiting-user"));
        QVERIFY(j.roundLimit);
        QCOMPARE(j.stage, 0);
        QCOMPARE(j.findings.size(), 1);
        QVERIFY(answer(j, QStringLiteral("go on")));
        QCOMPARE(j.round, 0);
        QVERIFY(!j.roundLimit);
        QCOMPARE(j.stage, 0);
    }

    void testUsage()
    {
        const auto u = usage(R"({"type":"result","result":"x","total_cost_usd":1.25,"num_turns":7,"duration_ms":90000,)"
                             R"("usage":{"input_tokens":10,"output_tokens":20,"cache_read_input_tokens":30,"cache_creation_input_tokens":40}})");
        QCOMPARE(u.costUsd, 1.25);
        QCOMPARE(u.turns, 7);
        QCOMPARE(u.cacheWriteTokens, 40);
        QVERIFY(describe(u).startsWith(QStringLiteral("1.25 USD")));
        QCOMPARE(usage("not json").costUsd, 0.0);
    }

    void testFail()
    {
        auto j = job();
        fail(j, QStringLiteral("x"));
        fail(j, QStringLiteral("y"));
        QCOMPARE(j.status, QStringLiteral("running"));
        fail(j, QStringLiteral("z"));
        QCOMPARE(j.status, QStringLiteral("failed"));
        QCOMPARE(j.error, QStringLiteral("z"));
    }

    void testQuota()
    {
        const qint64 now = 1800000000;
        QCOMPARE(quotaRetry(QStringLiteral("Claude AI usage limit reached|1800003600"), now), std::optional<qint64>(1800003660));
        QCOMPARE(quotaRetry(QStringLiteral("You've hit your limit · resets 3pm"), now), std::optional<qint64>(now + quotaRetrySeconds));
        QCOMPARE(quotaRetry(QStringLiteral("usage limit reached|1700000000"), now), std::optional<qint64>(now + quotaRetrySeconds));
        QVERIFY(!quotaRetry(QStringLiteral("claude failed: error_during_execution"), now));
    }

    void testJson()
    {
        auto j = job();
        j.answers << Answer{QStringLiteral("q"), QStringLiteral("a")};
        j.findings = {Finding{QStringLiteral("Tests"), QStringLiteral("f")}};
        j.reviews = {Review{}, Review{QStringLiteral("c1"), {QStringLiteral("x")}}};
        j.history = {Round{j.findings, QStringLiteral("done")}};
        j.costUsd = 2.5;
        j.retryAt = 1800000000;
        const auto back = jobFromJson(QJsonDocument::fromJson(QJsonDocument(toJson(j)).toJson()).object());
        QVERIFY(back);
        QCOMPARE(back->stages, j.stages);
        QCOMPARE(back->findings, j.findings);
        QCOMPARE(back->answers.first().answer, QStringLiteral("a"));
        QCOMPARE(back->retryAt, j.retryAt);
        QCOMPARE(back->reviews.at(1).findings, QStringList{QStringLiteral("x")});
        QCOMPARE(back->history.first().answer, QStringLiteral("done"));
        QCOMPARE(back->costUsd, 2.5);
        auto old = toJson(j);
        old.insert(QStringLiteral("findings"), QJsonArray{QStringLiteral("legacy")});
        old.insert(QStringLiteral("findingsFrom"), QStringLiteral("Security"));
        QCOMPARE(jobFromJson(old)->findings, (QList<Finding>{{QStringLiteral("Security"), QStringLiteral("legacy")}}));
        auto broken = toJson(j);
        broken.insert(QStringLiteral("stage"), j.stages.size());
        QVERIFY(!jobFromJson(broken));
    }

    void testHost()
    {
        Job j;
        j.owner = QStringLiteral("Owner");
        j.repo = QStringLiteral("Repo");
        j.number = 3;
        j.stages = defaultStages();
        QCOMPARE(ownerDirectory(j.host, j.owner), QStringLiteral("owner"));
        QCOMPARE(unitName(j), QStringLiteral("trackberg-implement-owner-repo-3"));
        QCOMPARE(containerLabel(j), QStringLiteral("trackberg.implement=owner/repo#3"));
        QVERIFY(listRunningCommand(j).contains(QStringLiteral("label=trackberg.implement=owner/repo#3 ")));
        const QByteArray id(64, 'a');
        QCOMPARE(containerIds(id + "\n--all\nabc\n\n"), QStringList{QString::fromLatin1(id)});
        QCOMPARE(summary(j).value(QStringLiteral("owner")).toString(), QStringLiteral("Owner"));
        auto old = toJson(j);
        old.remove(QStringLiteral("host"));
        QCOMPARE(jobFromJson(old)->host, QStringLiteral("github.com"));

        j.host = QStringLiteral("git.example.com:3000");
        QCOMPARE(ownerDirectory(j.host, j.owner), QStringLiteral("git.example.com_3000@owner"));
        QCOMPARE(unitName(j), QStringLiteral("trackberg-implement-git.example.com_3000:owner:repo-3"));
        QCOMPARE(containerLabel(j), QStringLiteral("trackberg.implement=git.example.com:3000/owner/repo#3"));
        QCOMPARE(summary(j).value(QStringLiteral("owner")).toString(), QStringLiteral("git.example.com:3000/Owner"));
        QCOMPARE(jobFromJson(toJson(j))->host, j.host);
        QCOMPARE(jobFromJson(toJson(j))->owner, j.owner);
        QVERIFY(!toJson(j).contains(QStringLiteral("owner")));
        auto broken = toJson(j);
        broken.insert(QStringLiteral("host"), QStringLiteral("../x"));
        QVERIFY(!jobFromJson(broken));
    }

    void testFollowUp()
    {
        for (const auto &mode : {QStringLiteral("feedback"), QStringLiteral("conflicts")}) {
            QString error;
            QVERIFY(stagesFromJson(toJson(followUpStages(mode)), &error));
            auto j = job();
            j.mode = mode;
            j.stages = followUpStages(mode);
            j.base = QStringLiteral("b");
            QCOMPARE(seriesStart(j), QStringLiteral("b"));
            j.baseRef = QStringLiteral("main");
            j.headOid = QStringLiteral("h");
            j.mergeBase = QStringLiteral("m");
            j.target = QStringLiteral("t");
            j.rebasing = true;
            QCOMPARE(seriesStart(j), QStringLiteral("t"));
            // a runner from before follow-ups would implement the pull request as an issue on the default branch
            QVERIFY(!toJson(j).contains(QStringLiteral("owner")));
            QVERIFY(!toJson(j).contains(QStringLiteral("hostOwner")));
            const auto back = jobFromJson(toJson(j));
            QVERIFY(back);
            QCOMPARE(back->owner, j.owner);
            QCOMPARE(back->mode, mode);
            QCOMPARE(back->baseRef, j.baseRef);
            QCOMPARE(back->headOid, j.headOid);
            QCOMPARE(back->mergeBase, j.mergeBase);
            QCOMPARE(back->target, j.target);
            QVERIFY(back->rebasing);
            QCOMPARE(summary(j).value(QStringLiteral("mode")).toString(), mode);
            auto broken = toJson(j);
            broken.insert(QStringLiteral("mode"), QStringLiteral("other"));
            QVERIFY(!jobFromJson(broken));
        }
        QCOMPARE(followUpStages(QStringLiteral("feedback")).size(), 5);
        QCOMPARE(followUpStages(QStringLiteral("conflicts")).size(), 3);
    }

    void testStages()
    {
        QString error;
        QVERIFY(stagesFromJson(toJson(defaultStages()), &error));
        QVERIFY(!stagesFromJson(toJson(defaultStages().mid(0, 1)), &error));
        QVERIFY(!stagesFromJson(toJson({{QStringLiteral(" "), QStringLiteral("x")}, {QStringLiteral("b"), QStringLiteral("y")}}), &error));
        QVERIFY(!stagesFromJson(toJson({{QStringLiteral("a"), QStringLiteral(" ")}, {QStringLiteral("b"), QStringLiteral("y")}}), &error));
    }

    void testRequests()
    {
        const auto json = [](QJsonObject o) {
            return QJsonDocument(o).toJson(QJsonDocument::Compact);
        };
        QJsonObject o{{QStringLiteral("kind"), QStringLiteral("implement")},
                      {QStringLiteral("owner"), QStringLiteral("nextcloud")},
                      {QStringLiteral("repo"), QStringLiteral("server")},
                      {QStringLiteral("number"), 7},
                      {QStringLiteral("notes"), QStringLiteral("use the cache")},
                      {QStringLiteral("stages"), toJson(defaultStages())}};
        QString error;
        auto r = ClaudeCore::parse(json(o), &error);
        QVERIFY2(r, qPrintable(error));
        QCOMPARE(r->stages, defaultStages());
        QCOMPARE(r->maxRounds, defaultMaxRounds);
        QCOMPARE(ClaudeCore::toJson(*r).value(QStringLiteral("notes")).toString(), QStringLiteral("use the cache"));
        o.insert(QStringLiteral("isPrivate"), true);
        QVERIFY(!ClaudeCore::parse(json(o), &error));
        o.remove(QStringLiteral("isPrivate"));
        o.insert(QStringLiteral("maxRounds"), 0);
        QVERIFY(!ClaudeCore::parse(json(o), &error));
        o.remove(QStringLiteral("maxRounds"));
        o.remove(QStringLiteral("stages"));
        QVERIFY(!ClaudeCore::parse(json(o), &error));

        QJsonObject f{{QStringLiteral("kind"), QStringLiteral("followup")},
                      {QStringLiteral("owner"), QStringLiteral("nextcloud")},
                      {QStringLiteral("repo"), QStringLiteral("server")},
                      {QStringLiteral("number"), 8},
                      {QStringLiteral("mode"), QStringLiteral("feedback")},
                      {QStringLiteral("notes"), QStringLiteral("skip the rename")},
                      {QStringLiteral("baseRef"), QStringLiteral("main")},
                      {QStringLiteral("headOid"), QString(40, QLatin1Char('a'))},
                      {QStringLiteral("reviewThreads"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("a.php")}}}}};
        r = ClaudeCore::parse(json(f), &error);
        QVERIFY2(r, qPrintable(error));
        const auto again = ClaudeCore::parse(json(ClaudeCore::toJson(*r)), &error);
        QVERIFY2(again, qPrintable(error));
        QCOMPARE(again->mode, QStringLiteral("feedback"));
        QCOMPARE(again->notes, QStringLiteral("skip the rename"));
        QCOMPARE(again->reviewThreads.size(), 1);
        for (const char *key : {"mode", "baseRef", "headOid"}) {
            auto broken = f;
            broken.remove(QLatin1String(key));
            QVERIFY2(!ClaudeCore::parse(json(broken), &error), key);
        }
        f.insert(QStringLiteral("isPrivate"), true);
        QVERIFY(!ClaudeCore::parse(json(f), &error));

        QJsonObject a{{QStringLiteral("kind"), QStringLiteral("answer")},
                      {QStringLiteral("owner"), QStringLiteral("nextcloud")},
                      {QStringLiteral("repo"), QStringLiteral("server")},
                      {QStringLiteral("number"), 7}};
        QVERIFY(!ClaudeCore::parse(json(a), &error));
        a.insert(QStringLiteral("answer"), QStringLiteral("yes"));
        r = ClaudeCore::parse(json(a), &error);
        QVERIFY(r);
        QCOMPARE(ClaudeCore::toJson(*r).value(QStringLiteral("answer")).toString(), QStringLiteral("yes"));
        QVERIFY(ClaudeCore::parse(json({{QStringLiteral("kind"), QStringLiteral("status")}}), &error));
        QVERIFY(!ClaudeCore::parse(json({{QStringLiteral("kind"), QStringLiteral("cancel")}}), &error));
    }
};

QTEST_GUILESS_MAIN(ImplementTest)
#include "implementtest.moc"
