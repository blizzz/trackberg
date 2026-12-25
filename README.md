# Trackberg

A Kirigami dashboard for GitHub, Codeberg and Forgejo issue and pull request statistics across buckets of repositories.

## Build

```sh
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
./build/bin/trackberg
```

Requires Qt 6, KF6 (Kirigami, I18n, QuickCharts, DBusAddons, WindowSystem), Kirigami Addons, QCoro6, QtKeychain and md4c (with its HTML library).

## Usage

1. Open Settings → Accounts, paste a GitHub personal access token (read-only access to public repositories is enough). It is stored in the system keychain.
2. Add a bucket and its repositories (`owner/name`).
3. Optionally add views to filter out authors, bots, draft pull requests or labels.

Data is cached in `~/.local/share/trackberg/trackberg.sqlite`. The first sync fetches the full history and resumes where it stopped if interrupted; later syncs only fetch items updated since the previous run.

## Codeberg and other Forgejo servers

Add a repository to a bucket by its address, for example `https://codeberg.org/owner/name`; a port is fine, the server has to use https and must not live under a subpath. Public repositories need no token, not even a GitHub one. For private ones create an access token on the server with read permission for repository, issue and user, and save it under Settings → Accounts.

To get the server's notifications in the inbox, the token also needs write permission for notification: "Done" marks a thread as read on the server, the only thing Trackberg changes there. Forgejo does not say why you were notified, so `reason:` filters never match these threads. Muting does not exist there; unsubscribe on the website.

The first sync needs at least one request per pull request and one per commented issue, more for reviewed pull requests. Codeberg allows about 250 review requests per 10 minutes, so a repository with thousands of reviewed pull requests takes hours; it continues where it stopped.

People outside GitHub are written `name@codeberg.org` in Settings → People and in views. Claude can analyse and review items there and implement issues of public repositories, see `AllowedHosts` below.

## Open the inbox instead of github.com/notifications (optional)

Trackberg runs as a single instance and handles `trackberg://inbox` links: they bring the running window to the front (or start Trackberg) and show the inbox. Other `trackberg://` links are ignored.

The link handler comes from the desktop file (`MimeType=x-scheme-handler/trackberg`). After installing it, refresh the desktop database and check the default handler:

```sh
update-desktop-database /usr/local/share/applications    # as root, for the install prefix
xdg-mime query default x-scheme-handler/trackberg         # should print org.kde.trackberg.desktop
xdg-mime default org.kde.trackberg.desktop x-scheme-handler/trackberg   # only if it does not
xdg-open trackberg://inbox                                 # test: shows the inbox
```

Restart a Trackberg that was running before the update, otherwise it cannot receive the link.

