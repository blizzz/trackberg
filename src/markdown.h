// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace Markdown
{
inline constexpr QLatin1StringView imageScheme{"trackberg-image:"};

// safe rich text for untrusted Markdown with HTML in it; images whose URL is a key in `localImages` are shown
// from the mapped local URL, all others become placeholder links
QString toHtml(const QString &markdown, const QHash<QString, QString> &localImages, const QString &labelTemplate);

// links from untrusted texts: http(s) and mailto only, relative ones resolved against base; empty if refused
QString openableUrl(const QString &link, const QString &base);

// png, jpeg, gif or webp by magic bytes, empty otherwise; downloaded images are only decoded with these
QByteArray imageFormat(const QByteArray &data);
}
