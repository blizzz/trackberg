// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QSqlDatabase>
#include <QString>

#include <limits>

namespace Database
{
bool open(const QString &path);
// upTo stops at an older schema version (tests)
bool migrate(QSqlDatabase db, int upTo = std::numeric_limits<int>::max());
}
