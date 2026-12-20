// SPDX-License-Identifier: GPL-3.0-or-later
#include "implement.h"

#include <QJsonDocument>
#include <QRegularExpression>

namespace Implement
{
namespace
{
QString str(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toString();
}

int number(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toInt();
}

qint64 time(const QJsonObject &o, const char *key)
{
    return qint64(o.value(QLatin1String(key)).toDouble());
}

QStringList strings(const QJsonValue &value)
{
    QStringList result;
    for (const auto &v : value.toArray()) {
        if (v.isString() && !v.toString().trimmed().isEmpty()) {
            result << v.toString();
        }
    }
    return result;
}

void restart(Job &job)
{
    job.attempts = 0;
    job.error.clear();
    job.retryAt = 0;
}
}

QList<Stage> defaultStages()
{
    return {
        {QStringLiteral("Implementation"),
         QStringLiteral("Use two subagents, both senior full-stack web developers, to implement the issue together. Follow the conventions of the repository. "
                        "Add or update tests where it makes sense, build the project and run the relevant tests if the environment allows it.")},
        {QStringLiteral("Security"),
         QStringLiteral("Use two subagents, a senior software architect and a senior application security engineer, to analyse the changes independently "
                        "and check whether they introduce any security issue. Merge their findings.")},
        {QStringLiteral("Clean code"),
         QStringLiteral("As a senior software architect, review the changes: clean code practices must be applied, and modern rather than traditional concepts. "
                        "The code must strive to be simple and understandable.")},
        {QStringLiteral("Database"),
         QStringLiteral("As a database expert, check whether any change is database related (schema, migrations, queries, data access). "
                        "If none is, report no findings. Otherwise evaluate it for best practices and performance.")},
        {QStringLiteral("Performance"),
         QStringLiteral("Use two subagents, a senior software architect and a networking expert, to review the changes and ensure that performance and scalability "
                        "are kept up. Merge their findings.")},
        {QStringLiteral("UX and accessibility"),
         QStringLiteral("If the changes have no user-facing part, report no findings. Otherwise use two subagents, a UX designer and an accessibility expert, "
                        "to evaluate them for a smooth user experience for everybody, including people with disabilities. Merge their findings.")},
        {QStringLiteral("Tests"),
         QStringLiteral("As a QA engineer, double check the tests for usefulness and practicality. Unnecessary tests must be removed, others may be compacted: "
                        "report that as findings. Where a one-off test helps to verify the changes but has little use in future, write and run it yourself; "
                        "it is discarded afterwards.")},
        {QStringLiteral("Commits"),
         QStringLiteral("Form the changes into commits: one commit per logical change, each with a short commit message to the point. Every change must be committed. "
                        "Then show the difference: run the software before the changes (a separate git worktree at the base commit, outside src/) and after them, "
                        "and save screenshots or a screen recording of both as media/before-*.png and media/after-*.png (or .webm/.mp4) in the working directory.")},
    };
}

QJsonArray toJson(const QList<Stage> &stages)
{
    QJsonArray result;
    for (const auto &s : stages) {
        result << QJsonObject{{QStringLiteral("name"), s.name}, {QStringLiteral("prompt"), s.prompt}};
    }
    return result;
}

std::optional<QList<Stage>> stagesFromJson(const QJsonValue &value, QString *error)
{
    const auto array = value.toArray();
    if (array.size() < minStages || array.size() > maxStages) {
        *error = QStringLiteral("between %1 and %2 stages are needed").arg(minStages).arg(maxStages);
        return std::nullopt;
    }
    QList<Stage> stages;
    for (const auto &v : array) {
        const auto o = v.toObject();
        const Stage stage{str(o, "name").trimmed(), str(o, "prompt")};
        if (stage.name.isEmpty() || stage.name.size() > maxStageName || stage.prompt.trimmed().isEmpty() || stage.prompt.size() > 20000) {
            *error = QStringLiteral("every stage needs a name (at most %1 characters) and a prompt (at most 20000)").arg(maxStageName);
            return std::nullopt;
        }
        stages << stage;
    }
    return stages;
}

QJsonObject toJson(const Job &job)
{
    QJsonArray answers;
    for (const auto &a : job.answers) {
        answers << QJsonObject{{QStringLiteral("question"), a.question}, {QStringLiteral("answer"), a.answer}};
    }
    return {
        {QStringLiteral("owner"), job.owner},
        {QStringLiteral("repo"), job.repo},
        {QStringLiteral("number"), job.number},
        {QStringLiteral("title"), job.title},
        {QStringLiteral("notes"), job.notes},
        {QStringLiteral("stages"), toJson(job.stages)},
        {QStringLiteral("maxRounds"), job.maxRounds},
        {QStringLiteral("status"), job.status},
        {QStringLiteral("stage"), job.stage},
        {QStringLiteral("round"), job.round},
        {QStringLiteral("attempts"), job.attempts},
        {QStringLiteral("base"), job.base},
        {QStringLiteral("stageStart"), job.stageStart},
        {QStringLiteral("findings"), QJsonArray::fromStringList(job.findings)},
        {QStringLiteral("findingsFrom"), job.findingsFrom},
        {QStringLiteral("answers"), answers},
        {QStringLiteral("question"), job.question},
        {QStringLiteral("roundLimit"), job.roundLimit},
        {QStringLiteral("error"), job.error},
        {QStringLiteral("retryAt"), double(job.retryAt)},
        {QStringLiteral("createdAt"), double(job.createdAt)},
        {QStringLiteral("updatedAt"), double(job.updatedAt)},
    };
}

std::optional<Job> jobFromJson(const QJsonObject &o)
{
    QString error;
    const auto stages = stagesFromJson(o.value(QLatin1String("stages")), &error);
    if (!stages) {
        return std::nullopt;
    }
    Job job;
    job.owner = str(o, "owner");
    job.repo = str(o, "repo");
    job.number = number(o, "number");
    job.title = str(o, "title");
    job.notes = str(o, "notes");
    job.stages = *stages;
    job.maxRounds = number(o, "maxRounds");
    job.status = str(o, "status");
    job.stage = number(o, "stage");
    job.round = number(o, "round");
    job.attempts = number(o, "attempts");
    job.base = str(o, "base");
    job.stageStart = str(o, "stageStart");
    job.findings = strings(o.value(QLatin1String("findings")));
    job.findingsFrom = str(o, "findingsFrom");
    for (const auto &v : o.value(QLatin1String("answers")).toArray()) {
        job.answers << Answer{str(v.toObject(), "question"), str(v.toObject(), "answer")};
    }
    job.question = str(o, "question");
    job.roundLimit = o.value(QLatin1String("roundLimit")).toBool();
    job.error = str(o, "error");
    job.retryAt = time(o, "retryAt");
    job.createdAt = time(o, "createdAt");
    job.updatedAt = time(o, "updatedAt");
    if (job.owner.isEmpty() || job.repo.isEmpty() || job.number <= 0 || job.stage < 0 || job.stage >= job.stages.size() || job.status.isEmpty()) {
        return std::nullopt;
    }
    return job;
}

QJsonObject summary(const Job &job)
{
    return {
        {QStringLiteral("owner"), job.owner},
        {QStringLiteral("repo"), job.repo},
        {QStringLiteral("number"), job.number},
        {QStringLiteral("title"), job.title},
        {QStringLiteral("status"), job.status},
        {QStringLiteral("stage"), job.stage},
        {QStringLiteral("stageName"), job.stages.value(job.stage).name},
        {QStringLiteral("stageCount"), job.stages.size()},
        {QStringLiteral("round"), job.round},
        {QStringLiteral("maxRounds"), job.maxRounds},
        {QStringLiteral("question"), job.question},
        {QStringLiteral("error"), job.error},
        {QStringLiteral("retryAt"), double(job.retryAt)},
        {QStringLiteral("updatedAt"), double(job.updatedAt)},
    };
}

bool finished(const Job &job)
{
    return job.status == QLatin1String("done") || job.status == QLatin1String("failed") || job.status == QLatin1String("cancelled");
}

Outcome parseOutcome(const QString &text)
{
    static const QRegularExpression block(QStringLiteral("```json[ \\t]*\\n(.*?)\\n[ \\t]*```"), QRegularExpression::DotMatchesEverythingOption);
    QString last;
    for (auto it = block.globalMatch(text); it.hasNext();) {
        last = it.next().captured(1);
    }
    const auto doc = QJsonDocument::fromJson(last.toUtf8());
    if (!doc.isObject() || !doc.object().value(QLatin1String("findings")).isArray()) {
        return {};
    }
    return {true, strings(doc.object().value(QLatin1String("findings"))), str(doc.object(), "question").trimmed()};
}

void advance(Job &job, const Outcome &outcome)
{
    restart(job);
    if (!outcome.question.isEmpty()) {
        job.status = QStringLiteral("waiting-user");
        job.question = outcome.question;
        return;
    }
    const int last = int(job.stages.size()) - 1;
    if (job.stage == last) {
        job.status = QStringLiteral("done");
        return;
    }
    if (job.stage == 0) {
        job.findings.clear();
        job.findingsFrom.clear();
        job.stage = 1;
        return;
    }
    if (outcome.findings.isEmpty()) {
        ++job.stage;
        return;
    }
    job.findings = outcome.findings;
    job.findingsFrom = job.stages.at(job.stage).name;
    job.stage = 0;
    if (++job.round >= job.maxRounds) {
        job.status = QStringLiteral("waiting-user");
        job.roundLimit = true;
        job.question = QStringLiteral("The reviews still have findings after %1 rounds. Answer to continue for another %1 rounds; the developers get your answer "
                                      "together with the findings. Cancel to stop.")
                           .arg(job.maxRounds);
    }
}

void fail(Job &job, const QString &error)
{
    job.error = error;
    job.retryAt = 0;
    if (++job.attempts >= maxAttempts) {
        job.status = QStringLiteral("failed");
    }
}

bool answer(Job &job, const QString &text)
{
    if (job.status != QLatin1String("waiting-user") || job.question.isEmpty() || text.trimmed().isEmpty()) {
        return false;
    }
    job.answers << Answer{job.question, text};
    job.question.clear();
    if (job.roundLimit) {
        job.roundLimit = false;
        job.round = 0;
    }
    job.status = QStringLiteral("running");
    restart(job);
    return true;
}

std::optional<qint64> quotaRetry(const QString &output, qint64 now)
{
    static const QRegularExpression limit(QStringLiteral("usage limit|limit reached|hit your limit|out of (extra )?usage"), QRegularExpression::CaseInsensitiveOption);
    if (!limit.match(output).hasMatch()) {
        return std::nullopt;
    }
    static const QRegularExpression epoch(QStringLiteral("\\|(\\d{10})\\b"));
    const auto m = epoch.match(output);
    const qint64 reset = m.hasMatch() ? m.captured(1).toLongLong() + 60 : 0;
    return reset > now ? reset : now + quotaRetrySeconds;
}

QString outputName(const QString &repo, int number)
{
    return QStringLiteral("%1-%2").arg(repo).arg(number);
}
}
