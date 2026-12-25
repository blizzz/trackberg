// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

// the "Implement" pipeline: stage 0 implements, the last stage commits, the stages between review the same snapshot one after another;
// when any of them reported findings, all of them go back to stage 0 together
namespace Implement
{
inline constexpr qsizetype minStages = 2;
inline constexpr qsizetype maxStages = 20;
inline constexpr qsizetype maxStageName = 100;
inline constexpr int defaultMaxRounds = 5;
inline constexpr int maxMaxRounds = 50;
inline constexpr int maxAttempts = 3;
inline constexpr int stageTimeoutSeconds = 3 * 60 * 60;
inline constexpr qint64 quotaRetrySeconds = 30 * 60;

struct Stage {
    QString name;
    QString prompt;
    bool operator==(const Stage &) const = default;
};

QList<Stage> defaultStages();
// follow-ups on a pull request: "feedback" addresses its reviews, "conflicts" only rebases it
bool validMode(const QString &mode);
QList<Stage> followUpStages(const QString &mode);
QJsonArray toJson(const QList<Stage> &stages);
std::optional<QList<Stage>> stagesFromJson(const QJsonValue &value, QString *error);

struct Answer {
    QString question;
    QString answer;
};

struct Finding {
    QString stage;
    QString text;
    bool operator==(const Finding &) const = default;
};

// a review stage's last pass: the commit it reviewed and what it found there
struct Review {
    QString commit;
    QStringList findings;
};

// one way back to stage 0: the findings it got and the developers' answer to them
struct Round {
    QList<Finding> findings;
    QString answer;
};

// what claude -p --output-format json reports about a run; zero when missing
struct Usage {
    double costUsd = 0;
    int turns = 0;
    qint64 durationMs = 0;
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 cacheReadTokens = 0;
    qint64 cacheWriteTokens = 0;
};
Usage usage(const QByteArray &claudeOutput);
QString describe(const Usage &usage);

struct Job {
    QString host = QStringLiteral("github.com");
    QString owner;
    QString repo;
    int number = 0;
    QString title;
    QString notes;
    // a follow-up on a pull request, see followUpStages(); empty: implements an issue
    QString mode;
    // the pull request's target branch, its head, and where its own commits begin
    QString baseRef;
    QString headOid;
    QString mergeBase;
    // the commit the pull request is rebased onto, empty when it is not; rebasing: stage 0 still has to do it
    QString target;
    bool rebasing = false;
    QList<Stage> stages;
    int maxRounds = defaultMaxRounds;
    // running, waiting-user, waiting-quota, failed, done, cancelled
    QString status = QStringLiteral("running");
    int stage = 0;
    int round = 0;
    int attempts = 0;
    // the commit the implementation starts from, and the one the current stage starts from
    QString base;
    QString stageStart;
    // for the next run of stage 0, from the last review pass
    QList<Finding> findings;
    // collected by the current review pass
    QList<Finding> pending;
    // index = stage; empty for stages that have not reviewed yet
    QList<Review> reviews;
    QList<Round> history;
    QList<Answer> answers;
    QString question;
    // the question is the round limit: an answer starts a new set of rounds
    bool roundLimit = false;
    QString error;
    qint64 retryAt = 0;
    double costUsd = 0;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
};

QJsonObject toJson(const Job &job);
std::optional<Job> jobFromJson(const QJsonObject &o);
// what Trackberg shows
QJsonObject summary(const Job &job);
bool finished(const Job &job);
// the delivered patches begin after this commit
QString seriesStart(const Job &job);

struct Outcome {
    bool valid = false;
    QStringList findings;
    QString question;
};

// the last ```json block of a stage's answer: {"findings": [...], "question": "..."}
Outcome parseOutcome(const QString &text);
// moves the job on after its current stage ended with this outcome; commit: what the stage worked on, reply: its answer
void advance(Job &job, const Outcome &outcome, const QString &commit = {}, const QString &reply = {});
// the commit the current review stage last passed without findings; empty when it did not
QString passedAt(const Job &job);
// earlier rounds for history.md: findings by stage and the developers' answers
QString historyMarkdown(const Job &job);
// the text of a stage's answer without the findings block
QString withoutOutcome(const QString &text);
// a stage that failed without an outcome: retried, then the job fails
void fail(Job &job, const QString &error);
// on a waiting-user job; false when it waits for nothing
bool answer(Job &job, const QString &text);

// claude's output when the usage limit is reached: the time to retry, nothing for other failures
std::optional<qint64> quotaRetry(const QString &output, qint64 now);

// the owner in directory names; no ":" because podman cannot mount such paths
QString ownerDirectory(const QString &host, const QString &owner);
QString unitName(const Job &job);
QString containerLabel(const Job &job);
QString listRunningCommand(const Job &job);
QStringList containerIds(const QByteArray &list);
// the directory below ImplDir: <repo>-<number>
QString outputName(const QString &repo, int number);
}
