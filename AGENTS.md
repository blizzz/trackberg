# AGENTS.md

Guidance for coding agents working on Trackberg. Keep this file up to date when architecture, conventions or gotchas change.

## What it is

A Kirigami (KDE, Qt 6) desktop app showing GitHub issue and pull request statistics for user-defined **buckets** of repositories, plus a per-repository view. Named **views** are saved filters (hide bots, exclude authors, include/exclude labels) applicable to any bucket or repo. Stats plus a notifications inbox. The **only** writes to GitHub are notification actions (mark read, done, mute, unsubscribe) via the notifications REST API with a separate classic token; everything else is read-only. Inspired by juliusknorr/gh-org-dashboard. License: GPL-3.0-or-later. github.com only.

## Stack

C++20 + QML. Qt 6 (Quick, Sql/SQLite, Network), Kirigami, Kirigami Addons (FormCard), KQuickCharts, KI18n, QCoro6 (async/await for network), QtKeychain (token in KWallet). Build: CMake + ECM, `qt_add_qml_module` (QML is compiled into the binary, URI `org.kde.trackberg`). UI state persists via QtCore `Settings` (not KConfig).

Target system: Arch Linux, Wayland only (no X11).

## Layout

```
src/database.{h,cpp}      schema + migrations (PRAGMA user_version)
src/stats.{h,cpp}         pure stats computation (no Qt GUI), unit tested
src/statsmodel.{h,cpp}    QML list model wrapping Stats::compute
src/githubclient.{h,cpp}  GraphQL POST, rate limit, retries
src/syncer.{h,cpp}        QML singleton: full + incremental sync, token, timer
src/configmodels.{h,cpp}  BucketModel, ViewModel, InboxFilterModel, PeopleModel singletons (MapListModel base)
src/itemlistmodel.{h,cpp} drill-down list model (wraps Stats::items)
src/inbox.{h,cpp}         notifications core: storage, filter query parser/matcher, URL whitelist (unit tested)
src/notificationclient.{h,cpp} REST client holding the classic notifications token
src/notifier.{h,cpp}      QML singleton: polls notifications, reconciles, actions, unread counts
src/inboxmodel.{h,cpp}    inbox list model (scope + view + saved filter query + search query)
src/markdown.{h,cpp}      remote image placeholders in Markdown (unit tested)
src/markdowntools.{h,cpp} QML singleton: Markdown helpers, image download + cache
src/clipboard.h           QML singleton for copying links
src/qml/                  Main, DashboardPage, ChartCard, SettingsPage, BucketPage, ViewPage, PeoplePage, ItemListPage, ItemDetailPage, AuthorPage, InboxView, InboxFilterPage, CountLabel, StateBadge, LabelChip, CategoryBadge
autotests/statstest.cpp   QtTest for stats (in-memory SQLite fixture)
autotests/inboxtest.cpp   QtTest for inbox parsing, matching, diff, storage, URL whitelist
autotests/markdowntest.cpp QtTest for Markdown image placeholders
```

`trackbergcore` (database, stats, inbox, markdown) is a static lib shared by the app and the tests.

## Build, test, run

```sh
cmake -B build -G Ninja && cmake --build build && ctest --test-dir build
cmake --build build-release          # Release build, prefix /usr/local
```

Install is done by **root**; always give the user the command with absolute paths:

```sh
install -Dm755 /home/nexx/repos/trackberg/build-release/bin/trackberg /usr/local/bin/trackberg
install -Dm644 /home/nexx/repos/trackberg/src/org.kde.trackberg.desktop /usr/local/share/applications/org.kde.trackberg.desktop
install -Dm644 /home/nexx/repos/trackberg/src/org.kde.trackberg.svg /usr/local/share/icons/hicolor/scalable/apps/org.kde.trackberg.svg
```

These are the same three files `cmake --install build-release` installs (that also works, but leaves a root-owned `install_manifest.txt` in the build dir). The window icon on Wayland comes from the desktop file (`setDesktopFileName("org.kde.trackberg")`). After installing or changing the desktop file or icon, a running Plasma doesn't pick them up even after `kbuildsycoca6`: restart it as the desktop user (`systemctl --user restart plasma-plasmashell`, and `plasma-krunner` for KRunner) or log in again. Diagnose with `kbuildsycoca6 --menutest | grep trackberg` (needs `XDG_MENU_PREFIX=plasma-`, set in Plasma sessions).

Never build as root. Runtime files (per user): `~/.local/share/trackberg/trackberg.sqlite`, `~/.config/trackberg/trackberg.conf`, token in KWallet service `trackberg`.

## Architecture notes

