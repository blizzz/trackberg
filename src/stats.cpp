// SPDX-License-Identifier: GPL-3.0-or-later
#include "stats.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>

#include <algorithm>
#include <tuple>

namespace
{
qint64 toTs(QDate d)
{
    return QDateTime(d, QTime(0, 0), QTimeZone::UTC).toSecsSinceEpoch();
}

QString placeholders(qsizetype n)
{
    QStringList p(n, QStringLiteral("?"));
    return p.join(QLatin1Char(','));
}

const QString categorySql = QStringLiteral(
    "(CASE WHEN i.author_is_bot THEN 'bot' ELSE COALESCE((SELECT p.category FROM people p WHERE p.login = i.author), 'contributor') END)");

const QString respondedSql = QStringLiteral(
    "(CASE WHEN i.is_pr THEN COALESCE(MIN(i.first_review_at, i.first_reply_at), i.first_review_at, i.first_reply_at) ELSE i.first_reply_at END)");

QDate alignStart(QDate d, Stats::Granularity g)
{
    return g == Stats::Granularity::Week ? d.addDays(1 - d.dayOfWeek()) : QDate(d.year(), d.month(), 1);
}

QDate nextStart(QDate d, Stats::Granularity g)
{
    return g == Stats::Granularity::Week ? d.addDays(7) : d.addMonths(1);
}
}

Stats::Where Stats::filterSql(const Filter &f)
{
    Where w;
    QStringList ids;
    for (int id : f.repoIds) {
        ids << QString::number(id);
    }
    QStringList parts{QStringLiteral("i.repo_id IN (%1)").arg(ids.join(QLatin1Char(',')))};
    if (f.hideBots) {
        parts << QStringLiteral("i.author_is_bot = 0");
    }
    if (f.hideDrafts) {
        parts << QStringLiteral("NOT (i.is_draft AND i.closed_at IS NULL)");
    }
    if (!f.author.isEmpty()) {
        parts << QStringLiteral("i.author = ?");
        w.binds << f.author;
    }
    if (!f.hiddenCategories.isEmpty()) {
        parts << QStringLiteral("%1 NOT IN (%2)").arg(categorySql, placeholders(f.hiddenCategories.size()));
        for (const auto &c : f.hiddenCategories) {
            w.binds << c;
        }
    }
    if (!f.excludedAuthors.isEmpty()) {
        parts << QStringLiteral("i.author COLLATE NOCASE NOT IN (%1)").arg(placeholders(f.excludedAuthors.size()));
        for (const auto &a : f.excludedAuthors) {
            w.binds << a;
        }
    }
    const auto labelClause = QStringLiteral("EXISTS (SELECT 1 FROM item_labels l WHERE l.repo_id = i.repo_id AND l.number = i.number AND l.label COLLATE NOCASE IN (%1))");
    if (!f.includeLabels.isEmpty()) {
        parts << labelClause.arg(placeholders(f.includeLabels.size()));
        for (const auto &l : f.includeLabels) {
            w.binds << l;
        }
    }
    if (!f.excludeLabels.isEmpty()) {
        parts << QStringLiteral("NOT ") + labelClause.arg(placeholders(f.excludeLabels.size()));
        for (const auto &l : f.excludeLabels) {
            w.binds << l;
        }
    }
    w.sql = parts.join(QStringLiteral(" AND "));
    return w;
}

QString Stats::state(const Item &item)
{
    return item.merged != 0 ? QStringLiteral("merged")
        : item.closed != 0  ? QStringLiteral("closed")
        : item.isDraft      ? QStringLiteral("draft")
                            : QStringLiteral("open");
}

