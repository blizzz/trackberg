// SPDX-License-Identifier: GPL-3.0-or-later
#include "configmodels.h"
#include "forgejo.h"
#include "inboxmodel.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>

namespace
{
QStringList fromJson(const QVariant &v)
{
    return QVariant(QJsonDocument::fromJson(v.toByteArray()).array().toVariantList()).toStringList();
}

QString toJson(const QVariant &v)
{
    QStringList list;
    for (const auto &s : v.toStringList()) {
        if (!s.trimmed().isEmpty()) {
            list << s.trimmed();
        }
    }
    return QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(list)).toJson(QJsonDocument::Compact));
}

bool exec(QSqlQuery &q)
{
    if (!q.exec()) {
        qWarning() << "Query failed:" << q.lastQuery() << q.lastError().text();
        return false;
    }
    return true;
}
}

MapListModel::MapListModel(const QByteArrayList &keys, QObject *parent)
    : QAbstractListModel(parent)
    , m_keys(keys)
{
}

int MapListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant MapListModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    return m_rows[index.row()].value(QString::fromLatin1(m_keys.value(role - Qt::UserRole)));
}

QHash<int, QByteArray> MapListModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    for (int i = 0; i < m_keys.size(); ++i) {
        roles[Qt::UserRole + i] = m_keys[i];
    }
    return roles;
}

QVariantMap MapListModel::get(int row) const
{
    return m_rows.value(row);
}

int MapListModel::indexOfId(int id) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].value(QStringLiteral("id")).toInt() == id) {
            return i;
        }
    }
    return -1;
}

void MapListModel::setRows(QList<QVariantMap> rows)
{
    if (rows.size() == m_rows.size() && !rows.isEmpty()) {
        m_rows = std::move(rows);
        Q_EMIT dataChanged(index(0), index(m_rows.size() - 1));
    } else {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
    }
    Q_EMIT rowsUpdated();
}

BucketModel::BucketModel(QObject *parent)
    : MapListModel({"id", "name", "repos", "repoIds"}, parent)
{
    reload();
}

void BucketModel::reload()
{
    QList<QVariantMap> rows;
    QSqlQuery q(QStringLiteral("SELECT id, name FROM buckets ORDER BY sort, name COLLATE NOCASE"));
    QSqlQuery r;
    r.prepare(QStringLiteral("SELECT r.id, r.owner || '/' || r.name AS full, r.host, r.owner, r.name FROM bucket_repos b JOIN repos r ON r.id = b.repo_id"
                             " WHERE b.bucket_id = ? ORDER BY full COLLATE NOCASE"));
    while (q.next()) {
        QVariantList repos, repoIds;
        r.addBindValue(q.value(0));
        exec(r);
        while (r.next()) {
            repos << QVariantMap{{QStringLiteral("id"), r.value(0)},
                                 {QStringLiteral("name"), r.value(1)},
                                 {QStringLiteral("host"), r.value(2)},
                                 {QStringLiteral("label"), Forgejo::repoLabel({r.value(2).toString(), r.value(3).toString(), r.value(4).toString()})}};
            repoIds << r.value(0);
        }
        rows << QVariantMap{{QStringLiteral("id"), q.value(0)}, {QStringLiteral("name"), q.value(1)}, {QStringLiteral("repos"), repos}, {QStringLiteral("repoIds"), repoIds}};
    }
    setRows(rows);
}

int BucketModel::addBucket(const QString &name)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO buckets (name, sort) VALUES (?, (SELECT COALESCE(MAX(sort), 0) + 1 FROM buckets))"));
    q.addBindValue(name.trimmed());
    exec(q);
    reload();
    return q.lastInsertId().toInt();
}

void BucketModel::renameBucket(int id, const QString &name)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("UPDATE buckets SET name = ? WHERE id = ?"));
    q.addBindValue(name.trimmed());
    q.addBindValue(id);
    exec(q);
    reload();
}

void BucketModel::removeBucket(int id)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM buckets WHERE id = ?"));
    q.addBindValue(id);
    exec(q);
    reload();
}

void BucketModel::addRepo(int bucketId, const QString &address)
{
    const auto repo = Forgejo::parseRepo(address);
    if (!repo) {
        return;
    }
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO repos (host, owner, name) VALUES (?, ?, ?)"));
    q.addBindValue(repo->host);
    q.addBindValue(repo->owner);
    q.addBindValue(repo->name);
    exec(q);
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO bucket_repos SELECT ?, id FROM repos WHERE host = ? AND owner = ? AND name = ?"));
    q.addBindValue(bucketId);
    q.addBindValue(repo->host);
    q.addBindValue(repo->owner);
    q.addBindValue(repo->name);
    exec(q);
    reload();
}

void BucketModel::removeRepo(int bucketId, int repoId)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM bucket_repos WHERE bucket_id = ? AND repo_id = ?"));
    q.addBindValue(bucketId);
    q.addBindValue(repoId);
    exec(q);
    reload();
}

ViewModel::ViewModel(QObject *parent)
    : MapListModel({"id", "name", "hideBots", "excludedAuthors", "includeLabels", "excludeLabels", "hiddenCategories", "hideDrafts"}, parent)
{
    reload();
}

void ViewModel::reload()
{
    QList<QVariantMap> rows;
    QSqlQuery q(QStringLiteral("SELECT id, name, hide_bots, excluded_authors, include_labels, exclude_labels, hidden_categories, hide_drafts FROM views ORDER BY name COLLATE NOCASE"));
    while (q.next()) {
        rows << QVariantMap{
            {QStringLiteral("id"), q.value(0)},
            {QStringLiteral("name"), q.value(1)},
            {QStringLiteral("hideBots"), q.value(2).toBool()},
            {QStringLiteral("excludedAuthors"), fromJson(q.value(3))},
            {QStringLiteral("includeLabels"), fromJson(q.value(4))},
            {QStringLiteral("excludeLabels"), fromJson(q.value(5))},
            {QStringLiteral("hiddenCategories"), fromJson(q.value(6))},
            {QStringLiteral("hideDrafts"), q.value(7).toBool()},
        };
    }
    setRows(rows);
}

