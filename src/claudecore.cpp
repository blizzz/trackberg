// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudecore.h"
#include "forgejo.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QDebug>
#include <QSqlError>
#include <QSqlQuery>
#include <QTextStream>

#include <pwd.h>
#include <sys/socket.h>

namespace ClaudeCore
{
namespace
{
QString str(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toString();
}

QList<QVariantMap> maps(const QJsonValue &value)
{
    QList<QVariantMap> result;
    for (const auto &v : value.toArray()) {
        result << v.toObject().toVariantMap();
    }
    return result;
}

QJsonArray toArray(const QList<QVariantMap> &list)
{
    QJsonArray result;
    for (const auto &m : list) {
        result << QJsonObject::fromVariantMap(m);
    }
    return result;
}

bool validRef(const QString &ref)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9._/-]{1,255}$"));
    return re.match(ref).hasMatch() && !ref.startsWith(QLatin1Char('-')) && !ref.startsWith(QLatin1Char('/')) && !ref.endsWith(QLatin1Char('/'))
        && !ref.contains(QLatin1String("..")) && !ref.contains(QLatin1String("//")) && !ref.endsWith(QLatin1String(".lock"));
}
}

QString defaultInstructions(const QString &kind)
{
    if (kind == QLatin1String("review")) {
        return QStringLiteral("Look for correctness bugs, security problems, performance and scalability issues, and architecture concerns. "
                              "Before you call something a regression, check how the code behaved before the change. "
                              "List findings ordered by severity, each with file:line, what is wrong, and a suggested fix; keep problems the pull request "
                              "introduces apart from ones that already existed before it. "
                              "Then give an overall verdict: only problems the pull request introduces that affect correctness, security or data can block it. "
                              "Pre-existing problems, suggestions and CI failures you cannot attribute to the change never block.\n"
                              "Answer in Markdown. Be concise.");
    }
    return QStringLiteral("Summarise the issue, assess whether it is valid, find the likely cause and the relevant code (file:line), "
                          "say what information is missing, and suggest next steps.\n"
                          "Answer in Markdown. Be concise.");
}

QString ownerKey(const QString &host, const QString &owner)
{
    return host.isEmpty() || host == Forgejo::github ? owner : host + QLatin1Char('/') + owner;
}

bool validName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.-]{1,100}$"));
    return re.match(name).hasMatch() && name != QLatin1String(".") && name != QLatin1String("..") && !name.startsWith(QLatin1Char('-'));
}

bool validPath(const QString &path)
{
    if (path.isEmpty() || path.size() > 4096 || path.startsWith(QLatin1Char('/')) || path.contains(QChar(0)) || path.contains(QLatin1Char('\\'))) {
        return false;
    }
    const auto parts = path.split(QLatin1Char('/'));
    return std::none_of(parts.cbegin(), parts.cend(), [](const QString &p) {
        return p.isEmpty() || p == QLatin1String(".") || p == QLatin1String("..") || p.compare(QLatin1String(".git"), Qt::CaseInsensitive) == 0;
    });
}

bool validOid(const QString &oid)
{
    static const QRegularExpression re(QStringLiteral("^(?:[0-9a-f]{40}|[0-9a-f]{64})$"));
    return re.match(oid).hasMatch();
}

