// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QString>

namespace Markdown
{
inline constexpr QLatin1StringView imageScheme{"trackberg-image:"};

// images whose URL is a key in `local` are shown from the mapped local URL, all others become placeholder links
QString withoutRemoteImages(const QString &markdown, const QHash<QString, QString> &local, const QString &labelTemplate);
}