- **Data model (schema v6):** `repos(id, owner, name, last_sync, last_error, issue_total, pr_total)`, `sync_state(repo_id, is_pr, cursor, full_done, watermark)`, `buckets`, `bucket_repos`, `items(repo_id, number, is_pr, author, author_is_bot, created_at, closed_at, merged_at, updated_at, first_review_at, title, first_reply_at)`, `item_labels`, `views`, `notifications(thread_id, repo_owner, repo_name, subject_type, number, title, reason, updated_at)`, `inbox_filters(id, name, query)`, `people(login COLLATE NOCASE, category)`; `views` also has `hidden_categories`. Timestamps are UTC unix seconds. A repo is synced once even if in several buckets. Migrations in `Database::migrate` are a list of steps indexed by `PRAGMA user_version`; append new steps, never edit released ones (v1–v6 are released). A step that needs data the old sync didn't fetch resets that kind's `sync_state` (`full_done = 0, cursor = NULL, watermark = now - 600`) so it is re-downloaded once (v4 does this for issues). Inserts into `items`/`repos` name their columns.
- **Notifications:** GitHub only accepts classic PATs (scope `notifications`) here; it is stored in KWallet key `notifications-token`, held only by `NotificationClient`, which refuses every URL not passing `Inbox::allowedUrl` (https://api.github.com/notifications[/threads/<id>[/subscription]]) and never follows redirects. The GraphQL token never goes there and vice versa. The API cannot tell *done* from *read* (done on the web just sets `unread=false`, measured 2026-10-14), and `Last-Modified`/304 do not reflect read changes. So the inbox = unread threads: `Notifier` polls every 15 min (or `X-Poll-Interval` if larger) all pages of `GET /notifications` without `If-Modified-Since` and replaces the table (`Inbox::replaceAll`); a poll with any failed page stores nothing. Actions go through one queue in `Notifier` worked off by 2 workers (GitHub's secondary limit is 900 points/min, a change costs 5, so ~180/min; more parallelism only hits the limit); `actionTotal`/`actionDone`/`pendingIds` drive the progress strip, `cancelActions()` drops the rest. Each success deletes the row at once, counts update coalesced every 300 ms. Mute/unsubscribe also mark the thread done. `NotificationClient` waits on 429/403 rate limits (`retry-after`, else ratelimit reset, else 60 s). Threads are joined at load time with `repos`/`items` (case-insensitive owner/name, only repos in a bucket: removed repos keep their rows but are no longer synced, so their data would be stale) for state, author, bot flag and labels. `Notifier.reloadCounts()` (which also reloads every inbox) runs after each sync run and each bucket change. Issues/PRs in repos outside the buckets get state, author and labels via `Syncer.fetchInboxItems` (GraphQL, read-only token, ≤100 aliased `issueOrPullRequest` per repo). The result lives only in memory (`Inbox::remoteItems()`, keyed by owner/repo#number@updated_at so new activity refetches); misses (no access, deleted) are remembered too; a transport failure caches nothing and triggers no reload (no fetch loop).
- **Sync:** per repo, issues and PRs separately. Full sync pages `CREATED_AT ASC` and saves the cursor after every page (resumable). Watermark = time the full sync started minus 10 min. Incremental sync pages `UPDATED_AT DESC` and stops at the watermark. Issues 100/page (comments(first:20)), PRs 50/page (reviews(first:20)), both labels(first:30). 3 repos concurrently. Every page also fetches `issueTotal: issues { totalCount }` and `prTotal: pullRequests { totalCount }` (stored on `repos`) so first-sync progress is right from the first page. Pauses when rate limit < 200. `GithubClient` mirrors `NotificationClient`: retries only rate limits (429, or 403 with `retry-after`/remaining 0/"secondary rate limit"), 5xx and transport errors, waiting `retry-after`, else the reset, else 60 s × attempt when limited; other 4xx fail at once. Redirects are never followed (token). `dataChanged` (stats refresh) is only emitted when a page actually stored rows. Page size is a query variable (`$first`): on a GitHub timeout (HTTP 502/504, or HTTP 200 with a GraphQL error mentioning "timeout") the sync halves it for that connection (100/50 → … → 10) and retries the same cursor immediately; only at 10 items does it fall back to the client's normal retries (4 attempts) and then fail the repo. Any non-200 or `repository: null` is an error and must never be treated as an empty final page (that would mark the full sync done).
- **Per-repo status:** `Syncer.repoStates` (map keyed by repo id: `state` new/queued/syncing/ok/error, `fetched`, `total`, `fullDone`, `lastSync`, `error`) is rebuilt from the DB by `readRepoState()` and overridden with transient queued/syncing states. `Syncer.repoStatusText(id)` is the single source of the human-readable text (sidebar tooltip, bucket page). A repo's success sets `last_sync` and clears `last_error`; a failure stores `last_error`. `Syncer.status` is only the global summary ("Syncing… 1 of 4 repositories done", "Last sync at … · 1 repository failed"); per-repo errors live in `repoStates`.
- **Drill-down:** clicking a bar in the Issues/PR charts, or a point of the backlog line chart, opens `ItemListPage` (layer) for exactly that period and series. Backlog kinds (`IssuesOpenAt`, `PrsOpenAt`) list items open at the period end (`created_at < end AND (closed_at IS NULL OR closed_at >= end)`); `ItemListModel::Kind` must mirror `Stats::Kind` (static_assert). `Stats::items(db, filter, start, end, Kind)` uses the same filter (`Stats::filterSql`, `Stats::filterFromVariant`) and the same date rules as `compute()` (closed/merged/closed-unmerged all bucket by `closed_at`), so the list length always equals the bar; `statstest::testItemsMatchCounts` enforces this. Titles are synced since v3; older items get titles via `Syncer.fetchTitles` (one aliased `issueOrPullRequest` query per repo, ≤100 per request) when a list opens. `ItemDetailPage` loads body, assignees, reviews and up to 100 comments via `Syncer.fetchDetails` (not cached). `GithubClient` returns partial `data` together with the first GraphQL error; callers must check `error` first where partial data is unacceptable (sync does).
- **Author page:** rows of "Top contributors" and the handles under "New contributors" open `AuthorPage`, an `ItemListPage` with a fixed `author` (author combo hidden, clear resets to it) and a profile `listHeader`. Kind `AuthorActivity` = items opened in the range plus PRs merged in it, so the rows are exactly what the contributor table counts (`statstest::testItemsMatchCounts`). The author is filtered client-side (`ListFilter.author`). Profile via `Syncer.fetchUser` (GraphQL `user`, not cached); bots (`ItemListModel.isBot`, logins are stored without `[bot]`) and `ghost` are never looked up, bots link to `github.com/apps/<login>`. The avatar is only loaded on click via `Markdown.fetchImage`.
- **Author categories:** team, company, partner are assigned manually (`people`, `PeopleModel`: Author page combo, Settings → People with paste import); everyone else is contributor, bots are bot (`author_is_bot` wins). Resolution lives in two places that must agree: SQL `categorySql` in stats.cpp and `Stats::category()` (C++, for the inbox via `Inbox::categorize`). Only the current category counts, for all past items too. Views hide categories via `hiddenCategories` (`hide_bots` still handles bots). `Stats::Result::byCategory` (fixed order of `Stats::categories()`) feeds the dashboard "By category" card and sums to the period totals (`statstest::testCategories`). Inbox qualifier `from:team|company|partner|contributor|bot` (plurals accepted). `CategoryBadge` shows team/company/partner only, placed before the label (a badge after an eliding label caused layout loops); item lists hide it on an author's page. `PeopleModel.rowsUpdated` refreshes stats and calls `Notifier.reloadCounts()`.
- **Item semantics:** `closed_at` is only stored when state != OPEN (reopened issues keep a stale closedAt on GitHub). Deleted authors become `ghost`. Bot = `__typename == Bot` or login ends in `[bot]`. `first_review_at` (PRs) and `first_reply_at` (issues) = first review/comment not by the author and not by a bot (`firstByOther()` in syncer.cpp; only the first 20 are looked at).
- **Stats:** `Stats::compute` loads the in-scope rows and buckets them in C++ (weekly periods start Monday UTC, or monthly). Backlog via a difference array. Median/p90 computed in C++ (first review, merge, first reply). `waitingForReply` = issues opened in the range, still open, with no reply. View filters become one SQL WHERE fragment with bound parameters. New contributors = authors whose first item in scope falls into the range. Runs on the GUI thread (30–85 ms on a 60k-item repo); move to a worker if it ever stutters.
- **Inbox model updates:** `InboxModel::apply` never resets the model (a reset scrolls the ListView to the top when there is no current item); it applies `Inbox::diff` (row removals/insertions, `layoutChanged` only if surviving rows changed order), unit tested.
- **Inbox UI:** sidebar entry "Inbox" (scope `inbox`, all notifications) plus unread counts per bucket/repo (`Notifier.repoCounts`/`count()`). `DashboardPage` is a `Kirigami.Page` with a Statistics | Inbox tab bar (`Settings` Dashboard/tab) and a `StackLayout`: stats live in a `ScrollView`, the inbox is the shared `InboxView` (also used alone for the `inbox` scope via `inboxOnly`). Trackberg views (bots, authors, labels) apply to the inbox too. `InboxFilterModel` stores saved filter queries (`inbox_filters`); the search field takes the same syntax and is ANDed; an invalid search is ignored (list unfiltered) and shown as a warning. Filter syntax (`Inbox::parse`): `repo:` `org:` `reason:` (dashes or underscores) `author:` `from:` `label:"…"` `is:pr|issue|release|open|closed|merged|unread`, free words match the title, leading `-` negates, same qualifier repeated = OR, different = AND, `OR` (any case) separates alternatives. When a query uses item data (`Inbox::usesItemData`) and some issues/PRs have none (typically private repos the read-only token can't read), `InboxModel.uncheckedCount` drives a notice that the result may be incomplete. Displayed reason names are readable forms of GitHub's reason words ("Review requested" = `reason:review-requested`); keep them recognisable so what you see is what you filter. Nothing above the list may appear/disappear during actions (it shifts the list = "jumps"): selection actions replace the filter row inside the same toolbar, and bulk progress floats over the bottom of the list (only for more than one action). Keyboard: Home/End (from anywhere outside a text field, or from the empty search field) focus the list on the first/last row, PgUp/PgDn move by a visible page; Down from search (or Tab) enters the list; j/k move, x/Space select, Ctrl+A select all, Esc clear, e done, Shift+I read, m mute, c copies the link(s) (`Clipboard` singleton), Return opens; e/Shift+I/m/c act on the selection if any, else the current row. Rows and their buttons are `Qt.NoFocus`, but the ListView still gives its current item focus, so the delegate handles Space (toggle) and Return (open) in its own `Keys.onPressed`, otherwise the button turns them into a click. Selection is a QML object of thread ids, pruned on `loaded`; always use `selectedIds()` (display order) since `Object.keys` sorts numeric ids ascending. Ctrl/Shift+Click: `ItemDelegate.clicked` has no modifiers and a modifier `TapHandler` loses its grab to the delegate even with `TakeOverForbidden`, so a passive `TapHandler` records `point.modifiers` on press and `onClicked` reads them. A plain click always opens; an icon right after the title shows whether it opens in Trackberg (app icon) or the browser (`opensInApp`); the title label gets an explicit `Layout.maximumWidth` (fillWidth + maximumWidth: implicitWidth elided everything).
- **Known limits:** label filters use current labels, not historical; author categories are current, not historical; first review only looks at the first 20 reviews; issues transferred to another repo or deleted stay in `items` with their last state (never removed); a GraphQL error that repeats on the same page (not a timeout) stops that repo's sync at its cursor until it goes away (visible in `repoStates`).

## Conventions

- Commit every verified change right away. Short messages. **No** `Co-Authored-By` line. Every commit needs the trailer `Assisted-by: AGENT_NAME:MODEL_VERSION`, e.g. `git commit --trailer "Assisted-by: Claude:claude-opus-5-5"`.
- No code comments unless truly important. Small changesets. Reuse before re-implementing.
- Never commit build directories (`build*/` is ignored).

## QML / Kirigami gotchas (learned the hard way)

- Do **not** call `applicationWindow()` in pages pushed onto `pageStack.layers`; it is undefined there. Pages use `readonly property QQC2.StackView stack: QQC2.StackView.view` and `page.stack.push/pop`.
- A full model reset (`beginResetModel`) while layer pages are open breaks Kirigami's back button. `MapListModel::setRows` updates in place (`dataChanged`) when the row count is unchanged and always emits `rowsUpdated()`; QML listens to `onRowsUpdated`, not `onModelReset`.
- The mouse back button calls `pageStack.goBack()` (same as Alt+Left) via `BackButtonFilter` on the window in `main.cpp`. A `TapHandler` for `Qt.BackButton` in QML does not work: scrollable pages and lists take the press first.
- Sidebar selection must close layers (`Main.qml: selectScope` → `closeLayers`), otherwise the dashboard stays hidden under Settings.
- `required` properties work with `layers.push(component, { prop: value })`.
- `Array.prototype.flatMap` failed in the QML JS engine here; use `reduce`.
- KQuickCharts: `ChartAxisSource` bound to a chart inside a `Loader` did not update, so y-axis labels and grid lines are drawn manually in `ChartCard.qml`. Legend values were misleading and are hidden. Y range is set explicitly via `StatsModel.maxOf()`. KQuickCharts (6.31) stores bar/line heights normalized in `onDataChanged()` and does **not** recompute when only `yRange` changes, so `ChartCard` calls `dataChanged()` on `yRange.rangeChanged`; without it bars stick to the old scale (all at the top) until something else repaints. `StatsModel` refreshes with `dataChanged` when the period count is unchanged and only resets otherwise; keep Repeater models static (e.g. summary labels) so refreshes don't recreate delegates. KQuickCharts `AxisLabels` destroys and asynchronously recreates all labels on every source `dataChanged` (labels vanish for a few frames), so the x-axis is fed by an `ArraySource`, which only signals when the array really changed.
- Clickable line charts: x picks the period (round over `count - 1` gaps), the series is the line closest to the cursor vertically (ties: first series); a dot marks it and the tooltip underlines it.
- Clickable bar charts: KQuickCharts `BarChart` gives every bar an equal slot (`width / (periods × series)`, ordered period by period), so `floor(mouseX / slot)` yields the bar; period = index / series, series = index % series.
- Remote images in issue/comment bodies are never loaded automatically (privacy). `Markdown::withoutRemoteImages` (core, `markdowntest`) turns every Markdown, reference-style and HTML `<img>` image into a `trackberg-image:` placeholder link. A click calls `Markdown.fetchImage(url, width)` (`markdowntools.cpp`): Trackberg downloads it itself (no token sent, 20 MB cap), scales it to the text width and caches it in `~/.cache/trackberg/images`; the Markdown then references the local file. Reasons: `TextEdit` with `MarkdownText` fetches remote images on its own, ignores sizes, and any raw HTML `<img>` inside Markdown makes all following text disappear, so allowed images are always emitted as Markdown `![alt](file://…)`.
- Kirigami `SelectableLabel` reports `textEdit.hoveredLink` on click, not the clicked link; synthetic clicks in the test harness need a preceding `move:` step.
- Item list filters (search, author, labels required/excluded with AND semantics, no reply/review yet) run in C++: `ItemListModel` keeps the loaded rows in `m_all` and shows those passing `Stats::matches()` (unit tested). `LabelChip.qml` is the shared tri-state label chip (rows and filter bar). Filters are per page and not persisted.
- `StateBadge.qml` is the single place for open/closed/merged colours (GitHub semantics: open green, merged and closed issues purple, closed-unmerged PRs red). Don't name a QML property `state` on an Item (clashes with QML states); it's `itemState`.
- Chart tooltips: `ChartCard.qml` overlays a hover `MouseArea` on the plot and maps `mouseX` to a period index (bars: floor over `count` slots; lines: round over `count - 1` gaps). Values come from `StatsModel::row(i)` (all roles as a map). Guard bindings against index -1, or `checkIndex` warnings appear.
- A property named `id` is invalid in QML; delegates use `required property var model` and `model.id`.

## Testing the UI without a desktop session

The agent sandbox has no Wayland session and no DBus (so the keychain fails there; that is expected).

- `QT_QPA_PLATFORM=offscreen` uses the software scenegraph, which does **not** draw KQuickCharts. Use a headless compositor instead:
  `XDG_RUNTIME_DIR=<scratch>/rt kwin_wayland --virtual --socket NAME --width 1300 --height 1000 --no-lockscreen --no-global-shortcuts &`
  then run with `WAYLAND_DISPLAY=NAME QT_QPA_PLATFORM=wayland`.
- Always set `QT_FORCE_STDERR_LOGGING=1`, otherwise Qt logs (and QML errors) go to journald.
- For screenshots/click tests, patch a **scratch copy** of `main.cpp` (never the repo) to run JS steps via `QQmlExpression` in the root context, synthesize mouse clicks and save `grabWindow()` images. Use `XDG_DATA_HOME`/`XDG_CONFIG_HOME` pointing to scratch dirs.
- Sync logic can be tested against a local Python mock GraphQL server with a scratch build whose API URL is patched.
- The user can verify against real GitHub (e.g. merged PR counts matched GitHub search).

## Verifying data against GitHub

Verified on 2026-10-09 with the user's real cache (4 nextcloud repos, ~22k items): totals, monthly opened/closed/merged counts and open counts all match, once GitHub search quirks are accounted for. Use the public REST search API (`/search/issues`, works without a token at 10 req/min) and the REST item APIs as ground truth. Known search quirks, which are **not** Trackberg bugs:

- Search omits **PRs** by deleted accounts (`ghost`), but includes their **issues**. The repository connections Trackberg syncs include both.
- Search can undercount closed-unmerged PRs (`is:unmerged is:closed closed:...`); the REST pulls API confirmed Trackberg's values.
- Search date qualifiers compare against UTC dates, same as Trackberg's buckets.
- `nextcloud-command` is a regular user account, not a GitHub Bot; exclude it via a view.
