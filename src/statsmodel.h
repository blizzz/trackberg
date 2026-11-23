// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "stats.h"

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QTimer>

class StatsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList repoIds MEMBER m_repoIds NOTIFY inputChanged)
    Q_PROPERTY(QVariantMap filter MEMBER m_filter NOTIFY inputChanged)
    Q_PROPERTY(QDate from MEMBER m_from NOTIFY inputChanged)
    Q_PROPERTY(QDate to MEMBER m_to NOTIFY inputChanged)
    Q_PROPERTY(bool monthly MEMBER m_monthly NOTIFY inputChanged)
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY resultChanged)
    Q_PROPERTY(QVariantList contributors READ contributors NOTIFY resultChanged)
    Q_PROPERTY(QStringList newContributors READ newContributors NOTIFY resultChanged)
    Q_PROPERTY(QVariantList byCategory READ byCategory NOTIFY resultChanged)
    // unix seconds: start of the first period, end of the last one (0 without periods)
    Q_PROPERTY(double rangeStart READ rangeStart NOTIFY resultChanged)
    Q_PROPERTY(double rangeEnd READ rangeEnd NOTIFY resultChanged)

public:
    enum Role {
        LabelRole = Qt::UserRole,
        AxisLabelRole,
        IssuesOpenedRole,
        IssuesClosedRole,
        PrsOpenedRole,
        PrsMergedRole,
        PrsClosedRole,
        OpenIssuesRole,
        OpenPrsRole,
        IssuesUnansweredRole,
        PrsUnansweredRole,
        UnansweredIssuesAtRole,
        UnansweredPrsAtRole,
        ReviewMedianRole,
        MergeMedianRole,
        ReplyMedianRole,
        IssuesCommentedRole,
        PrsCommentedRole,
        PrsApprovedRole,
        PrsChangesRequestedRole,
        PrsReviewCommentRole,
    };

    explicit StatsModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantMap summary() const;
    QVariantList contributors() const;
    QStringList newContributors() const;
    QVariantList byCategory() const;
    double rangeStart() const;
    double rangeEnd() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE double maxOf(const QStringList &roles) const;
    Q_INVOKABLE QVariantMap row(int row) const;

Q_SIGNALS:
    void inputChanged();
    void resultChanged();

private:
    QVariantList m_repoIds;
    QVariantMap m_filter;
    QDate m_from;
    QDate m_to;
    bool m_monthly = false;
    Stats::Result m_result;
    QTimer m_refreshTimer;
};
