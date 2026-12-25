// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudeclient.h"
#include "claudecore.h"
#include "forgejo.h"

#include <KLocalizedString>
#include <QCoroLocalSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QSettings>
#include <QSqlQuery>
#ifndef Q_OS_ANDROID
#include <KNotification>
#include <KWindowSystem>
#include <QGuiApplication>
#include <QWindow>
#endif

#include <chrono>
#include <pwd.h>
#include <unistd.h>

using namespace std::chrono_literals;

namespace
{
const auto group = QStringLiteral("Claude/");

QString currentUser()
{
    const passwd *pw = getpwuid(getuid());
    return pw ? QString::fromLocal8Bit(pw->pw_name) : QString::number(getuid());
}
}

ClaudeClient::ClaudeClient(QObject *parent)
    : QObject(parent)
{
    m_poll.setInterval(1min);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        const bool active = std::any_of(m_implementations.cbegin(), m_implementations.cend(), [](const QVariant &job) {
            const QString status = job.toMap().value(QStringLiteral("status")).toString();
            return status != QLatin1String("done") && status != QLatin1String("failed") && status != QLatin1String("cancelled");
        });
        if (active || !m_refreshed) {
            refreshImplementations();
        }
    });
    m_poll.start();
    QTimer::singleShot(0, this, &ClaudeClient::refreshImplementations);
}

bool ClaudeClient::enabled() const
{
    return QSettings().value(group + QStringLiteral("enabled"), false).toBool();
}

void ClaudeClient::setEnabled(bool enabled)
{
    QSettings().setValue(group + QStringLiteral("enabled"), enabled);
    Q_EMIT settingsChanged();
}

QString ClaudeClient::account() const
{
    return QSettings().value(group + QStringLiteral("account")).toString();
}

void ClaudeClient::setAccount(const QString &account)
{
    QSettings().setValue(group + QStringLiteral("account"), account.trimmed());
    Q_EMIT settingsChanged();
}

QString ClaudeClient::socketName() const
{
    return QSettings().value(group + QStringLiteral("socketName"), QStringLiteral("trackberg-claude")).toString();
}

void ClaudeClient::setSocketName(const QString &name)
{
    QSettings().setValue(group + QStringLiteral("socketName"), name.trimmed());
    Q_EMIT settingsChanged();
}

QString ClaudeClient::defaultPrompt(const QString &kind)
{
    return ClaudeCore::defaultInstructions(kind);
}

QString ClaudeClient::prompt(const QString &kind) const
{
    const QString custom = QSettings().value(group + kind + QStringLiteral("Prompt")).toString();
    return custom.trimmed().isEmpty() ? defaultPrompt(kind) : custom;
}

bool ClaudeClient::customPrompt(const QString &kind) const
{
    return prompt(kind) != defaultPrompt(kind);
}

void ClaudeClient::setPrompt(const QString &kind, const QString &text)
{
    if (kind != QLatin1String("analyze") && kind != QLatin1String("review")) {
        return;
    }
    QSettings().setValue(group + kind + QStringLiteral("Prompt"), text.trimmed() == defaultPrompt(kind).trimmed() ? QString() : text);
    Q_EMIT settingsChanged();
}

QVariantMap ClaudeClient::jobs() const
{
    return m_jobs;
}

bool ClaudeClient::checking() const
{
    return m_checking;
}

QVariantList ClaudeClient::checks() const
{
    return m_checks;
}

QString ClaudeClient::key(const QString &owner, const QString &repo, int number)
{
    return QStringLiteral("%1/%2#%3").arg(owner, repo).arg(number).toLower();
}

QString ClaudeClient::run(const QVariantMap &request)
{
    QString error;
    const auto parsed = ClaudeCore::parse(QJsonDocument(QJsonObject::fromVariantMap(request)).toJson(QJsonDocument::Compact), &error);
    if (!parsed) {
        return error;
    }
    const QString k = key(ClaudeCore::ownerKey(parsed->host, parsed->owner), parsed->repo, parsed->number);
    const QString state = m_jobs.value(k).toMap().value(QStringLiteral("state")).toString();
    if (state == QLatin1String("queued") || state == QLatin1String("running")) {
        return {};
    }
    m_queue << ClaudeCore::toJson(*parsed);
    setJob(k, QStringLiteral("queued"));
    if (!m_working) {
        work();
    }
    return {};
}

QVariantMap ClaudeClient::result(const QString &owner, const QString &repo, int number) const
{
    return ClaudeCore::load(owner, repo, number);
}

