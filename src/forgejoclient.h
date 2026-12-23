// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QDateTime>
#include <QHash>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrlQuery>

// REST client, read-only except for markRead(); tokens are kept per host, rate limits per host and kind of request
class ForgejoClient : public QObject
{
    Q_OBJECT
public:
    struct Reply {
        QJsonValue data;
        QString error;
        int status = 0;
        // another page follows
        bool hasNext = false;
        int total = 0;
        bool tooLarge = false;
    };

    using QObject::QObject;

    // statistics and notifications use the same tokens and rate limits
    static ForgejoClient *shared();

    void setToken(const QString &host, const QString &token);
    bool hasToken(const QString &host) const;
    QString token(const QString &host) const;
    // hosts with a token
    QStringList hosts() const;

    // interactive requests (a page waiting for them) skip the wait that keeps a rate limit reserve
    QCoro::Task<Reply> get(QString host, QStringList path, QUrlQuery query = {}, bool interactive = false);
    // the only write: marks a notification thread as read
    QCoro::Task<Reply> markRead(QString host, qint64 thread);

Q_SIGNALS:
    void tokenChanged(const QString &host);
    void waiting(const QString &reason);

private:
    struct Budget {
        int remaining = -1;
        QDateTime reset;
    };

    QCoro::Task<Reply> request(QByteArray verb, QString host, QStringList path, QUrlQuery query, bool interactive);

    QNetworkAccessManager m_nam;
    QHash<QString, QByteArray> m_tokens;
    QHash<QString, Budget> m_budgets;
};
