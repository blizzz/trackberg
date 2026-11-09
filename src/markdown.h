// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace Markdown
{
inline constexpr QLatin1StringView imageScheme{"trackberg-image:"};

// images whose URL is a key in `local` are shown from the mapped local URL, all others become placeholder links
QString withoutRemoteImages(const QString &markdown, const QHash<QString, QString> &local, const QString &labelTemplate);

// links from untrusted texts: http(s) and mailto only, relative ones resolved against base; empty if refused
QString openableUrl(const QString &link, const QString &base);

// png, jpeg, gif or webp by magic bytes, empty otherwise; downloaded images are only decoded with these
QByteArray imageFormat(const QByteArray &data);
}