std::optional<Request> parse(const QByteArray &line, QString *error)
{
    const auto fail = [error](const QString &message) {
        *error = message;
        return std::nullopt;
    };
    if (line.size() > maxRequestSize) {
        return fail(QStringLiteral("request too large"));
    }
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(line, &parseError);
    if (!doc.isObject()) {
        return fail(QStringLiteral("invalid JSON: %1").arg(parseError.errorString()));
    }
    const auto o = doc.object();
    Request r;
    r.kind = str(o, "kind");
    if (r.kind == QLatin1String("check") || r.kind == QLatin1String("status")) {
        return r;
    }
    static const QStringList kinds{QStringLiteral("analyze"), QStringLiteral("review"), QStringLiteral("implement"), QStringLiteral("answer"), QStringLiteral("cancel"),
                                   QStringLiteral("resume"), QStringLiteral("followup")};
    if (!kinds.contains(r.kind)) {
        return fail(QStringLiteral("unknown kind"));
    }
    r.owner = str(o, "owner");
    r.repo = str(o, "repo");
    r.number = o.value(QLatin1String("number")).toInt();
    if (!validName(r.owner) || !validName(r.repo) || r.number <= 0) {
        return fail(QStringLiteral("invalid repository or number"));
    }
    if (o.contains(QLatin1String("host"))) {
        r.host = str(o, "host");
        if (r.host.isEmpty() || Forgejo::normalizeHost(r.host) != r.host) {
            return fail(QStringLiteral("invalid host"));
        }
    }
    if (r.kind == QLatin1String("answer")) {
        r.answer = str(o, "answer");
        if (r.answer.trimmed().isEmpty() || r.answer.size() > maxInstructionsSize) {
            return fail(QStringLiteral("an answer needs a text of at most %1 characters").arg(maxInstructionsSize));
        }
        return r;
    }
    if (r.kind == QLatin1String("cancel") || r.kind == QLatin1String("resume")) {
        return r;
    }
    r.isPrivate = o.value(QLatin1String("isPrivate")).toBool();
    const bool followUp = r.kind == QLatin1String("followup");
    if (r.kind == QLatin1String("implement") || followUp) {
        if (r.isPrivate) {
            return fail(QStringLiteral("private repositories cannot be implemented: the Claude account has no access to clone them"));
        }
        r.notes = str(o, "notes");
        if (r.notes.size() > maxInstructionsSize) {
            return fail(QStringLiteral("notes too long"));
        }
        if (followUp) {
            r.mode = str(o, "mode");
            if (!Implement::validMode(r.mode)) {
                return fail(QStringLiteral("unknown mode"));
            }
            r.reviewThreads = maps(o.value(QLatin1String("reviewThreads")));
        } else {
            const auto stages = Implement::stagesFromJson(o.value(QLatin1String("stages")), error);
            if (!stages) {
                return std::nullopt;
            }
            r.stages = *stages;
        }
        r.maxRounds = o.value(QLatin1String("maxRounds")).toInt(Implement::defaultMaxRounds);
        if (r.maxRounds < 1 || r.maxRounds > Implement::maxMaxRounds) {
            return fail(QStringLiteral("maxRounds must be between 1 and %1").arg(Implement::maxMaxRounds));
        }
    }
    r.title = str(o, "title");
    r.body = str(o, "body");
    r.baseRef = str(o, "baseRef");
    r.baseOid = str(o, "baseOid");
    r.headOid = str(o, "headOid");
    if ((!r.baseRef.isEmpty() && !validRef(r.baseRef)) || (!r.baseOid.isEmpty() && !validOid(r.baseOid)) || (!r.headOid.isEmpty() && !validOid(r.headOid))) {
        return fail(QStringLiteral("invalid ref or commit"));
    }
    if (followUp && (r.baseRef.isEmpty() || r.headOid.isEmpty())) {
        return fail(QStringLiteral("a follow-up needs the pull request's target branch and head commit"));
    }
    r.comments = maps(o.value(QLatin1String("comments")));
    r.reviews = maps(o.value(QLatin1String("reviews")));
    r.filesTruncated = o.value(QLatin1String("filesTruncated")).toBool();
    for (const auto &v : o.value(QLatin1String("files")).toArray()) {
        const auto f = v.toObject();
        File file{str(f, "path"), {}, {}};
        if (!validPath(file.path)) {
            return fail(QStringLiteral("invalid file path"));
        }
        if (f.value(QLatin1String("base")).isString()) {
            file.base = str(f, "base");
        }
        if (f.value(QLatin1String("head")).isString()) {
            file.head = str(f, "head");
        }
        r.files << file;
    }
    if (o.value(QLatin1String("checks")).isArray()) {
        QList<Check> checks;
        const auto checkArray = o.value(QLatin1String("checks")).toArray();
        for (qsizetype i = 0; i < std::min(checkArray.size(), maxChecks); ++i) {
            const auto c = checkArray.at(i).toObject();
            Check check{str(c, "name").left(maxCheckText), str(c, "result").left(maxCheckText), str(c, "details").left(maxCheckText), {}};
            const auto annotationArray = c.value(QLatin1String("annotations")).toArray();
            for (qsizetype j = 0; j < std::min(annotationArray.size(), maxAnnotations); ++j) {
                const auto n = annotationArray.at(j).toObject();
                check.annotations << Annotation{str(n, "path").left(maxCheckText), n.value(QLatin1String("line")).toInt(), str(n, "level").left(maxCheckText),
                                                str(n, "message").left(maxCheckText)};
            }
            checks << check;
        }
        r.checks = checks;
    }
    r.checksError = str(o, "checksError").left(maxCheckText);
    r.instructions = str(o, "instructions");
    if (r.instructions.size() > maxInstructionsSize) {
        return fail(QStringLiteral("instructions too long"));
    }
    r.question = str(o, "question");
    r.previous = str(o, "previous");
    for (const auto &v : o.value(QLatin1String("thread")).toArray()) {
        const auto t = v.toObject();
        if (!t.value(QLatin1String("question")).isString() || !t.value(QLatin1String("answer")).isString()) {
            return fail(QStringLiteral("invalid thread"));
        }
        r.thread << t.toVariantMap();
    }
    if (r.question.trimmed().isEmpty() ? (!r.previous.isEmpty() || !r.thread.isEmpty()) : r.previous.isEmpty()) {
        return fail(QStringLiteral("a follow-up needs a question and the earlier result"));
    }
    return r;
}

