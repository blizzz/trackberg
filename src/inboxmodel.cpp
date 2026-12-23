// SPDX-License-Identifier: GPL-3.0-or-later
#include "inboxmodel.h"

#include <KLocalizedString>
#include <QDateTime>
#include <QSqlDatabase>

InboxModel::InboxModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_loadTimer.setSingleShot(true);
    m_loadTimer.setInterval(0);
    connect(&m_loadTimer, &QTimer::timeout, this, &InboxModel::reload);
    connect(this, &InboxModel::inputChanged, &m_loadTimer, qOverload<>(&QTimer::start));
    m_loadTimer.start();
}

QList<Inbox::Thread> InboxModel::loadThreads() const
{
    return Inbox::load(QSqlDatabase::database());
}

void InboxModel::reload()
{
    const auto scope = Stats::filterFromVariant(m_repoIds, m_filter);
    m_all.clear();
    auto threads = loadThreads();
    Inbox::enrich(threads);
    Inbox::categorize(threads, Stats::people(QSqlDatabase::database()));
    for (const auto &t : threads) {
        if (Inbox::inScope(t, scope)) {
            m_all << t;
        }
    }
    apply();
    Q_EMIT loaded();
}

void InboxModel::apply()
{
    m_unchecked = 0;
    if (Inbox::usesItemData(m_saved) || Inbox::usesItemData(m_search)) {
        m_unchecked = std::count_if(m_all.cbegin(), m_all.cend(), [](const Inbox::Thread &t) {
            return !t.known && (t.type == QLatin1String("PullRequest") || t.type == QLatin1String("Issue"));
        });
    }
    Q_EMIT applied();
    QList<Inbox::Thread> filtered;
    for (const auto &t : std::as_const(m_all)) {
        if (Inbox::matches(t, m_saved) && Inbox::matches(t, m_search)) {
            filtered << t;
        }
    }
    QStringList from, to;
    for (const auto &t : std::as_const(m_threads)) {
        from << t.id;
    }
    for (const auto &t : std::as_const(filtered)) {
        to << t.id;
    }
    // no model reset: it would scroll the list back to the top
    const auto d = Inbox::diff(from, to);
    for (int i : d.removals) {
        beginRemoveRows({}, i, i);
        m_threads.removeAt(i);
        endRemoveRows();
    }
    for (int i : d.insertions) {
        beginInsertRows({}, i, i);
        m_threads.insert(i, filtered[i]);
        endInsertRows();
    }
    // moves, not a layout change: the ListView keeps its current row on the same thread (keyboard actions act on it)
    for (int i = 0; d.reordered && i < filtered.size(); ++i) {
        if (m_threads[i].id == filtered[i].id) {
            continue;
        }
        int j = i + 1;
        while (m_threads[j].id != filtered[i].id) {
            ++j;
        }
        beginMoveRows({}, j, j, {}, i);
        m_threads.move(j, i);
        endMoveRows();
    }
    m_threads = filtered;
    if (!m_threads.isEmpty()) {
        Q_EMIT dataChanged(index(0), index(m_threads.size() - 1));
    }
}

QString InboxModel::query() const
{
    return m_query;
}

void InboxModel::setQuery(const QString &query)
{
    if (m_query == query) {
        return;
    }
    m_query = query;
    m_saved = Inbox::parse(query);
    apply();
    Q_EMIT queryChanged();
}

QString InboxModel::searchText() const
{
    return m_searchText;
}

void InboxModel::setSearchText(const QString &text)
{
    if (m_searchText == text) {
        return;
    }
    m_searchText = text;
    m_search = Inbox::parse(text);
    // a half-typed qualifier must not empty the list
    if (m_search.error != Inbox::Query::NoError) {
        m_search.alternatives.clear();
    }
    apply();
    Q_EMIT queryChanged();
}

QString InboxModel::errorText(const QString &query)
{
    return errorText(Inbox::parse(query));
}