int ViewModel::addView(const QString &name)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO views (name) VALUES (?)"));
    q.addBindValue(name.trimmed());
    exec(q);
    reload();
    return q.lastInsertId().toInt();
}

void ViewModel::saveView(int id, const QVariantMap &view)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("UPDATE views SET name = ?, hide_bots = ?, excluded_authors = ?, include_labels = ?, exclude_labels = ?, hidden_categories = ?, hide_drafts = ? WHERE id = ?"));
    q.addBindValue(view.value(QStringLiteral("name")).toString().trimmed());
    q.addBindValue(view.value(QStringLiteral("hideBots")).toBool());
    q.addBindValue(toJson(view.value(QStringLiteral("excludedAuthors"))));
    q.addBindValue(toJson(view.value(QStringLiteral("includeLabels"))));
    q.addBindValue(toJson(view.value(QStringLiteral("excludeLabels"))));
    q.addBindValue(toJson(view.value(QStringLiteral("hiddenCategories"))));
    q.addBindValue(view.value(QStringLiteral("hideDrafts")).toBool());
    q.addBindValue(id);
    exec(q);
    reload();
}

void ViewModel::removeView(int id)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM views WHERE id = ?"));
    q.addBindValue(id);
    exec(q);
    reload();
}

InboxFilterModel::InboxFilterModel(QObject *parent)
    : MapListModel({"id", "name", "query"}, parent)
{
    reload();
}

void InboxFilterModel::reload()
{
    QList<QVariantMap> rows;
    QSqlQuery q(QStringLiteral("SELECT id, name, query FROM inbox_filters ORDER BY name COLLATE NOCASE"));
    while (q.next()) {
        rows << QVariantMap{{QStringLiteral("id"), q.value(0)}, {QStringLiteral("name"), q.value(1)}, {QStringLiteral("query"), q.value(2)}};
    }
    setRows(rows);
}

int InboxFilterModel::addFilter(const QString &name)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO inbox_filters (name) VALUES (?)"));
    q.addBindValue(name.trimmed());
    exec(q);
    reload();
    return q.lastInsertId().toInt();
}

void InboxFilterModel::saveFilter(int id, const QString &name, const QString &query)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("UPDATE inbox_filters SET name = ?, query = ? WHERE id = ?"));
    q.addBindValue(name.trimmed());
    q.addBindValue(query.trimmed());
    q.addBindValue(id);
    exec(q);
    reload();
}

void InboxFilterModel::removeFilter(int id)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("DELETE FROM inbox_filters WHERE id = ?"));
    q.addBindValue(id);
    exec(q);
    reload();
}

QString InboxFilterModel::errorText(const QString &query) const
{
    return InboxModel::errorText(query);
}

PeopleModel::PeopleModel(QObject *parent)
    : MapListModel({"login", "category"}, parent)
{
    reload();
}

void PeopleModel::reload()
{
    QList<QVariantMap> rows;
    m_categories.clear();
    QSqlQuery q(QStringLiteral("SELECT login, category FROM people"
                               " ORDER BY CASE category WHEN 'team' THEN 0 WHEN 'company' THEN 1 ELSE 2 END, login COLLATE NOCASE"));
    while (q.next()) {
        rows << QVariantMap{{QStringLiteral("login"), q.value(0)}, {QStringLiteral("category"), q.value(1)}};
        m_categories.insert(q.value(0).toString().toLower(), q.value(1));
    }
    setRows(rows);
}

QVariantMap PeopleModel::categories() const
{
    return m_categories;
}

void PeopleModel::setCategory(const QString &login, const QString &category)
{
    store({login}, category);
}

int PeopleModel::addMany(const QString &text, const QString &category)
{
    static const QRegularExpression separators(QStringLiteral("[\\s,;]+"));
    QStringList logins;
    for (const QString &entry : text.split(separators, Qt::SkipEmptyParts)) {
        const QString login = Forgejo::normalizeLogin(entry);
        if (!login.isEmpty()) {
            logins << login;
        }
    }
    return store(logins, category);
}

int PeopleModel::store(const QStringList &logins, const QString &category)
{
    const bool remove = category.isEmpty() || category == QLatin1String("contributor");
    QSqlQuery q;
    q.prepare(remove ? QStringLiteral("DELETE FROM people WHERE login = ?") : QStringLiteral("INSERT OR REPLACE INTO people (login, category) VALUES (?, ?)"));
    int count = 0;
    QSqlDatabase::database().transaction();
    for (const QString &login : logins) {
        q.addBindValue(login);
        if (!remove) {
            q.addBindValue(category);
        }
        if (exec(q)) {
            ++count;
        }
    }
    QSqlDatabase::database().commit();
    reload();
    return count;
}

QString PeopleModel::categoryName(const QString &category, bool group) const
{
    if (category == QLatin1String("team")) {
        return i18nc("author category", "Team");
    }
    if (category == QLatin1String("company")) {
        return i18nc("author category", "Company");
    }
    if (category == QLatin1String("partner")) {
        return group ? i18nc("author category", "Partners") : i18nc("author category", "Partner");
    }
    if (category == QLatin1String("bot")) {
        return group ? i18nc("author category", "Bots") : i18nc("author category", "Bot");
    }
    return group ? i18nc("author category", "Contributors") : i18nc("author category", "Contributor");
}
