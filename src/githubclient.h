// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QDateTime>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>

class GithubClient : public QObject
{
    Q_OBJECT
public:
    struct Reply {
        QJsonObject data;
        QString error;
        bool timedOut = false;
    };

    using QObject::QObject;

    void setToken(const QString &token);
    bool hasToken() const;

    // retryTimeouts = false hands 502/504 straight back (timedOut) so the caller can ask for less
    // interactive requests (a page waiting for them) skip the wait that keeps a budget for other tools when the limit is nearly used up
    QCoro::Task<Reply> query(QString query, QJsonObject variables, bool retryTimeouts = true, bool interactive = false);

Q_SIGNALS:
    void waiting(const QString &reason);

private:
    QNetworkAccessManager m_nam;
    QByteArray m_token;
    int m_remaining = -1;
    QDateTime m_reset;
};