QString InboxModel::errorText(const Inbox::Query &q)
{
    switch (q.error) {
    case Inbox::Query::NoError:
        return {};
    case Inbox::Query::UnknownQualifier:
        return i18n("Unknown qualifier \"%1:\". Use repo:, org:, reason:, author:, from:, label: or is:", q.errorArg);
    case Inbox::Query::MissingValue:
        return i18n("\"%1:\" needs a value", q.errorArg);
    case Inbox::Query::UnsupportedIs:
        return i18n("\"is:%1\" is not supported. Use is:pr, is:issue, is:release, is:open, is:draft, is:closed, is:merged or is:unread", q.errorArg);
    case Inbox::Query::UnsupportedFrom:
        return i18n("\"from:%1\" is not supported. Use from:team, from:company, from:partner, from:contributor or from:bot", q.errorArg);
    case Inbox::Query::DanglingOr:
        return i18n("OR needs a condition on both sides");
    }
    return {};
}

QString InboxModel::queryError() const
{
    const QString saved = errorText(m_query);
    return saved.isEmpty() ? errorText(m_searchText) : saved;
}

int InboxModel::uncheckedCount() const
{
    return m_unchecked;
}

int InboxModel::totalCount() const
{
    return m_all.size();
}

QStringList InboxModel::threadIds() const
{
    QStringList ids;
    for (const auto &t : m_threads) {
        ids << t.id;
    }
    return ids;
}

QStringList InboxModel::urlsOf(const QStringList &threadIds) const
{
    QStringList urls;
    for (const auto &t : m_threads) {
        if (threadIds.contains(t.id)) {
            urls << Inbox::htmlUrl(t);
        }
    }
    return urls;
}

QVariantList InboxModel::missingItems() const
{
    QVariantList list;
    for (const auto &t : m_all) {
        if (Inbox::needsRemote(t)) {
            list << QVariantMap{{QStringLiteral("host"), t.host}, {QStringLiteral("owner"), t.owner}, {QStringLiteral("repo"), t.repo}, {QStringLiteral("number"), t.number}, {QStringLiteral("key"), Inbox::remoteKey(t)}};
        }
    }
    return list;
}

int InboxModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_threads.size();
}

QVariant InboxModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    const auto &t = m_threads[index.row()];
    switch (role) {
    case ThreadIdRole:
        return t.id;
    case TitleRole:
        return t.title;
    case RepoRole:
        return QStringLiteral("%1/%2").arg(t.owner, t.repo);
    case RepoIdRole:
        return t.repoId;
    case NumberRole:
        return t.number;
    case TypeRole:
        return t.type;
    case IsPrRole:
        return t.type == QLatin1String("PullRequest");
    case ReasonRole:
        return t.reason;
    case UpdatedRole:
        return QDateTime::fromSecsSinceEpoch(t.activity);
    case KnownRole:
        return t.known;
    case ItemStateRole:
        return t.state;
    case AuthorRole:
        return t.author;
    case IsBotRole:
        return t.isBot;
    case LabelsRole:
        return t.labels;
    case UrlRole:
        return Inbox::htmlUrl(t);
    case UnreadRole:
        return t.unread;
    case HostRole:
        return t.host;
    case OpensInAppRole:
        return (t.type == QLatin1String("PullRequest") || t.type == QLatin1String("Issue")) && t.repoId > 0 && t.number > 0;
    }
    return {};
}

QHash<int, QByteArray> InboxModel::roleNames() const
{
    return {
        {ThreadIdRole, "threadId"},
        {TitleRole, "title"},
        {RepoRole, "repo"},
        {RepoIdRole, "repoId"},
        {NumberRole, "number"},
        {TypeRole, "type"},
        {IsPrRole, "isPr"},
        {ReasonRole, "reason"},
        {UpdatedRole, "updated"},
        {KnownRole, "known"},
        {ItemStateRole, "itemState"},
        {AuthorRole, "author"},
        {IsBotRole, "isBot"},
        {LabelsRole, "labels"},
        {UrlRole, "url"},
        {UnreadRole, "unread"},
        {HostRole, "host"},
        {OpensInAppRole, "opensInApp"},
    };
}
