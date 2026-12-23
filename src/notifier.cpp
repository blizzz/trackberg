// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"
#include "forgejo.h"
#include "inbox.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTime>
#include <qt6keychain/keychain.h>

namespace
{
const auto keychainService = QStringLiteral("trackberg");
const auto keychainKey = QStringLiteral("notifications-token");
constexpr int pollSeconds = 15 * 60;
// GitHub allows about 180 changes per minute; more workers would only run into its secondary rate limit
constexpr int actionWorkers = 2;
constexpr int maxForgejoPages = 200;
constexpr int forgejoPageSize = 50;
const auto api = QStringLiteral("https://api.github.com/notifications");
}

Notifier::Notifier(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(pollSeconds * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Notifier::pollGithub);
    m_countsTimer.setSingleShot(true);
    m_countsTimer.setInterval(300);
    connect(&m_countsTimer, &QTimer::timeout, this, &Notifier::reloadCounts);
    reloadCounts();

    connect(&m_forgejo, &ForgejoClient::tokenChanged, this, &Notifier::forgejoTokenChanged);
    m_forgejoTimer.setInterval(pollSeconds * 1000);
    connect(&m_forgejoTimer, &QTimer::timeout, this, &Notifier::refreshForgejo);
    m_forgejoTimer.start();
    refreshForgejo();

    auto *job = new QKeychain::ReadPasswordJob(keychainService, this);
    job->setKey(keychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            m_client.setToken(job->textData());
            Q_EMIT hasTokenChanged();
            pollGithub();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setKeychainError(i18n("Cannot read the notifications token from the keychain: %1", job->errorString()));
            setStatus({}, m_keychainError);
        }
    });
    job->start();
}

QString Notifier::keychainError() const
{
    return m_keychainError;
}

void Notifier::setKeychainError(const QString &error)
{
    if (m_keychainError != error) {
        m_keychainError = error;
        Q_EMIT keychainErrorChanged();
    }
}

bool Notifier::hasToken() const
{
    return m_client.hasToken();
}

bool Notifier::active() const
{
    const auto hosts = m_forgejo.hosts();
    return hasToken() || std::any_of(hosts.cbegin(), hosts.cend(), [this](const QString &host) {
        return !m_denied.contains(host);
    });
}

QStringList Notifier::deniedHosts() const
{
    return m_denied.values();
}

bool Notifier::running() const
{
    return m_running || !m_forgejoPolls.isEmpty();
}

QString Notifier::status() const
{
    return m_status;
}

QString Notifier::error() const
{
    return (QStringList{m_error} + m_forgejoErrors.values()).filter(QRegularExpression(QStringLiteral("."))).join(QLatin1Char('\n'));
}

int Notifier::total() const
{
    return m_total;
}

QVariantMap Notifier::repoCounts() const
{
    return m_repoCounts;
}

int Notifier::actionTotal() const
{
    return m_actionTotal;
}

int Notifier::actionDone() const
{
    return m_actionDone;
}

QStringList Notifier::pendingIds() const
{
    QStringList ids = m_runningIds;
    for (const auto &job : m_queue) {
        ids << job.id;
    }
    return ids;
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
    m_total = 0;
    m_repoCounts.clear();
    for (const auto &t : threads) {
        if (!t.unread) {
            continue;
        }
        ++m_total;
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
            setKeychainError(i18n("Cannot store the notifications token in the keychain: %1", job->errorString()));
            setStatus({}, m_keychainError);
        } else {
            setKeychainError({});
        }
    });
    job->start();
    pollGithub();
}

void Notifier::refreshForgejo()
{
    for (const auto &host : m_forgejo.hosts()) {
        if (!m_forgejoPolls.contains(host)) {
            pollForgejo(host);
        }
    }
}

void Notifier::forgejoTokenChanged(const QString &host)
{
    m_denied.remove(host);
    m_forgejoErrors.remove(host);
    Q_EMIT hasTokenChanged();
    Q_EMIT statusChanged();
    if (!m_forgejo.hasToken(host)) {
        Inbox::removeHost(QSqlDatabase::database(), host);
        reloadCounts();
    } else if (!m_forgejoPolls.contains(host)) {
        pollForgejo(host);
    }
}