void ClaudeClient::setJob(const QString &key, const QString &state, const QString &error)
{
    if (state.isEmpty()) {
        m_jobs.remove(key);
    } else {
        m_jobs.insert(key, QVariantMap{{QStringLiteral("state"), state}, {QStringLiteral("error"), error}});
    }
    Q_EMIT jobsChanged();
}

QCoro::Task<ClaudeClient::Reply> ClaudeClient::send(QJsonObject request)
{
    const auto expected = ClaudeCore::resolveUid(account());
    if (!expected) {
        co_return Reply{{}, i18n("Unknown Claude account \"%1\"", account()), 1};
    }
    QLocalSocket socket;
    socket.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
    if (!co_await qCoro(socket).connectToServer(socketName(), QIODevice::ReadWrite, 5s)) {
        co_return Reply{{}, i18n("Nothing listens on @%1: %2", socketName(), socket.errorString()), 1};
    }
    // anyone can create an abstract socket: talk only to the configured account
    const auto owner = ClaudeCore::peerUid(int(socket.socketDescriptor()));
    if (owner != expected) {
        co_return Reply{{}, i18n("@%1 belongs to uid %2, not to %3. Nothing was sent.", socketName(), owner ? QString::number(*owner) : QStringLiteral("?"), account()), 2};
    }
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    if (socket.state() != QLocalSocket::UnconnectedState) {
        co_await qCoro(socket).waitForDisconnected(35min);
    }
    const QByteArray data = socket.readAll();
    if (data.size() > ClaudeCore::maxResponseSize) {
        co_return Reply{{}, i18n("The answer is too large"), 0};
    }
    const auto reply = QJsonDocument::fromJson(data).object();
    if (reply.isEmpty()) {
        co_return Reply{{}, i18n("No answer from the service; see journalctl --user -u 'trackberg-claude@*' on the Claude account"), 0};
    }
    if (!reply.value(QStringLiteral("ok")).toBool()) {
        co_return Reply{reply, reply.value(QStringLiteral("error")).toString(), reply.value(QStringLiteral("refused")).toBool() ? 3 : 0};
    }
    co_return Reply{reply, {}, 0};
}

QCoro::Task<QString> ClaudeClient::hostError(QJsonObject request)
{
    const QString host = request.value(QStringLiteral("host")).toString();
    if (host.isEmpty()) {
        co_return QString();
    }
    const QString kind = request.value(QStringLiteral("kind")).toString();
    const bool analysis = kind == QLatin1String("analyze") || kind == QLatin1String("review");
    const auto status = co_await send({{QStringLiteral("kind"), QStringLiteral("status")}});
    // the first release does not even know "status"
    const bool unknownKind = status.failedStep == 0 && status.data.value(QStringLiteral("error")).toString() == QLatin1String("unknown kind");
    if (!status.error.isEmpty() && !unknownKind) {
        co_return status.error;
    }
    if (!status.data.value(QStringLiteral("hosts")).isArray()) {
        co_return i18n("The Claude account runs an older trackberg-claude that only knows GitHub. Update it there.");
    }
    if (request.value(QStringLiteral("isPrivate")).toBool() && !status.data.value(QStringLiteral("privateHosts")).toBool()) {
        co_return i18n("The Claude account runs an older trackberg-claude that knows private repositories only on GitHub. Update it there.");
    }
    if (!analysis && !status.data.value(QStringLiteral("implementHosts")).toBool()) {
        co_return i18n("The Claude account runs an older trackberg-claude that implements only GitHub issues. Update it there.");
    }
    // the others concern a job that exists; cancelling must always work
    if ((analysis || kind == QLatin1String("implement") || kind == QLatin1String("followup")) && !status.data.value(QStringLiteral("hosts")).toArray().contains(host)) {
        co_return i18n("The Claude account does not allow %1 yet. Add it to AllowedHosts in ~/.config/trackberg-claude.conf of %2.", host, account());
    }
    co_return QString();
}

