// SPDX-License-Identifier: GPL-3.0-or-later
#include "markdown.h"

#include <QTest>

class MarkdownTest : public QObject
{
    Q_OBJECT

    const QString label = QStringLiteral("Load image: %1");

private Q_SLOTS:
    void testImages_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::addColumn<QString>("expected");
        const QString link = QStringLiteral("<p></a><a href=\"trackberg-image:https%3A%2F%2Fx.org%2Fa.png\">Load image: %1</a></p>\n");
        QTest::newRow("markdown") << QStringLiteral("![shot](https://x.org/a.png)") << link.arg(QStringLiteral("shot"));
        QTest::newRow("title") << QStringLiteral("![](https://x.org/a.png \"title\")") << link.arg(QStringLiteral("image"));
        QTest::newRow("reference") << QStringLiteral("![x][ref]\n\n[ref]: https://x.org/a.png") << link.arg(QStringLiteral("x"));
        QTest::newRow("html") << QStringLiteral("<img width=\"500\" alt=\"Shot\" src=\"https://x.org/a.png\" />") << link.arg(QStringLiteral("Shot")).remove(QLatin1String("<p>")).remove(QLatin1String("</p>\n"));
        QTest::newRow("unquoted") << QStringLiteral("a <IMG SRC=https://x.org/a.png>") << link.arg(QStringLiteral("image")).replace(QLatin1String("<p>"), QLatin1String("<p>a "));
        QTest::newRow("no source") << QStringLiteral("x<img alt=\"no source\">y") << QStringLiteral("<p>xy</p>\n");
        QTest::newRow("data-src") << QStringLiteral("x<img data-src=\"https://x.org/a.png\">y") << QStringLiteral("<p>xy</p>\n");
        QTest::newRow("local") << QStringLiteral("![b](https://x.org/b.png?a=1&c='2)") << QStringLiteral("<p><img src=\"file:///c/b.png\" alt=\"b\"></p>\n");
        QTest::newRow("code") << QStringLiteral("`![a](b)` `<img src=\"c\">`") << QStringLiteral("<p><code>![a](b)</code> <code>&lt;img src=&quot;c&quot;&gt;</code></p>\n");
    }

    void testImages()
    {
        QFETCH(QString, markdown);
        QFETCH(QString, expected);
        const QHash<QString, QString> local{{QStringLiteral("https://x.org/b.png?a=1&c=%272"), QStringLiteral("file:///c/b.png")}};
        QCOMPARE(Markdown::toHtml(markdown, local, label).trimmed(), expected.trimmed());
    }

    void testHtml_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::addColumn<QString>("expected");
        QTest::newRow("pasted block") << QStringLiteral("<html>\n<body>\n<!--StartFragment--><h2><span>A</span></h2><p>x</p><!--EndFragment-->\n</body>\n</html>")
                                      << QStringLiteral("<h2>A</h2><p>x</p>");
        QTest::newRow("details") << QStringLiteral("<details open><summary>S</summary>\n\n**b**\n\n</details>")
                                 << QStringLiteral("<div><p><b>S</b></p>\n<p><strong>b</strong></p>\n</div>");
        QTest::newRow("line break") << QStringLiteral("a<br/>b") << QStringLiteral("<p>a<br>b</p>");
        QTest::newRow("unknown tag") << QStringLiteral("Map<String> x") << QStringLiteral("<p>Map&lt;String> x</p>");
        QTest::newRow("attributes") << QStringLiteral("<p style=\"background:url(https://x.org/t)\" onclick='x'>a</p>") << QStringLiteral("<p>a</p>");
        QTest::newRow("style") << QStringLiteral("<style>p{}</style>") << QStringLiteral("&lt;style>p{}&lt;/style>");
        QTest::newRow("broken tag") << QStringLiteral("<div>\n<img src=\"https://x.org/t\n<b>x</b>") << QStringLiteral("<div>\n&lt;img src=\"https://x.org/t\n<b>x</b>");
        QTest::newRow("tag in attribute") << QStringLiteral("<div>\n<a href='\"><img src=x>'>x</a></div>") << QStringLiteral("<div>\n<a href=\"&quot;&gt;&lt;img src=x&gt;\">x</a></div>");
        QTest::newRow("tasks") << QStringLiteral("- [x] a\n- [ ] b") << QStringLiteral("<ul>\n<li>☑ a</li>\n<li>☐ b</li>\n</ul>");
        QTest::newRow("table") << QStringLiteral("<table background=\"https://x.org/t\"><tr><td colspan=\"2\" align=right>x</td><td colspan=\"99999999\">y</td></tr></table>")
                               << QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\"><tr><td align=\"right\" colspan=\"2\">x</td><td>y</td></tr></table>");
    }

    void testHtml()
    {
        QFETCH(QString, markdown);
        QFETCH(QString, expected);
        QCOMPARE(Markdown::toHtml(markdown, {}, label).trimmed(), expected);
    }

    void testNestedTables()
    {
        const QString html = Markdown::toHtml(QStringLiteral("<table><tr><td>").repeated(4000), {}, label);
        QCOMPARE(html.count(QLatin1String("<table")), 5);
    }

    void testOpenableUrl()
    {
        const QString base = QStringLiteral("https://github.com/o/r/issues/5");
        QCOMPARE(Markdown::openableUrl(QStringLiteral("https://x.org/a"), base), QStringLiteral("https://x.org/a"));
        QCOMPARE(Markdown::openableUrl(QStringLiteral("http://x.org/a"), base), QStringLiteral("http://x.org/a"));
        QCOMPARE(Markdown::openableUrl(QStringLiteral("mailto:a@x.org"), base), QStringLiteral("mailto:a@x.org"));
        QCOMPARE(Markdown::openableUrl(QStringLiteral("/o/r/pull/7"), base), QStringLiteral("https://github.com/o/r/pull/7"));
        QCOMPARE(Markdown::openableUrl(QStringLiteral("6"), base), QStringLiteral("https://github.com/o/r/issues/6"));
        for (const char *bad : {"file:///etc/passwd", "smb://evil/share", "ssh://evil", "javascript:alert(1)", "trackberg://inbox",
                                "vnd.libreoffice.command:x", "HTTPS:", "https:///path", "#anchor", "", "steam://run/1"}) {
            QVERIFY2(Markdown::openableUrl(QString::fromLatin1(bad), base).isEmpty(), bad);
        }
    }

    void testImageFormat()
    {
        QCOMPARE(Markdown::imageFormat(QByteArray("\x89PNG\r\n\x1a\nrest", 12)), QByteArray("png"));
        QCOMPARE(Markdown::imageFormat(QByteArray("\xff\xd8\xff\xe0")), QByteArray("jpeg"));
        QCOMPARE(Markdown::imageFormat(QByteArray("GIF89a...")), QByteArray("gif"));
        QCOMPARE(Markdown::imageFormat(QByteArray("RIFF\x10\0\0\0WEBPVP8 ", 16)), QByteArray("webp"));
        QVERIFY(Markdown::imageFormat(QByteArray("8BPS\0\x01")).isEmpty());
        QVERIFY(Markdown::imageFormat(QByteArray("gimp xcf v011")).isEmpty());
        QVERIFY(Markdown::imageFormat(QByteArray("RIFF\x10\0\0\0AVI ", 12)).isEmpty());
        QVERIFY(Markdown::imageFormat(QByteArray("%!PS-Adobe-3.0 EPSF")).isEmpty());
        QVERIFY(Markdown::imageFormat({}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(MarkdownTest)
#include "markdowntest.moc"
