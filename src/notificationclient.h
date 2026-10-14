// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

// The only code that holds the classic notifications token. Requests are restricted to Inbox::allowedUrl.
class NotificationClient : public QObject
{
    Q_OBJECT
public:
    struct Reply {
        int status = 0;
        QJsonDocument json;
        QUrl next;
        int pollInterval = 0;
        QString error;
    };

    using QObject::QObject;

    void setToken(const QString &token);
    bool hasToken() const;

    QCoro::Task<Reply> request(QByteArray verb, QUrl url, QJsonDocument body = {});

private:
    QNetworkAccessManager m_nam;
    QByteArray m_token;
};