QJsonObject toJson(const Request &r)
{
    QJsonObject o{{QStringLiteral("kind"), r.kind}};
    if (r.kind == QLatin1String("check") || r.kind == QLatin1String("status")) {
        return o;
    }
    if (r.host != Forgejo::github) {
        o.insert(QStringLiteral("host"), r.host);
    }
    o.insert(QStringLiteral("owner"), r.owner);
    o.insert(QStringLiteral("repo"), r.repo);
    o.insert(QStringLiteral("number"), r.number);
    if (r.kind == QLatin1String("answer")) {
        o.insert(QStringLiteral("answer"), r.answer);
        return o;
    }
    if (r.kind == QLatin1String("cancel") || r.kind == QLatin1String("resume")) {
        return o;
    }
    if (r.kind == QLatin1String("implement")) {
        o.insert(QStringLiteral("notes"), r.notes);
        o.insert(QStringLiteral("stages"), Implement::toJson(r.stages));
        o.insert(QStringLiteral("maxRounds"), r.maxRounds);
    }
    if (r.kind == QLatin1String("followup")) {
        o.insert(QStringLiteral("notes"), r.notes);
        o.insert(QStringLiteral("maxRounds"), r.maxRounds);
        o.insert(QStringLiteral("mode"), r.mode);
        o.insert(QStringLiteral("reviewThreads"), toArray(r.reviewThreads));
    }
    o.insert(QStringLiteral("isPrivate"), r.isPrivate);
    o.insert(QStringLiteral("title"), r.title);
    o.insert(QStringLiteral("body"), r.body);
    o.insert(QStringLiteral("baseRef"), r.baseRef);
    o.insert(QStringLiteral("baseOid"), r.baseOid);
    o.insert(QStringLiteral("headOid"), r.headOid);
    o.insert(QStringLiteral("comments"), toArray(r.comments));
    o.insert(QStringLiteral("reviews"), toArray(r.reviews));
    o.insert(QStringLiteral("filesTruncated"), r.filesTruncated);
    QJsonArray files;
    for (const auto &f : r.files) {
        QJsonObject file{{QStringLiteral("path"), f.path}};
        if (f.base) {
            file.insert(QStringLiteral("base"), *f.base);
        }
        if (f.head) {
            file.insert(QStringLiteral("head"), *f.head);
        }
        files << file;
    }
    o.insert(QStringLiteral("files"), files);
    if (r.checks) {
        QJsonArray checks;
        for (const auto &c : *r.checks) {
            QJsonArray annotations;
            for (const auto &a : c.annotations) {
                annotations << QJsonObject{{QStringLiteral("path"), a.path}, {QStringLiteral("line"), a.line}, {QStringLiteral("level"), a.level}, {QStringLiteral("message"), a.message}};
            }
            checks << QJsonObject{{QStringLiteral("name"), c.name}, {QStringLiteral("result"), c.result}, {QStringLiteral("details"), c.details}, {QStringLiteral("annotations"), annotations}};
        }
        o.insert(QStringLiteral("checks"), checks);
    }
    if (!r.checksError.isEmpty()) {
        o.insert(QStringLiteral("checksError"), r.checksError);
    }
    if (!r.instructions.isEmpty()) {
        o.insert(QStringLiteral("instructions"), r.instructions);
    }
    if (!r.question.isEmpty()) {
        o.insert(QStringLiteral("question"), r.question);
        o.insert(QStringLiteral("previous"), r.previous);
        o.insert(QStringLiteral("thread"), toArray(r.thread));
    }
    return o;
}

