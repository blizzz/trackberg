// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QDateTime>
#include <QHash>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrlQuery>

// read-only REST client; tokens are kept per host, rate limits per host and kind of request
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
    };

    using QObject::QObject;

    void setToken(const QString &host, const QString &token);
    bool hasToken(const QString &host) const;
    QString token(const QString &host) const;

    // interactive requests (a page waiting for them) skip the wait that keeps a rate limit reserve
    QCoro::Task<Reply> get(QString host, QStringList path, QUrlQuery query = {}, bool interactive = false);

Q_SIGNALS:
    void waiting(const QString &reason);

private:
    struct Budget {
        int remaining = -1;
        QDateTime reset;
    };

    QNetworkAccessManager m_nam;
    QHash<QString, QByteArray> m_tokens;
    QHash<QString, Budget> m_budgets;
};
