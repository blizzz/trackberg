// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudecore.h"
#include "database.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QTest>

#include <sys/socket.h>
#include <unistd.h>

using namespace ClaudeCore;

class ClaudeTest : public QObject
{
    Q_OBJECT

    static QByteArray json(const QJsonObject &o)
    {
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }

    static QJsonObject review()
    {
        return {{QStringLiteral("kind"), QStringLiteral("review")},
                {QStringLiteral("owner"), QStringLiteral("nextcloud")},
                {QStringLiteral("repo"), QStringLiteral("server")},
                {QStringLiteral("number"), 42}};
    }

private Q_SLOTS:
    void testNames()
    {
        QVERIFY(validName(QStringLiteral("nextcloud")));
        QVERIFY(validName(QStringLiteral("my.repo_name-2")));
        QVERIFY(!validName(QStringLiteral("..")));
        QVERIFY(!validName(QStringLiteral("a/b")));
        QVERIFY(!validName(QStringLiteral("-x")));
        QVERIFY(!validName(QString()));
    }

    void testPaths()
    {
        QVERIFY(validPath(QStringLiteral("src/a.cpp")));
        QVERIFY(validPath(QStringLiteral(".github/workflows/ci.yml")));
        QVERIFY(!validPath(QStringLiteral("/etc/passwd")));
        QVERIFY(!validPath(QStringLiteral("a/../../b")));
        QVERIFY(!validPath(QStringLiteral("a//b")));
        QVERIFY(!validPath(QStringLiteral("./a")));
        QVERIFY(!validPath(QStringLiteral(".git/hooks/post-checkout")));
        QVERIFY(!validPath(QStringLiteral("sub/.GIT/config")));
        QVERIFY(!validPath(QStringLiteral("a\\b")));
        QVERIFY(!validPath(QString()));
    }

