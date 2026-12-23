// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "inbox.h"

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QTimer>

class InboxModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    // empty = all notifications
    Q_PROPERTY(QVariantList repoIds MEMBER m_repoIds NOTIFY inputChanged)
    Q_PROPERTY(QVariantMap filter MEMBER m_filter NOTIFY inputChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY queryChanged)
    Q_PROPERTY(QString queryError READ queryError NOTIFY queryChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY loaded)
    // issues/PRs without item data while the filter needs it (e.g. private repositories the read-only token cannot see)
    Q_PROPERTY(int uncheckedCount READ uncheckedCount NOTIFY applied)

public:
    enum Role {
        ThreadIdRole = Qt::UserRole,
        TitleRole,
        RepoRole,
        RepoIdRole,
        NumberRole,
        TypeRole,
        IsPrRole,
        ReasonRole,
        UpdatedRole,
        KnownRole,
        ItemStateRole,
        AuthorRole,
        IsBotRole,
        LabelsRole,
        UrlRole,
        UnreadRole,
        HostRole,
        OpensInAppRole,
    };

    explicit InboxModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString query() const;
    void setQuery(const QString &query);
    QString searchText() const;
    void setSearchText(const QString &text);
    QString queryError() const;
    int totalCount() const;
    int uncheckedCount() const;

    Q_INVOKABLE void reload();
    Q_INVOKABLE QStringList threadIds() const;
    Q_INVOKABLE QStringList urlsOf(const QStringList &threadIds) const;
    // [{ host, owner, repo, number, key }] of threads whose item data has to be fetched
    Q_INVOKABLE QVariantList missingItems() const;
    // translated parse error of a query, empty if valid
    static QString errorText(const QString &query);
    static QString errorText(const Inbox::Query &query);

Q_SIGNALS:
    void inputChanged();
    void queryChanged();
    void loaded();
    void applied();

protected:
    virtual QList<Inbox::Thread> loadThreads() const;
    virtual void apply();

    Inbox::Query m_search;
    QList<Inbox::Thread> m_all;
    QList<Inbox::Thread> m_threads;

private:
    QVariantList m_repoIds;
    QVariantMap m_filter;
    QString m_query;
    QString m_searchText;
    Inbox::Query m_saved;
    int m_unchecked = 0;
    QTimer m_loadTimer;
};
