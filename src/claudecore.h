// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>
#include <sys/types.h>

namespace ClaudeCore
{
inline constexpr qsizetype maxRequestSize = 20 * 1024 * 1024;
inline constexpr qsizetype maxResponseSize = 4 * 1024 * 1024;
inline constexpr qsizetype maxInstructionsSize = 20000;

struct File {
    QString path;
    std::optional<QString> base;
    std::optional<QString> head;
};

struct Request {
    QString kind;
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
    // a follow-up question about the earlier result `previous`, after the questions and answers in `thread`
    QString question;
    QString previous;
    QList<QVariantMap> thread;
    // replaces defaultInstructions(kind); on a follow-up, the instructions the earlier result was made with
    QString instructions;
};

// the editable task part of the prompt; the service always adds the workspace description and the untrusted-data note
QString defaultInstructions(const QString &kind);

bool validName(const QString &name);
bool validPath(const QString &path);
bool validOid(const QString &oid);

// kind "check" needs nothing else; "analyze" and "review" need a valid owner, repo and number
std::optional<Request> parse(const QByteArray &line, QString *error);
QJsonObject toJson(const Request &request);

// invisible content a human reader of GitHub would not see but Claude does
QStringList hiddenContent(const QString &text);

std::optional<uid_t> peerUid(int fd);
// a number, or a user name known to this system
std::optional<uid_t> resolveUid(const QString &user);

// starts a new thread: earlier follow-ups of the item are removed
void store(const QString &owner, const QString &repo, int number, const QString &kind, const QString &headOid, const QString &text, const QStringList &warnings,
           const QString &instructions = {}, bool custom = false);
void storeFollowUp(const QString &owner, const QString &repo, int number, const QString &headOid, const QString &question, const QString &answer, const QStringList &warnings);
// kind, createdAt (unix seconds), headOid, text, warnings, instructions (empty: not recorded), custom, followUps (question, answer, createdAt, headOid, warnings); empty when there is none
QVariantMap load(const QString &owner, const QString &repo, int number);
}
