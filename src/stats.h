// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDate>
#include <QList>
#include <QSqlDatabase>
#include <QStringList>

namespace Stats
{
enum class Granularity { Week, Month };

struct Filter {
    QList<int> repoIds;
    bool hideBots = false;
    QStringList excludedAuthors;
    QStringList includeLabels;
    QStringList excludeLabels;
};

struct Durations {
    double median = -1;
    double p90 = -1;
    int count = 0;
};

struct Period {
    QDate start;
    int issuesOpened = 0;
    int issuesClosed = 0;
    int prsOpened = 0;
    int prsMerged = 0;
    int prsClosed = 0;
    int openIssues = 0;
    int openPrs = 0;
    Durations reviewHours;
    Durations mergeHours;
};

struct Contributor {
    QString author;
    int prsMerged = 0;
    int prsOpened = 0;
    int issuesOpened = 0;
};

struct Result {
    QList<Period> periods;
    Durations reviewHours;
    Durations mergeHours;
    QList<Contributor> contributors;
    QStringList newContributors;
};

Durations durations(QList<double> hours);
Result compute(const QSqlDatabase &db, const Filter &filter, QDate from, QDate to, Granularity granularity, int topContributors = 15);
}