QCoro::Task<> ClaudeClient::work()
{
    m_working = true;
    while (!m_queue.isEmpty()) {
        const auto request = m_queue.takeFirst();
        const QString host = request.value(QStringLiteral("host")).toString();
        const QString owner = ClaudeCore::ownerKey(host, request.value(QStringLiteral("owner")).toString());
        const QString repo = request.value(QStringLiteral("repo")).toString();
        const int number = request.value(QStringLiteral("number")).toInt();
        const QString k = key(owner, repo, number);
        setJob(k, QStringLiteral("running"));
        // an older service would ignore the host and take the repository of the same name on GitHub
        if (const QString error = co_await hostError(request); !error.isEmpty()) {
            setJob(k, QStringLiteral("error"), error);
            continue;
        }
        const auto reply = co_await send(request);
        if (!reply.error.isEmpty()) {
            setJob(k, QStringLiteral("error"), reply.error);
            continue;
        }
        const QString question = request.value(QStringLiteral("question")).toString();
        const QString headOid = reply.data.value(QStringLiteral("headOid")).toString();
        const QString text = reply.data.value(QStringLiteral("text")).toString();
        const QStringList warnings = reply.data.value(QStringLiteral("warnings")).toVariant().toStringList();
        const QString kind = request.value(QStringLiteral("kind")).toString();
        const QString sent = request.value(QStringLiteral("instructions")).toString();
        if (question.isEmpty() && !sent.isEmpty() && !reply.data.contains(QStringLiteral("instructions"))) {
            setJob(k, QStringLiteral("error"), i18n("The Claude account runs an older trackberg-claude that ignores custom prompts. Update it there."));
            continue;
        }
        bool stored = false;
        if (question.isEmpty()) {
            stored = ClaudeCore::store(owner, repo, number, kind, headOid, text, warnings, reply.data.value(QStringLiteral("instructions")).toString(),
                                       !sent.isEmpty() && sent.trimmed() != ClaudeCore::defaultInstructions(kind).trimmed());
        } else if (reply.data.value(QStringLiteral("followUp")).toBool()) {
            stored = ClaudeCore::storeFollowUp(owner, repo, number, headOid, question, text, warnings);
        } else {
            // an older service ignores the question and reviews again
            setJob(k, QStringLiteral("error"), i18n("The Claude account runs an older trackberg-claude that cannot answer questions. Update it there."));
            continue;
        }
        if (!stored) {
            setJob(k, QStringLiteral("error"), i18n("Claude answered, but storing the result failed. See the log for details."));
            continue;
        }
        setJob(k, {});
        Q_EMIT finished(owner, repo, number);
    }
    m_working = false;
}

void ClaudeClient::check()
{
    if (!m_checking) {
        doCheck();
    }
}

QCoro::Task<> ClaudeClient::doCheck()
{
    m_checking = true;
    m_checks.clear();
    Q_EMIT checksChanged();
    const auto add = [this](const QString &title, bool ok, const QString &detail) {
        m_checks << QVariantMap{{QStringLiteral("title"), title}, {QStringLiteral("ok"), ok}, {QStringLiteral("detail"), detail}};
    };
    const auto uid = ClaudeCore::resolveUid(account());
    add(i18n("Claude account"), uid.has_value(),
        uid ? i18n("%1 (uid %2)", account(), QString::number(*uid)) : i18n("Enter the user name or uid of the account that runs Claude Code."));
    if (uid) {
        const auto reply = co_await send({{QStringLiteral("kind"), QStringLiteral("check")}});
        const int failed = reply.failedStep;
        add(i18n("Service socket"), failed != 1,
            failed == 1 ? i18n("%1\nOn the account %2: install trackberg-claude, then run \"systemctl --user enable --now trackberg-claude.socket\". "
                               "If that account does not stay logged in, root has to run \"loginctl enable-linger %2\" once.",
                               reply.error, account())
                        : QStringLiteral("@%1").arg(socketName()));
        if (failed != 1) {
            add(i18n("Socket owner"), failed != 2, failed == 2 ? reply.error : i18n("Runs as %1", account()));
        }
        if (failed == 0 || failed == 3) {
            add(i18n("Access"), failed != 3,
                failed == 3 ? i18n("%1\nAdd %2 to AllowedUsers in ~/.config/trackberg-claude.conf of %3.", reply.error, currentUser(), account())
                            : i18n("%1 is allowed", currentUser()));
        }
        if (failed == 0 && !reply.error.isEmpty()) {
            add(i18n("Service"), false, reply.error);
        }
        for (const auto &v : reply.data.value(QStringLiteral("checks")).toArray()) {
            const auto c = v.toObject();
            add(c.value(QStringLiteral("title")).toString(), c.value(QStringLiteral("ok")).toBool(), c.value(QStringLiteral("detail")).toString());
        }
    }
    m_checking = false;
    Q_EMIT checksChanged();
}

