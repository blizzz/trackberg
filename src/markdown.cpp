// SPDX-License-Identifier: GPL-3.0-or-later
#include "markdown.h"

#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <md4c.h>
#include <md4c-html.h>

namespace
{
constexpr int maxTableDepth = 5;

QString attribute(const QString &attributes, QLatin1StringView name)
{
    static const QRegularExpression re(QStringLiteral(R"re(([a-z-]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"']+)))re"), QRegularExpression::CaseInsensitiveOption);
    auto it = re.globalMatch(attributes);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.captured(1).compare(name, Qt::CaseInsensitive) == 0) {
            return QString(m.captured(2) + m.captured(3) + m.captured(4)).trimmed();
        }
    }
    return {};
}

// keeps entities, so the value must come from HTML
QString quoted(QString value)
{
    return value.replace(QLatin1Char('<'), QLatin1String("&lt;")).replace(QLatin1Char('>'), QLatin1String("&gt;")).replace(QLatin1Char('"'), QLatin1String("&quot;"));
}

QString image(const QString &attributes, const QHash<QString, QString> &local, const QString &labelTemplate)
{
    const QString url = attribute(attributes, QLatin1StringView("src")).replace(QLatin1String("&amp;"), QLatin1String("&"));
    if (url.isEmpty()) {
        return {};
    }
    const QString alt = quoted(attribute(attributes, QLatin1StringView("alt")));
    if (const auto it = local.constFind(url); it != local.cend()) {
        return QStringLiteral("<img src=\"%1\" alt=\"%2\">").arg(it->toHtmlEscaped(), alt);
    }
    // the leading </a> ends a link around the image, links cannot be nested
    return QStringLiteral("</a><a href=\"%1%2\">%3</a>")
        .arg(Markdown::imageScheme, QString::fromLatin1(QUrl::toPercentEncoding(url)), labelTemplate.toHtmlEscaped().arg(alt.isEmpty() ? QStringLiteral("image") : alt));
}

// Rebuilds the HTML from known tags without their attributes, everything else becomes visible text.
// Qt would load remote images and apply styles, so nothing from the input may be passed on as a tag.
QString sanitized(const QString &html, const QHash<QString, QString> &local, const QString &labelTemplate)
{
    static const QRegularExpression tagOrComment(QStringLiteral(R"re(<!--.*?-->|<(/?)([a-z][a-z0-9-]*)((?:[^<>"']++|"[^"]*"|'[^']*')*+)>)re"),
                                                 QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QSet<QString> kept{
        QStringLiteral("b"), QStringLiteral("strong"), QStringLiteral("i"), QStringLiteral("em"), QStringLiteral("s"), QStringLiteral("u"),
        QStringLiteral("code"), QStringLiteral("pre"), QStringLiteral("p"), QStringLiteral("div"), QStringLiteral("br"), QStringLiteral("hr"),
        QStringLiteral("h1"), QStringLiteral("h2"), QStringLiteral("h3"), QStringLiteral("h4"), QStringLiteral("h5"), QStringLiteral("h6"),
        QStringLiteral("ul"), QStringLiteral("ol"), QStringLiteral("li"), QStringLiteral("dl"), QStringLiteral("dt"), QStringLiteral("dd"),
        QStringLiteral("blockquote"), QStringLiteral("sub"), QStringLiteral("sup"),
    };
    static const QHash<QString, QString> renamed{
        {QStringLiteral("del"), QStringLiteral("s")}, {QStringLiteral("strike"), QStringLiteral("s")}, {QStringLiteral("ins"), QStringLiteral("u")},
        {QStringLiteral("kbd"), QStringLiteral("code")}, {QStringLiteral("samp"), QStringLiteral("code")}, {QStringLiteral("tt"), QStringLiteral("code")},
        {QStringLiteral("details"), QStringLiteral("div")}, {QStringLiteral("section"), QStringLiteral("div")}, {QStringLiteral("center"), QStringLiteral("div")},
    };
    static const QSet<QString> tableParts{QStringLiteral("table"), QStringLiteral("thead"), QStringLiteral("tbody"), QStringLiteral("tr"),
                                          QStringLiteral("th"), QStringLiteral("td")};
    static const QSet<QString> dropped{QStringLiteral("html"), QStringLiteral("body"), QStringLiteral("span"), QStringLiteral("font"),
                                       QStringLiteral("picture"), QStringLiteral("source"), QStringLiteral("small"), QStringLiteral("big"),
                                       QStringLiteral("tfoot")};
    static const QSet<QString> alignments{QStringLiteral("left"), QStringLiteral("center"), QStringLiteral("right")};
    static const QRegularExpression smallNumber(QStringLiteral("^\\d{1,2}$"));

    QString out;
    qsizetype last = 0;
    int tableDepth = 0;
    const auto text = [&](qsizetype end) {
        out += html.mid(last, end - last).replace(QLatin1Char('<'), QLatin1String("&lt;"));
    };
    auto it = tagOrComment.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        text(m.capturedStart());
        last = m.capturedEnd();
        if (!m.hasCaptured(2)) {
            continue;
        }
        const bool closing = !m.captured(1).isEmpty();
        const QString original = m.captured(2).toLower();
        const QString name = renamed.value(original, original);
        const QString attributes = m.captured(3);
        const QString plainTag = (closing ? QStringLiteral("</") : QStringLiteral("<")) + name + QLatin1Char('>');

        if (name == QLatin1String("ol") && !closing) {
            const QString start = attribute(attributes, QLatin1StringView("start"));
            out += smallNumber.match(start).hasMatch() ? QStringLiteral("<ol start=\"%1\">").arg(start) : plainTag;
        } else if (kept.contains(name)) {
            out += plainTag;
        } else if (name == QLatin1String("a")) {
            const QString href = closing ? QString() : attribute(attributes, QLatin1StringView("href"));
            out += href.isEmpty() ? plainTag : QStringLiteral("<a href=\"%1\">").arg(quoted(href));
        } else if (name == QLatin1String("img")) {
            out += image(attributes, local, labelTemplate);
        } else if (name == QLatin1String("input") && attribute(attributes, QLatin1StringView("type")) == QLatin1String("checkbox")) {
            static const QRegularExpression checked(QStringLiteral("\\schecked\\b"), QRegularExpression::CaseInsensitiveOption);
            out += checked.match(attributes).hasMatch() ? QStringLiteral("☑ ") : QStringLiteral("☐ ");
        } else if (name == QLatin1String("summary")) {
            out += closing ? QStringLiteral("</b></p>") : QStringLiteral("<p><b>");
        } else if (tableParts.contains(name)) {
            const bool table = name == QLatin1String("table");
            if (table && !closing) {
                ++tableDepth;
            }
            // Qt lays out nested tables recursively
            if (tableDepth > 0 && tableDepth <= maxTableDepth) {
                if (closing) {
                    out += plainTag;
                } else if (table) {
                    out += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">");
                } else {
                    out += QLatin1Char('<') + name;
                    if (const QString align = attribute(attributes, QLatin1StringView("align")).toLower(); alignments.contains(align)) {
                        out += QStringLiteral(" align=\"%1\"").arg(align);
                    }
                    for (const auto span : {QLatin1StringView("colspan"), QLatin1StringView("rowspan")}) {
                        if (const QString value = attribute(attributes, span); smallNumber.match(value).hasMatch()) {
                            out += QStringLiteral(" %1=\"%2\"").arg(span, value);
                        }
                    }
                    out += QLatin1Char('>');
                }
            }
            if (table && closing && tableDepth > 0) {
                --tableDepth;
            }
        } else if (!dropped.contains(name)) {
            out += m.captured(0).replace(QLatin1Char('<'), QLatin1String("&lt;"));
        }
    }
    text(html.size());
    return out;
}
}

QString Markdown::toHtml(const QString &markdown, const QHash<QString, QString> &localImages, const QString &labelTemplate)
{
    const QByteArray input = markdown.toUtf8();
    QByteArray html;
    const auto append = [](const MD_CHAR *data, MD_SIZE size, void *target) {
        static_cast<QByteArray *>(target)->append(data, size);
    };
    constexpr unsigned flags = MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS;
    if (md_html(input.constData(), MD_SIZE(input.size()), append, &html, flags, 0) != 0) {
        return QStringLiteral("<pre>%1</pre>").arg(markdown.toHtmlEscaped());
    }
    return sanitized(QString::fromUtf8(html), localImages, labelTemplate);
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
