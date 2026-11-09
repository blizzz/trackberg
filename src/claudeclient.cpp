// SPDX-License-Identifier: GPL-3.0-or-later
#include "claudeclient.h"
#include "claudecore.h"

#include <KLocalizedString>
#include <QCoroLocalSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QSettings>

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
    const QString k = key(parsed->owner, parsed->repo, parsed->number);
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

QCoro::Task<> ClaudeClient::work()
{
    m_working = true;
    while (!m_queue.isEmpty()) {
        const auto request = m_queue.takeFirst();
        const QString owner = request.value(QStringLiteral("owner")).toString();
        const QString repo = request.value(QStringLiteral("repo")).toString();
        const int number = request.value(QStringLiteral("number")).toInt();
        const QString k = key(owner, repo, number);
        setJob(k, QStringLiteral("running"));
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
