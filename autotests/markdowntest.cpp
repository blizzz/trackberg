// SPDX-License-Identifier: GPL-3.0-or-later
#include "markdown.h"

#include <QTest>

using Markdown::withoutRemoteImages;

class MarkdownTest : public QObject
{
    Q_OBJECT

    const QString label = QStringLiteral("Load image: %1");

private Q_SLOTS:
    void testMarkdownImages()
    {
        QCOMPARE(withoutRemoteImages(QStringLiteral("a ![shot](https://x.org/a.png) b"), {}, label),
                 QStringLiteral("a [Load image: shot](trackberg-image:https%3A%2F%2Fx.org%2Fa.png) b"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("![](https://x.org/a.png \"title\")"), {}, label),
                 QStringLiteral("[Load image: image](trackberg-image:https%3A%2F%2Fx.org%2Fa.png)"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("![x](<https://x.org/a.png>)"), {}, label),
                 QStringLiteral("[Load image: x](trackberg-image:https%3A%2F%2Fx.org%2Fa.png)"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("![x][ref]\n\n[ref]: https://x.org/a.png"), {}, label),
                 QStringLiteral("[Load image: x][ref]\n\n[ref]: https://x.org/a.png"));
    }

    void testHtmlImages()
    {
        QCOMPARE(withoutRemoteImages(QStringLiteral("<img width=\"500\" alt=\"Screenshot\" src=\"https://github.com/user-attachments/assets/1\" />"), {}, label),
                 QStringLiteral("[Load image: Screenshot](trackberg-image:https%3A%2F%2Fgithub.com%2Fuser-attachments%2Fassets%2F1)"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("<IMG SRC='https://x.org/p.gif'>"), {}, label),
                 QStringLiteral("[Load image: image](trackberg-image:https%3A%2F%2Fx.org%2Fp.gif)"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("<img src=https://x.org/p.gif>"), {}, label),
                 QStringLiteral("[Load image: image](trackberg-image:https%3A%2F%2Fx.org%2Fp.gif)"));
        QCOMPARE(withoutRemoteImages(QStringLiteral("x<img alt=\"no source\">y"), {}, label), QStringLiteral("xy"));
    }

    void testAllowedAndUntouched()
    {
        const QString md = QStringLiteral("![a](https://x.org/1.png) <img src=\"https://x.org/2.png\"> ![b](https://x.org/3.png)");
        const QHash<QString, QString> local{{QStringLiteral("https://x.org/1.png"), QStringLiteral("file:///c/1.png")},
                                            {QStringLiteral("https://x.org/2.png"), QStringLiteral("file:///c/2.png")}};
        QCOMPARE(withoutRemoteImages(md, local, label),
                 QStringLiteral("![a](file:///c/1.png) ![](file:///c/2.png) [Load image: b](trackberg-image:https%3A%2F%2Fx.org%2F3.png)"));
        const QString plain = QStringLiteral("A [link](https://x.org) and `![not](code)`? and an <imgfoo> tag");
        const QString result = withoutRemoteImages(plain, {}, label);
        QVERIFY(result.contains(QLatin1String("[link](https://x.org)")));
        QVERIFY(result.contains(QLatin1String("<imgfoo>")));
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
