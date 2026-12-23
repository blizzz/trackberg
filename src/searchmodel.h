// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "inboxmodel.h"

// everything Trackberg knows locally: items of all buckets and notifications; `repoIds`, `filter` and `query` are not used
class SearchModel : public InboxModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(QString textError READ textError NOTIFY textChanged)
    // both or neither: any type
    Q_PROPERTY(bool issues MEMBER m_issues NOTIFY typesChanged)
    Q_PROPERTY(bool pullRequests MEMBER m_pullRequests NOTIFY typesChanged)
    Q_PROPERTY(bool inDescriptions MEMBER m_inDescriptions NOTIFY typesChanged)
    // also list notifications that belong to no item of the buckets (releases, other repositories)
    Q_PROPERTY(bool includeNotifications MEMBER m_includeNotifications NOTIFY typesChanged)

public:
    // where a row that only matches in its description was found, else empty
    static constexpr int SnippetRole = OpensInAppRole + 1;

    explicit SearchModel(QObject *parent = nullptr);

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString text() const;
    void setText(const QString &text);
    QString textError() const;

Q_SIGNALS:
    void textChanged();
    void typesChanged();

protected:
    QList<Inbox::Thread> loadThreads() const override;
    void apply() override;

private:
    QString m_text;
    QString m_textError;
    // a search per keystroke would make typing lag on large databases
    QTimer m_applyTimer;
    bool m_issues = false;
    bool m_pullRequests = false;
    bool m_includeNotifications = true;
    bool m_inDescriptions = true;
    // rows from here on only match in their description
    qsizetype m_firstInBody = 0;
};
