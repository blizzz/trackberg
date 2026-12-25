// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "forgejoclient.h"
#include "githubclient.h"
#include "inbox.h"
#include "sync.h"

#include <QQmlEngine>
#include <QSet>
#include <QTimer>

#include <array>

class Syncer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY statusChanged)
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY hasTokenChanged)
    // a sync can be started now: GitHub and Forgejo repositories sync independently
    Q_PROPERTY(bool canSync READ canSync NOTIFY canSyncChanged)
    // { host, hasToken } of every Forgejo instance with a repository in a bucket or a token
    Q_PROPERTY(QVariantList forgejoHosts READ forgejoHosts NOTIFY forgejoHostsChanged)
    Q_PROPERTY(QString forgejoKeychainError READ forgejoKeychainError NOTIFY forgejoHostsChanged)
    Q_PROPERTY(QString keychainError READ keychainError NOTIFY keychainErrorChanged)
    Q_PROPERTY(int intervalMinutes READ intervalMinutes WRITE setIntervalMinutes NOTIFY intervalMinutesChanged)
    Q_PROPERTY(QVariantMap repoStates READ repoStates NOTIFY repoStatesChanged)

public:
    explicit Syncer(QObject *parent = nullptr);

    bool running() const;
    QString status() const;
    // some repository failed in the current or last run
    bool failed() const;
    bool hasToken() const;
    bool canSync() const;
    QVariantList forgejoHosts() const;
    QString forgejoKeychainError() const;
    QString keychainError() const;
    int intervalMinutes() const;
    void setIntervalMinutes(int minutes);
    QVariantMap repoStates() const;

    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void setToken(const QString &token);
    // an empty token removes the stored one; returns false when the address is invalid
    Q_INVOKABLE bool setForgejoToken(const QString &address, const QString &token);
    // moves an instance to another address once the server there knows one of its repositories
    Q_INVOKABLE void changeForgejoHost(const QString &from, const QString &address);
    Q_INVOKABLE void validateRepo(const QString &fullName);
    Q_INVOKABLE QString repoStatusText(int repoId) const;
    // returns the request id that titlesFetched carries
    Q_INVOKABLE int fetchTitles(const QVariantList &items);
    Q_INVOKABLE void fetchDetails(int repoId, int number);
    Q_INVOKABLE void fetchInboxItems(const QVariantList &items);
    Q_INVOKABLE void fetchUser(const QString &login);
    // changed files of a pull request at base and head, for Claude reviews of repositories its account cannot clone
    Q_INVOKABLE void fetchPrFiles(const QString &host, const QString &owner, const QString &name, int number, const QString &baseOid, const QString &headOid);
    // CI check results of a commit, for Claude reviews
    Q_INVOKABLE void fetchChecks(const QString &host, const QString &owner, const QString &name, int number, const QString &headOid);
    // an open pull request with its newest comments and unresolved review threads as they are now, for a follow-up by Claude
    Q_INVOKABLE void fetchFollowUp(const QString &host, const QString &owner, const QString &name, int number);

Q_SIGNALS:
    void runningChanged();
    void statusChanged();
    void hasTokenChanged();
    void forgejoHostsChanged();
    void canSyncChanged();
    void forgejoHostMoved(const QString &from, const QString &error);
    void keychainErrorChanged();
    void intervalMinutesChanged();
    void repoStatesChanged();
    void dataChanged();
    void repoValidated(const QString &input, bool ok, const QString &address, const QString &error);
    void titlesFetched(int request, const QString &error);
    void detailsLoaded(int repoId, int number, const QVariantMap &details, const QString &error);
    void inboxItemsFetched();
    void userLoaded(const QString &login, const QVariantMap &user, const QString &error);
    // `owner` is "host/owner" outside GitHub, also in checksLoaded()
    void prFilesLoaded(const QString &owner, const QString &name, int number, const QString &headOid, const QVariantList &files, bool truncated, const QString &error);
    void followUpLoaded(const QString &owner, const QString &name, int number, const QVariantMap &item, const QString &error);
    void checksLoaded(const QString &owner, const QString &name, int number, const QString &headOid, const QVariantList &checks, const QString &error);

private:
    struct Repo {
        int id;
        QString host;
        QString owner;
        QString name;
    };

    // separate, so a slow server or a first sync of hours does not hold up GitHub
    enum PoolKind { GithubPool, ForgejoPool };
    struct Pool {
        QList<Repo> queue;
        // failed repositories of this run
        QSet<int> errors;
        int total = 0;
        int done = 0;
        int workers = 0;
    };

    QCoro::Task<> worker(PoolKind kind);
    void showProgress();
    QCoro::Task<QString> syncConnection(Repo repo, bool isPr);
    QCoro::Task<QString> syncForgejo(Repo repo, bool isPr);
    // sync_state of one connection, created on the first run
    Sync::State readState(int repoId, bool isPr);
    void pageStored(int repoId, bool stored, int pages);
    // once per repository: draft flags of open PRs synced before is_draft existed
    QCoro::Task<QString> syncDrafts(Repo repo);
    // once per repository: descriptions of items synced before they were stored
    QCoro::Task<QString> syncBodies(Repo repo);
    QCoro::Task<> doValidate(QString fullName);
    QCoro::Task<> doFetchTitles(int request, QVariantList items);
    QCoro::Task<> doFetchDetails(int repoId, int number);
    QCoro::Task<> doChangeForgejoHost(QString from, QString address);
    // host of an address typed by the user, empty when invalid
    static QString hostFromAddress(const QString &address);
    // `replaces`: instance whose token is removed once this one is safely stored
    void storeForgejoToken(const QString &host, const QString &token, const QString &replaces = {});
    QCoro::Task<> doFetchForgejoDetails(Repo repo, int number);
    QStringList forgejoHostNames() const;
    void keychainRead();
    static Repo repoById(int repoId);
    QCoro::Task<> doFetchInboxItems(QVariantList items);
    QCoro::Task<> doFetchForgejoInboxItems(QVariantList items);
    static Inbox::RemoteItem remoteItem(const QJsonObject &node);
    QCoro::Task<> doFetchUser(QString login);
    QCoro::Task<> doFetchPrFiles(QString owner, QString name, int number, QString baseOid, QString headOid);
    QCoro::Task<> doFetchForgejoPrFiles(QString host, QString owner, QString name, int number, QString baseOid, QString headOid);
    QCoro::Task<> doFetchForgejoChecks(QString host, QString owner, QString name, int number, QString headOid);
    QCoro::Task<> doFetchFollowUp(QString owner, QString name, int number);
    QCoro::Task<> doFetchForgejoFollowUp(QString host, QString owner, QString name, int number);
    QCoro::Task<> doFetchChecks(QString owner, QString name, int number, QString headOid);
    void setStatus(const QString &status);
    void setKeychainError(const QString &error);
    void loadRepoStates();
    void setRepoState(int repoId, const QString &state = {});

    GithubClient m_client;
    ForgejoClient &m_forgejo = *ForgejoClient::shared();
    QTimer m_timer;
    std::array<Pool, 2> m_pools;
    bool m_dirty = false;
    int m_titlesRequest = 0;
    // profiles by lowercased login, for this session
    QHash<QString, QVariantMap> m_users;
    QString m_status;
    QVariantMap m_repoStates;
    bool m_fetchingInboxItems = false;
    bool m_fetchingForgejoInboxItems = false;
    QString m_keychainError;
    QString m_forgejoKeychainError;
    int m_keychainJobs = 0;
};
