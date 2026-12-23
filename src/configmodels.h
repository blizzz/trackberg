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

    Q_INVOKABLE void reload();
    Q_INVOKABLE int addBucket(const QString &name);
    Q_INVOKABLE void renameBucket(int id, const QString &name);
    Q_INVOKABLE void removeBucket(int id);
    // "owner/name" on GitHub or a repository URL
    Q_INVOKABLE void addRepo(int bucketId, const QString &address);
    Q_INVOKABLE void removeRepo(int bucketId, int repoId);
};

class ViewModel : public MapListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit ViewModel(QObject *parent = nullptr);

    Q_INVOKABLE void reload();
    Q_INVOKABLE int addView(const QString &name);
    Q_INVOKABLE void saveView(int id, const QVariantMap &view);
    Q_INVOKABLE void removeView(int id);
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

class PeopleModel : public MapListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // lowercased login -> team/company/partner
    Q_PROPERTY(QVariantMap categories READ categories NOTIFY rowsUpdated)
    Q_PROPERTY(int count READ rowCount NOTIFY rowsUpdated)
public:
    explicit PeopleModel(QObject *parent = nullptr);

    Q_INVOKABLE void reload();

    QVariantMap categories() const;
    // "contributor" or an empty category removes the login
    Q_INVOKABLE void setCategory(const QString &login, const QString &category);
    // logins separated by whitespace or commas, a leading @ is ignored; returns how many were valid
    Q_INVOKABLE int addMany(const QString &text, const QString &category);
    // "Partners" as a group, "Partner" for one person
    Q_INVOKABLE QString categoryName(const QString &category, bool group = true) const;

private:
    int store(const QStringList &logins, const QString &category);
    QVariantMap m_categories;
};