QVariantMap ClaudeClient::implementations() const
{
    return m_implementations;
}

bool ClaudeClient::fullAccess() const
{
    return m_fullAccess;
}

QVariantList ClaudeClient::defaultImplementStages()
{
    return Implement::toJson(Implement::defaultStages()).toVariantList();
}

QVariantList ClaudeClient::implementStages() const
{
    QString error;
    const auto stages = Implement::stagesFromJson(QJsonDocument::fromJson(QSettings().value(group + QStringLiteral("implementStages")).toByteArray()).array(), &error);
    return stages ? Implement::toJson(*stages).toVariantList() : defaultImplementStages();
}

void ClaudeClient::setImplementStages(const QVariantList &stages)
{
    const auto json = QJsonArray::fromVariantList(stages);
    QString error;
    const auto parsed = Implement::stagesFromJson(json, &error);
    if (!parsed) {
        return;
    }
    QSettings().setValue(group + QStringLiteral("implementStages"), *parsed == Implement::defaultStages() ? QByteArray() : QJsonDocument(json).toJson(QJsonDocument::Compact));
    Q_EMIT settingsChanged();
}

int ClaudeClient::implementMaxRounds() const
{
    return std::clamp(QSettings().value(group + QStringLiteral("implementMaxRounds"), Implement::defaultMaxRounds).toInt(), 1, Implement::maxMaxRounds);
}

void ClaudeClient::setImplementMaxRounds(int rounds)
{
    QSettings().setValue(group + QStringLiteral("implementMaxRounds"), std::clamp(rounds, 1, Implement::maxMaxRounds));
    Q_EMIT settingsChanged();
}

int ClaudeClient::repoId(const QString &owner, const QString &repo)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT id FROM repos WHERE host = ? AND owner = ? COLLATE NOCASE AND name = ? COLLATE NOCASE"));
    q.addBindValue(owner.contains(QLatin1Char('/')) ? owner.section(QLatin1Char('/'), 0, 0) : Forgejo::github);
    q.addBindValue(owner.section(QLatin1Char('/'), -1));
    q.addBindValue(repo);
    return q.exec() && q.next() ? q.value(0).toInt() : -1;
}

QString ClaudeClient::implement(QVariantMap request)
{
    request.insert(QStringLiteral("kind"), QStringLiteral("implement"));
    request.insert(QStringLiteral("stages"), implementStages());
    return startJob(request);
}

QString ClaudeClient::followUp(QVariantMap request)
{
    request.insert(QStringLiteral("kind"), QStringLiteral("followup"));
    return startJob(request);
}

QString ClaudeClient::startJob(QVariantMap request)
{
    request.insert(QStringLiteral("maxRounds"), implementMaxRounds());
    QString error;
    const auto parsed = ClaudeCore::parse(QJsonDocument(QJsonObject::fromVariantMap(request)).toJson(QJsonDocument::Compact), &error);
    if (!parsed) {
        return error;
    }
    command(ClaudeCore::toJson(*parsed));
    return {};
}

void ClaudeClient::answerImplementation(const QString &host, const QString &owner, const QString &repo, int number, const QString &answer)
{
    command({{QStringLiteral("kind"), QStringLiteral("answer")},
             {QStringLiteral("host"), host},
             {QStringLiteral("owner"), owner},
             {QStringLiteral("repo"), repo},
             {QStringLiteral("number"), number},
             {QStringLiteral("answer"), answer}});
}

void ClaudeClient::cancelImplementation(const QString &host, const QString &owner, const QString &repo, int number)
{
    command({{QStringLiteral("kind"), QStringLiteral("cancel")}, {QStringLiteral("host"), host}, {QStringLiteral("owner"), owner}, {QStringLiteral("repo"), repo}, {QStringLiteral("number"), number}});
}

void ClaudeClient::resumeImplementation(const QString &host, const QString &owner, const QString &repo, int number)
{
    command({{QStringLiteral("kind"), QStringLiteral("resume")}, {QStringLiteral("host"), host}, {QStringLiteral("owner"), owner}, {QStringLiteral("repo"), repo}, {QStringLiteral("number"), number}});
}

