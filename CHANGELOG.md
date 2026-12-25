# Changelog

All notable changes to Trackberg are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.6.0] - 2026-12-26

### Added

- "Follow Up…" on open pull requests of public repositories (GitHub and Forgejo) lets Claude Code address the review feedback, including unresolved comments on code lines, or only resolve conflicts. Small changes are delivered as fixup commits, larger ones as new commits, and conflicts as a rebased patch series. `replies.md` says what was done about each comment. Nothing is pushed or posted. Needs the new `trackberg-claude` on the Claude account.

## [0.5.0] - 2026-12-25

### Changed

- Implement: the review stages leave out nit-picks and optional low-severity points and no longer cross-check them, which saves Claude quota.
- Implement: a new Correctness stage checks whether the issue is really solved, and every review stage reports defects the changes introduce, even outside its focus.
- Implement: one developer instead of two, Performance is one session with separate passes for its two experts, and review stages stop early if the changes clearly don't concern them. Edited stage lists keep their prompts.
- Implement: commits carry an `Assisted-by` trailer, no Co-Authored-By or Signed-off-by, and must contain exactly the reviewed code.
- Implement: before/after can also be measurements, delivered as one Markdown table in `measurements.md` instead of images.
- Implement: tests run against the most recent release of the relevant series (e.g. the newest Nextcloud 35.0.x), with images pulled first.

### Fixed

- Implement: test containers that were running at the end of a stage run again in the next one.
- HTML in descriptions and comments (headings, lists, tables, `<details>`, `<br>` and similar) is rendered instead of shown as tags. Unknown tags stay visible as text, and remote images still load only on click.

## [0.4.0] - 2026-12-23

### Added

- Search across all buckets and notifications (sidebar, Ctrl+K): title, number, author or the inbox filter syntax, with buttons for issues and pull requests, and one to leave out notifications that belong to nothing in the buckets (releases, other repositories). Every word has to match.
- The search also finds words, or their beginnings, in descriptions, listed after matching titles with an excerpt ("In descriptions" switches it off). Comments are not searched. The first sync after the update downloads the descriptions once, and the database grows by roughly 6 MB per 1000 items. The database changes its format: older versions of Trackberg must not be used with it afterwards.

### Changed

- Settings open as a short overview with the status of each section; buckets, views, inbox filters, accounts and Claude Code have their own pages. Implementation stages are a list, each edited on its own page, and Claude's options only show when it is enabled.
- "Add bucket…" in the empty sidebar opens a new bucket instead of the settings.
- Views and inbox filters are saved automatically; leaving the page no longer discards changes. An invalid filter keeps its last valid version.

### Fixed

- Long titles pushed the buttons of inbox rows out of narrow windows; the title is now shortened.

## [0.3.0] - 2026-12-23

### Changed

- Titles, labels and logins are always shown as plain text; markup in them could load remote images.
- A database written by a newer version of Trackberg is refused with a message.
- Default review prompt: check earlier behaviour before calling something a regression, keep pre-existing problems apart, and only problems the pull request introduces (correctness, security, data) can block it. With full access, reviews are told how to see the base version of a file.

### Added

- Repositories on Codeberg and self-hosted Forgejo servers: add them to a bucket by their address, next to GitHub ones. Public repositories work without a token; tokens for private ones are kept per server. Accounts outside GitHub count as separate people (`name@codeberg.org`) and show the service's logo. A server's address can be changed in the settings without losing data. The database changes its format: older versions of Trackberg must not be used with it afterwards.
- "Implement…" for issues of public repositories on Codeberg and Forgejo servers; needs the new `trackberg-claude`.
- Notifications from Codeberg and Forgejo servers in the inbox, when the server's token has write permission for notifications. "Done" marks them as read on the server; mute and unsubscribe are GitHub only.
- Claude analyses, reviews and follow-up questions for repositories on Codeberg and Forgejo servers, with the CI results of pull requests. For private repositories Trackberg sends the changed files, its token stays with it. The Claude account decides which servers it contacts (`AllowedHosts` in `trackberg-claude.conf`, empty by default) and needs the new `trackberg-claude`.
- Reviews of private repositories (GitHub too) tell Claude which changed files it did not get (binary, too large, not UTF-8), and a pull request's own `.gitignore` or `.gitattributes` can no longer hide changes from the diff.
- "Implement…" on issues: Claude Code implements the issue in configurable stages (implementation, reviews for security, clean code, database, performance, UX and accessibility, tests, then commits with before/after screenshots), each in a fresh session, looping back while reviews have findings. Patches, screenshots and a log of all prompts and replies end up in `/impl/<repo>-<number>/`. Questions arrive as desktop notifications and are answered on the issue page; jobs survive reboots and the usage limit. Needs `FullAccess=true` on the Claude account and the new `trackberg-claude-implement.timer`.
- Implement uses less quota: all review stages run on the same state and their findings go back together; later rounds review only what changed since a stage's last pass, unchanged passed stages are skipped; stages share the test environment through `notes.md` and get the history of findings and answers. Cost per stage is logged and shown. Default review prompts let the two reviewers check each other's findings, but only when there are any; re-checks in later rounds and fixing concrete findings run without subagents unless the changes are substantial. When an issue does not reproduce (on the reporter's versions where possible), the implementation stops with questions to forward to the reporter instead of fixing a guessed cause. Subagents run in the foreground only (a background subagent's result got lost).

## [0.2.0] - 2026-12-20

First tagged release.

### Added

- Issue and pull request statistics for buckets of repositories and single repositories: opened, closed, merged, backlog, time to first review/reply/merge, unanswered items, new and top contributors, drafts.
- Views: saved filters (bots, authors, labels, author categories, drafts) for any bucket or repository.
- Drill-down from every chart to item lists with filters, item details with body, comments and reviews.
- Author pages with activity, discussion and review charts; author categories (team, company, partner, contributor, bot).
- Participation: comments and review verdicts per period, dashboard review chart.
- Notifications inbox with saved filter queries, keyboard navigation, bulk done/mute/unsubscribe, locally tracked done state.
- Single instance, `trackberg://inbox` URL scheme and userscript, extra windows.
- Optional Claude Code analyses, reviews and follow-up questions via a socket-activated service running as another local account, with reference repositories, CI check results, an optional container tool and an optional full-access mode.
- Experimental Android build via KDE Craft.
