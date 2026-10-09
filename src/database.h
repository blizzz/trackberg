// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QSqlDatabase>
#include <QString>

namespace Database
{
bool open(const QString &path);
bool migrate(QSqlDatabase db);
}