bool Stats::matches(const Item &item, const ListFilter &f)
{
    if (!f.type.isEmpty() && f.type != (item.isPr ? QLatin1String("pr") : QLatin1String("issue"))) {
        return false;
    }
    if (!f.state.isEmpty() && f.state != state(item)) {
        return false;
    }
    if (!f.author.isEmpty() && item.author != f.author) {
        return false;
    }
    if (f.withoutResponse && (item.firstReply != 0 || (item.isPr && item.firstReview != 0))) {
        return false;
    }
    for (const auto &label : f.requiredLabels) {
        if (!item.labels.contains(label)) {
            return false;
        }
    }
    for (const auto &label : f.excludedLabels) {
        if (item.labels.contains(label)) {
            return false;
        }
    }
    const QString text = f.text.trimmed();
    if (text.isEmpty()) {
        return true;
    }
    const QString number = text.startsWith(QLatin1Char('#')) ? text.mid(1) : text;
    return item.title.contains(text, Qt::CaseInsensitive) || item.author.contains(text, Qt::CaseInsensitive) || QString::number(item.number) == number;
}

Stats::Filter Stats::filterFromVariant(const QVariantList &repoIds, const QVariantMap &view)
{
    Filter f;
    for (const auto &id : repoIds) {
        f.repoIds << id.toInt();
    }
    f.hideBots = view.value(QStringLiteral("hideBots")).toBool();
    f.hideDrafts = view.value(QStringLiteral("hideDrafts")).toBool();
    f.excludedAuthors = view.value(QStringLiteral("excludedAuthors")).toStringList();
    f.includeLabels = view.value(QStringLiteral("includeLabels")).toStringList();
    f.excludeLabels = view.value(QStringLiteral("excludeLabels")).toStringList();
    f.hiddenCategories = view.value(QStringLiteral("hiddenCategories")).toStringList();
    f.author = view.value(QStringLiteral("author")).toString();
    f.participant = view.value(QStringLiteral("participant")).toString();
    return f;
}

const QStringList &Stats::categories()
{
    static const QStringList list{QStringLiteral("team"), QStringLiteral("company"), QStringLiteral("partner"), QStringLiteral("contributor"), QStringLiteral("bot")};
    return list;
}

QHash<QString, QString> Stats::people(const QSqlDatabase &db)
{
    QHash<QString, QString> result;
    QSqlQuery q(QStringLiteral("SELECT login, category FROM people"), db);
    while (q.next()) {
        result.insert(q.value(0).toString().toLower(), q.value(1).toString());
    }
    return result;
}

QString Stats::category(const QHash<QString, QString> &people, const QString &author, bool isBot)
{
    return isBot ? QStringLiteral("bot") : people.value(author.toLower(), QStringLiteral("contributor"));
}

