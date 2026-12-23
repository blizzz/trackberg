// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

qint64 Sync::ts(const QJsonValue &v)
{
    return QDateTime::fromString(v.toString(), Qt::ISODate).toSecsSinceEpoch();
}

bool Sync::isBot(const QJsonObject &actor)
{
    return actor.value(QStringLiteral("__typename")).toString() == QLatin1String("Bot")
        || actor.value(QStringLiteral("login")).toString().endsWith(QLatin1String("[bot]"));
}

namespace
{
QVariant tsOrNull(const QJsonValue &v)
{
    return v.isString() ? QVariant(Sync::ts(v)) : QVariant(QMetaType::fromType<qint64>());
}

// earliest entry of `connection` by someone other than the author and not a bot
QVariant firstByOther(const QJsonObject &node, const QString &connection, const QString &dateField, const QString &author)
{
    const auto entries = node.value(connection).toObject().value(QStringLiteral("nodes")).toArray();
    for (const auto &e : entries) {
        const auto entry = e.toObject();
        const auto who = entry.value(QStringLiteral("author")).toObject();
        if (entry.value(dateField).isString() && !Sync::isBot(who) && who.value(QStringLiteral("login")).toString() != author) {
            return Sync::ts(entry.value(dateField));
        }
    }
    return QVariant(QMetaType::fromType<qint64>());
}

// comments and reviews by others than the author, bots and ghosts
bool storeParticipation(QSqlQuery &part, int repoId, int number, const QString &author, const QJsonObject &n)
{
    const QList<std::pair<QString, bool>> connections{
        {QStringLiteral("comments"), false},
        {QStringLiteral("lastComments"), false},
        {QStringLiteral("reviews"), true},
        {QStringLiteral("lastReviews"), true},
    };
    for (const auto &[connection, review] : connections) {
        const auto entries = n.value(connection).toObject().value(QStringLiteral("nodes")).toArray();
        for (const auto &e : entries) {
            const auto entry = e.toObject();
            const auto who = entry.value(QStringLiteral("author")).toObject();
            const QString login = who.value(QStringLiteral("login")).toString();
            const auto at = entry.value(review ? QStringLiteral("submittedAt") : QStringLiteral("createdAt"));
            if (login.isEmpty() || Sync::isBot(who) || login.compare(author, Qt::CaseInsensitive) == 0 || !at.isString()) {
                continue;
            }
            part.addBindValue(repoId);
            part.addBindValue(number);
            part.addBindValue(login);
            part.addBindValue(review ? entry.value(QStringLiteral("state")).toString() : QStringLiteral("comment"));
            part.addBindValue(Sync::ts(at));
            if (!part.exec()) {
                qWarning() << "Storing participation failed:" << part.lastError().text();
                return false;
            }
        }
    }
    return true;
}

void prepareText(QSqlQuery &text)
{
    text.prepare(QStringLiteral("INSERT OR REPLACE INTO item_text (rowid, body) VALUES (?, ?)"));
}

bool storeText(QSqlQuery &text, int repoId, const QJsonObject &n)
{
    if (!n.contains(QStringLiteral("body"))) {
        return true;
    }
    // hints of issue templates, invisible on the website
    static const QRegularExpression hidden(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
    text.addBindValue(Sync::textKey(repoId, n.value(QStringLiteral("number")).toInt()));
    text.addBindValue(n.value(QStringLiteral("body")).toString(QStringLiteral("")).left(65536).remove(hidden));
    if (!text.exec()) {
        qWarning() << "Storing description failed:" << text.lastError().text();
        return false;
    }
    return true;
}

bool storeNode(QSqlQuery &item, QSqlQuery &delLabels, QSqlQuery &label, QSqlQuery &part, int repoId, bool isPr, const QJsonObject &n)
{
    const auto authorObj = n.value(QStringLiteral("author")).toObject();
    const QString author = authorObj.isEmpty() ? QStringLiteral("ghost") : authorObj.value(QStringLiteral("login")).toString();
    const bool open = n.value(QStringLiteral("state")).toString() == QLatin1String("OPEN");

    const QVariant firstReview = firstByOther(n, QStringLiteral("reviews"), QStringLiteral("submittedAt"), author);
    const QVariant firstReply = firstByOther(n, QStringLiteral("comments"), QStringLiteral("createdAt"), author);

    const int number = n.value(QStringLiteral("number")).toInt();
    item.addBindValue(repoId);
    item.addBindValue(number);
    item.addBindValue(isPr);
    item.addBindValue(author);
    item.addBindValue(!authorObj.isEmpty() && Sync::isBot(authorObj));
    item.addBindValue(Sync::ts(n.value(QStringLiteral("createdAt"))));
    item.addBindValue(open ? QVariant(QMetaType::fromType<qint64>()) : tsOrNull(n.value(QStringLiteral("closedAt"))));
    item.addBindValue(tsOrNull(n.value(QStringLiteral("mergedAt"))));
    item.addBindValue(Sync::ts(n.value(QStringLiteral("updatedAt"))));
    item.addBindValue(firstReview);
    item.addBindValue(firstReply);
    item.addBindValue(n.value(QStringLiteral("title")).toString());
    item.addBindValue(n.value(QStringLiteral("isDraft")).toBool());
    if (!item.exec()) {
        qWarning() << "Storing item failed:" << item.lastError().text();
        return false;
    }

    if (!storeParticipation(part, repoId, number, author, n)) {
        return false;
    }
    delLabels.addBindValue(repoId);
    delLabels.addBindValue(number);
    if (!delLabels.exec()) {
        return false;
    }
    const auto labels = n.value(QStringLiteral("labels")).toObject().value(QStringLiteral("nodes")).toArray();
    for (const auto &l : labels) {
        label.addBindValue(repoId);
        label.addBindValue(number);
        label.addBindValue(l.toObject().value(QStringLiteral("name")).toString());
        if (!label.exec()) {
            return false;
        }
    }
    return true;
}
}

void Sync::saveWatermark(QSqlDatabase db, int repoId, bool isPr, qint64 watermark)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE sync_state SET watermark = ? WHERE repo_id = ? AND is_pr = ?"));
    q.addBindValue(watermark);
    q.addBindValue(repoId);
    q.addBindValue(isPr);
    q.exec();
}

