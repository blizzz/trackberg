// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QQmlEngine>

class MapListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ANONYMOUS
public:
    MapListModel(const QByteArrayList &keys, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE int indexOfId(int id) const;

Q_SIGNALS:
    void rowsUpdated();

protected:
    void setRows(QList<QVariantMap> rows);

private:
    QByteArrayList m_keys;
    QList<QVariantMap> m_rows;
};

class BucketModel : public MapListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit BucketModel(QObject *parent = nullptr);

    Q_INVOKABLE int addBucket(const QString &name);
    Q_INVOKABLE void renameBucket(int id, const QString &name);
    Q_INVOKABLE void removeBucket(int id);
    Q_INVOKABLE void addRepo(int bucketId, const QString &nameWithOwner);
    Q_INVOKABLE void removeRepo(int bucketId, int repoId);

private:
    void reload();
};

class ViewModel : public MapListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit ViewModel(QObject *parent = nullptr);

    Q_INVOKABLE int addView(const QString &name);
    Q_INVOKABLE void saveView(int id, const QVariantMap &view);
    Q_INVOKABLE void removeView(int id);

private:
    void reload();
};

class InboxFilterModel : public MapListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit InboxFilterModel(QObject *parent = nullptr);

    Q_INVOKABLE int addFilter(const QString &name);
    Q_INVOKABLE void saveFilter(int id, const QString &name, const QString &query);
    Q_INVOKABLE void removeFilter(int id);
    Q_INVOKABLE QString errorText(const QString &query) const;

private:
    void reload();
};
