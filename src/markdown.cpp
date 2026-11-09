// SPDX-License-Identifier: GPL-3.0-or-later
#include "markdown.h"

#include <QRegularExpression>
#include <QUrl>

namespace
{
QString placeholder(const QString &url, QString alt, const QString &labelTemplate)
{
    alt = alt.trimmed();
    alt.remove(QLatin1Char('[')).remove(QLatin1Char(']'));
    const QString label = labelTemplate.arg(alt.isEmpty() ? QStringLiteral("image") : alt);
    return QStringLiteral("[%1](%2%3)").arg(label, Markdown::imageScheme, QString::fromLatin1(QUrl::toPercentEncoding(url)));
}

template<typename Fn>
QString replaceAll(const QString &text, const QRegularExpression &re, Fn replacement)
{
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(text).mid(last, m.capturedStart() - last);
        out += replacement(m);
        last = m.capturedEnd();
    }
    out += QStringView(text).mid(last);
    return out;
}
}

QString Markdown::withoutRemoteImages(const QString &markdown, const QHash<QString, QString> &local, const QString &labelTemplate)
{
    static const QRegularExpression inlineImage(QStringLiteral(R"(!\[([^\]]*)\]\(\s*<?([^\s)>]+)>?(?:\s+(?:"[^"]*"|'[^']*'))?\s*\))"));
    static const QRegularExpression referenceImage(QStringLiteral(R"(!\[([^\]]*)\]\[([^\]]*)\])"));
    static const QRegularExpression htmlImage(QStringLiteral(R"(<img\b[^>]*>)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression src(QStringLiteral(R"(\bsrc\s*=\s*["']?([^"'\s>]+))"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression alt(QStringLiteral(R"(\balt\s*=\s*["']([^"']*)["'])"), QRegularExpression::CaseInsensitiveOption);

    QString out = replaceAll(markdown, inlineImage, [&](const QRegularExpressionMatch &m) {
        const QString url = m.captured(2);
        return local.contains(url) ? QStringLiteral("![%1](%2)").arg(m.captured(1), local.value(url)) : placeholder(url, m.captured(1), labelTemplate);
    });
    out = replaceAll(out, referenceImage, [&](const QRegularExpressionMatch &m) {
        return QStringLiteral("[%1][%2]").arg(labelTemplate.arg(m.captured(1).isEmpty() ? QStringLiteral("image") : m.captured(1)), m.captured(2));
    });
    return replaceAll(out, htmlImage, [&](const QRegularExpressionMatch &m) {
        const QString url = src.match(m.captured(0)).captured(1);
        if (url.isEmpty()) {
            return QString();
        }
        const QString description = alt.match(m.captured(0)).captured(1);
        return local.contains(url) ? QStringLiteral("![%1](%2)").arg(description, local.value(url)) : placeholder(url, description, labelTemplate);
    });
}

QString Markdown::openableUrl(const QString &link, const QString &base)
{
    const QUrl url(link.trimmed());
    if (!url.isValid() || link.trimmed().startsWith(QLatin1Char('#'))) {
        return {};
    }
    const QUrl resolved = url.isRelative() ? QUrl(base).resolved(url) : url;
    const QString scheme = resolved.scheme();
    if ((scheme == QLatin1String("https") || scheme == QLatin1String("http")) && !resolved.host().isEmpty()) {
        return resolved.toString();
    }
    return scheme == QLatin1String("mailto") ? resolved.toString() : QString();
}

QByteArray Markdown::imageFormat(const QByteArray &data)
{
    if (data.startsWith("\x89PNG\r\n\x1a\n")) {
        return QByteArrayLiteral("png");
    }
    if (data.startsWith("\xff\xd8\xff")) {
        return QByteArrayLiteral("jpeg");
    }
    if (data.startsWith("GIF87a") || data.startsWith("GIF89a")) {
        return QByteArrayLiteral("gif");
    }
    if (data.startsWith("RIFF") && data.mid(8, 4) == "WEBP") {
        return QByteArrayLiteral("webp");
    }
    return {};
}
