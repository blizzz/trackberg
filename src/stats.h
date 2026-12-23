// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDate>
#include <QHash>
#include <QList>
#include <QSqlDatabase>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace Stats
{
enum class Granularity { Week, Month };

struct Filter {
    QList<int> repoIds;
    bool hideBots = false;
    // open draft PRs; only the current draft flag is known
    bool hideDrafts = false;
    QStringList excludedAuthors;
    QStringList includeLabels;
    QStringList excludeLabels;
    QStringList hiddenCategories;
    QString author;
    // comments and reviews on items in scope by this login; empty = by anyone (never by the item's author or a bot)
    QString participant;
};

struct Durations {
    double median = -1;
    double p90 = -1;
    int count = 0;
};

struct Period {
    QDate start;
    int issuesOpened = 0;
    int issuesClosed = 0;
    int prsOpened = 0;
    int prsMerged = 0;
    int prsClosed = 0;
    int openIssues = 0;
    int openPrs = 0;
    // opened in the period, still open and without a response
    int issuesUnanswered = 0;
    int prsUnanswered = 0;
    // open at the end of the period without a response by then
    int unansweredIssuesAt = 0;
    int unansweredPrsAt = 0;
    // distinct items with a comment (participant filter) in the period
    int issuesCommented = 0;
    int prsCommented = 0;
    // distinct reviewed PRs by the strongest review in the period: approved > changes requested > comment only
    int prsApproved = 0;
    int prsChangesRequested = 0;
    int prsReviewComment = 0;
    Durations reviewHours;
    Durations mergeHours;
    Durations replyHours;
};

struct Contributor {
    QString author;
    int prsMerged = 0;
    int prsOpened = 0;
    int issuesOpened = 0;
};

struct CategoryStats {
    QString category;
    int issuesOpened = 0;
    int prsOpened = 0;
    int prsMerged = 0;
    Durations reviewHours;
    Durations replyHours;
};

struct Result {
    QList<Period> periods;
    Durations reviewHours;
    Durations mergeHours;
    Durations replyHours;
    int waitingForReply = 0;
    // open draft PRs now, independent of the range
    int draftPrs = 0;
    QList<Contributor> contributors;
    QStringList newContributors;
    // one entry per categories() entry, in that order
    QList<CategoryStats> byCategory;
};

struct Where {
    QString sql;
    QVariantList binds;
};

// *OpenAt: open at `end` (the backlog at the end of a period); `start` is ignored; ItemsOpenAt = issues and PRs
// *Unanswered: opened in the range, still open, no response; *UnansweredAt: open at `end` without a response by then
// response = first reply for issues, first review or comment for PRs (by someone else, not a bot)
// AuthorActivity: issues and PRs opened in the range plus PRs merged in it (what the contributor table counts)
// *Commented, PrsApproved, PrsChangesRequested, PrsReviewComment: see Period; filter.author is ignored, filter.participant applies
// append only: the values are mirrored in ItemListModel::Kind
enum class Kind { IssuesOpened, IssuesClosed, PrsOpened, PrsMerged, PrsClosed, IssuesOpenAt, PrsOpenAt, AuthorActivity, ItemsOpenAt,
                  IssuesUnanswered, PrsUnanswered, IssuesUnansweredAt, PrsUnansweredAt,
                  IssuesCommented, PrsCommented, PrsApproved, PrsChangesRequested, PrsReviewComment };

struct Item {
    int repoId = 0;
    QString host;
    QString owner;
    QString name;
    int number = 0;
    bool isPr = false;
    QString title;
    QString author;
    bool isBot = false;
    qint64 created = 0;
    qint64 closed = 0;
    qint64 merged = 0;
    qint64 firstReview = 0;
    qint64 firstReply = 0;
    bool isDraft = false;
    QStringList labels;
};

// interactive filter on an already loaded item list
struct ListFilter {
    QString text{};
    QString author{};
    QStringList requiredLabels{};
    QStringList excludedLabels{};
    bool withoutResponse = false;
    // "issue" or "pr"
    QString type{};
    // current state: "open", "draft", "closed" (unmerged) or "merged"
    QString state{};
};

// team, company, partner, contributor, bot; only the first three are stored in `people`, the rest is derived
const QStringList &categories();
// lowercased login -> team/company/partner
QHash<QString, QString> people(const QSqlDatabase &db);
QString category(const QHash<QString, QString> &people, const QString &author, bool isBot);

QString state(const Item &item);
bool matches(const Item &item, const ListFilter &filter);
Where filterSql(const Filter &filter);
Filter filterFromVariant(const QVariantList &repoIds, const QVariantMap &view);
QList<Item> items(const QSqlDatabase &db, const Filter &filter, qint64 start, qint64 end, Kind kind);
Durations durations(QList<double> hours);
Result compute(const QSqlDatabase &db, const Filter &filter, QDate from, QDate to, Granularity granularity, int topContributors = 15);
}
