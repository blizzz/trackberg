// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "notificationclient.h"

#include <QQmlEngine>
#include <QTimer>

class Notifier : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY hasTokenChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(int total READ total NOTIFY threadsChanged)
    // repo id (as string) -> unread threads
    Q_PROPERTY(QVariantMap repoCounts READ repoCounts NOTIFY threadsChanged)

public:
    explicit Notifier(QObject *parent = nullptr);

    bool hasToken() const;
    bool running() const;
    QString status() const;
    QString error() const;
    int total() const;
    QVariantMap repoCounts() const;

    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE int count(const QVariantList &repoIds) const;
    Q_INVOKABLE void markRead(const QStringList &threadIds);
    Q_INVOKABLE void markDone(const QStringList &threadIds);
    Q_INVOKABLE void mute(const QStringList &threadIds);
    Q_INVOKABLE void unsubscribe(const QStringList &threadIds);

Q_SIGNALS:
    void hasTokenChanged();
    void runningChanged();
    void statusChanged();
    void threadsChanged();

private:
    enum class Action { Read, Done, Mute, Unsubscribe };

    QCoro::Task<> poll();
    QCoro::Task<> act(Action action, QStringList threadIds);
    void reloadCounts();
    void setStatus(const QString &status, const QString &error = {});

    NotificationClient m_client;
    QTimer m_timer;
    bool m_running = false;
    int m_pending = 0;
    bool m_actedDuringPoll = false;
    bool m_repollAfterActions = false;
    QString m_status;
    QString m_error;
    int m_total = 0;
    QVariantMap m_repoCounts;
};
