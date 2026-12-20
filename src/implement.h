// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

// the "Implement" pipeline: stage 0 implements, the last stage commits, the stages between review; findings go back to stage 0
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
QJsonArray toJson(const QList<Stage> &stages);
std::optional<QList<Stage>> stagesFromJson(const QJsonValue &value, QString *error);

struct Answer {
    QString question;
    QString answer;
};

struct Job {
    QString owner;
    QString repo;
    int number = 0;
    QString title;
    QString notes;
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
    QStringList findings;
    QString findingsFrom;
    QList<Answer> answers;
    QString question;
    // the question is the round limit: an answer starts a new set of rounds
    bool roundLimit = false;
    QString error;
    qint64 retryAt = 0;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
};

QJsonObject toJson(const Job &job);
std::optional<Job> jobFromJson(const QJsonObject &o);
// what Trackberg shows
QJsonObject summary(const Job &job);
bool finished(const Job &job);

struct Outcome {
    bool valid = false;
    QStringList findings;
    QString question;
};

// the last ```json block of a stage's answer: {"findings": [...], "question": "..."}
Outcome parseOutcome(const QString &text);
// moves the job on after its current stage ended with this outcome
void advance(Job &job, const Outcome &outcome);
// a stage that failed without an outcome: retried, then the job fails
void fail(Job &job, const QString &error);
// on a waiting-user job; false when it waits for nothing
bool answer(Job &job, const QString &text);

// claude's output when the usage limit is reached: the time to retry, nothing for other failures
std::optional<qint64> quotaRetry(const QString &output, qint64 now);

// the directory below ImplDir: <repo>-<number>
QString outputName(const QString &repo, int number);
}
