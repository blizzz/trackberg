// SPDX-License-Identifier: GPL-3.0-or-later
#include "implement.h"

#include "claudecore.h"
#include "forgejo.h"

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

QJsonArray toJson(const QList<Finding> &findings)
{
    QJsonArray result;
    for (const auto &f : findings) {
        result << QJsonObject{{QStringLiteral("stage"), f.stage}, {QStringLiteral("text"), f.text}};
    }
    return result;
}

QList<Finding> findingsFromJson(const QJsonValue &value)
{
    QList<Finding> result;
    for (const auto &v : value.toArray()) {
        if (!str(v.toObject(), "text").trimmed().isEmpty()) {
            result << Finding{str(v.toObject(), "stage"), str(v.toObject(), "text")};
        }
    }
    return result;
}

qint64 integer(const QJsonObject &o, const char *key)
{
    return qint64(o.value(QLatin1String(key)).toDouble());
}

QString ownerField(const QString &host, const QString &mode)
{
    return !mode.isEmpty() ? QStringLiteral("prOwner") : host == Forgejo::github ? QStringLiteral("owner") : QStringLiteral("hostOwner");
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
         QStringLiteral("As a senior full-stack web developer, implement the issue yourself. You may hand the setup of the test environment to one subagent: it writes "
                        "notes.md and only reports how to use the environment. Follow the conventions of the repository. "
                        "Add or update tests where it makes sense, build the project and run the relevant tests if the environment allows it.")},
        {QStringLiteral("Correctness"),
         QStringLiteral("As a senior engineer who did not write this, check whether the changes are correct. Read request.md and the diff before anything else. "
                        "Is every point of the issue solved, and at its cause? Do callers and edge cases still work? Can a failure lose or corrupt data? "
                        "Did anything change that the issue does not ask for? Reproduce the issue against the result where the environment allows it. "
                        "Report only defects with a concrete trigger and a wrong outcome, and leave style to others.")},
        {QStringLiteral("Security"),
         QStringLiteral("Use two subagents, a senior software architect and a senior application security engineer, to check whether the changes introduce "
                        "any security issue. Let each analyse on its own first. Only if either has findings, give each the other's findings to confirm or refute. "
                        "Report the findings that hold up.")},
        {QStringLiteral("Clean code"),
         QStringLiteral("As a senior software architect, review the changes: clean code practices must be applied, and modern rather than traditional concepts. "
                        "The code must strive to be simple and understandable.")},
        {QStringLiteral("Database"),
         QStringLiteral("As a database expert, check whether any change is database related (schema, migrations, queries, data access). "
                        "If none is, report no findings. Otherwise evaluate it for best practices and performance.")},
        {QStringLiteral("Performance"),
         QStringLiteral("Review the changes in two separate passes, yourself and without subagents, to ensure that performance and scalability are kept up. First as a "
                        "senior software architect: runtime behaviour (code paths, queries, memory, background work). Then, from a fresh look at the diff, as a "
                        "networking expert: requests, payloads, caching and connections. Skip a pass only if the changes clearly do not touch its area. "
                        "Try to refute each finding before you report it.")},
        {QStringLiteral("UX and accessibility"),
         QStringLiteral("If the changes have no user-facing part, report no findings. Otherwise use two subagents, a UX designer and an accessibility expert, "
                        "to evaluate them for a smooth user experience for everybody, including people with disabilities. Let each evaluate on its own first. "
                        "Only if either has findings, give each the other's findings to confirm or refute. Report the findings that hold up.")},
        {QStringLiteral("Tests"),
         QStringLiteral("As a QA engineer, double check the tests for usefulness and practicality. Unnecessary tests must be removed, others may be compacted: "
                        "report that as findings. Where a one-off test helps to verify the changes but has little use in future, write and run it yourself; "
                        "it is discarded afterwards.")},
        {QStringLiteral("Commits"),
         QStringLiteral("Form the changes into commits: one commit per logical change, each with a short commit message to the point. Every change must be committed. "
                        "Then show the difference between the software before the changes (a separate git worktree at the base commit, outside src/) and after them, in the "
                        "form that fits the topic, or both: for visible changes screenshots or a screen recording as media/before-*.png and media/after-*.png (or "
                        ".webm/.mp4), only where they show a difference; for performance, queries, sizes and the like measurements in media/measurements.md. "
                        "Reuse measurements recorded by earlier stages if the code they measured has not changed. If neither fits, say so and refer to the test results.")},
    };
}