QVariantMap followUpItem(const QJsonObject &pull, const QJsonArray &threads)
{
    const auto entries = [](const QJsonValue &connection) {
        QVariantList result;
        for (const auto &v : connection.toObject().value(QLatin1String("nodes")).toArray()) {
            const auto c = v.toObject();
            // hidden on the website: spam, off-topic, outdated
            if (c.value(QLatin1String("isMinimized")).toBool()) {
                continue;
            }
            // GitHub records every answer in a review thread as an empty review
            if (str(c, "state") == QLatin1String("COMMENTED") && str(c, "body").trimmed().isEmpty()) {
                continue;
            }
            const QString role = str(c, "authorAssociation");
            result << QVariantMap{{QStringLiteral("author"), c.value(QLatin1String("author")).toObject().value(QLatin1String("login")).toString(QStringLiteral("ghost"))},
                                  {QStringLiteral("role"), role == QLatin1String("NONE") ? QString() : role},
                                  {QStringLiteral("createdAt"), str(c, "createdAt")},
                                  {QStringLiteral("state"), str(c, "state")},
                                  {QStringLiteral("url"), str(c, "url")},
                                  {QStringLiteral("body"), str(c, "body")}};
        }
        return result;
    };
    QVariantList open;
    for (const auto &v : threads) {
        const auto t = v.toObject();
        const auto comments = entries(t.value(QLatin1String("comments")));
        if (t.value(QLatin1String("isResolved")).toBool() || comments.isEmpty()) {
            continue;
        }
        const auto line = t.value(QLatin1String("line"));
        open << QVariantMap{{QStringLiteral("path"), str(t, "path")},
                            {QStringLiteral("line"), (line.isDouble() ? line : t.value(QLatin1String("originalLine"))).toInt()},
                            {QStringLiteral("outdated"), t.value(QLatin1String("isOutdated")).toBool()},
                            {QStringLiteral("diff"), str(t.value(QLatin1String("comments")).toObject().value(QLatin1String("nodes")).toArray().first().toObject(), "diffHunk")},
                            {QStringLiteral("comments"), comments}};
    }
    return {{QStringLiteral("title"), str(pull, "title")},
            {QStringLiteral("body"), str(pull, "body")},
            {QStringLiteral("baseRef"), str(pull, "baseRefName")},
            {QStringLiteral("headOid"), str(pull, "headRefOid")},
            {QStringLiteral("comments"), entries(pull.value(QLatin1String("comments")))},
            {QStringLiteral("reviews"), entries(pull.value(QLatin1String("reviews")))},
            {QStringLiteral("reviewThreads"), open}};
}

QString threadsMarkdown(const Request &r)
{
    // GitHub sends the whole hunk above the commented line
    constexpr int diffLines = 12;
    QString md;
    QTextStream s(&md);
    for (const auto &t : r.reviewThreads) {
        s << "\n## Unresolved review thread on " << t.value(QStringLiteral("path")).toString();
        if (const int line = t.value(QStringLiteral("line")).toInt(); line > 0) {
            s << " line " << line;
        }
        s << (t.value(QStringLiteral("outdated")).toBool() ? " (outdated: the code changed since)" : "") << "\n\n";
        const auto diff = t.value(QStringLiteral("diff")).toString().split(QLatin1Char('\n'));
        for (const auto &line : diff.mid(std::max<qsizetype>(0, diff.size() - diffLines))) {
            s << "    " << line << "\n";
        }
        for (const auto &v : t.value(QStringLiteral("comments")).toList()) {
            const auto c = v.toMap();
            s << "\n### " << byline(c) << "\n\n" << c.value(QStringLiteral("body")).toString() << "\n";
        }
    }
    return md;
}

QString byline(const QVariantMap &comment)
{
    const auto text = [&comment](const char *key) {
        return comment.value(QLatin1String(key)).toString();
    };
    QString line = text("author");
    if (!text("role").isEmpty()) {
        line += QStringLiteral(" (%1)").arg(text("role"));
    }
    if (!text("createdAt").isEmpty()) {
        line += QStringLiteral(" at ") + text("createdAt");
    }
    return text("url").isEmpty() ? line : line + QStringLiteral(", ") + text("url");
}

