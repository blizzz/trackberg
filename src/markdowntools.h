// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QNetworkAccessManager>
#include <QObject>
#include <QQmlEngine>

class MarkdownTools : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Markdown)
    QML_SINGLETON

public:
    using QObject::QObject;

    Q_INVOKABLE QString withoutRemoteImages(const QString &markdown, const QVariantMap &local, const QString &labelTemplate) const;
    Q_INVOKABLE QString toHtml(const QString &markdown) const;
    Q_INVOKABLE QString imageUrl(const QString &link) const;
    Q_INVOKABLE QString openableUrl(const QString &link, const QString &base) const;
    Q_INVOKABLE void fetchImage(const QString &url, int maxWidth, bool sameOrigin = false);

Q_SIGNALS:
    void imageReady(const QString &url, const QString &localUrl);
    void imageFailed(const QString &url, const QString &error);

private:
    QCoro::Task<> doFetchImage(QString url, int maxWidth, bool sameOrigin);

    QNetworkAccessManager m_nam;
};
