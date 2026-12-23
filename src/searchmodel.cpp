// SPDX-License-Identifier: GPL-3.0-or-later
#include "searchmodel.h"

#include <QSqlDatabase>

SearchModel::SearchModel(QObject *parent)
    : InboxModel(parent)
{
    m_applyTimer.setSingleShot(true);
    m_applyTimer.setInterval(100);
    connect(&m_applyTimer, &QTimer::timeout, this, &SearchModel::apply);
    connect(this, &SearchModel::typesChanged, this, &SearchModel::apply);
}

QString SearchModel::text() const
{
    return m_text;
}

void SearchModel::setText(const QString &text)
{
    if (m_text == text) {
        return;
    }
    m_text = text;
    const auto query = Inbox::parseSearch(text);
    m_textError = errorText(query);
    // a half-typed qualifier keeps the previous result
    if (query.error == Inbox::Query::NoError) {
        m_search = query;
        m_applyTimer.start();
    }
    Q_EMIT textChanged();
}

QString SearchModel::textError() const
{
    return m_textError;
}

QVariant SearchModel::data(const QModelIndex &index, int role) const
{
    if (role != SnippetRole) {
        return InboxModel::data(index, role);
    }
    return index.row() < m_firstInBody ? QString() : Inbox::snippet(QSqlDatabase::database(), m_threads[index.row()], m_search);
}

QHash<int, QByteArray> SearchModel::roleNames() const
{
    auto names = InboxModel::roleNames();
    names.insert(SnippetRole, "snippet");
    return names;
}

QList<Inbox::Thread> SearchModel::loadThreads() const
{
    return Inbox::loadEverything(QSqlDatabase::database());
}

void SearchModel::apply()
{
    m_search.bodies.clear();
    auto withBodies = m_search;
    if (m_inDescriptions) {
        Inbox::findInBodies(QSqlDatabase::database(), withBodies);
    }
    QList<Inbox::Thread> filtered, inBody;
    for (const auto &t : std::as_const(m_all)) {
        const bool typeOk = m_issues == m_pullRequests ? !m_issues || t.type == QLatin1String("Issue") || t.type == QLatin1String("PullRequest")
                                                       : t.type == (m_issues ? QLatin1String("Issue") : QLatin1String("PullRequest"));
        const bool isItem = t.known && t.repoId > 0;
        if (typeOk && (m_includeNotifications || isItem)) {
            if (Inbox::matches(t, m_search)) {
                filtered << t;
            } else if (!withBodies.bodies.isEmpty() && Inbox::matches(t, withBodies)) {
                inBody << t;
            }
        }
    }
    m_firstInBody = filtered.size();
    filtered << inBody;
    const bool sameRows = std::equal(filtered.cbegin(), filtered.cend(), m_threads.cbegin(), m_threads.cend(), [](const Inbox::Thread &a, const Inbox::Thread &b) {
        return a.number == b.number && a.type == b.type && a.repo == b.repo && a.owner == b.owner && a.host == b.host && (a.known || a.id == b.id);
    });
    if (sameRows) {
        m_threads = filtered;
        if (!m_threads.isEmpty()) {
            Q_EMIT dataChanged(index(0), index(m_threads.size() - 1));
        }
        return;
    }
    beginResetModel();
    m_threads = filtered;
    endResetModel();
}