QString checksMarkdown(const Request &r)
{
    if (!r.checks && r.checksError.isEmpty()) {
        return {};
    }
    QString md;
    QTextStream s(&md);
    s << "\n## CI checks for " << (r.headOid.isEmpty() ? QStringLiteral("the head commit") : r.headOid) << "\n\n";
    if (!r.checksError.isEmpty()) {
        s << "Not available: " << r.checksError << "\n";
        return md;
    }
    if (r.checks->isEmpty()) {
        s << "No checks reported.\n";
        return md;
    }
    for (const auto &c : *r.checks) {
        s << "- " << c.name << ": " << c.result;
        if (!c.details.isEmpty()) {
            s << " (" << c.details << ")";
        }
        s << "\n";
        for (const auto &a : c.annotations) {
            s << "  - " << a.level << " " << a.path;
            if (a.line > 0) {
                s << ":" << a.line;
            }
            s << ": " << QString(a.message).replace(QLatin1Char('\n'), QStringLiteral("\n    ")) << "\n";
        }
    }
    return md;
}

QString testImage(const QStringList &entries, const QString &owner, const QString &repo)
{
    QString fallback;
    for (const auto &entry : entries) {
        const auto key = entry.section(QLatin1Char('='), 0, 0).trimmed();
        const auto image = entry.section(QLatin1Char('='), 1).trimmed();
        if (image.isEmpty() || image.startsWith(QLatin1Char('-'))) {
            continue;
        }
        if (key.compare(QStringLiteral("%1/%2").arg(owner, repo), Qt::CaseInsensitive) == 0) {
            return image;
        }
        if (key == QLatin1String("*")) {
            fallback = image;
        }
    }
    return fallback;
}

QStringList containerArgs(const QString &image, const QList<QPair<QString, QString>> &mounts, const QString &command, int timeoutSeconds)
{
    QStringList args{QStringLiteral("--user"), QStringLiteral("--wait"), QStringLiteral("--pipe"), QStringLiteral("--quiet"), QStringLiteral("--collect"),
                     QStringLiteral("podman"), QStringLiteral("run"), QStringLiteral("--rm"), QStringLiteral("--pull=never"), QStringLiteral("--network=none"),
                     QStringLiteral("--read-only"), QStringLiteral("--tmpfs=/tmp:rw,exec,size=2g"), QStringLiteral("--userns=keep-id"), QStringLiteral("--cap-drop=all"),
                     QStringLiteral("--security-opt=no-new-privileges"), QStringLiteral("--pids-limit=512"), QStringLiteral("--memory=4g"), QStringLiteral("--cpus=2"),
                     QStringLiteral("--timeout=%1").arg(timeoutSeconds), QStringLiteral("--env=HOME=/tmp"), QStringLiteral("--workdir=/src")};
    for (const auto &[host, container] : mounts) {
        args << QStringLiteral("--volume=%1:%2:O").arg(host, container);
    }
    args << QStringLiteral("--") << image << QStringLiteral("sh") << QStringLiteral("-c") << command;
    return args;
}

QStringList claudeArgs(bool fullAccess, const QString &systemPrompt)
{
    QStringList args{QStringLiteral("-p")};
    if (fullAccess) {
        args << QStringLiteral("--dangerously-skip-permissions");
    } else {
        args << QStringLiteral("--tools") << QStringLiteral("Read,Grep,Glob");
    }
    args << QStringLiteral("--setting-sources") << QString() << QStringLiteral("--strict-mcp-config") << QStringLiteral("--no-session-persistence")
         << QStringLiteral("--output-format") << QStringLiteral("json") << QStringLiteral("--append-system-prompt") << systemPrompt;
    return args;
}

QString claudeResult(const QByteArray &out, QString *error)
{
    const auto o = QJsonDocument::fromJson(out).object();
    const auto result = o.value(QStringLiteral("result"));
    if (!result.isString() || o.value(QStringLiteral("is_error")).toBool()) {
        *error = QStringLiteral("claude failed: %1").arg(result.isString() ? result.toString().right(500) : o.value(QStringLiteral("subtype")).toString(QStringLiteral("no result")));
        return {};
    }
    return result.toString().trimmed();
}

