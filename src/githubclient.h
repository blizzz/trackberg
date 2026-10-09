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
    };

    using QObject::QObject;

    void setToken(const QString &token);
    bool hasToken() const;

    QCoro::Task<Reply> query(QString query, QJsonObject variables);

Q_SIGNALS:
    void waiting(const QString &reason);

private:
    QNetworkAccessManager m_nam;
    QByteArray m_token;
    int m_remaining = -1;
    QDateTime m_reset;
};
