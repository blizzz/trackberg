// SPDX-License-Identifier: GPL-3.0-or-later
#include "itemlistmodel.h"

#include <QDateTime>
#include <QSqlDatabase>

static_assert(int(ItemListModel::Kind::PrsOpenAt) == int(Stats::Kind::PrsOpenAt), "ItemListModel::Kind must mirror Stats::Kind");

namespace
{
QVariant dateOrNull(qint64 ts)
{
    return ts ? QVariant(QDateTime::fromSecsSinceEpoch(ts)) : QVariant();
}
}

ItemListModel::ItemListModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_loadTimer.setSingleShot(true);
    m_loadTimer.setInterval(0);
    connect(&m_loadTimer, &QTimer::timeout, this, [this] {
        beginResetModel();
        m_items = query();
        endResetModel();
        m_loaded = true;
        Q_EMIT loadedChanged();
    });
    connect(this, &ItemListModel::inputChanged, &m_loadTimer, qOverload<>(&QTimer::start));
}

QList<Stats::Item> ItemListModel::query() const
{
    return Stats::items(QSqlDatabase::database(), Stats::filterFromVariant(m_repoIds, m_filter), m_start, m_end, static_cast<Stats::Kind>(m_kind));
}

void ItemListModel::reloadTitles()
{
    const auto fresh = query();
    if (fresh.size() != m_items.size()) {
        beginResetModel();
        m_items = fresh;
        endResetModel();
        return;
    }
    m_items = fresh;
    if (!m_items.isEmpty()) {
        Q_EMIT dataChanged(index(0), index(m_items.size() - 1), {TitleRole});
    }
}

QVariantList ItemListModel::missingTitles() const
{
    QVariantList list;
    for (const auto &it : m_items) {
        if (it.title.isEmpty()) {
            list << QVariantMap{{QStringLiteral("repoId"), it.repoId}, {QStringLiteral("number"), it.number}};
        }
    }
    return list;
}

bool ItemListModel::loaded() const
{
    return m_loaded;
}

int ItemListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QVariant ItemListModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    const auto &it = m_items[index.row()];
    switch (role) {
    case RepoIdRole:
        return it.repoId;
    case RepoRole:
        return QStringLiteral("%1/%2").arg(it.owner, it.name);
    case NumberRole:
        return it.number;
    case IsPrRole:
        return it.isPr;
    case TitleRole:
        return it.title;
    case AuthorRole:
        return it.author;
    case IsBotRole:
        return it.isBot;
    case CreatedRole:
        return dateOrNull(it.created);
    case ClosedRole:
        return dateOrNull(it.closed);
    case MergedRole:
        return dateOrNull(it.merged);
    case FirstReviewRole:
        return dateOrNull(it.firstReview);
    case FirstReplyRole:
        return dateOrNull(it.firstReply);
    case LabelsRole:
        return it.labels;
    case UrlRole:
        return QStringLiteral("https://github.com/%1/%2/%3/%4").arg(it.owner, it.name, it.isPr ? QStringLiteral("pull") : QStringLiteral("issues")).arg(it.number);
    }
    return {};
}

QHash<int, QByteArray> ItemListModel::roleNames() const
{
    return {
        {RepoIdRole, "repoId"},
        {RepoRole, "repo"},
        {NumberRole, "number"},
        {IsPrRole, "isPr"},
        {TitleRole, "title"},
        {AuthorRole, "author"},
        {IsBotRole, "isBot"},
        {CreatedRole, "created"},
        {ClosedRole, "closed"},
        {MergedRole, "merged"},
        {FirstReviewRole, "firstReview"},
        {FirstReplyRole, "firstReply"},
        {LabelsRole, "labels"},
        {UrlRole, "url"},
    };
}
