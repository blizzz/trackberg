// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "forgejoclient.h"
#include "notificationclient.h"

#include <QQmlEngine>
#include <QSet>
#include <QTimer>

class Notifier : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY hasTokenChanged)
    // some service can be asked for notifications
    Q_PROPERTY(bool active READ active NOTIFY hasTokenChanged)
    // Forgejo servers whose token lacks the permission for notifications
    Q_PROPERTY(QStringList deniedHosts READ deniedHosts NOTIFY hasTokenChanged)
    Q_PROPERTY(QString keychainError READ keychainError NOTIFY keychainErrorChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(int total READ total NOTIFY threadsChanged)
    // repo id (as string) -> unread threads
    Q_PROPERTY(QVariantMap repoCounts READ repoCounts NOTIFY threadsChanged)
    // actions queued in this batch, finished ones, and the threads still waiting or running
    Q_PROPERTY(int actionTotal READ actionTotal NOTIFY actionProgressChanged)
    Q_PROPERTY(int actionDone READ actionDone NOTIFY actionProgressChanged)
    Q_PROPERTY(QStringList pendingIds READ pendingIds NOTIFY actionProgressChanged)

public:
    explicit Notifier(QObject *parent = nullptr);

    bool hasToken() const;
    bool active() const;
    QStringList deniedHosts() const;
    QString keychainError() const;
    bool running() const;
    QString status() const;
    QString error() const;
    int total() const;
    QVariantMap repoCounts() const;
    int actionTotal() const;
    int actionDone() const;
    QStringList pendingIds() const;

    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE int count(const QVariantList &repoIds) const;
    Q_INVOKABLE void markDone(const QStringList &threadIds);
    Q_INVOKABLE void mute(const QStringList &threadIds);
    Q_INVOKABLE void unsubscribe(const QStringList &threadIds);
    // Forgejo has no mute, and unsubscribing would need a token that may edit issues
    Q_INVOKABLE bool canMute(const QStringList &threadIds) const;
    Q_INVOKABLE void cancelActions();
    Q_INVOKABLE void reloadCounts();

Q_SIGNALS:
    void hasTokenChanged();
    void keychainErrorChanged();
    void runningChanged();
    void statusChanged();
    void threadsChanged();
    void actionProgressChanged();

private:
    enum class Action { Done, Mute, Unsubscribe };

    QCoro::Task<> poll();
    QCoro::Task<> pollForgejo(QString host);
    void forgejoTokenChanged(const QString &host);
    void pollGithub();
    void refreshForgejo();
    QCoro::Task<QString> runForgejo(QString threadId);
    struct Job {
        Action action;
        QString id;
    };

    void enqueue(Action action, const QStringList &threadIds);
    QCoro::Task<> worker();
    void setStatus(const QString &status, const QString &error = {});
    void setKeychainError(const QString &error);

    NotificationClient m_client;
    ForgejoClient &m_forgejo = *ForgejoClient::shared();
    QTimer m_timer;
    QTimer m_forgejoTimer;
    QSet<QString> m_forgejoPolls;
    QSet<QString> m_denied;
    QMap<QString, QString> m_forgejoErrors;
    bool m_running = false;
    QTimer m_countsTimer;
    QList<Job> m_queue;
    QStringList m_runningIds;
    int m_workers = 0;
    int m_actionTotal = 0;
    int m_actionDone = 0;
    QString m_actionError;
    bool m_actedDuringPoll = false;
    bool m_repollAfterActions = false;
    QString m_status;
    QString m_error;
    QString m_keychainError;
    int m_total = 0;
    QVariantMap m_repoCounts;
};
