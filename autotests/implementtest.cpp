// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudecore.h"
#include "implement.h"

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
        advance(j, findings({}));
        QCOMPARE(j.stage, 2);
        advance(j, findings({QStringLiteral("too clever")}));
        QCOMPARE(j.stage, 0);
        QCOMPARE(j.round, 1);
        QCOMPARE(j.findings, QStringList{QStringLiteral("too clever")});
        QCOMPARE(j.findingsFrom, QStringLiteral("Clean code"));
        advance(j, findings({}));
        QCOMPARE(j.stage, 1);
        QVERIFY(j.findings.isEmpty());
        for (int i = 1; i < last; ++i) {
            advance(j, findings({}));
        }
        QCOMPARE(j.stage, last);
        QCOMPARE(j.status, QStringLiteral("running"));
        advance(j, findings({}));
        QCOMPARE(j.status, QStringLiteral("done"));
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
        j.maxRounds = 2;
        j.stage = 1;
        advance(j, findings({QStringLiteral("a")}));
        QCOMPARE(j.status, QStringLiteral("running"));
        j.stage = 1;
        advance(j, findings({QStringLiteral("b")}));
        QCOMPARE(j.status, QStringLiteral("waiting-user"));
        QVERIFY(j.roundLimit);
        QCOMPARE(j.stage, 0);
        QCOMPARE(j.findings, QStringList{QStringLiteral("b")});
        QVERIFY(answer(j, QStringLiteral("go on")));
        QCOMPARE(j.round, 0);
        QVERIFY(!j.roundLimit);
        QCOMPARE(j.stage, 0);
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
        j.findings = {QStringLiteral("f")};
        j.retryAt = 1800000000;
        const auto back = jobFromJson(QJsonDocument::fromJson(QJsonDocument(toJson(j)).toJson()).object());
        QVERIFY(back);
        QCOMPARE(back->stages, j.stages);
        QCOMPARE(back->findings, j.findings);
        QCOMPARE(back->answers.first().answer, QStringLiteral("a"));
        QCOMPARE(back->retryAt, j.retryAt);
        auto broken = toJson(j);
        broken.insert(QStringLiteral("stage"), 8);
        QVERIFY(!jobFromJson(broken));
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