bool validMode(const QString &mode)
{
    return mode == QLatin1String("feedback") || mode == QLatin1String("conflicts");
}

QList<Stage> followUpStages(const QString &mode)
{
    const Stage commits{QStringLiteral("Commits"),
                        QStringLiteral("Form the staged changes into commits on top of the pull request's own commits, which must stay as they are: never amend, reorder or squash them. "
                                       "A small change that belongs to one of the pull request's own commits becomes a fixup commit for it (git commit --fixup=<commit>). "
                                       "A more substantial change becomes a new commit of its own, one per logical change, with a short commit message to the point. "
                                       "Every change must be committed.")};
    if (mode == QLatin1String("conflicts")) {
        return {
            {QStringLiteral("Rebase"),
             QStringLiteral("As a senior software engineer, resolve the conflicts. Understand what both sides wanted before you resolve one, and keep both intentions. "
                            "Change nothing that the rebase does not need, and do not address review comments. Build the project and run the tests that cover the conflicting code.")},
            {QStringLiteral("Correctness"),
             QStringLiteral("As a senior engineer who did not do this, check whether the conflicts were resolved correctly: nothing of the pull request and nothing of the target branch "
                            "may be lost or undone, and code that merged without a conflict must still fit together (renamed or changed functions, moved code). "
                            "Report only defects with a concrete trigger and a wrong outcome.")},
            commits,
        };
    }
    QList<Stage> stages{
        {QStringLiteral("Implementation"),
         QStringLiteral("As a senior full-stack web developer, address the open feedback on the pull request yourself: unresolved review threads, reviews that request changes and comments "
                        "that ask for something and are not settled yet. Do exactly what is asked and nothing beyond it, at its cause, and follow the conventions of the repository. "
                        "Add or update tests where it makes sense, build the project and run the relevant tests if the environment allows it.")},
        {QStringLiteral("Correctness"),
         QStringLiteral("As a senior engineer who did not write this, check whether the changes are correct. Read request.md and the diff before anything else. "
                        "Is every open request of the reviewers addressed as they meant it, or declined in replies.md for a good reason? Do callers and edge cases still work? "
                        "Can a failure lose or corrupt data? Did anything change that nobody asked for? "
                        "Report only defects with a concrete trigger and a wrong outcome, and leave style to others.")},
    };
    for (const auto &stage : defaultStages()) {
        if (stage.name == QLatin1String("Security") || stage.name == QLatin1String("Tests")) {
            stages << stage;
        }
    }
    return stages << commits;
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
    QJsonArray reviews;
    for (const auto &r : job.reviews) {
        reviews << QJsonObject{{QStringLiteral("commit"), r.commit}, {QStringLiteral("findings"), QJsonArray::fromStringList(r.findings)}};
    }
    QJsonArray history;
    for (const auto &r : job.history) {
        history << QJsonObject{{QStringLiteral("findings"), toJson(r.findings)}, {QStringLiteral("answer"), r.answer}};
    }
    return {
        {QStringLiteral("host"), job.host},
        // older runners must not take this for a GitHub repository or an issue: they refuse jobs without the owner they know
        {ownerField(job.host, job.mode), job.owner},
        {QStringLiteral("mode"), job.mode},
        {QStringLiteral("baseRef"), job.baseRef},
        {QStringLiteral("headOid"), job.headOid},
        {QStringLiteral("mergeBase"), job.mergeBase},
        {QStringLiteral("target"), job.target},
        {QStringLiteral("rebasing"), job.rebasing},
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
        {QStringLiteral("findings"), toJson(job.findings)},
        {QStringLiteral("pending"), toJson(job.pending)},
        {QStringLiteral("reviews"), reviews},
        {QStringLiteral("history"), history},
        {QStringLiteral("costUsd"), job.costUsd},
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
    job.host = o.value(QLatin1String("host")).toString(Forgejo::github);
    job.mode = str(o, "mode");
    if (!job.mode.isEmpty() && !validMode(job.mode)) {
        return std::nullopt;
    }
    job.owner = o.value(ownerField(job.host, job.mode)).toString();
    job.baseRef = str(o, "baseRef");
    job.headOid = str(o, "headOid");
    job.mergeBase = str(o, "mergeBase");
    job.target = str(o, "target");
    job.rebasing = o.value(QLatin1String("rebasing")).toBool();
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
    // jobs started before findings were collected: plain strings of one stage
    const QString oldFrom = str(o, "findingsFrom");
    for (const auto &v : o.value(QLatin1String("findings")).toArray()) {
        if (v.isString() && !v.toString().trimmed().isEmpty()) {
            job.findings << Finding{oldFrom, v.toString()};
        }
    }
    job.findings << findingsFromJson(o.value(QLatin1String("findings")));
    job.pending = findingsFromJson(o.value(QLatin1String("pending")));
    for (const auto &v : o.value(QLatin1String("reviews")).toArray()) {
        job.reviews << Review{str(v.toObject(), "commit"), strings(v.toObject().value(QLatin1String("findings")))};
    }
    for (const auto &v : o.value(QLatin1String("history")).toArray()) {
        job.history << Round{findingsFromJson(v.toObject().value(QLatin1String("findings"))), str(v.toObject(), "answer")};
    }
    job.costUsd = o.value(QLatin1String("costUsd")).toDouble();
    for (const auto &v : o.value(QLatin1String("answers")).toArray()) {
        job.answers << Answer{str(v.toObject(), "question"), str(v.toObject(), "answer")};
    }
    job.question = str(o, "question");
    job.roundLimit = o.value(QLatin1String("roundLimit")).toBool();
    job.error = str(o, "error");
    job.retryAt = time(o, "retryAt");
    job.createdAt = time(o, "createdAt");
    job.updatedAt = time(o, "updatedAt");
    if (job.host.isEmpty() || Forgejo::normalizeHost(job.host) != job.host || job.owner.isEmpty() || job.repo.isEmpty() || job.number <= 0 || job.stage < 0 || job.stage >= job.stages.size() || job.status.isEmpty()) {
        return std::nullopt;
    }
    return job;
}

QJsonObject summary(const Job &job)
{
    return {
        {QStringLiteral("owner"), ClaudeCore::ownerKey(job.host, job.owner)},
        {QStringLiteral("repo"), job.repo},
        {QStringLiteral("number"), job.number},
        {QStringLiteral("title"), job.title},
        {QStringLiteral("mode"), job.mode},
        {QStringLiteral("target"), job.target},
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
        {QStringLiteral("costUsd"), job.costUsd},
    };
}

bool finished(const Job &job)
{
    return job.status == QLatin1String("done") || job.status == QLatin1String("failed") || job.status == QLatin1String("cancelled");
}

QString seriesStart(const Job &job)
{
    return job.target.isEmpty() ? job.base : job.target;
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

void advance(Job &job, const Outcome &outcome, const QString &commit, const QString &reply)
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
        if (!job.findings.isEmpty() && !job.history.isEmpty()) {
            job.history.last().answer = withoutOutcome(reply);
        }
        job.findings.clear();
        job.pending.clear();
        job.stage = 1;
        return;
    }
    while (job.reviews.size() <= job.stage) {
        job.reviews << Review{};
    }
    job.reviews[job.stage] = Review{commit, outcome.findings};
    for (const auto &f : outcome.findings) {
        job.pending << Finding{job.stages.at(job.stage).name, f};
    }
    if (job.stage < last - 1) {
        ++job.stage;
        return;
    }
    if (job.pending.isEmpty()) {
        job.stage = last;
        return;
    }
    job.findings = job.pending;
    job.pending.clear();
    job.history << Round{job.findings, {}};
    job.stage = 0;
    if (++job.round >= job.maxRounds) {
        job.status = QStringLiteral("waiting-user");
        job.roundLimit = true;
        job.question = QStringLiteral("The reviews still have findings after %1 rounds. Answer to continue for another %1 rounds; the developers get your answer "
                                      "together with the findings. Cancel to stop.")
                           .arg(job.maxRounds);
    }
}