QList<Stats::Item> Stats::items(const QSqlDatabase &db, const Filter &filter, qint64 start, qint64 end, Kind kind)
{
    QList<Item> result;
    if (filter.repoIds.isEmpty()) {
        return result;
    }
    QString condition;
    QString order = QStringLiteral("i.closed_at");
    QVariantList binds;
    Filter scope = filter;
    const auto participated = [&](const char *kinds) {
        scope.author.clear();
        order = QStringLiteral("i.updated_at");
        if (!filter.participant.isEmpty()) {
            binds << filter.participant;
        }
        binds << start << end;
        return QStringLiteral("EXISTS (SELECT 1 FROM participation p WHERE p.repo_id = i.repo_id AND p.number = i.number AND p.kind IN (%1)%2"
                              " AND p.at >= ? AND p.at < ?)")
            .arg(QLatin1String(kinds), filter.participant.isEmpty() ? QString() : QStringLiteral(" AND p.login = ?"));
    };
    switch (kind) {
    case Kind::IssuesOpened:
        condition = QStringLiteral("i.is_pr = 0 AND i.created_at >= ? AND i.created_at < ?");
        order = QStringLiteral("i.created_at");
        break;
    case Kind::IssuesClosed:
        condition = QStringLiteral("i.is_pr = 0 AND i.closed_at >= ? AND i.closed_at < ?");
        break;
    case Kind::PrsOpened:
        condition = QStringLiteral("i.is_pr = 1 AND i.created_at >= ? AND i.created_at < ?");
        order = QStringLiteral("i.created_at");
        break;
    case Kind::PrsMerged:
        condition = QStringLiteral("i.is_pr = 1 AND i.merged_at IS NOT NULL AND i.closed_at >= ? AND i.closed_at < ?");
        break;
    case Kind::PrsClosed:
        condition = QStringLiteral("i.is_pr = 1 AND i.merged_at IS NULL AND i.closed_at >= ? AND i.closed_at < ?");
        break;
    case Kind::IssuesOpenAt:
    case Kind::PrsOpenAt:
        condition = QStringLiteral("i.is_pr = %1 AND i.created_at < ? AND (i.closed_at IS NULL OR i.closed_at >= ?)").arg(kind == Kind::PrsOpenAt ? 1 : 0);
        order = QStringLiteral("i.created_at");
        start = end;
        break;
    case Kind::ItemsOpenAt:
        condition = QStringLiteral("i.created_at < ? AND (i.closed_at IS NULL OR i.closed_at >= ?)");
        order = QStringLiteral("i.created_at");
        start = end;
        break;
    case Kind::IssuesUnanswered:
    case Kind::PrsUnanswered:
        condition = QStringLiteral("i.is_pr = %1 AND i.created_at >= ? AND i.created_at < ? AND i.closed_at IS NULL AND %2 IS NULL")
                        .arg(kind == Kind::PrsUnanswered ? 1 : 0)
                        .arg(respondedSql);
        order = QStringLiteral("i.created_at");
        break;
    case Kind::IssuesUnansweredAt:
    case Kind::PrsUnansweredAt:
        // neither closed nor answered before `end`
        condition = QStringLiteral("i.is_pr = %1 AND i.created_at < ? AND MIN(COALESCE(i.closed_at, 9223372036854775807), COALESCE(%2, 9223372036854775807)) >= ?")
                        .arg(kind == Kind::PrsUnansweredAt ? 1 : 0)
                        .arg(respondedSql);
        order = QStringLiteral("i.created_at");
        start = end;
        break;
    case Kind::AuthorActivity:
        condition = QStringLiteral("((i.created_at >= ? AND i.created_at < ?) OR (i.is_pr = 1 AND i.merged_at IS NOT NULL AND i.closed_at >= ? AND i.closed_at < ?))");
        order = QStringLiteral("i.created_at");
        break;
    case Kind::IssuesCommented:
    case Kind::PrsCommented:
        condition = QStringLiteral("i.is_pr = %1 AND ").arg(kind == Kind::PrsCommented ? 1 : 0) + participated("'comment'");
        break;
    case Kind::PrsApproved:
        condition = QStringLiteral("i.is_pr = 1 AND ") + participated("'APPROVED'");
        break;
    case Kind::PrsChangesRequested:
        condition = QStringLiteral("i.is_pr = 1 AND ") + participated("'CHANGES_REQUESTED'");
        condition += QStringLiteral(" AND NOT ") + participated("'APPROVED'");
        break;
    case Kind::PrsReviewComment:
        condition = QStringLiteral("i.is_pr = 1 AND ") + participated("'COMMENTED', 'DISMISSED'");
        condition += QStringLiteral(" AND NOT ") + participated("'APPROVED', 'CHANGES_REQUESTED'");
        break;
    }

    if (binds.isEmpty()) {
        for (int i = kind == Kind::AuthorActivity ? 2 : 1; i > 0; --i) {
            binds << start << end;
        }
    }

    const Where where = filterSql(scope);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT i.repo_id, r.owner, r.name, i.number, i.is_pr, i.title, i.author, i.author_is_bot,"
                             " i.created_at, i.closed_at, i.merged_at, i.first_review_at, i.first_reply_at, i.is_draft,"
                             " (SELECT group_concat(l.label, char(31)) FROM item_labels l WHERE l.repo_id = i.repo_id AND l.number = i.number), r.host"
                             " FROM items i JOIN repos r ON r.id = i.repo_id WHERE %1 AND %2 ORDER BY %3 DESC, i.number DESC")
                  .arg(where.sql, condition, order));
    for (const auto &b : where.binds) {
        q.addBindValue(b);
    }
    for (const auto &b : binds) {
        q.addBindValue(b);
    }
    if (!q.exec()) {
        qWarning() << "Item query failed:" << q.lastError().text();
        return result;
    }
    while (q.next()) {
        Item it;
        it.repoId = q.value(0).toInt();
        it.owner = q.value(1).toString();
        it.name = q.value(2).toString();
        it.number = q.value(3).toInt();
        it.isPr = q.value(4).toBool();
        it.title = q.value(5).toString();
        it.author = q.value(6).toString();
        it.isBot = q.value(7).toBool();
        it.created = q.value(8).toLongLong();
        it.closed = q.value(9).toLongLong();
        it.merged = q.value(10).toLongLong();
        it.firstReview = q.value(11).toLongLong();
        it.firstReply = q.value(12).toLongLong();
        it.isDraft = q.value(13).toBool();
        it.labels = q.value(14).toString().split(QChar(31), Qt::SkipEmptyParts);
        it.host = q.value(15).toString();
        result << it;
    }
    return result;
}

