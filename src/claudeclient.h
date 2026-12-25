// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QJsonObject>
#include <QQmlEngine>
#include <QTimer>

// talks to trackberg-claude, which runs Claude Code as another local account (see README)
class ClaudeClient : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Claude)
    QML_SINGLETON
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString account READ account WRITE setAccount NOTIFY settingsChanged)
    Q_PROPERTY(QString socketName READ socketName WRITE setSocketName NOTIFY settingsChanged)
    // key() -> {state: "queued" | "running" | "error", error}
    Q_PROPERTY(QVariantMap jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY checksChanged)
    // [{title, ok, detail}]
    Q_PROPERTY(QVariantList checks READ checks NOTIFY checksChanged)
    // key() -> the service's job summary: status (running, waiting-user, waiting-quota, failed, done, cancelled), stage, stageName, stageCount, round,
    // maxRounds, question, error, retryAt, outputDir
    Q_PROPERTY(QVariantMap implementations READ implementations NOTIFY implementationsChanged)
    // whether the service runs Claude with FullAccess, which Implement needs; known after the first status reply
    Q_PROPERTY(bool fullAccess READ fullAccess NOTIFY implementationsChanged)
    // [{name, prompt}]; the first stage implements, the last one commits, the others review
    Q_PROPERTY(QVariantList implementStages READ implementStages WRITE setImplementStages NOTIFY settingsChanged)
    Q_PROPERTY(int implementMaxRounds READ implementMaxRounds WRITE setImplementMaxRounds NOTIFY settingsChanged)

public:
    explicit ClaudeClient(QObject *parent = nullptr);

    bool enabled() const;
    void setEnabled(bool enabled);
    QString account() const;
    void setAccount(const QString &account);
    QString socketName() const;
    void setSocketName(const QString &name);
    QVariantMap jobs() const;
    bool checking() const;
    QVariantList checks() const;
    QVariantMap implementations() const;
    bool fullAccess() const;
    QVariantList implementStages() const;
    // stages equal to the defaults clear the setting, so later default changes arrive
    void setImplementStages(const QVariantList &stages);
    int implementMaxRounds() const;
    void setImplementMaxRounds(int rounds);

    // `owner` is "host/owner" outside GitHub, also in result() and finished()
    Q_INVOKABLE static QString key(const QString &owner, const QString &repo, int number);
    // request as in ClaudeCore::parse; returns an error, or an empty string when queued
    Q_INVOKABLE QString run(const QVariantMap &request);
    Q_INVOKABLE QVariantMap result(const QString &owner, const QString &repo, int number) const;
    Q_INVOKABLE void check();
    // kind "analyze" or "review"; prompt() is the user's setting, or the default
    Q_INVOKABLE static QString defaultPrompt(const QString &kind);
    Q_INVOKABLE QString prompt(const QString &kind) const;
    Q_INVOKABLE bool customPrompt(const QString &kind) const;
    // text equal to the default clears the setting, so later default changes arrive
    Q_INVOKABLE void setPrompt(const QString &kind, const QString &text);

    Q_INVOKABLE static QVariantList defaultImplementStages();
    // request as for run(), without kind; the stages and round limit come from the settings. Returns an error, or an empty string when sent
    Q_INVOKABLE QString implement(QVariantMap request);
    // lets Claude continue an open pull request, request.mode as in Implement::followUpStages(); returns an error or nothing
    Q_INVOKABLE QString followUp(QVariantMap request);
    Q_INVOKABLE void answerImplementation(const QString &host, const QString &owner, const QString &repo, int number, const QString &answer);
    Q_INVOKABLE void cancelImplementation(const QString &host, const QString &owner, const QString &repo, int number);
    Q_INVOKABLE void resumeImplementation(const QString &host, const QString &owner, const QString &repo, int number);
    Q_INVOKABLE void refreshImplementations();
    // owner as in key(); -1 when the repository is not in Trackberg's database
    Q_INVOKABLE static int repoId(const QString &owner, const QString &repo);

Q_SIGNALS:
    void settingsChanged();
    void jobsChanged();
    void checksChanged();
    void implementationsChanged();
    void finished(const QString &owner, const QString &repo, int number);
    // a command for an implementation failed
    void implementationError(const QString &key, const QString &error);
    // the notification of an implementation was clicked
    void openRequested(const QString &owner, const QString &repo, int number);

private:
    QString startJob(QVariantMap request);
    struct Reply {
        QJsonObject data;
        QString error;
        // the step that failed: 1 connect, 2 owner, 3 refused, 0 none
        int failedStep = 0;
    };

    QCoro::Task<Reply> send(QJsonObject request);
    // why the service cannot handle a request for a repository outside GitHub, empty when it can
    QCoro::Task<QString> hostError(QJsonObject request);
    QCoro::Task<> work();
    QCoro::Task<> doCheck();
    void setJob(const QString &key, const QString &state, const QString &error = {});
    QCoro::Task<> command(QJsonObject request);
    QCoro::Task<> doRefresh();
    void notify(const QVariantMap &job);

    QList<QJsonObject> m_queue;
    QVariantMap m_jobs;
    QVariantList m_checks;
    bool m_working = false;
    bool m_checking = false;
    QVariantMap m_implementations;
    bool m_fullAccess = false;
    bool m_refreshing = false;
    bool m_refreshed = false;
    QTimer m_poll;
};
