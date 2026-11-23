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
    Q_PROPERTY(int totalCount READ totalCount NOTIFY loadedChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY listFilterChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY listFilterChanged)
    Q_PROPERTY(QStringList requiredLabels READ requiredLabels WRITE setRequiredLabels NOTIFY listFilterChanged)
    Q_PROPERTY(QStringList excludedLabels READ excludedLabels WRITE setExcludedLabels NOTIFY listFilterChanged)
    Q_PROPERTY(bool withoutResponse READ withoutResponse WRITE setWithoutResponse NOTIFY listFilterChanged)
    Q_PROPERTY(QString itemType READ itemType WRITE setItemType NOTIFY listFilterChanged)
    Q_PROPERTY(QString itemState READ itemState WRITE setItemState NOTIFY listFilterChanged)

public:
    enum class Kind { IssuesOpened, IssuesClosed, PrsOpened, PrsMerged, PrsClosed, IssuesOpenAt, PrsOpenAt, AuthorActivity, ItemsOpenAt,
                      IssuesUnanswered, PrsUnanswered, IssuesUnansweredAt, PrsUnansweredAt,
                      IssuesCommented, PrsCommented, PrsApproved, PrsChangesRequested, PrsReviewComment };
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
        ItemStateRole,
    };

    explicit ItemListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool loaded() const;

    int totalCount() const;
    QString searchText() const;
    void setSearchText(const QString &text);
    QString author() const;
    void setAuthor(const QString &author);
    QStringList requiredLabels() const;
    void setRequiredLabels(const QStringList &labels);
    QStringList excludedLabels() const;
    void setExcludedLabels(const QStringList &labels);
    bool withoutResponse() const;
    void setWithoutResponse(bool without);
    QString itemType() const;
    void setItemType(const QString &type);
    QString itemState() const;
    void setItemState(const QString &state);

    // labels and authors of the unfiltered list, most frequent first: [{ name, count }]
    Q_INVOKABLE QVariantList labelCounts() const;
    Q_INVOKABLE QVariantList authorCounts() const;
    // fixed order, only values present in the unfiltered list: [{ name, count }]
    Q_INVOKABLE QVariantList typeCounts() const;
    Q_INVOKABLE QVariantList stateCounts() const;
    Q_INVOKABLE bool isBot(const QString &author) const;
    Q_INVOKABLE QVariantList missingTitles() const;
    Q_INVOKABLE void reloadTitles();

Q_SIGNALS:
    void inputChanged();
    void loadedChanged();
    void listFilterChanged();

private:
    QList<Stats::Item> query() const;
    void applyListFilter();

    QVariantList m_repoIds;
    QVariantMap m_filter;
    qint64 m_start = 0;
    qint64 m_end = 0;
    Kind m_kind = Kind::IssuesOpened;
    QList<Stats::Item> m_all;
    QList<Stats::Item> m_items;
    Stats::ListFilter m_listFilter;
    bool m_loaded = false;
    QTimer m_loadTimer;
};
