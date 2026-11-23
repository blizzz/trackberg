// SPDX-License-Identifier: GPL-3.0-or-later
#include "itemlistmodel.h"

#include <QDateTime>
#include <QSqlDatabase>

static_assert(int(ItemListModel::Kind::PrsReviewComment) == int(Stats::Kind::PrsReviewComment), "ItemListModel::Kind must mirror Stats::Kind");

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
        m_all = query();
        m_loaded = true;
        applyListFilter();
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
    m_all = query();
    applyListFilter();
}

void ItemListModel::applyListFilter()
{
    QList<Stats::Item> filtered;
    for (const auto &it : std::as_const(m_all)) {
        if (Stats::matches(it, m_listFilter)) {
            filtered << it;
        }
    }
    const bool sameRows = filtered.size() == m_items.size()
        && std::equal(filtered.cbegin(), filtered.cend(), m_items.cbegin(), [](const Stats::Item &a, const Stats::Item &b) {
               return a.repoId == b.repoId && a.number == b.number;
           });
    if (sameRows) {
        m_items = filtered;
        if (!m_items.isEmpty()) {
            Q_EMIT dataChanged(index(0), index(m_items.size() - 1));
        }
        return;
    }
    beginResetModel();
    m_items = filtered;
    endResetModel();
}

int ItemListModel::totalCount() const
{
    return m_all.size();
}

QString ItemListModel::searchText() const
{
    return m_listFilter.text;
}

void ItemListModel::setSearchText(const QString &text)
{
    if (m_listFilter.text != text) {
        m_listFilter.text = text;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

QString ItemListModel::author() const
{
    return m_listFilter.author;
}

void ItemListModel::setAuthor(const QString &author)
{
    if (m_listFilter.author != author) {
        m_listFilter.author = author;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

QStringList ItemListModel::requiredLabels() const
{
    return m_listFilter.requiredLabels;
}

void ItemListModel::setRequiredLabels(const QStringList &labels)
{
    if (m_listFilter.requiredLabels != labels) {
        m_listFilter.requiredLabels = labels;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

QStringList ItemListModel::excludedLabels() const
{
    return m_listFilter.excludedLabels;
}

void ItemListModel::setExcludedLabels(const QStringList &labels)
{
    if (m_listFilter.excludedLabels != labels) {
        m_listFilter.excludedLabels = labels;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

bool ItemListModel::withoutResponse() const
{
    return m_listFilter.withoutResponse;
}

void ItemListModel::setWithoutResponse(bool without)
{
    if (m_listFilter.withoutResponse != without) {
        m_listFilter.withoutResponse = without;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

QString ItemListModel::itemType() const
{
    return m_listFilter.type;
}

void ItemListModel::setItemType(const QString &type)
{
    if (m_listFilter.type != type) {
        m_listFilter.type = type;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

QString ItemListModel::itemState() const
{
    return m_listFilter.state;
}

void ItemListModel::setItemState(const QString &state)
{
    if (m_listFilter.state != state) {
        m_listFilter.state = state;
        applyListFilter();
        Q_EMIT listFilterChanged();
    }
}

namespace
{
QVariantList orderedCounts(const QStringList &order, const QHash<QString, int> &counts)
{
    QVariantList result;
    for (const auto &name : order) {
        if (counts.value(name) > 0) {
            result << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("count"), counts.value(name)}};
        }
    }
    return result;
}

QVariantList sortedCounts(const QHash<QString, int> &counts)
{
    QList<std::pair<QString, int>> list;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        list.append({it.key(), it.value()});
    }
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });
    QVariantList result;
    for (const auto &[name, count] : list) {
        result << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("count"), count}};
    }
    return result;
}
}

QVariantList ItemListModel::labelCounts() const
{
    QHash<QString, int> counts;
    for (const auto &it : m_all) {
        for (const auto &label : it.labels) {
            ++counts[label];
        }
    }
    return sortedCounts(counts);
}

QVariantList ItemListModel::authorCounts() const
{
    QHash<QString, int> counts;
    for (const auto &it : m_all) {
        ++counts[it.author];
    }
    return sortedCounts(counts);
}

bool ItemListModel::isBot(const QString &author) const
{
    return std::any_of(m_all.cbegin(), m_all.cend(), [&](const Stats::Item &it) {
        return it.author == author && it.isBot;
    });
}

QVariantList ItemListModel::missingTitles() const
{
    QVariantList list;
    for (const auto &it : m_all) {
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
    case ItemStateRole:
        return Stats::state(it);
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
        {ItemStateRole, "itemState"},
    };
}

QVariantList ItemListModel::typeCounts() const
{
    QHash<QString, int> counts;
    for (const auto &it : m_all) {
        ++counts[it.isPr ? QStringLiteral("pr") : QStringLiteral("issue")];
    }
    return orderedCounts({QStringLiteral("issue"), QStringLiteral("pr")}, counts);
}

QVariantList ItemListModel::stateCounts() const
{
    QHash<QString, int> counts;
    for (const auto &it : m_all) {
        ++counts[Stats::state(it)];
    }
    return orderedCounts({QStringLiteral("open"), QStringLiteral("draft"), QStringLiteral("closed"), QStringLiteral("merged")}, counts);
}
