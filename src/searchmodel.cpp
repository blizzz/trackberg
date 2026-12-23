// SPDX-License-Identifier: GPL-3.0-or-later
#include "searchmodel.h"

#include <QSqlDatabase>

SearchModel::SearchModel(QObject *parent)
    : InboxModel(parent)
{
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
        apply();
    }
    Q_EMIT textChanged();
}

QString SearchModel::textError() const
{
    return m_textError;
}

QList<Inbox::Thread> SearchModel::loadThreads() const
{
    return Inbox::loadEverything(QSqlDatabase::database());
}

void SearchModel::apply()
{
    QList<Inbox::Thread> filtered;
    for (const auto &t : std::as_const(m_all)) {
        const bool typeOk = m_issues == m_pullRequests ? !m_issues || t.type == QLatin1String("Issue") || t.type == QLatin1String("PullRequest")
                                                       : t.type == (m_issues ? QLatin1String("Issue") : QLatin1String("PullRequest"));
        if (typeOk && (!m_notificationsOnly || !t.id.isEmpty()) && Inbox::matches(t, m_search)) {
            filtered << t;
        }
    }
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
