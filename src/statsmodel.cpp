// SPDX-License-Identifier: GPL-3.0-or-later
#include "statsmodel.h"

#include <QLocale>
#include <QSqlDatabase>

namespace
{
constexpr int maxAxisLabels = 5;

QVariant hours(const Stats::Durations &d)
{
    return d.count > 0 ? QVariant(d.median) : QVariant(0.0);
}

QVariantMap durationMap(const Stats::Durations &d)
{
    return {{QStringLiteral("median"), d.median}, {QStringLiteral("p90"), d.p90}, {QStringLiteral("count"), d.count}};
}
}

StatsModel::StatsModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(0);
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] {
        Stats::Filter f;
        for (const auto &id : std::as_const(m_repoIds)) {
            f.repoIds << id.toInt();
        }
        f.hideBots = m_filter.value(QStringLiteral("hideBots")).toBool();
        f.excludedAuthors = m_filter.value(QStringLiteral("excludedAuthors")).toStringList();
        f.includeLabels = m_filter.value(QStringLiteral("includeLabels")).toStringList();
        f.excludeLabels = m_filter.value(QStringLiteral("excludeLabels")).toStringList();

        // ponytail: runs on the GUI thread; move to a worker thread if big buckets make the UI stutter
        beginResetModel();
        m_result = Stats::compute(QSqlDatabase::database(), f, m_from, m_to, m_monthly ? Stats::Granularity::Month : Stats::Granularity::Week);
        endResetModel();
        Q_EMIT resultChanged();
    });
    connect(this, &StatsModel::inputChanged, this, &StatsModel::refresh);
}

void StatsModel::refresh()
{
    m_refreshTimer.start();
}

double StatsModel::maxOf(const QStringList &roles) const
{
    const auto names = roleNames();
    double max = 0;
    for (const auto &role : roles) {
        const int r = names.key(role.toUtf8(), -1);
        for (int row = 0; row < rowCount(); ++row) {
            max = std::max(max, data(index(row), r).toDouble());
        }
    }
    return max;
}

QVariantMap StatsModel::row(int row) const
{
    QVariantMap map;
    const auto names = roleNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        map.insert(QString::fromUtf8(it.value()), data(index(row), it.key()));
    }
    return map;
}

int StatsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_result.periods.size();
}

QVariant StatsModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    const auto &p = m_result.periods[index.row()];
    switch (role) {
    case LabelRole:
    case AxisLabelRole: {
        const auto step = std::max<qsizetype>(1, (m_result.periods.size() + maxAxisLabels - 1) / maxAxisLabels);
        if (role == AxisLabelRole && index.row() % step != 0) {
            return QString();
        }
        return m_monthly ? QLocale().toString(p.start, QStringLiteral("MMM yy")) : QLocale().toString(p.start, QStringLiteral("d MMM yy"));
    }
    case IssuesOpenedRole:
        return p.issuesOpened;
    case IssuesClosedRole:
        return p.issuesClosed;
    case PrsOpenedRole:
        return p.prsOpened;
    case PrsMergedRole:
        return p.prsMerged;
    case PrsClosedRole:
        return p.prsClosed;
    case OpenIssuesRole:
        return p.openIssues;
    case OpenPrsRole:
        return p.openPrs;
    case ReviewMedianRole:
        return hours(p.reviewHours);
    case MergeMedianRole:
        return hours(p.mergeHours);
    }
    return {};
}

QHash<int, QByteArray> StatsModel::roleNames() const
{
    return {
        {LabelRole, "label"},
        {AxisLabelRole, "axisLabel"},
        {IssuesOpenedRole, "issuesOpened"},
        {IssuesClosedRole, "issuesClosed"},
        {PrsOpenedRole, "prsOpened"},
        {PrsMergedRole, "prsMerged"},
        {PrsClosedRole, "prsClosed"},
        {OpenIssuesRole, "openIssues"},
        {OpenPrsRole, "openPrs"},
        {ReviewMedianRole, "reviewMedian"},
        {MergeMedianRole, "mergeMedian"},
    };
}

QVariantMap StatsModel::summary() const
{
    int issuesOpened = 0, issuesClosed = 0, prsOpened = 0, prsMerged = 0, prsClosed = 0;
    for (const auto &p : m_result.periods) {
        issuesOpened += p.issuesOpened;
        issuesClosed += p.issuesClosed;
        prsOpened += p.prsOpened;
        prsMerged += p.prsMerged;
        prsClosed += p.prsClosed;
    }
    const auto last = m_result.periods.isEmpty() ? Stats::Period() : m_result.periods.last();
    return {
        {QStringLiteral("issuesOpened"), issuesOpened},
        {QStringLiteral("issuesClosed"), issuesClosed},
        {QStringLiteral("prsOpened"), prsOpened},
        {QStringLiteral("prsMerged"), prsMerged},
        {QStringLiteral("prsClosed"), prsClosed},
        {QStringLiteral("openIssues"), last.openIssues},
        {QStringLiteral("openPrs"), last.openPrs},
        {QStringLiteral("review"), durationMap(m_result.reviewHours)},
        {QStringLiteral("merge"), durationMap(m_result.mergeHours)},
    };
}

QVariantList StatsModel::contributors() const
{
    QVariantList list;
    for (const auto &c : m_result.contributors) {
        list << QVariantMap{
            {QStringLiteral("author"), c.author},
            {QStringLiteral("prsMerged"), c.prsMerged},
            {QStringLiteral("prsOpened"), c.prsOpened},
            {QStringLiteral("issuesOpened"), c.issuesOpened},
        };
    }
    return list;
}

QStringList StatsModel::newContributors() const
{
    return m_result.newContributors;
}