QStringList fullAccessCommand(const QString &claude, int timeoutSeconds, const QString &unit, const QString &stopCommand)
{
    QStringList args{QStringLiteral("--user"), QStringLiteral("--pipe"), QStringLiteral("--wait"), QStringLiteral("--quiet"), QStringLiteral("--collect"),
                     QStringLiteral("--same-dir"), QStringLiteral("-p"), QStringLiteral("RuntimeMaxSec=%1").arg(timeoutSeconds - 60), QStringLiteral("-p"), QStringLiteral("TimeoutStopSec=5"),
                     QStringLiteral("-E"), QStringLiteral("PATH"), QStringLiteral("-E"), QStringLiteral("HOME")};
    if (!unit.isEmpty()) {
        args << QStringLiteral("--unit=%1").arg(unit);
    }
    if (!stopCommand.isEmpty()) {
        args << QStringLiteral("-p") << QStringLiteral("ExecStop=") + stopCommand;
    }
    return args << QStringLiteral("--") << claude;
}

std::optional<QJsonObject> mcpReply(const QJsonObject &message, const std::function<QString(const QString &command, bool *failed)> &run)
{
    if (!message.contains(QLatin1String("id"))) {
        return std::nullopt;
    }
    QJsonObject reply{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), message.value(QLatin1String("id"))}};
    const auto method = str(message, "method");
    const auto params = message.value(QLatin1String("params")).toObject();
    if (method == QLatin1String("initialize")) {
        const auto version = str(params, "protocolVersion");
        reply.insert(QStringLiteral("result"),
                     QJsonObject{{QStringLiteral("protocolVersion"), version.isEmpty() ? QStringLiteral("2025-06-18") : version},
                                 {QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("tools"), QJsonObject{}}}},
                                 {QStringLiteral("serverInfo"), QJsonObject{{QStringLiteral("name"), QStringLiteral("trackberg")}, {QStringLiteral("version"), QStringLiteral("1")}}}});
    } else if (method == QLatin1String("ping")) {
        reply.insert(QStringLiteral("result"), QJsonObject{});
    } else if (method == QLatin1String("tools/list")) {
        const QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                                 {QStringLiteral("properties"), QJsonObject{{QStringLiteral("command"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}}}},
                                 {QStringLiteral("required"), QJsonArray{QStringLiteral("command")}}};
        reply.insert(QStringLiteral("result"),
                     QJsonObject{{QStringLiteral("tools"),
                                  QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("run")},
                                                         {QStringLiteral("description"),
                                                          QStringLiteral("Runs a shell command (sh -c) in a container without network. /src is the repository, reference "
                                                                         "repositories are below /ref; writes are discarded after each call, /tmp is writable. "
                                                                         "Returns the exit code and the end of the combined output.")},
                                                         {QStringLiteral("inputSchema"), schema}}}}});
    } else if (method == QLatin1String("tools/call")) {
        const auto args = params.value(QLatin1String("arguments")).toObject();
        if (str(params, "name") != QLatin1String("run") || !args.value(QLatin1String("command")).isString() || str(args, "command").trimmed().isEmpty()) {
            reply.insert(QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), -32602}, {QStringLiteral("message"), QStringLiteral("unknown tool or missing command")}});
            return reply;
        }
        bool failed = false;
        const auto output = run(str(args, "command"), &failed);
        reply.insert(QStringLiteral("result"),
                     QJsonObject{{QStringLiteral("content"), QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), output}}}},
                                 {QStringLiteral("isError"), failed}});
    } else {
        reply.insert(QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), -32601}, {QStringLiteral("message"), QStringLiteral("method not found")}});
    }
    return reply;
}

QStringList hiddenContent(const QString &text)
{
    QStringList found;
    if (text.contains(QLatin1String("<!--"))) {
        found << QStringLiteral("HTML comments");
    }
    bool bidi = false;
    bool zeroWidth = false;
    for (const QChar c : text) {
        const auto u = c.unicode();
        bidi = bidi || (u >= 0x202A && u <= 0x202E) || (u >= 0x2066 && u <= 0x2069) || u == 0x200E || u == 0x200F;
        zeroWidth = zeroWidth || (u >= 0x200B && u <= 0x200D) || u == 0x2060;
    }
    if (bidi) {
        found << QStringLiteral("bidirectional control characters");
    }
    if (zeroWidth) {
        found << QStringLiteral("zero-width characters");
    }
    return found;
}

std::optional<uid_t> peerUid(int fd)
{
    ucred cred{};
    socklen_t len = sizeof(cred);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return std::nullopt;
    }
    return cred.uid;
}