Stats::Durations Stats::durations(QList<double> hours)
{
    Durations d;
    d.count = hours.size();
    if (hours.isEmpty()) {
        return d;
    }
    std::sort(hours.begin(), hours.end());
    const auto quantile = [&](double p) {
        const double pos = p * (hours.size() - 1);
        const auto lo = qsizetype(pos);
        const auto hi = std::min(lo + 1, hours.size() - 1);
        return hours[lo] + (hours[hi] - hours[lo]) * (pos - lo);
    };
    d.median = quantile(0.5);
    d.p90 = quantile(0.9);
    return d;
}

Stats::Result Stats::compute(const QSqlDatabase &db, const Filter &filter, QDate from, QDate to, Granularity granularity, int topContributors)
{
    Result r;
    if (filter.repoIds.isEmpty() || !from.isValid() || !to.isValid() || from > to) {
        return r;
    }

    QList<qint64> bounds;
    for (QDate d = alignStart(from, granularity); d <= to; d = nextStart(d, granularity)) {
        Period p;
        p.start = d;
        r.periods << p;
        bounds << toTs(d);
    }
    bounds << toTs(nextStart(r.periods.last().start, granularity));
    const qint64 rangeStart = bounds.first();
    const qint64 rangeEnd = bounds.last();
    const auto n = r.periods.size();

    // index of the period containing ts; -1 before the range, n after it
    const auto periodOf = [&](qint64 ts) -> qsizetype {
        return std::upper_bound(bounds.cbegin(), bounds.cend(), ts) - bounds.cbegin() - 1;
    };

    const Where where = filterSql(filter);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT i.is_pr, i.author, i.created_at, i.closed_at, i.merged_at, i.first_review_at, i.first_reply_at, %2 FROM items i"
                             " WHERE %1 AND i.created_at < ? AND (i.closed_at IS NULL OR i.closed_at >= ?)")
                  .arg(where.sql, categorySql));
    for (const auto &b : where.binds) {
        q.addBindValue(b);
    }
    q.addBindValue(rangeEnd);
    q.addBindValue(rangeStart);
    if (!q.exec()) {
        qWarning() << "Stats query failed:" << q.lastError().text();
        return r;
    }

    QList<int> issueDelta(n + 1, 0);
    QList<int> prDelta(n + 1, 0);
    QList<int> unansweredIssueDelta(n + 1, 0);
    QList<int> unansweredPrDelta(n + 1, 0);
    QList<QList<double>> reviewPer(n), mergePer(n), replyPer(n);
    QList<double> reviewAll, mergeAll, replyAll;
    QHash<QString, Contributor> contributors;
    for (const auto &c : categories()) {
        r.byCategory << CategoryStats();
        r.byCategory.last().category = c;
    }
    QList<QList<double>> reviewByCat(r.byCategory.size()), replyByCat(r.byCategory.size());

    while (q.next()) {
        const bool isPr = q.value(0).toBool();
        const QString author = q.value(1).toString();
        const qint64 created = q.value(2).toLongLong();
        const bool closed = !q.value(3).isNull();
        const qint64 closedAt = q.value(3).toLongLong();
        const bool merged = !q.value(4).isNull();
        const qint64 mergedAt = q.value(4).toLongLong();
        const auto cat = std::max<qsizetype>(categories().indexOf(q.value(7).toString()), 0);
        const bool reviewed = isPr && !q.value(5).isNull();
        const bool replied = !q.value(6).isNull();
        const bool responded = reviewed || replied;
        const qint64 respondedAt = reviewed && replied ? std::min(q.value(5).toLongLong(), q.value(6).toLongLong())
            : reviewed                                 ? q.value(5).toLongLong()
                                                       : q.value(6).toLongLong();
        auto &cs = r.byCategory[cat];

        const auto ci = periodOf(created);
        if (ci >= 0 && ci < n && !closed && !responded) {
            ++(isPr ? r.periods[ci].prsUnanswered : r.periods[ci].issuesUnanswered);
        }
        if (ci >= 0 && ci < n) {
            auto &c = contributors[author];
            c.author = author;
            if (isPr) {
                ++r.periods[ci].prsOpened;
                ++c.prsOpened;
                ++cs.prsOpened;
                if (!q.value(5).isNull()) {
                    const double h = (q.value(5).toLongLong() - created) / 3600.0;
                    reviewPer[ci] << h;
                    reviewAll << h;
                    reviewByCat[cat] << h;
                }
            } else {
                ++r.periods[ci].issuesOpened;
                ++c.issuesOpened;
                ++cs.issuesOpened;
                if (!q.value(6).isNull()) {
                    const double h = (q.value(6).toLongLong() - created) / 3600.0;
                    replyPer[ci] << h;
                    replyAll << h;
                    replyByCat[cat] << h;
                } else if (!closed) {
                    ++r.waitingForReply;
                }
            }
        }

        const auto cl = closed ? periodOf(closedAt) : n;
        if (closed && cl >= 0 && cl < n) {
            if (!isPr) {
                ++r.periods[cl].issuesClosed;
            } else if (merged) {
                ++r.periods[cl].prsMerged;
                auto &c = contributors[author];
                c.author = author;
                ++c.prsMerged;
                ++cs.prsMerged;
                const double h = (mergedAt - created) / 3600.0;
                mergePer[cl] << h;
                mergeAll << h;
            } else {
                ++r.periods[cl].prsClosed;
            }
        }

        // open at the end of period k  <=>  max(ci,0) <= k < cl
        auto &delta = isPr ? prDelta : issueDelta;
        const auto first = std::max<qsizetype>(ci, 0);
        const auto last = std::min<qsizetype>(cl, n);
        if (first < last) {
            ++delta[first];
            --delta[last];
        }
        // unanswered at the end of period k  <=>  also k < period of the response
        const auto lastUnanswered = std::min<qsizetype>(last, responded ? periodOf(respondedAt) : n);
        if (first < lastUnanswered) {
            auto &unanswered = isPr ? unansweredPrDelta : unansweredIssueDelta;
            ++unanswered[first];
            --unanswered[lastUnanswered];
        }
    }

    Filter scope = filter;
    scope.author.clear();
    const Where scopeWhere = filterSql(scope);
    QSqlQuery pq(db);
    pq.prepare(QStringLiteral("SELECT i.repo_id, i.number, i.is_pr, p.kind, p.at FROM participation p JOIN items i ON i.repo_id = p.repo_id AND i.number = p.number"
                              " WHERE %1%2 AND p.at >= ? AND p.at < ?")
                   .arg(scopeWhere.sql, filter.participant.isEmpty() ? QString() : QStringLiteral(" AND p.login = ?")));
    for (const auto &b : scopeWhere.binds) {
        pq.addBindValue(b);
    }
    if (!filter.participant.isEmpty()) {
        pq.addBindValue(filter.participant);
    }
    pq.addBindValue(rangeStart);
    pq.addBindValue(rangeEnd);
    if (pq.exec()) {
        // per period: item -> comment flag, and PR -> strongest review (1 comment only, 2 changes requested, 3 approved)
        QList<QSet<qint64>> commented(n);
        QList<QHash<qint64, int>> verdicts(n);
        while (pq.next()) {
            const auto k = periodOf(pq.value(4).toLongLong());
            const qint64 key = (pq.value(0).toLongLong() << 32) | pq.value(1).toLongLong();
            const QString kind = pq.value(3).toString();
            if (kind == QLatin1String("comment")) {
                if (!commented[k].contains(key)) {
                    commented[k].insert(key);
                    ++(pq.value(2).toBool() ? r.periods[k].prsCommented : r.periods[k].issuesCommented);
                }
                continue;
            }
            const int verdict = kind == QLatin1String("APPROVED") ? 3 : kind == QLatin1String("CHANGES_REQUESTED") ? 2 : 1;
            auto &v = verdicts[k][key];
            v = std::max(v, verdict);
        }
        for (qsizetype k = 0; k < n; ++k) {
            for (const int v : std::as_const(verdicts[k])) {
                ++(v == 3 ? r.periods[k].prsApproved : v == 2 ? r.periods[k].prsChangesRequested : r.periods[k].prsReviewComment);
            }
        }
    } else {
        qWarning() << "Participation query failed:" << pq.lastError().text();
    }

    int openIssues = 0, openPrs = 0, unansweredIssues = 0, unansweredPrs = 0;
    for (qsizetype k = 0; k < n; ++k) {
        openIssues += issueDelta[k];
        openPrs += prDelta[k];
        unansweredIssues += unansweredIssueDelta[k];
        unansweredPrs += unansweredPrDelta[k];
        r.periods[k].openIssues = openIssues;
        r.periods[k].openPrs = openPrs;
        r.periods[k].unansweredIssuesAt = unansweredIssues;
        r.periods[k].unansweredPrsAt = unansweredPrs;
        r.periods[k].reviewHours = durations(reviewPer[k]);
        r.periods[k].replyHours = durations(replyPer[k]);
        r.periods[k].mergeHours = durations(mergePer[k]);
    }
    r.reviewHours = durations(reviewAll);
    r.replyHours = durations(replyAll);
    r.mergeHours = durations(mergeAll);
    for (qsizetype k = 0; k < r.byCategory.size(); ++k) {
        r.byCategory[k].reviewHours = durations(reviewByCat[k]);
        r.byCategory[k].replyHours = durations(replyByCat[k]);
    }

    r.contributors = contributors.values();
    std::sort(r.contributors.begin(), r.contributors.end(), [](const Contributor &a, const Contributor &b) {
        return std::tie(a.prsMerged, a.prsOpened, a.issuesOpened, b.author) > std::tie(b.prsMerged, b.prsOpened, b.issuesOpened, a.author);
    });
    if (r.contributors.size() > topContributors) {
        r.contributors.resize(topContributors);
    }

    QSqlQuery dq(db);
    dq.prepare(QStringLiteral("SELECT COUNT(*) FROM items i WHERE %1 AND i.is_pr = 1 AND i.is_draft = 1 AND i.closed_at IS NULL").arg(where.sql));
    for (const auto &b : where.binds) {
        dq.addBindValue(b);
    }
    if (dq.exec() && dq.next()) {
        r.draftPrs = dq.value(0).toInt();
    } else {
        qWarning() << "Draft query failed:" << dq.lastError().text();
    }

    QSqlQuery nq(db);
    nq.prepare(QStringLiteral("SELECT i.author, MIN(i.created_at) AS first FROM items i WHERE %1"
                              " GROUP BY i.author HAVING first >= ? AND first < ? ORDER BY first")
                   .arg(where.sql));
    for (const auto &b : where.binds) {
        nq.addBindValue(b);
    }
    nq.addBindValue(rangeStart);
    nq.addBindValue(rangeEnd);
    if (nq.exec()) {
        while (nq.next()) {
            r.newContributors << nq.value(0).toString();
        }
    } else {
        qWarning() << "New contributors query failed:" << nq.lastError().text();
    }
    return r;
}