QCoro::Task<> ClaudeClient::command(QJsonObject request)
{
    if (request.value(QStringLiteral("host")).toString() == Forgejo::github) {
        request.remove(QStringLiteral("host"));
    }
    const QString k = key(ClaudeCore::ownerKey(request.value(QStringLiteral("host")).toString(), request.value(QStringLiteral("owner")).toString()), request.value(QStringLiteral("repo")).toString(), request.value(QStringLiteral("number")).toInt());
    // as in work()
    if (const QString error = co_await hostError(request); !error.isEmpty()) {
        Q_EMIT implementationError(k, error);
        co_return;
    }
    const auto reply = co_await send(request);
    if (!reply.error.isEmpty()) {
        const bool outdated = request.value(QStringLiteral("kind")).toString() == QLatin1String("followup") && reply.error == QLatin1String("unknown kind");
        Q_EMIT implementationError(k, outdated ? i18n("The Claude account runs an older trackberg-claude that cannot follow up on pull requests. Update it there.") : reply.error);
        co_return;
    }
    const auto job = reply.data.value(QStringLiteral("job")).toObject().toVariantMap();
    if (job.isEmpty()) {
        Q_EMIT implementationError(k, i18n("The Claude account runs an older trackberg-claude that cannot implement. Update it there."));
        co_return;
    }
    m_implementations.insert(k, job);
    Q_EMIT implementationsChanged();
}

void ClaudeClient::refreshImplementations()
{
    if (enabled() && !account().isEmpty() && !m_refreshing) {
        doRefresh();
    }
}

QCoro::Task<> ClaudeClient::doRefresh()
{
    m_refreshing = true;
    const auto reply = co_await send({{QStringLiteral("kind"), QStringLiteral("status")}});
    m_refreshing = false;
    // an older service, or none: nothing to show
    if (!reply.error.isEmpty()) {
        co_return;
    }
    QVariantMap jobs;
    for (const auto &v : reply.data.value(QStringLiteral("jobs")).toArray()) {
        const auto job = v.toObject().toVariantMap();
        const QString k = key(job.value(QStringLiteral("owner")).toString(), job.value(QStringLiteral("repo")).toString(), job.value(QStringLiteral("number")).toInt());
        const auto before = m_implementations.value(k).toMap();
        const QString status = job.value(QStringLiteral("status")).toString();
        const bool changed = before.value(QStringLiteral("status")).toString() != status || before.value(QStringLiteral("question")) != job.value(QStringLiteral("question"));
        if (changed && (status == QLatin1String("waiting-user") || (m_refreshed && (status == QLatin1String("done") || status == QLatin1String("failed"))))) {
            notify(job);
        }
        jobs.insert(k, job);
    }
    m_implementations = jobs;
    m_fullAccess = reply.data.value(QStringLiteral("fullAccess")).toBool();
    m_refreshed = true;
    Q_EMIT implementationsChanged();
}

void ClaudeClient::notify(const QVariantMap &job)
{
#ifndef Q_OS_ANDROID
    const QString owner = job.value(QStringLiteral("owner")).toString();
    const QString repo = job.value(QStringLiteral("repo")).toString();
    const int number = job.value(QStringLiteral("number")).toInt();
    const QString item = QStringLiteral("%1/%2#%3").arg(owner, repo).arg(number);
    const QString status = job.value(QStringLiteral("status")).toString();
    const bool followUp = !job.value(QStringLiteral("mode")).toString().isEmpty();
    auto *n = new KNotification(QStringLiteral("implement"));
    n->setTitle(status == QLatin1String("waiting-user") ? i18n("Claude has a question about %1", item)
                    : status == QLatin1String("done")   ? (followUp ? i18n("Follow-up on %1 is done", item) : i18n("Implementation of %1 is done", item))
                    : followUp                           ? i18n("Follow-up on %1 failed", item)
                                                         : i18n("Implementation of %1 failed", item));
    n->setText(status == QLatin1String("waiting-user") ? job.value(QStringLiteral("question")).toString().toHtmlEscaped()
                   : status == QLatin1String("done")   ? i18n("The results and the log are in %1", job.value(QStringLiteral("outputDir")).toString())
                                                       : job.value(QStringLiteral("error")).toString().toHtmlEscaped());
    auto *open = n->addDefaultAction(i18n("Open"));
    connect(open, &KNotificationAction::activated, this, [this, n, owner, repo, number] {
        KWindowSystem::setCurrentXdgActivationToken(n->xdgActivationToken());
        for (QWindow *window : QGuiApplication::topLevelWindows()) {
            if (window->property("primary").toBool()) {
                window->show();
                KWindowSystem::activateWindow(window);
            }
        }
        Q_EMIT openRequested(owner, repo, number);
    });
    n->sendEvent();
#else
    Q_UNUSED(job)
#endif
}