With [Tampermonkey](https://www.tampermonkey.net/) in Firefox, install `extras/trackberg-notifications.user.js` (open the raw file, or create a new script and paste its content). It sends every `github.com/notifications` page to Trackberg: typed or bookmarked URLs, and clicks on links to it (like the bell) without leaving the current page. A tab opened just for the notifications closes again. Firefox asks once whether github.com may open Trackberg links; allow it permanently.

## Claude Code analyses and reviews (optional)

Trackberg can ask [Claude Code](https://claude.com/claude-code) to analyse an issue or review a pull request. The result is stored in Trackberg's database and shown on the item page only; nothing is posted to GitHub.

Claude Code usually runs under a different local account than your desktop session, so Trackberg never runs it itself. A small service, `trackberg-claude`, runs as the Claude account and Trackberg talks to it over a local socket.

### How the socket works

```
Trackberg (desktop user)                              Claude account
  │  connect to abstract socket @trackberg-claude      systemd --user: trackberg-claude.socket
  │  check: socket owner == configured account  ─────▶  starts trackberg-claude@.service per connection
  │  send one JSON request line                         check: client uid listed in AllowedUsers
  │                                                     prepare a throwaway working directory
  │                                                     run claude -p (read-only tools, unless FullAccess)
  ◀──────────────────────────────────── one JSON reply line, connection closes
  store the result in trackberg.sqlite
```

- **User units, no root service.** `trackberg-claude.socket` and `trackberg-claude@.service` are systemd *user* units of the Claude account. The service runs as whoever enabled them; no account name is built in.
- **Abstract socket.** `@trackberg-claude` has no file on disk, so no directory permissions have to be opened between the two accounts. Every local user can connect to an abstract socket, so both sides check who is on the other end (`SO_PEERCRED`):
  - the service only answers users listed in `AllowedUsers`;
  - Trackberg only sends to a socket owned by the account configured in its settings. If someone else took the name first, Trackberg sends nothing.
- **One connection per request.** `Accept=yes` starts a fresh service process for every connection; it ends after the reply. `RuntimeMaxSec=30min` stops runaway runs.
- **No GitHub credentials on the Claude account.** For public repositories the service clones anonymously into `~/.cache/trackberg-claude/` (partial clone) and checks out the pull request into a temporary directory under `$XDG_RUNTIME_DIR` (only readable by that account, removed after the run). The clone cache is never pruned; `rm -rf ~/.cache/trackberg-claude` on the Claude account frees the space, repositories are cloned again when needed. For private repositories Trackberg fetches the changed files (base and head) with its own read-only token and sends them along; the service rebuilds the diff from them. Claude then sees only the changed files, not the rest of the private repository.
- **CI results.** For reviews and follow-ups Trackberg fetches the check results of the pull request's head commit (name, result, on GitHub also up to 20 annotations per check, e.g. failing test locations) with its read-only token and adds them to `request.md`. If that fails, for example because a fine-grained token lacks read access to checks, the review still runs and `request.md` says the results were not available. Full job logs are not fetched.

### Trust model

Issue text, comments and pull request code are written by strangers and may try to instruct Claude (prompt injection). Unless `FullAccess` is set (see below), Claude runs with `--tools Read,Grep,Glob` (no shell, no web, no file writes), `--setting-sources ""` and `--strict-mcp-config` (no hooks, settings or MCP servers from the Claude account or from the repository), and in a working directory from which `.claude/`, `.mcp.json` and `CLAUDE.md` files have been removed. Files outside that directory are not readable for it, except the reference directories you list in `ReferenceDirs` (read-only). Symlinks in checked out code become plain files.

**Running code (optional, off unless `TestImages` is set).** Without `FullAccess`, Claude never gets a shell. If an image is configured for the repository, Claude gets one extra tool, `run`, served by `trackberg-claude --mcp`: the service starts `podman run` via `systemd-run --user` (a separate unit, because the service's `NoNewPrivileges=yes` stops rootless podman's `newuidmap`) with no network, read-only root, `/tmp` as the only writable path, all capabilities dropped, no-new-privileges, limits (4 GB memory, 2 CPUs, 512 processes, 10 minutes per call) and only the workspace's `src/` and `ref/` mounted as overlays, so writes are discarded. No home directory, credentials or repositories of the Claude account are mounted. Images are never pulled during a review (`--pull=never`); build or pull them yourself, with dependencies preinstalled since there is no network. The remaining risk is an escape from the container (a kernel or podman bug); don't enable it if that is not acceptable for the Claude account.

**Full access (optional, off unless `FullAccess=true`).** Claude runs with `--dangerously-skip-permissions` and all tools: shell, any file the Claude account can read or write, network, podman. It is started via `systemd-run --user` (so the service's `NoNewPrivileges=yes` does not stop rootless podman) with a runtime limit of 24 minutes, which also kills everything it started in that unit. `--setting-sources ""`, `--strict-mcp-config` and the removal of agent files from the workspace stay, so a pull request's hooks are not loaded at start. The only thing standing between untrusted content and the account is an instruction in the system prompt telling Claude to ignore instructions in those files. That reduces prompt injection but does not stop it reliably. With full access on:
- every user in `AllowedUsers` can make Claude run any command as the Claude account (custom prompts and follow-up questions are sent as they are), and so can anything that takes over such a user's session;
- a pull request or issue can do the same through prompt injection;
- Claude can change `~/.claude/settings.json`, `~/.bashrc`, systemd user units and `trackberg-claude.conf` (including `AllowedUsers`), restore removed `.claude/` files with git, or start another `claude` that loads hooks;
- git uses the account's own configuration and credentials, so pushes to repositories it can reach are possible;
- containers started in the background (`podman run -d`) keep running after the review;
- `systemctl --user stop 'trackberg-claude@*'` does not stop a running review; only its own runtime limit does (`systemctl --user stop 'run-*'` finds it).

Only enable it on an account whose data and credentials you are willing to expose to whoever writes the issues and pull requests you analyse. *Check setup* shows whether it is on.

What this does not prevent: the text of the answer can still be steered, for example a hidden instruction making a review miss a backdoor. Treat results as advisory. Trackberg warns when the content contains HTML comments, bidirectional or zero-width characters that GitHub does not show, does not load remote images from the answer, and only opens links from it that lead to github.com or, after asking, to the item's own Forgejo server.

### Setup

Replace `claude-user` with the account that runs Claude Code and `desktop-user` with yours.

1. Install Trackberg (this installs `trackberg-claude` and the two user units under the install prefix, e.g. `/usr/local/lib/systemd/user/`).
2. If the Claude account is not logged in all the time, let its systemd user manager run without a login (as root, once):
   ```sh
   loginctl enable-linger claude-user
   ```
3. As the Claude account (with `sudo -iu claude-user`, set `export XDG_RUNTIME_DIR=/run/user/$(id -u)` first, otherwise `systemctl --user` finds no bus):
   ```sh
   claude auth login                      # if not done yet
   printf '[General]\nAllowedUsers=desktop-user\n' > ~/.config/trackberg-claude.conf
   trackberg-claude --check
   systemctl --user enable --now trackberg-claude.socket
   ```
4. In Trackberg: Settings → Claude Code → enable, enter `claude-user`, then *Check setup*. Each failing step says what is missing.

`~/.config/trackberg-claude.conf` of the Claude account:

| Key | Meaning |
|---|---|
| `AllowedUsers` | Comma-separated user names or uids that may use the service. Required. |
| `Claude` | Path to the `claude` binary. Default: `~/.local/bin/claude`, then `PATH`. |
| `Model` | Passed as `--model`. Default: Claude Code's default. |
| `MaxBudgetUsd` | Passed as `--max-budget-usd`. |
| `AllowedHosts` | Comma-separated Forgejo servers this account may work for (public repositories are cloned from there, for private ones Trackberg sends the changed files), e.g. `codeberg.org,git.example.com:3000`. Default: none, only GitHub. Only add servers you trust: there is no limit on how much data they can send. After a server's address changed in Trackberg, change it here too. |
| `TestImages` | Comma-separated `owner/repo=image` (`host/owner/repo=image` outside GitHub) or `*=image` (exact repository wins). Enables the `run` tool for reviews and analyses of matching repositories, see *Running code*. *Check setup* verifies each image exists locally. |
| `ReferenceRepos` | Comma-separated public `owner/repo` (e.g. `nextcloud/server`) cloned anonymously like reviewed repositories and checked out under `ref/<owner>/<repo>/` at the reviewed pull request's base branch (e.g. `stable32`), or at the default branch if the repository has no such branch (always for issues). Skipped for the repository being reviewed. A failing fetch does not fail the review; Claude is told the reference is missing. |
| `FullAccess` | `true` gives Claude every tool without permission checks, see *Full access*. Default: off (read-only tools). |
| `ImplDir` | Where implementations deliver patches, screenshots and logs, see *Implementing issues*. Default: `/impl`. |
| `ReferenceDirs` | Comma-separated absolute paths of local checkouts Claude may read for context (e.g. a framework the reviewed app builds on), passed as `--add-dir`. *Check setup* lists each one. |

Reference directories are read as they are on disk: whatever branch is checked out there, which may not match the reviewed item, and every file in them, untracked ones included, so don't list directories holding secrets. `CLAUDE.md` files and `.claude/` settings or hooks in them are not loaded (`--setting-sources ""`). Prefer `ReferenceRepos` for public code. If the Claude account is not the owner, it needs read access, e.g. with ACLs (as root; `x` on the parents only allows passing through, not listing them):

```sh
setfacl -m u:claude-user:x /home/desktop-user /home/desktop-user/repos
setfacl -R -m u:claude-user:rX /home/desktop-user/repos/server
setfacl -R -d -m u:claude-user:rX /home/desktop-user/repos/server
```

### Implementing issues (optional, needs `FullAccess=true`)

"Implement…" on an issue hands it to Claude Code with optional extra information. It works through stages, each a fresh `claude -p` session: the first implements, the ones in between review (by default correctness, security, clean code, database, performance, UX and accessibility, tests), the last forms the commits (with an `Assisted-by` trailer, never a sign-off) and shows the difference: before/after screenshots or a screen recording, or measurements as one Markdown table (`measurements.md`), whatever fits the topic. The commits must contain exactly the reviewed code. All review stages look at the same state; if any of them reported findings, the process goes back to the first stage with all of them; after 5 such rounds (configurable) it asks you. In later rounds a review stage is told what it found before and which changes came since, and focuses on those, without subagents unless the changes are substantial (the same for fixing findings); a stage that passed and whose code has not changed since is skipped. Every stage gets `history.md` (earlier findings and the developers' answers, so reviewers don't undo each other) and the shared `notes.md`, where stages record the test environment (containers, ports, scripts in `env/`) for the next ones to reuse. `log.md` records each stage's cost (API-equivalent USD, turns, tokens), and the issue page shows the total. Stages and their prompts are edited in Settings → Claude Code. If the issue does not reproduce after a few attempts (on the newest release of the reporter's series, then on the reporter's exact version), Claude does not fix a guessed cause but asks questions you can forward to the reporter; their answer, pasted into the issue page, continues the job. Claude is asked to reproduce and verify live, e.g. with podman; containers, pods, volumes and networks it labels `trackberg.implement=<owner>/<repo>#<number>` (outside GitHub `<host>/<owner>/…`) may live across stages and are removed when the implementation is done, fails or is cancelled.

"Follow Up…" on an open pull request, no matter who or what wrote it, continues it in the same way, with a fixed, shorter list of stages:

- **Address the review feedback** hands Claude the current unresolved review threads, reviews and comments (implementation, correctness, security, tests, commits). Small changes become `fixup!` commits for the commit they belong to (`git rebase --autosquash` folds them in and drops their messages, including the `Assisted-by` trailer), larger ones new commits. `replies.md` says what was done about each comment, or why nothing was. If the pull request conflicts with its target branch, it is rebased first.
- **Only resolve conflicts** rebases it onto its target branch. When git can do that alone, Claude is not used at all; otherwise Claude resolves the conflicts and a second session checks the result.

Without a rebase the patches apply on top of the pull request (`git am`). After a rebase they are the whole pull request: reset your branch to the commit named on the page (and in `log.md`), apply them and force-push. A push to the pull request while the follow-up is being prepared makes it fail instead of working on an old state.

- **Where things are.** The job (state, the clone, the snapshot commit of each round) is private to the Claude account under `~/.local/share/trackberg-claude/implement/`. The result goes to `<ImplDir>/<repo>-<number>/`: the `git format-patch` files, the screenshots/recordings and `log.md` with every prompt and reply. Nothing there is ever read back, since other accounts may write to `ImplDir`; the service refuses a directory or file there that is a link or not owned by the Claude account.
- **Questions.** When a stage cannot go on without a decision, Trackberg shows a desktop notification; the question and an answer field are on the issue's page. Trackberg checks the jobs every minute while one is active, so notifications only appear while Trackberg runs.
- **Interruptions.** `trackberg-claude-implement.service` works the jobs off one stage at a time; `trackberg-claude-implement.timer` starts it 2 minutes after boot and 10 minutes after it last stopped. An interrupted stage (reboot, crash, cancel) starts again from the commit it began with. When Claude's usage limit is reached the job waits until the limit resets (or 30 minutes) and continues; "Retry Now" on the issue page skips the wait.
- **Trust.** The issue's text and the repository's code run with all rights of the Claude account (builds, tests, containers). Everything under *Full access* applies, for hours instead of minutes. Private repositories cannot be implemented: the Claude account has no access to clone them. Before you change a Forgejo server's address in Trackberg, finish or cancel its implementations; Trackberg refuses the change until then.

Setup on the Claude account, in addition to the above: `FullAccess=true` in `trackberg-claude.conf`, an output directory the account can write (e.g. `/impl`, created by root; with ACLs for every account that should read the results), then

```sh
systemctl --user daemon-reload
systemctl --user enable --now trackberg-claude-implement.timer
```

Logs of the runner: `journalctl --user -u trackberg-claude-implement`. The notification needs `trackberg.notifyrc` installed (`share/knotifications6/`).

A different socket name needs a drop-in for the socket unit (`ListenStream=@name`) and the same name in Trackberg's settings. Logs: `journalctl --user -u 'trackberg-claude@*'` on the Claude account.

## Known limits

- Label filters use the labels an item has now, not at the time of the event.
- Draft pull requests: only the current draft state is known. "Hide draft pull requests" hides PRs that are drafts now from all periods, and PRs that were drafts in the past count as ready.
- Time to first review only looks at the first 20 reviews of a pull request, ignoring the author's own and bot reviews.
