// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "stats.h"

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QTimer>

class ItemListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList repoIds MEMBER m_repoIds NOTIFY inputChanged)
    Q_PROPERTY(QVariantMap filter MEMBER m_filter NOTIFY inputChanged)
    Q_PROPERTY(qint64 start MEMBER m_start NOTIFY inputChanged)
    Q_PROPERTY(qint64 end MEMBER m_end NOTIFY inputChanged)
    Q_PROPERTY(Kind kind MEMBER m_kind NOTIFY inputChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)

public:
    enum class Kind { IssuesOpened, IssuesClosed, PrsOpened, PrsMerged, PrsClosed, IssuesOpenAt, PrsOpenAt };
    Q_ENUM(Kind)

    enum Role {
        RepoIdRole = Qt::UserRole,
        RepoRole,
        NumberRole,
        IsPrRole,
        TitleRole,
        AuthorRole,
        IsBotRole,
        CreatedRole,
        ClosedRole,
        MergedRole,
        FirstReviewRole,
        FirstReplyRole,
        LabelsRole,
        UrlRole,
    };

    explicit ItemListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool loaded() const;

    Q_INVOKABLE QVariantList missingTitles() const;
    Q_INVOKABLE void reloadTitles();

Q_SIGNALS:
    void inputChanged();
    void loadedChanged();

private:
    QList<Stats::Item> query() const;

    QVariantList m_repoIds;
    QVariantMap m_filter;
    qint64 m_start = 0;
    qint64 m_end = 0;
    Kind m_kind = Kind::IssuesOpened;
    QList<Stats::Item> m_items;
    bool m_loaded = false;
    QTimer m_loadTimer;
};