    void testParse()
    {
        QString error;
        auto o = review();
        o.insert(QStringLiteral("baseRef"), QStringLiteral("stable33"));
        o.insert(QStringLiteral("files"), QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("a.txt")}, {QStringLiteral("head"), QStringLiteral("x")}}});
        const auto r = parse(json(o), &error);
        QVERIFY2(r, qPrintable(error));
        QCOMPARE(r->number, 42);
        QCOMPARE(r->files.size(), 1);
        QVERIFY(!r->files.first().base);
        QCOMPARE(*r->files.first().head, QStringLiteral("x"));
        const auto again = parse(json(toJson(*r)), &error);
        QVERIFY(again);
        QCOMPARE(again->baseRef, r->baseRef);
        QCOMPARE(*again->files.first().head, QStringLiteral("x"));

        QVERIFY(parse(json({{QStringLiteral("kind"), QStringLiteral("check")}}), &error));
        QVERIFY(!parse("not json", &error));
        QVERIFY(!parse(json({{QStringLiteral("kind"), QStringLiteral("shell")}}), &error));

        const auto rejects = [&](const char *key, const QJsonValue &value) {
            auto bad = review();
            bad.insert(QLatin1String(key), value);
            return !parse(json(bad), &error);
        };
        QVERIFY(rejects("owner", QStringLiteral("../x")));
        QVERIFY(rejects("number", 0));
        QVERIFY(rejects("baseRef", QStringLiteral("-x")));
        QVERIFY(rejects("baseRef", QStringLiteral("a..b")));
        QVERIFY(rejects("headOid", QStringLiteral("HEAD")));
        QVERIFY(rejects("files", QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("../x")}}}));
        QVERIFY(!parse(QByteArray(maxRequestSize + 1, ' '), &error));
    }

    void testHost()
    {
        const auto parsed = [](const char *json) {
            QString error;
            return parse(json, &error);
        };
        QCOMPARE(parsed(R"({"kind":"review","owner":"o","repo":"r","number":1})")->host, QStringLiteral("github.com"));
        const auto forgejo = parsed(R"({"kind":"review","host":"git.example.com:3000","owner":"o","repo":"r","number":1})");
        QVERIFY(forgejo);
        QCOMPARE(toJson(*forgejo).value(QStringLiteral("host")).toString(), QStringLiteral("git.example.com:3000"));
        QVERIFY(!toJson(*parsed(R"({"kind":"review","host":"github.com","owner":"o","repo":"r","number":1})")).contains(QStringLiteral("host")));
        for (const char *host : {"", "Codeberg.org", "codeberg.org/x", "https://codeberg.org", "a@codeberg.org", "-x", "codeberg.org:443"}) {
            const auto json = QJsonObject{{QStringLiteral("kind"), QStringLiteral("review")}, {QStringLiteral("host"), QLatin1String(host)},
                                          {QStringLiteral("owner"), QStringLiteral("o")}, {QStringLiteral("repo"), QStringLiteral("r")}, {QStringLiteral("number"), 1}};
            QVERIFY2(!parsed(QJsonDocument(json).toJson().constData()), host);
        }
        QVERIFY(!parsed(R"({"kind":"review","host":7,"owner":"o","repo":"r","number":1})"));
        QVERIFY(parsed(R"({"kind":"review","host":"codeberg.org","owner":"o","repo":"r","number":1,"isPrivate":true})")->isPrivate);
        for (const char *kind : {"implement", "answer", "cancel", "resume"}) {
            const auto json = QJsonObject{{QStringLiteral("kind"), QLatin1String(kind)}, {QStringLiteral("host"), QStringLiteral("codeberg.org")},
                                          {QStringLiteral("owner"), QStringLiteral("o")}, {QStringLiteral("repo"), QStringLiteral("r")},
                                          {QStringLiteral("number"), 1}, {QStringLiteral("answer"), QStringLiteral("a")}};
            auto request = json;
            request.insert(QStringLiteral("stages"), Implement::toJson(Implement::defaultStages()));
            QString error;
            const auto r = parse(QJsonDocument(request).toJson(), &error);
            QVERIFY2(r, kind);
            QCOMPARE(toJson(*r).value(QStringLiteral("host")).toString(), QStringLiteral("codeberg.org"));
            request.insert(QStringLiteral("isPrivate"), true);
            QCOMPARE(parse(QJsonDocument(request).toJson(), &error).has_value(), qstrcmp(kind, "implement") != 0);
        }
        QCOMPARE(ownerKey(QStringLiteral("github.com"), QStringLiteral("o")), QStringLiteral("o"));
        QCOMPARE(ownerKey(QStringLiteral("codeberg.org"), QStringLiteral("o")), QStringLiteral("codeberg.org/o"));
        const QStringList images{QStringLiteral("o/r=github"), QStringLiteral("codeberg.org/o/r=codeberg")};
        QCOMPARE(testImage(images, QStringLiteral("o"), QStringLiteral("r")), QStringLiteral("github"));
        QCOMPARE(testImage(images, QStringLiteral("codeberg.org/o"), QStringLiteral("r")), QStringLiteral("codeberg"));
        QVERIFY(testImage(images, QStringLiteral("git.example.com/o"), QStringLiteral("r")).isEmpty());
    }

    void testFollowUpItem()
    {
        const auto pull = QJsonDocument::fromJson(R"({"title":"T","body":"B","baseRefName":"main","headRefOid":"h","comments":{"nodes":[{"author":{"login":"spam"},"body":"buy","isMinimized":true},{"author":null,"authorAssociation":"NONE","body":"hm","createdAt":"C"}]},"reviews":{"nodes":[{"author":{"login":"m"},"authorAssociation":"MEMBER","state":"COMMENTED","body":""},{"author":{"login":"m"},"authorAssociation":"MEMBER","state":"CHANGES_REQUESTED","body":""}]}})").object();
        const auto threads = QJsonDocument::fromJson(R"([{"isResolved":true,"path":"done.php","line":1,"comments":{"nodes":[{"body":"x"}]}},{"isResolved":false,"isOutdated":true,"path":"a.php","line":null,"originalLine":7,"comments":{"nodes":[{"author":{"login":"m"},"authorAssociation":"MEMBER","createdAt":"D","url":"LINK","body":"Rename","diffHunk":"@@ x\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n+last"},{"author":{"login":"dev"},"body":"Why?"}]}}])").array();
        const auto item = followUpItem(pull, threads);
        QCOMPARE(item.value(QStringLiteral("baseRef")).toString(), QStringLiteral("main"));
        QCOMPARE(item.value(QStringLiteral("headOid")).toString(), QStringLiteral("h"));
        QCOMPARE(item.value(QStringLiteral("comments")).toList().size(), 1);
        QCOMPARE(byline(item.value(QStringLiteral("comments")).toList().first().toMap()), QStringLiteral("ghost at C"));
        QCOMPARE(item.value(QStringLiteral("reviews")).toList().size(), 1);
        Request r;
        for (const auto &t : item.value(QStringLiteral("reviewThreads")).toList()) {
            r.reviewThreads << t.toMap();
        }
        QCOMPARE(r.reviewThreads.size(), 1);
        const QString md = threadsMarkdown(r);
        QVERIFY(md.contains(QStringLiteral("thread on a.php line 7 (outdated")));
        QVERIFY(md.contains(QStringLiteral("### m (MEMBER) at D, LINK\n\nRename")));
        QVERIFY(md.contains(QStringLiteral("    +last")));
        QVERIFY(!md.contains(QStringLiteral("@@ x")));
        QVERIFY(md.contains(QStringLiteral("### dev\n\nWhy?")));
        QVERIFY(threadsMarkdown({}).isEmpty());
    }

    void testChecks()
    {
        QString error;
        auto r = parse(json(review()), &error);
        QVERIFY2(r, qPrintable(error));
        QVERIFY(!r->checks);
        QVERIFY(checksMarkdown(*r).isEmpty());
        QVERIFY(!toJson(*r).contains(QStringLiteral("checks")));

        QJsonArray many;
        for (int i = 0; i < maxChecks + 5; ++i) {
            QJsonArray annotations;
            for (int j = 0; j < maxAnnotations + 5; ++j) {
                annotations << QJsonObject{{QStringLiteral("path"), QStringLiteral("lib/A.php")}, {QStringLiteral("line"), 12}, {QStringLiteral("level"), QStringLiteral("FAILURE")},
                                           {QStringLiteral("message"), QString(maxCheckText + 10, QLatin1Char('m'))}};
            }
            many << QJsonObject{{QStringLiteral("name"), QStringLiteral("phpunit %1").arg(i)}, {QStringLiteral("result"), QStringLiteral("FAILURE")}, {QStringLiteral("annotations"), annotations}};
        }
        auto o = review();
        o.insert(QStringLiteral("checks"), many);
        r = parse(json(o), &error);
        QVERIFY2(r, qPrintable(error));
        QCOMPARE(r->checks->size(), maxChecks);
        QCOMPARE(r->checks->first().annotations.size(), maxAnnotations);
        QCOMPARE(r->checks->first().annotations.first().message.size(), maxCheckText);
        const auto again = parse(json(toJson(*r)), &error);
        QVERIFY(again);
        QCOMPARE(again->checks->size(), maxChecks);
        QCOMPARE(again->checks->first().annotations.first().line, 12);
        QVERIFY(checksMarkdown(*r).contains(QStringLiteral("- phpunit 0: FAILURE\n  - FAILURE lib/A.php:12: mmm")));

        o.insert(QStringLiteral("checks"), QJsonArray{});
        r = parse(json(o), &error);
        QVERIFY(r->checks && r->checks->isEmpty());
        QVERIFY(checksMarkdown(*r).contains(QStringLiteral("No checks reported.")));

        o.remove(QStringLiteral("checks"));
        o.insert(QStringLiteral("checksError"), QStringLiteral("Resource not accessible"));
        r = parse(json(o), &error);
        QVERIFY(!r->checks);
        QVERIFY(checksMarkdown(*r).contains(QStringLiteral("Not available: Resource not accessible")));
        QCOMPARE(parse(json(toJson(*r)), &error)->checksError, QStringLiteral("Resource not accessible"));
    }

    void testContainer()
    {
        const QStringList entries{QStringLiteral("*=generic"), QStringLiteral("nextcloud/text = text-image"), QStringLiteral("x/y=--privileged")};
        QCOMPARE(testImage(entries, QStringLiteral("Nextcloud"), QStringLiteral("Text")), QStringLiteral("text-image"));
        QCOMPARE(testImage(entries, QStringLiteral("nextcloud"), QStringLiteral("deck")), QStringLiteral("generic"));
        QCOMPARE(testImage(entries, QStringLiteral("x"), QStringLiteral("y")), QStringLiteral("generic"));
        QVERIFY(testImage({}, QStringLiteral("a"), QStringLiteral("b")).isEmpty());

        const auto args = containerArgs(QStringLiteral("img"), {{QStringLiteral("/w/src"), QStringLiteral("/src")}}, QStringLiteral("--privileged; id"), 600);
        for (const auto &flag : {"--network=none", "--read-only", "--cap-drop=all", "--security-opt=no-new-privileges", "--pull=never", "--volume=/w/src:/src:O"}) {
            QVERIFY2(args.contains(QLatin1String(flag)), flag);
        }
        QCOMPARE(args.mid(args.size() - 5), (QStringList{QStringLiteral("--"), QStringLiteral("img"), QStringLiteral("sh"), QStringLiteral("-c"), QStringLiteral("--privileged; id")}));
        QCOMPARE(args.filter(QStringLiteral("--volume")).size(), 1);
    }

    void testClaudeArgs()
    {
        for (const bool full : {false, true}) {
            const auto args = claudeArgs(full, QStringLiteral("note"));
            const auto sources = args.indexOf(QStringLiteral("--setting-sources"));
            QVERIFY(sources >= 0);
            QCOMPARE(args.at(sources + 1), QString());
            QVERIFY(args.contains(QStringLiteral("--strict-mcp-config")));
            QCOMPARE(args.last(), QStringLiteral("note"));
            QCOMPARE(args.contains(QStringLiteral("--dangerously-skip-permissions")), full);
            QCOMPARE(args.contains(QStringLiteral("--tools")), !full);
            QCOMPARE(args.at(args.indexOf(QStringLiteral("--output-format")) + 1), QStringLiteral("json"));
        }
        const auto cmd = fullAccessCommand(QStringLiteral("/bin/claude"));
        QVERIFY(cmd.contains(QStringLiteral("RuntimeMaxSec=%1").arg(claudeTimeoutSeconds - 60)));
        QVERIFY(cmd.contains(QStringLiteral("TimeoutStopSec=5")));
        QCOMPARE(cmd.mid(cmd.size() - 2), (QStringList{QStringLiteral("--"), QStringLiteral("/bin/claude")}));
        QVERIFY(cmd.filter(QStringLiteral("ExecStop")).isEmpty());
        const auto stop = fullAccessCommand(QStringLiteral("/bin/claude"), 100, QStringLiteral("unit"), QStringLiteral("/bin/true"));
        QVERIFY(stop.indexOf(QStringLiteral("ExecStop=/bin/true")) < stop.indexOf(QStringLiteral("--")));
        QVERIFY(stop.contains(QStringLiteral("ExecStop=/bin/true")));
    }

    void testClaudeResult()
    {
        QString error;
        QCOMPARE(claudeResult(R"({"type":"result","is_error":false,"result":" final\n"})", &error), QStringLiteral("final"));
        QVERIFY(error.isEmpty());
        QVERIFY(claudeResult(R"({"is_error":true,"result":"limit reached"})", &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("limit reached")));
        error.clear();
        claudeResult("LAUNCHED\n", &error);
        QVERIFY(!error.isEmpty());
        error.clear();
        claudeResult(R"({"is_error":false})", &error);
        QVERIFY(!error.isEmpty());
        claudeResult(R"({"is_error":true,"subtype":"error_max_turns"})", &error);
        QVERIFY(error.contains(QStringLiteral("error_max_turns")));
    }

    void testMcp()
    {
        QStringList ran;
        const auto run = [&ran](const QString &command, bool *failed) {
            ran << command;
            *failed = true;
            return QStringLiteral("exit code 1\nboom");
        };
        const auto msg = [](const char *method, const QJsonObject &params = {}) {
            return QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), 7}, {QStringLiteral("method"), QLatin1String(method)}, {QStringLiteral("params"), params}};
        };
        auto r = mcpReply(msg("initialize", {{QStringLiteral("protocolVersion"), QStringLiteral("2099-01-01")}}), run);
        QCOMPARE(r->value(QStringLiteral("id")).toInt(), 7);
        QCOMPARE(r->value(QStringLiteral("result")).toObject().value(QStringLiteral("protocolVersion")).toString(), QStringLiteral("2099-01-01"));
        QVERIFY(!mcpReply(QJsonObject{{QStringLiteral("method"), QStringLiteral("notifications/initialized")}}, run));
        r = mcpReply(msg("tools/list"), run);
        QCOMPARE(r->value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray().first().toObject().value(QStringLiteral("name")).toString(), QStringLiteral("run"));
        r = mcpReply(msg("tools/call", {{QStringLiteral("name"), QStringLiteral("run")}, {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("command"), QStringLiteral("phpunit")}}}}), run);
        QCOMPARE(ran, QStringList{QStringLiteral("phpunit")});
        const auto result = r->value(QStringLiteral("result")).toObject();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(result.value(QStringLiteral("content")).toArray().first().toObject().value(QStringLiteral("text")).toString(), QStringLiteral("exit code 1\nboom"));
        QVERIFY(mcpReply(msg("tools/call", {{QStringLiteral("name"), QStringLiteral("other")}}), run)->contains(QStringLiteral("error")));
        QVERIFY(mcpReply(msg("tools/call", {{QStringLiteral("name"), QStringLiteral("run")}, {QStringLiteral("arguments"), QJsonObject{}}}), run)->contains(QStringLiteral("error")));
        QVERIFY(mcpReply(msg("resources/list"), run)->contains(QStringLiteral("error")));
        QCOMPARE(ran.size(), 1);
    }

    void testFollowUpParse()
    {
        QString error;
        auto o = review();
        o.insert(QStringLiteral("question"), QStringLiteral("Why?"));
        o.insert(QStringLiteral("previous"), QStringLiteral("the review"));
        o.insert(QStringLiteral("thread"), QJsonArray{QJsonObject{{QStringLiteral("question"), QStringLiteral("q1")}, {QStringLiteral("answer"), QStringLiteral("a1")}}});
        const auto r = parse(json(o), &error);
        QVERIFY2(r, qPrintable(error));
        const auto again = parse(json(toJson(*r)), &error);
        QVERIFY2(again, qPrintable(error));
        QCOMPARE(again->question, QStringLiteral("Why?"));
        QCOMPARE(again->previous, QStringLiteral("the review"));
        QCOMPARE(again->thread.size(), 1);
        QCOMPARE(again->thread.first().value(QStringLiteral("answer")).toString(), QStringLiteral("a1"));
        QVERIFY(!toJson(*parse(json(review()), &error)).contains(QStringLiteral("question")));

        auto noPrevious = o;
        noPrevious.remove(QStringLiteral("previous"));
        QVERIFY(!parse(json(noPrevious), &error));
        auto noQuestion = o;
        noQuestion.insert(QStringLiteral("question"), QStringLiteral("  "));
        QVERIFY(!parse(json(noQuestion), &error));
        auto badThread = o;
        badThread.insert(QStringLiteral("thread"), QJsonArray{QJsonObject{{QStringLiteral("question"), QStringLiteral("q1")}}});
        QVERIFY(!parse(json(badThread), &error));
    }

    void testInstructions()
    {
        QString error;
        QVERIFY(defaultInstructions(QStringLiteral("review")).contains(QStringLiteral("Answer in Markdown")));
        QVERIFY(defaultInstructions(QStringLiteral("analyze")).contains(QStringLiteral("Answer in Markdown")));
        QVERIFY(defaultInstructions(QStringLiteral("review")) != defaultInstructions(QStringLiteral("analyze")));
        auto o = review();
        o.insert(QStringLiteral("instructions"), QStringLiteral("Only check the SQL."));
        const auto r = parse(json(o), &error);
        QVERIFY2(r, qPrintable(error));
        QCOMPARE(parse(json(toJson(*r)), &error)->instructions, QStringLiteral("Only check the SQL."));
        QVERIFY(!toJson(*parse(json(review()), &error)).contains(QStringLiteral("instructions")));
        o.insert(QStringLiteral("instructions"), QString(maxInstructionsSize + 1, QLatin1Char('x')));
        QVERIFY(!parse(json(o), &error));
    }

    void testHiddenContent()
    {
        QVERIFY(hiddenContent(QStringLiteral("plain text")).isEmpty());
        QCOMPARE(hiddenContent(QStringLiteral("a <!-- do this --> b")), QStringList{QStringLiteral("HTML comments")});
        QCOMPARE(hiddenContent(QStringLiteral("x") + QChar(0x202E) + QStringLiteral("y")), QStringList{QStringLiteral("bidirectional control characters")});
        QCOMPARE(hiddenContent(QStringLiteral("x") + QChar(0x200B) + QStringLiteral("y")), QStringList{QStringLiteral("zero-width characters")});
    }

    void testPeerUid()
    {
        int fds[2];
        QCOMPARE(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
        QCOMPARE(peerUid(fds[0]), std::optional<uid_t>(getuid()));
        close(fds[0]);
        close(fds[1]);
        QVERIFY(!peerUid(STDIN_FILENO + 1000));
    }

    void testResolveUid()
    {
        QCOMPARE(resolveUid(QStringLiteral("1234")), std::optional<uid_t>(1234));
        QCOMPARE(resolveUid(QStringLiteral("root")), std::optional<uid_t>(0));
        QVERIFY(!resolveUid(QStringLiteral("no-such-user-trackberg")));
        QVERIFY(!resolveUid(QString()));
    }

    void testStorage()
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
        db.setDatabaseName(QStringLiteral(":memory:"));
        QVERIFY(db.open());
        QVERIFY(Database::migrate(db));
        QVERIFY(load(QStringLiteral("o"), QStringLiteral("r"), 1).isEmpty());
        QVERIFY(store(QStringLiteral("Nextcloud"), QStringLiteral("Server"), 1, QStringLiteral("review"), QStringLiteral("abc"), QStringLiteral("first"), {}));
        store(QStringLiteral("nextcloud"), QStringLiteral("server"), 1, QStringLiteral("review"), QStringLiteral("def"), QStringLiteral("second"), {QStringLiteral("HTML comments")});
        const auto result = load(QStringLiteral("NEXTCLOUD"), QStringLiteral("server"), 1);
        QCOMPARE(result.value(QStringLiteral("text")).toString(), QStringLiteral("second"));
        QCOMPARE(result.value(QStringLiteral("headOid")).toString(), QStringLiteral("def"));
        QCOMPARE(result.value(QStringLiteral("warnings")).toStringList(), QStringList{QStringLiteral("HTML comments")});
        QVERIFY(result.value(QStringLiteral("createdAt")).toLongLong() > 0);
        QVERIFY(result.value(QStringLiteral("followUps")).toList().isEmpty());

        QVERIFY(storeFollowUp(QStringLiteral("nextcloud"), QStringLiteral("server"), 1, QStringLiteral("def"), QStringLiteral("q1"), QStringLiteral("a1"), {}));
        storeFollowUp(QStringLiteral("Nextcloud"), QStringLiteral("Server"), 1, QStringLiteral("ghi"), QStringLiteral("q2"), QStringLiteral("a2"), {QStringLiteral("x")});
        storeFollowUp(QStringLiteral("nextcloud"), QStringLiteral("server"), 2, QStringLiteral("def"), QStringLiteral("other"), QStringLiteral("item"), {});
        const auto thread = load(QStringLiteral("nextcloud"), QStringLiteral("server"), 1).value(QStringLiteral("followUps")).toList();
        QCOMPARE(thread.size(), 2);
        QCOMPARE(thread.at(0).toMap().value(QStringLiteral("question")).toString(), QStringLiteral("q1"));
        QCOMPARE(thread.at(1).toMap().value(QStringLiteral("answer")).toString(), QStringLiteral("a2"));
        QCOMPARE(thread.at(1).toMap().value(QStringLiteral("headOid")).toString(), QStringLiteral("ghi"));
        QCOMPARE(thread.at(1).toMap().value(QStringLiteral("warnings")).toStringList(), QStringList{QStringLiteral("x")});

        store(QStringLiteral("nextcloud"), QStringLiteral("server"), 1, QStringLiteral("review"), QStringLiteral("jkl"), QStringLiteral("third"), {});
        QVERIFY(load(QStringLiteral("nextcloud"), QStringLiteral("server"), 1).value(QStringLiteral("followUps")).toList().isEmpty());
        QCOMPARE(load(QStringLiteral("nextcloud"), QStringLiteral("server"), 1).value(QStringLiteral("instructions")).toString(), QString());
        QVERIFY(!load(QStringLiteral("nextcloud"), QStringLiteral("server"), 1).value(QStringLiteral("custom")).toBool());
        store(QStringLiteral("nextcloud"), QStringLiteral("server"), 1, QStringLiteral("review"), QStringLiteral("jkl"), QStringLiteral("fourth"), {},
              QStringLiteral("Only check the SQL."), true);
        const auto custom = load(QStringLiteral("nextcloud"), QStringLiteral("server"), 1);
        QCOMPARE(custom.value(QStringLiteral("instructions")).toString(), QStringLiteral("Only check the SQL."));
        QVERIFY(custom.value(QStringLiteral("custom")).toBool());
    }
};

QTEST_GUILESS_MAIN(ClaudeTest)
#include "claudetest.moc"
