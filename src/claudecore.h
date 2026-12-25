// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include "implement.h"

#include <functional>
#include <optional>
#include <sys/types.h>

namespace ClaudeCore
{
inline constexpr qsizetype maxRequestSize = 20 * 1024 * 1024;
inline constexpr qsizetype maxResponseSize = 4 * 1024 * 1024;
inline constexpr qsizetype maxInstructionsSize = 20000;
inline constexpr qsizetype maxChecks = 100;
inline constexpr qsizetype maxAnnotations = 20;
inline constexpr qsizetype maxCheckText = 2000;
inline constexpr int claudeTimeoutSeconds = 25 * 60;

struct File {
    QString path;
    std::optional<QString> base;
    std::optional<QString> head;
};

// binary, not UTF-8, too large or no regular file: only the path is known
inline bool isOmitted(const File &file)
{
    return !file.base && !file.head;
}

struct Annotation {
    QString path;
    int line = 0;
    QString level;
    QString message;
};

struct Check {
    QString name;
    QString result;
    QString details;
    QList<Annotation> annotations;
};

struct Request {
    QString kind;
    QString host = QStringLiteral("github.com");
    QString owner;
    QString repo;
    int number = 0;
    bool isPrivate = false;
    QString title;
    QString body;
    QString baseRef;
    QString baseOid;
    QString headOid;
    QList<QVariantMap> comments;
    QList<QVariantMap> reviews;
    QList<File> files;
    bool filesTruncated = false;
    // CI results for headOid; unset when not fetched (issues, older clients), checksError when the fetch failed
    std::optional<QList<Check>> checks;
    QString checksError;
    // a follow-up question about the earlier result `previous`, after the questions and answers in `thread`
    QString question;
    QString previous;
    QList<QVariantMap> thread;
    // replaces defaultInstructions(kind); on a follow-up, the instructions the earlier result was made with
    QString instructions;
    // kind "followup", on a pull request: see Implement::followUpStages(), and its unresolved review threads {path, line, outdated, diff, comments}
    QString mode;
    QList<QVariantMap> reviewThreads;
    // kinds "implement" and "followup": the user's extra information, the round limit and (only "implement") the stages; kind "answer": the answer to the job's question
    QString notes;
    QList<Implement::Stage> stages;
    int maxRounds = Implement::defaultMaxRounds;
    QString answer;
};

// the editable task part of the prompt; the service always adds the workspace description and the untrusted-data note
QString defaultInstructions(const QString &kind);

// the owner under which results, jobs and TestImages of a repository are kept: "host/owner" outside GitHub
QString ownerKey(const QString &host, const QString &owner);

bool validName(const QString &name);
bool validPath(const QString &path);
bool validOid(const QString &oid);

// kinds "check" and "status" need nothing else; the others need a valid owner, repo and number;
// hosts other than github.com only for "analyze" and "review"
std::optional<Request> parse(const QByteArray &line, QString *error);
QJsonObject toJson(const Request &request);

// what kind "followup" needs of a pull request, from a GraphQL PullRequest (or Forgejo's data in that shape)
QVariantMap followUpItem(const QJsonObject &pull, const QJsonArray &threads);
// who wrote a comment or review and when, with role and link if known
QString byline(const QVariantMap &comment);
// the unresolved review threads for request.md
QString threadsMarkdown(const Request &request);

// the CI section of request.md; empty when the request carries no CI information
QString checksMarkdown(const Request &request);

// TestImages entries "owner/repo=image", "host/owner/repo=image" or "*=image", `owner` as from ownerKey(); the exact repository wins; empty when none matches
QString testImage(const QStringList &entries, const QString &owner, const QString &repo);
// systemd-run starts podman outside the service's NoNewPrivileges; no network, no home, writes discarded
// mounts: host directory -> container path, both overlay mounted
QStringList containerArgs(const QString &image, const QList<QPair<QString, QString>> &mounts, const QString &command, int timeoutSeconds);
QStringList claudeArgs(bool fullAccess, const QString &systemPrompt);
// unit: a fixed name, so a leftover run can be stopped
QStringList fullAccessCommand(const QString &claude, int timeoutSeconds = claudeTimeoutSeconds, const QString &unit = {}, const QString &stopCommand = {});
// the final answer of claude -p --output-format json; text mode concatenates every turn when subagents run in the background
QString claudeResult(const QByteArray &out, QString *error);
// one JSON-RPC message of the MCP stdio server offering the tool "run"; nothing for notifications
std::optional<QJsonObject> mcpReply(const QJsonObject &message, const std::function<QString(const QString &command, bool *failed)> &run);

// invisible content a human reader of GitHub would not see but Claude does
QStringList hiddenContent(const QString &text);

std::optional<uid_t> peerUid(int fd);
// a number, or a user name known to this system
std::optional<uid_t> resolveUid(const QString &user);

// starts a new thread: earlier follow-ups of the item are removed
bool store(const QString &owner, const QString &repo, int number, const QString &kind, const QString &headOid, const QString &text, const QStringList &warnings,
           const QString &instructions = {}, bool custom = false);
bool storeFollowUp(const QString &owner, const QString &repo, int number, const QString &headOid, const QString &question, const QString &answer, const QStringList &warnings);
// kind, createdAt (unix seconds), headOid, text, warnings, instructions (empty: not recorded), custom, followUps (question, answer, createdAt, headOid, warnings); empty when there is none
QVariantMap load(const QString &owner, const QString &repo, int number);
}
