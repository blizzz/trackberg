// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoroTask>
#include <QJsonObject>
#include <QQmlEngine>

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

Q_SIGNALS:
    void settingsChanged();
    void jobsChanged();
    void checksChanged();
    void finished(const QString &owner, const QString &repo, int number);

private:
    struct Reply {
        QJsonObject data;
        QString error;
        // the step that failed: 1 connect, 2 owner, 3 refused, 0 none
        int failedStep = 0;
    };

    QCoro::Task<Reply> send(QJsonObject request);
    QCoro::Task<> work();
    QCoro::Task<> doCheck();
    void setJob(const QString &key, const QString &state, const QString &error = {});

    QList<QJsonObject> m_queue;
    QVariantMap m_jobs;
    QVariantList m_checks;
    bool m_working = false;
    bool m_checking = false;
};