QCoro::Task<> Notifier::pollForgejo(QString host)
{
    m_forgejoPolls << host;
    Q_EMIT runningChanged();
    const QString token = m_forgejo.token(host);
    QList<Inbox::Thread> threads;
    QString error;
    bool denied = false;
    int received = 0;
    for (int page = 1;; ++page) {
        const auto reply = co_await m_forgejo.get(host, {QStringLiteral("notifications")},
                                                  {{QStringLiteral("limit"), QString::number(forgejoPageSize)}, {QStringLiteral("page"), QString::number(page)}});
        denied = reply.status == 403;
        error = reply.error;
        if (!error.isEmpty()) {
            break;
        }
        const auto list = reply.data.toArray();
        if (!reply.data.isArray() || list.size() > forgejoPageSize) {
            error = i18n("Unexpected answer from %1", host);
            break;
        }
        for (const auto &v : list) {
            if (const auto thread = Inbox::fromForgejo(host, v.toObject())) {
                threads << *thread;
            }
        }
        received += list.size();
        if (list.isEmpty() || (reply.total > 0 && received >= reply.total)) {
            break;
        }
        // an incomplete list must not be stored, the rest would count as read
        if (page >= maxForgejoPages) {
            error = i18n("%1 has too many unread notifications", host);
            break;
        }
    }
    m_forgejoPolls.remove(host);
    Q_EMIT runningChanged();

    // removed or replaced meanwhile, or the server moved to another address
    if (m_forgejo.token(host) != token) {
        if (m_forgejo.hasToken(host)) {
            pollForgejo(host);
        }
        co_return;
    }
    if (denied) {
        m_denied << host;
    } else {
        m_denied.remove(host);
    }
    Q_EMIT hasTokenChanged();
    if (error.isEmpty() && !Inbox::storeUnread(QSqlDatabase::database(), host, threads)) {
        error = i18n("Cannot store notifications");
    }
    if (error.isEmpty() || denied) {
        m_forgejoErrors.remove(host);
    } else {
        m_forgejoErrors.insert(host, error);
    }
    if (error.isEmpty()) {
        reloadCounts();
    }
    if (error.isEmpty() && !hasToken()) {
        setStatus(i18n("Notifications updated at %1", QLocale().toString(QTime::currentTime(), QLocale::ShortFormat)), m_keychainError);
    } else {
        Q_EMIT statusChanged();
    }
}

void Notifier::refresh()
{
    refreshForgejo();
    pollGithub();
}

void Notifier::pollGithub()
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
    const int workersAtStart = m_workers;
    QList<Inbox::Thread> threads;
    QUrl url(api + QStringLiteral("?all=true&per_page=50"));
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
    if (m_workers > 0) {
        m_repollAfterActions = true;
        co_return;
    }
    if (workersAtStart > 0 || m_actedDuringPoll) {
        m_actedDuringPoll = false;
        pollGithub();
        co_return;
    }
    if (!Inbox::replaceAll(QSqlDatabase::database(), threads)) {
        setStatus({}, i18n("Cannot store notifications"));
        co_return;
    }
    // GitHub cannot tell read from done: older read threads count as done once, newer ones show up
    QSettings settings;
    if (!settings.value(QStringLiteral("Notifications/readBaseline")).toBool()) {
        const qint64 cutoff = QDateTime::currentSecsSinceEpoch() - 7 * 24 * 3600;
        QStringList old;
        for (const auto &t : std::as_const(threads)) {
            if (!t.unread && t.updated < cutoff) {
                old << t.id;
            }
        }
        if (Inbox::markDone(QSqlDatabase::database(), old)) {
            settings.setValue(QStringLiteral("Notifications/readBaseline"), true);
        }
    }
    reloadCounts();
    setStatus(i18n("Notifications updated at %1", time));
}

void Notifier::markDone(const QStringList &threadIds)
{
    enqueue(Action::Done, threadIds);
}

void Notifier::mute(const QStringList &threadIds)
{
    enqueue(Action::Mute, threadIds);
}

void Notifier::unsubscribe(const QStringList &threadIds)
{
    enqueue(Action::Unsubscribe, threadIds);
}