QString passedAt(const Job &job)
{
    const int last = int(job.stages.size()) - 1;
    if (job.stage <= 0 || job.stage >= last || job.stage >= job.reviews.size()) {
        return {};
    }
    const auto &review = job.reviews.at(job.stage);
    return review.findings.isEmpty() ? review.commit : QString();
}

QString withoutOutcome(const QString &text)
{
    const auto at = text.lastIndexOf(QLatin1String("```json"));
    return (at < 0 ? text : text.left(at)).trimmed();
}

QString historyMarkdown(const Job &job)
{
    QString md;
    for (int i = 0; i < job.history.size(); ++i) {
        const auto &round = job.history.at(i);
        md += QStringLiteral("# Round %1: findings of the reviews\n").arg(i + 1);
        QString stage;
        for (const auto &f : round.findings) {
            if (f.stage != stage) {
                stage = f.stage;
                md += QStringLiteral("\n## %1\n\n").arg(stage);
            }
            md += QStringLiteral("- ") + QString(f.text).replace(QLatin1Char('\n'), QStringLiteral("\n  ")) + QLatin1Char('\n');
        }
        if (!round.answer.isEmpty()) {
            md += QStringLiteral("\n## The developers' answer\n\n") + round.answer + QLatin1Char('\n');
        }
        md += QLatin1Char('\n');
    }
    return md;
}

