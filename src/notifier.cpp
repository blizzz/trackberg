// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"
#include "inbox.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QTime>
#include <qt6keychain/keychain.h>

namespace
{
const auto keychainService = QStringLiteral("trackberg");
const auto keychainKey = QStringLiteral("notifications-token");
constexpr int pollSeconds = 15 * 60;
const auto api = QStringLiteral("https://api.github.com/notifications");
}

Notifier::Notifier(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(pollSeconds * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Notifier::refresh);
    reloadCounts();

    auto *job = new QKeychain::ReadPasswordJob(keychainService, this);
    job->setKey(keychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            m_client.setToken(job->textData());
            Q_EMIT hasTokenChanged();
            refresh();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setStatus({}, i18n("Cannot read the notifications token from the keychain: %1", job->errorString()));
        }
    });
    job->start();
}

bool Notifier::hasToken() const
{
    return m_client.hasToken();
}

bool Notifier::running() const
{
    return m_running;
}

QString Notifier::status() const
{
    return m_status;
}

QString Notifier::error() const
{
    return m_error;
}

int Notifier::total() const
{
    return m_total;
}

QVariantMap Notifier::repoCounts() const
{
    return m_repoCounts;
}

int Notifier::count(const QVariantList &repoIds) const
{
    int sum = 0;
    for (const auto &id : repoIds) {
        sum += m_repoCounts.value(id.toString()).toInt();
    }
    return sum;
}

void Notifier::setStatus(const QString &status, const QString &error)
{
    m_status = status;
    m_error = error;
    Q_EMIT statusChanged();
}

void Notifier::reloadCounts()
{
    const auto threads = Inbox::load(QSqlDatabase::database());
    m_total = threads.size();
    m_repoCounts.clear();
    for (const auto &t : threads) {
        if (t.repoId > 0) {
            const auto key = QString::number(t.repoId);
            m_repoCounts.insert(key, m_repoCounts.value(key).toInt() + 1);
        }
    }
    Q_EMIT threadsChanged();
}

void Notifier::setToken(const QString &token)
{
    m_client.setToken(token);
    Q_EMIT hasTokenChanged();

    auto *job = new QKeychain::WritePasswordJob(keychainService, this);
    job->setKey(keychainKey);
    job->setTextData(token.trimmed());
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() != QKeychain::NoError) {
            setStatus({}, i18n("Cannot store the notifications token in the keychain: %1", job->errorString()));
        }
    });
    job->start();
    refresh();
}

void Notifier::refresh()
{
    if (m_running || !hasToken()) {
        return;
    }
    poll();
}

QCoro::Task<> Notifier::poll()
{
    m_running = true;
    m_actedDuringPoll = false;
    Q_EMIT runningChanged();
    const int pendingAtStart = m_pending;
    QList<Inbox::Thread> threads;
    QUrl url(api + QStringLiteral("?per_page=50"));
    QString error;
    int pollInterval = 0;
    while (url.isValid() && !url.isEmpty()) {
        const auto reply = co_await m_client.request("GET", url);
        if (!reply.error.isEmpty() || !reply.json.isArray()) {
            error = reply.error.isEmpty() ? i18n("Unexpected answer from GitHub") : reply.error;
            break;
        }
        pollInterval = std::max(pollInterval, reply.pollInterval);
        for (const auto &v : reply.json.array()) {
            threads << Inbox::fromJson(v.toObject());
        }
        url = reply.next;
    }
    m_timer.start(std::max(pollSeconds, pollInterval) * 1000);
    m_running = false;
    Q_EMIT runningChanged();

    const auto time = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
    if (!error.isEmpty()) {
        setStatus(i18n("Notifications not updated at %1", time), error);
        co_return;
    }
    // an action ran meanwhile: this list may still contain threads it removed
    if (m_pending > 0) {
        m_repollAfterActions = true;
        co_return;
    }
    if (pendingAtStart > 0 || m_actedDuringPoll) {
        m_actedDuringPoll = false;
        refresh();
        co_return;
    }
    if (!Inbox::replaceAll(QSqlDatabase::database(), threads)) {
        setStatus({}, i18n("Cannot store notifications"));
        co_return;
    }
    reloadCounts();
    setStatus(i18n("Notifications updated at %1", time));
}

void Notifier::markRead(const QStringList &threadIds)
{
    act(Action::Read, threadIds);
}

void Notifier::markDone(const QStringList &threadIds)
{
    act(Action::Done, threadIds);
}

void Notifier::mute(const QStringList &threadIds)
{
    act(Action::Mute, threadIds);
}

void Notifier::unsubscribe(const QStringList &threadIds)
{
    act(Action::Unsubscribe, threadIds);
}

QCoro::Task<> Notifier::act(Action action, QStringList threadIds)
{
    ++m_pending;
    QString error;
    for (const auto &id : std::as_const(threadIds)) {
        const QUrl thread(api + QStringLiteral("/threads/") + id);
        const QUrl subscription(thread.toString() + QStringLiteral("/subscription"));
        NotificationClient::Reply reply;
        if (action == Action::Mute) {
            reply = co_await m_client.request("PUT", subscription, QJsonDocument(QJsonObject{{QStringLiteral("ignored"), true}}));
        } else if (action == Action::Unsubscribe) {
            reply = co_await m_client.request("DELETE", subscription);
        }
        if (reply.error.isEmpty()) {
            reply = co_await m_client.request(action == Action::Read ? "PATCH" : "DELETE", thread);
        }
        if (!reply.error.isEmpty()) {
            error = reply.error;
            continue;
        }
        Inbox::remove(QSqlDatabase::database(), id);
    }
    --m_pending;
    m_actedDuringPoll = m_running;
    reloadCounts();
    if (m_pending == 0 && m_repollAfterActions) {
        m_repollAfterActions = false;
        refresh();
    }
    if (!error.isEmpty()) {
        setStatus(m_status, error);
    }
}