bool Notifier::canMute(const QStringList &threadIds) const
{
    return std::all_of(threadIds.cbegin(), threadIds.cend(), [](const QString &id) {
        return Inbox::threadHost(id) == Forgejo::github;
    });
}

void Notifier::cancelActions()
{
    m_actionTotal -= m_queue.size();
    m_queue.clear();
    Q_EMIT actionProgressChanged();
}

void Notifier::enqueue(Action action, const QStringList &threadIds)
{
    const auto pending = pendingIds();
    for (const auto &id : threadIds) {
        if (!pending.contains(id) && (action == Action::Done || canMute({id}))) {
            m_queue << Job{action, id};
            ++m_actionTotal;
        }
    }
    Q_EMIT actionProgressChanged();
    for (int i = m_workers; i < actionWorkers && !m_queue.isEmpty(); ++i) {
        ++m_workers;
        worker();
    }
}

QCoro::Task<QString> Notifier::runForgejo(QString threadId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT 1 FROM notifications WHERE thread_id = ? AND NOT unread"));
    q.addBindValue(threadId);
    if (q.exec() && q.next()) {
        co_return QString();
    }
    q.finish();
    const QString host = Inbox::threadHost(threadId);
    const auto reply = co_await m_forgejo.markRead(host, Inbox::threadNumber(threadId));
    if (!reply.error.isEmpty() && (reply.status == 0 || reply.status == 429 || reply.status >= 500)) {
        // the further ones would fail the same way
        m_actionDone += m_queue.removeIf([&host](const Job &job) {
            return Inbox::threadHost(job.id) == host;
        });
    }
    if (reply.status == 403) {
        co_return i18n("The token of %1 may not change notifications, it needs write permission for them", host);
    }
    // gone on the server, nothing left to mark
    co_return reply.status == 404 ? QString() : reply.error;
}

QCoro::Task<> Notifier::worker()
{
    for (;;) {
        // one at a time per Forgejo server, so a slow one leaves a worker for GitHub
        const auto next = std::find_if(m_queue.cbegin(), m_queue.cend(), [this](const Job &job) {
            const QString host = Inbox::threadHost(job.id);
            return host == Forgejo::github || std::none_of(m_runningIds.cbegin(), m_runningIds.cend(), [&host](const QString &id) {
                return Inbox::threadHost(id) == host;
            });
        });
        if (next == m_queue.cend()) {
            break;
        }
        const Job job = m_queue.takeAt(next - m_queue.cbegin());
        m_runningIds << job.id;
        Q_EMIT actionProgressChanged();

        const bool github = Inbox::threadHost(job.id) == Forgejo::github;
        const QUrl thread(api + QStringLiteral("/threads/") + job.id);
        const QUrl subscription(thread.toString() + QStringLiteral("/subscription"));
        NotificationClient::Reply reply;
        if (!github) {
            reply.error = co_await runForgejo(job.id);
        } else if (job.action == Action::Mute) {
            reply = co_await m_client.request("PUT", subscription, QJsonDocument(QJsonObject{{QStringLiteral("ignored"), true}}));
        } else if (job.action == Action::Unsubscribe) {
            reply = co_await m_client.request("DELETE", subscription);
        }
        if (github && reply.error.isEmpty()) {
            reply = co_await m_client.request("DELETE", thread);
        }
        if (reply.error.isEmpty()) {
            Inbox::markDone(QSqlDatabase::database(), {job.id});
            m_actedDuringPoll = m_running && (m_actedDuringPoll || github);
            if (!m_countsTimer.isActive()) {
                m_countsTimer.start();
            }
        } else {
            m_actionError = reply.error;
        }
        m_runningIds.removeOne(job.id);
        ++m_actionDone;
        Q_EMIT actionProgressChanged();
    }

    if (--m_workers > 0) {
        co_return;
    }
    m_countsTimer.stop();
    reloadCounts();
    m_actionTotal = 0;
    m_actionDone = 0;
    Q_EMIT actionProgressChanged();
    if (!m_actionError.isEmpty()) {
        setStatus(m_status, m_actionError);
        m_actionError.clear();
    }
    if (m_repollAfterActions) {
        m_repollAfterActions = false;
        pollGithub();
    }
}