Usage usage(const QByteArray &claudeOutput)
{
    const auto o = QJsonDocument::fromJson(claudeOutput).object();
    const auto u = o.value(QLatin1String("usage")).toObject();
    return {o.value(QLatin1String("total_cost_usd")).toDouble(), number(o, "num_turns"), integer(o, "duration_ms"), integer(u, "input_tokens"),
            integer(u, "output_tokens"), integer(u, "cache_read_input_tokens"), integer(u, "cache_creation_input_tokens")};
}

QString describe(const Usage &u)
{
    return QStringLiteral("%1 USD (API-equivalent), %2 turns, %3 min; tokens: %4 in, %5 out, %6 cache read, %7 cache write")
        .arg(u.costUsd, 0, 'f', 2)
        .arg(u.turns)
        .arg(double(u.durationMs) / 60000.0, 0, 'f', 1)
        .arg(u.inputTokens)
        .arg(u.outputTokens)
        .arg(u.cacheReadTokens)
        .arg(u.cacheWriteTokens);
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

QString ownerDirectory(const QString &host, const QString &owner)
{
    if (host == Forgejo::github) {
        return owner.toLower();
    }
    return (QString(host).replace(QLatin1Char(':'), QLatin1Char('_')) + QLatin1Char('@') + owner).toLower();
}

QString unitName(const Job &job)
{
    // "@" would make it an instance of a template unit; ":" occurs in no part, so it cannot be another job's name
    const bool github = job.host == Forgejo::github;
    const QString owner = ownerDirectory(job.host, job.owner).replace(QLatin1Char('@'), QLatin1Char(':'));
    return QStringLiteral("trackberg-implement-%1%2%3-%4").arg(owner, github ? QStringLiteral("-") : QStringLiteral(":"), job.repo.toLower()).arg(job.number);
}

QString containerLabel(const Job &job)
{
    return QStringLiteral("trackberg.implement=%1/%2#%3").arg(ClaudeCore::ownerKey(job.host, job.owner).toLower(), job.repo.toLower()).arg(job.number);
}

// runs as ExecStop: after claude has exited, before systemd kills the containers' conmon; the working directory is ws/
QString listRunningCommand(const Job &job)
{
    return QStringLiteral("/bin/sh -c 'podman ps --quiet --no-trunc --filter label=%1 > ../running'").arg(containerLabel(job));
}

QStringList containerIds(const QByteArray &list)
{
    static const QRegularExpression id(QStringLiteral("^[0-9a-f]{64}$"));
    return QString::fromLatin1(list).split(QLatin1Char('\n'), Qt::SkipEmptyParts).filter(id);
}

QString outputName(const QString &repo, int number)
{
    return QStringLiteral("%1-%2").arg(repo).arg(number);
}
}