std::optional<uid_t> resolveUid(const QString &user)
{
    bool numeric = false;
    const uint uid = user.trimmed().toUInt(&numeric);
    if (numeric) {
        return uid;
    }
    if (user.trimmed().isEmpty()) {
        return std::nullopt;
    }
    const passwd *pw = getpwnam(user.trimmed().toLocal8Bit().constData());
    return pw ? std::optional<uid_t>(pw->pw_uid) : std::nullopt;
}

bool store(const QString &owner, const QString &repo, int number, const QString &kind, const QString &headOid, const QString &text, const QStringList &warnings,
           const QString &instructions, bool custom)
{
    auto db = QSqlDatabase::database();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO analyses (repo_owner, repo_name, number, kind, created_at, head_oid, text, warnings, instructions, custom)"
                             " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(owner);
    q.addBindValue(repo);
    q.addBindValue(number);
    q.addBindValue(kind);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(headOid);
    q.addBindValue(text);
    q.addBindValue(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(warnings)).toJson(QJsonDocument::Compact)));
    q.addBindValue(instructions);
    q.addBindValue(custom);
    bool ok = q.exec();
    q.prepare(QStringLiteral("DELETE FROM analysis_followups WHERE repo_owner = ? AND repo_name = ? AND number = ?"));
    q.addBindValue(owner);
    q.addBindValue(repo);
    q.addBindValue(number);
    ok = ok && q.exec();
    if (!ok) {
        qWarning() << "Storing the Claude result failed:" << q.lastError().text();
        db.rollback();
        return false;
    }
    return db.commit();
}

bool storeFollowUp(const QString &owner, const QString &repo, int number, const QString &headOid, const QString &question, const QString &answer, const QStringList &warnings)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO analysis_followups (repo_owner, repo_name, number, seq, created_at, head_oid, question, answer, warnings)"
                             " SELECT ?, ?, ?, COALESCE(MAX(seq), 0) + 1, ?, ?, ?, ?, ? FROM analysis_followups WHERE repo_owner = ? AND repo_name = ? AND number = ?"));
    for (const QVariant &v : {QVariant(owner), QVariant(repo), QVariant(number), QVariant(QDateTime::currentSecsSinceEpoch()), QVariant(headOid), QVariant(question),
                              QVariant(answer), QVariant(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(warnings)).toJson(QJsonDocument::Compact))),
                              QVariant(owner), QVariant(repo), QVariant(number)}) {
        q.addBindValue(v);
    }
    if (!q.exec()) {
        qWarning() << "Storing the Claude follow-up failed:" << q.lastError().text();
        return false;
    }
    return true;
}

QVariantMap load(const QString &owner, const QString &repo, int number)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT kind, created_at, head_oid, text, warnings, instructions, custom FROM analyses WHERE repo_owner = ? AND repo_name = ? AND number = ?"));
    q.addBindValue(owner);
    q.addBindValue(repo);
    q.addBindValue(number);
    if (!q.exec() || !q.next()) {
        return {};
    }
    QVariantMap result{
        {QStringLiteral("kind"), q.value(0)},
        {QStringLiteral("createdAt"), q.value(1)},
        {QStringLiteral("headOid"), q.value(2)},
        {QStringLiteral("text"), q.value(3)},
        {QStringLiteral("warnings"), QJsonDocument::fromJson(q.value(4).toByteArray()).array().toVariantList()},
        {QStringLiteral("instructions"), q.value(5).toString()},
        {QStringLiteral("custom"), q.value(6).toBool()},
    };
    q.prepare(QStringLiteral("SELECT question, answer, created_at, head_oid, warnings FROM analysis_followups WHERE repo_owner = ? AND repo_name = ? AND number = ? ORDER BY seq"));
    q.addBindValue(owner);
    q.addBindValue(repo);
    q.addBindValue(number);
    QVariantList followUps;
    if (q.exec()) {
        while (q.next()) {
            followUps << QVariantMap{
                {QStringLiteral("question"), q.value(0)},
                {QStringLiteral("answer"), q.value(1)},
                {QStringLiteral("createdAt"), q.value(2)},
                {QStringLiteral("headOid"), q.value(3)},
                {QStringLiteral("warnings"), QJsonDocument::fromJson(q.value(4).toByteArray()).array().toVariantList()},
            };
        }
    }
    result.insert(QStringLiteral("followUps"), followUps);
    return result;
}
}