Sync::Page Sync::applyPage(QSqlDatabase db, int repoId, bool isPr, State &state, const QJsonObject &data)
{
    Page page;
    const auto repository = data.value(QStringLiteral("repository"));
    if (!repository.isObject()) {
        page.result = Page::NotFound;
        return page;
    }
    const auto repoObj = repository.toObject();
    const auto conn = repoObj.value(isPr ? QStringLiteral("pullRequests") : QStringLiteral("issues")).toObject();
    const auto nodes = conn.value(QStringLiteral("nodes")).toArray();
    const auto pageInfo = conn.value(QStringLiteral("pageInfo")).toObject();

    db.transaction();
    QSqlQuery item(db), delLabels(db), label(db), part(db), text(db);
    prepareText(text);
    item.prepare(QStringLiteral("INSERT OR REPLACE INTO items (repo_id, number, is_pr, author, author_is_bot, created_at, closed_at, merged_at, updated_at, first_review_at, first_reply_at, title, is_draft) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    delLabels.prepare(QStringLiteral("DELETE FROM item_labels WHERE repo_id = ? AND number = ?"));
    label.prepare(QStringLiteral("INSERT OR IGNORE INTO item_labels (repo_id, number, label) VALUES (?,?,?)"));
    part.prepare(QStringLiteral("INSERT OR IGNORE INTO participation (repo_id, number, login, kind, at) VALUES (?,?,?,?,?)"));
    bool reachedWatermark = false;
    qint64 newest = state.newest;
    for (const auto &v : nodes) {
        const auto n = v.toObject();
        const qint64 updated = ts(n.value(QStringLiteral("updatedAt")));
        if (state.fullDone && updated < state.watermark) {
            reachedWatermark = true;
            break;
        }
        newest = std::max(newest, updated);
        if (!storeNode(item, delLabels, label, part, repoId, isPr, n) || !storeText(text, repoId, n)) {
            db.rollback();
            page.result = Page::StoreFailed;
            return page;
        }
        page.stored = true;
    }

    page.hasNext = pageInfo.value(QStringLiteral("hasNextPage")).toBool() && !reachedWatermark;
    const QString cursor = pageInfo.value(QStringLiteral("endCursor")).toString();
    QSqlQuery save(db);
    if (!state.fullDone) {
        save.prepare(QStringLiteral("UPDATE sync_state SET cursor = ?, full_done = ? WHERE repo_id = ? AND is_pr = ?"));
        save.addBindValue(cursor);
        save.addBindValue(!page.hasNext);
    } else if (!page.hasNext && newest > 0) {
        save.prepare(QStringLiteral("UPDATE sync_state SET watermark = ? WHERE repo_id = ? AND is_pr = ?"));
        save.addBindValue(newest);
    }
    if (!save.lastQuery().isEmpty()) {
        save.addBindValue(repoId);
        save.addBindValue(isPr);
        save.exec();
    }
    if (repoObj.contains(QStringLiteral("issueTotal"))) {
        QSqlQuery totals(db);
        totals.prepare(QStringLiteral("UPDATE repos SET issue_total = ?, pr_total = ? WHERE id = ?"));
        totals.addBindValue(repoObj.value(QStringLiteral("issueTotal")).toObject().value(QStringLiteral("totalCount")).toInt());
        totals.addBindValue(repoObj.value(QStringLiteral("prTotal")).toObject().value(QStringLiteral("totalCount")).toInt());
        totals.addBindValue(repoId);
        totals.exec();
    }
    db.commit();

    state.cursor = cursor;
    state.newest = newest;
    return page;
}

qint64 Sync::textKey(int repoId, int number)
{
    return (qint64(repoId) << 32) | number;
}

bool Sync::applyBodies(QSqlDatabase db, int repoId, bool isPr, const QJsonArray &nodes, const QString &cursor, bool done)
{
    db.transaction();
    QSqlQuery text(db);
    prepareText(text);
    bool ok = std::all_of(nodes.cbegin(), nodes.cend(), [&](const QJsonValue &n) {
        return storeText(text, repoId, n.toObject());
    });
    QSqlQuery state(db);
    state.prepare(QStringLiteral("UPDATE sync_state SET bodies_cursor = ?, bodies_done = ? WHERE repo_id = ? AND is_pr = ?"));
    state.addBindValue(cursor);
    state.addBindValue(done);
    state.addBindValue(repoId);
    state.addBindValue(isPr);
    ok = ok && state.exec();
    if (!ok || !db.commit()) {
        db.rollback();
        return false;
    }
    return true;
}
