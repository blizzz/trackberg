// SPDX-License-Identifier: GPL-3.0-or-later
#include "markdowntools.h"
#include "markdown.h"

#include <KLocalizedString>
#include <QBuffer>
#include <QCoroNetworkReply>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QUrl>

#include <memory>

namespace
{
constexpr qint64 maxImageBytes = 20 * 1024 * 1024;
}

QString MarkdownTools::withoutRemoteImages(const QString &markdown, const QVariantMap &local, const QString &labelTemplate) const
{
    QHash<QString, QString> map;
    for (auto it = local.cbegin(); it != local.cend(); ++it) {
        map.insert(it.key(), it.value().toString());
    }
    return Markdown::withoutRemoteImages(markdown, map, labelTemplate);
}

QString MarkdownTools::toHtml(const QString &markdown) const
{
    static const QRegularExpression comment(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
    QTextDocument doc;
    doc.setMarkdown(QString(markdown).remove(comment), QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML));
    return QTextDocumentFragment(&doc).toHtml();
}

QString MarkdownTools::imageUrl(const QString &link) const
{
    return link.startsWith(Markdown::imageScheme) ? QUrl::fromPercentEncoding(link.mid(Markdown::imageScheme.size()).toLatin1()) : QString();
}

QString MarkdownTools::openableUrl(const QString &link, const QString &base) const
{
    return Markdown::openableUrl(link, base);
}

void MarkdownTools::fetchImage(const QString &url, int maxWidth, bool sameOrigin)
{
    doFetchImage(url, maxWidth, sameOrigin);
}

QCoro::Task<> MarkdownTools::doFetchImage(QString url, int maxWidth, bool sameOrigin)
{
    const QUrl source(url);
    if (!source.isValid() || (source.scheme() != QLatin1String("https") && source.scheme() != QLatin1String("http"))) {
        Q_EMIT imageFailed(url, i18n("Unsupported image address"));
        co_return;
    }
    maxWidth = std::max(maxWidth, 100);
#ifdef Q_OS_ANDROID
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/images");
#else
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/trackberg/images");
#endif
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString path = QStringLiteral("%1/%2-%3.png").arg(dir, hash).arg(maxWidth);
    if (QFile::exists(path)) {
        Q_EMIT imageReady(url, QUrl::fromLocalFile(path).toString());
        co_return;
    }

    QNetworkRequest request(source);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Trackberg"));
    request.setTransferTimeout(30000);
    if (sameOrigin) {
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    }
    std::unique_ptr<QNetworkReply, void (*)(QNetworkReply *)> reply(m_nam.get(request), [](QNetworkReply *r) {
        r->deleteLater();
    });
    bool tooLarge = false;
    connect(reply.get(), &QNetworkReply::downloadProgress, reply.get(), [r = reply.get(), &tooLarge](qint64 received) {
        if (received > maxImageBytes) {
            tooLarge = true;
            r->abort();
        }
    });
    co_await reply.get();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError) {
        Q_EMIT imageFailed(url, tooLarge ? i18n("Image is larger than 20 MB")
                                      // errorString() would repeat text the server chose
                                      : status > 0 ? i18n("Unexpected HTTP status %1", status)
                                                   : reply->errorString());
        co_return;
    }

    const QByteArray data = reply->readAll();
    const QByteArray format = Markdown::imageFormat(data);
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    QImage image;
    if (format.isEmpty() || !reader.read(&image)) {
        Q_EMIT imageFailed(url, i18n("Not a supported image"));
        co_return;
    }
    if (image.width() > maxWidth) {
        image = image.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    }
    QDir().mkpath(dir);
    if (!image.save(path, "PNG")) {
        Q_EMIT imageFailed(url, i18n("Cannot write image cache"));
        co_return;
    }
    Q_EMIT imageReady(url, QUrl::fromLocalFile(path).toString());
}
