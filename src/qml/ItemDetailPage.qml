// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Nav.js" as Nav
import "Login.js" as Login

Kirigami.ScrollablePage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    required property int repoId
    required property int number
    // scope for author pages opened from logins; empty = all repositories in buckets
    property var repoIds: []
    property var filter: ({})
    // set when opened from a notification: offers "Done" (button and E), then goes back
    property string threadId
    required property string url
    property string itemTitle
    property var details: ({})
    property string error
    property var requestedImages: []
    // address used in the text by absolute address, Forgejo's attachments are relative
    property var imageLinks: ({})
    property bool loading: true
    property var localImages: ({})
    readonly property bool isPr: details.reviews !== undefined
    readonly property bool onGithub: (details.host ?? "github.com") === "github.com"
    readonly property bool claudeUsable: details.owner !== undefined && (onGithub || (details.isPrivate !== undefined && (!isPr || !!details.baseRefOid)))
    property string movedFrom
    // as Claude keeps results and jobs
    readonly property string claudeOwner: !details.owner ? "" : onGithub ? details.owner : details.host + "/" + details.owner
    readonly property string claudeKey: claudeOwner ? Claude.key(claudeOwner, details.name, number) : ""
    readonly property var claudeJob: claudeKey ? (Claude.jobs[claudeKey] ?? null) : null
    readonly property bool claudeBusy: preparingClaude || (claudeJob !== null && claudeJob.state !== "error")
    property var claudeResult: ({})
    property var claudeRequest: null
    property bool preparingClaude: false
    property string preparingText
    property string claudeError
    readonly property var implementation: claudeKey ? (Claude.implementations[claudeKey] ?? null) : null
    readonly property bool implementing: implementation !== null && !["done", "failed", "cancelled"].includes(implementation.status)
    property string implementError
    // {mode, notes} while the pull request's current state is fetched
    property var followUpRequest: null
    property string claudeQuestion
    readonly property var followUps: claudeResult.followUps ?? []

    component ClaudeAnswer: LinkLabel {
        font: Kirigami.Theme.defaultFont
        textFormat: TextEdit.RichText
        wrapMode: Text.Wrap
        onLinkActivated: link => page.openClaudeLink(link)
    }

    // logins become links (`login()`) that open the author page
    component LoginLabel: QQC2.Label {
        textFormat: Text.StyledText
        onLinkActivated: link => page.openAuthor(link.slice("trackberg-author:".length))
        HoverHandler {
            cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
        }
    }

    Settings {
        id: dashboardSettings
        category: "Dashboard"
        property bool monthly: false
        property int rangeIndex: 3
        property string customFrom
        property string customTo
    }

    function escaped(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
    }

    // for message boxes: they detect rich text, and errors may quote what a server sent
    function plain(text) {
        return text ? "<span>" + escaped(text).replace(/\n/g, "<br>") + "</span>" : "";
    }

    function login(actor) {
        const name = actor?.login;
        return name ? `<a href="trackberg-author:${escaped(name)}">${escaped(Login.bare(name))}</a>` : "ghost";
    }

    function openAuthor(login) {
        let repoIds = page.repoIds;
        if (repoIds.length === 0) {
            const all = new Set();
            for (let i = 0; i < BucketModel.rowCount(); ++i) {
                (BucketModel.get(i).repoIds ?? []).forEach(id => all.add(id));
            }
            repoIds = Array.from(all);
        }
        Nav.open(page.stack, "AuthorPage", {
            login: login,
            repoIds: repoIds,
            filter: Object.assign({}, page.filter, { author: "", participant: "" }),
            initialRangeIndex: dashboardSettings.rangeIndex,
            initialCustomFrom: dashboardSettings.customFrom,
            initialCustomTo: dashboardSettings.customTo,
            initialMonthly: dashboardSettings.monthly,
        });
    }

    component CopyMarkdownButton: QQC2.ToolButton {
        property string markdown
        Layout.alignment: Qt.AlignTop
        icon.name: "edit-copy"
        text: i18n("Copy Markdown")
        display: QQC2.AbstractButton.IconOnly
        QQC2.ToolTip.text: text
        QQC2.ToolTip.visible: hovered
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        onClicked: {
            Clipboard.copy(markdown);
            page.QQC2.ApplicationWindow.window.showPassiveNotification(i18n("Markdown copied"));
        }
    }

    function toHtml(markdown) {
        return Markdown.toHtml(markdown, localImages, i18nc("placeholder for a remote image, %1 is its description", "Load image: %1", "%1"));
    }

    Connections {
        target: Markdown
        function onImageReady(url, localUrl) {
            const images = Object.assign({}, page.localImages);
            images[page.imageLinks[url] ?? url] = localUrl;
            page.localImages = images;
        }
        function onImageFailed(url, error) {
            if (!page.requestedImages.includes(url)) {
                return;
            }
            page.error = i18n("Could not load image: %1", error);
        }
    }

    function openLink(link) {
        if (!link) {
            return;
        }
        const image = Markdown.imageUrl(link);
        if (image) {
            const source = Markdown.openableUrl(image, page.url) || image;
            page.imageLinks[source] = image;
            page.requestedImages = page.requestedImages.concat([source]);
            Markdown.fetchImage(source, bodyLabel.width);
            return;
        }
        const target = Markdown.openableUrl(link, page.url);
        if (target) {
            Qt.openUrlExternally(target);
        } else {
            page.error = i18n("Not opened, only web and mail links open: %1", link);
        }
    }

    title: details.title || itemTitle || "#" + number

    function reviewState(state) {
        switch (state) {
        case "APPROVED": return i18nc("review state", "approved");
        case "CHANGES_REQUESTED": return i18nc("review state", "changes requested");
        case "COMMENTED": return i18nc("review state", "commented");
        case "DISMISSED": return i18nc("review state", "dismissed");
        case "PENDING": return i18nc("review state", "pending");
        }
        return state;
    }

    function dateTime(iso) {
        return iso ? new Date(iso).toLocaleString(Qt.locale(), Locale.ShortFormat) : "";
    }

    Component.onCompleted: Syncer.fetchDetails(repoId, number)

    Connections {
        target: Syncer
        function onDetailsLoaded(repoId, number, details, error) {
            if (repoId !== page.repoId || number !== page.number) {
                return;
            }
            page.details = details;
            if (page.movedFrom && details.host) {
                page.url = page.url.replace(`https://${page.movedFrom}/`, `https://${details.host}/`);
                page.movedFrom = "";
            }
            page.error = error;
            page.loading = false;
            page.loadClaudeResult();
        }
        function onForgejoHostMoved(from, error) {
            if (!error && page.details.host === from) {
                page.movedFrom = from;
                page.claudeRequest = null;
                page.preparingClaude = false;
                Syncer.fetchDetails(page.repoId, page.number);
            }
        }
        function onChecksLoaded(owner, name, number, headOid, checks, error) {
            if (page.claudeRequest?.headOid !== headOid || Claude.key(owner, name, number) !== page.claudeKey) {
                return;
            }
            const request = page.claudeRequest;
            if (error) {
                request.checksError = error;
            } else {
                request.checks = checks;
            }
            page.claudeRequest = null;
            page.preparingClaude = false;
            page.continueClaude(request);
        }
        function onFollowUpLoaded(owner, name, number, item, error) {
            if (!page.followUpRequest || Claude.key(owner, name, number) !== page.claudeKey) {
                return;
            }
            const d = page.details;
            const request = Object.assign({}, item, page.followUpRequest, {
                host: d.host ?? "github.com", owner: d.owner, repo: d.name, number: page.number, isPrivate: d.isPrivate
            });
            page.followUpRequest = null;
            const failure = error || Claude.followUp(request);
            if (failure) {
                page.implementError = failure;
            }
        }
        function onPrFilesLoaded(owner, name, number, headOid, files, truncated, error) {
            if (page.claudeRequest?.headOid !== headOid || Claude.key(owner, name, number) !== page.claudeKey) {
                return;
            }
            // left over from an earlier page, this request still waits for its CI results
            if (headOid && page.claudeRequest.checks === undefined && page.claudeRequest.checksError === undefined) {
                return;
            }
            page.preparingClaude = false;
            if (error) {
                page.claudeError = error;
                return;
            }
            const request = page.claudeRequest;
            request.files = files;
            request.filesTruncated = truncated;
            page.claudeRequest = null;
            page.claudeError = Claude.run(request);
        }
    }

    Connections {
        target: Claude
        function onImplementationError(key, error) {
            if (key === page.claudeKey) {
                page.implementError = error;
            }
        }
        function onFinished(owner, repo, number) {
            if (Claude.key(owner, repo, number) === page.claudeKey) {
                page.claudeQuestion = "";
                questionField.text = "";
                page.loadClaudeResult();
            }
        }
    }

    function loadClaudeResult() {
        page.claudeResult = page.claudeOwner ? Claude.result(page.claudeOwner, page.details.name, page.number) : {};
    }

    readonly property string claudeKind: page.isPr ? "review" : "analyze"
    readonly property string claudeRunText: page.isPr ? (page.claudeResult.text ? i18n("Review again with Claude") : i18n("Review with Claude"))
                                                      : (page.claudeResult.text ? i18n("Analyze again with Claude") : i18n("Analyze with Claude"))

    // instructions: the task part of the prompt for this run; the settings' prompt when not given
    // a new review or analysis discards the follow-up thread, which may have taken many runs
    function startOver(instructions) {
        if (page.followUps.length > 0) {
            startOverDialog.instructions = instructions;
            startOverDialog.open();
        } else {
            page.startClaude(undefined, instructions);
        }
    }

    function startClaude(question, instructions) {
        page.claudeError = "";
        page.claudeQuestion = question ?? "";
        const d = page.details;
        const kind = question ? page.claudeResult.kind : page.claudeKind;
        const request = {
            kind: kind,
            host: d.host ?? "github.com",
            owner: d.owner,
            repo: d.name,
            number: page.number,
            isPrivate: d.isPrivate,
            title: d.title ?? "",
            body: d.body ?? "",
            comments: (d.comments?.nodes ?? []).map(c => ({ author: c.author?.login ?? "ghost", createdAt: c.createdAt, body: c.body })),
            reviews: (d.reviews?.nodes ?? []).map(r => ({ author: r.author?.login ?? "ghost", state: r.state, body: r.body ?? "" })),
            baseRef: d.baseRefName ?? "",
            baseOid: d.baseRefOid ?? "",
            headOid: d.headRefOid ?? ""
        };
        if (question) {
            if (page.claudeResult.custom) {
                request.instructions = page.claudeResult.instructions;
            }
        } else {
            const text = instructions ?? Claude.prompt(kind);
            if (text.trim() !== Claude.defaultPrompt(kind).trim()) {
                request.instructions = text;
            }
        }
        if (question) {
            request.question = question;
            request.previous = page.claudeResult.text;
            request.thread = page.followUps.map(f => ({ question: f.question, answer: f.answer }));
        }
        if (page.isPr && request.headOid) {
            page.claudeRequest = request;
            page.preparingText = i18n("Fetching the CI results…");
            page.preparingClaude = true;
            Syncer.fetchChecks(request.host, d.owner, d.name, page.number, request.headOid);
            return;
        }
        page.continueClaude(request);
    }

    function continueClaude(request) {
        // the Claude account cannot clone private repositories, so the changed files travel with the request
        if (page.isPr && request.isPrivate) {
            page.claudeRequest = request;
            page.preparingText = i18n("Fetching the changed files…");
            page.preparingClaude = true;
            Syncer.fetchPrFiles(request.host, request.owner, request.repo, page.number, request.baseOid, request.headOid);
            return;
        }
        page.claudeError = Claude.run(request);
    }

    function startImplement(notes) {
        const d = page.details;
        page.implementError = "";
        const error = Claude.implement({
            host: d.host ?? "github.com",
            owner: d.owner,
            repo: d.name,
            number: page.number,
            isPrivate: d.isPrivate,
            title: d.title ?? "",
            body: d.body ?? "",
            comments: (d.comments?.nodes ?? []).map(c => ({ author: c.author?.login ?? "ghost", createdAt: c.createdAt, body: c.body })),
            notes: notes
        });
        // an error can also have arrived by signal during the call
        if (error) {
            page.implementError = error;
        }
    }

    function startFollowUp(mode, notes) {
        page.implementError = "";
        page.followUpRequest = { mode: mode, notes: notes };
        Syncer.fetchFollowUp(page.details.host ?? "github.com", page.details.owner, page.details.name, page.number);
    }

    function implementationText(j) {
        const text = implementationStatusText(j);
        return j.costUsd > 0 ? i18n("%1 Cost so far: %2 USD (API-equivalent).", text, j.costUsd.toFixed(2)) : text;
    }

    function implementationStatusText(j) {
        const stage = i18n("stage %1 of %2 (%3), round %4", j.stage + 1, j.stageCount, j.stageName, j.round + 1);
        switch (j.status) {
        case "running":
            if (j.mode) {
                return j.mode === "conflicts" ? i18n("Claude is resolving the conflicts, now in %1. You get a notification when it is done or has a question.", stage)
                                              : i18n("Claude is addressing the feedback, now in %1. This takes long; you get a notification when it is done or has a question.", stage);
            }
            return i18n("Claude is implementing the issue, now in %1. This takes long; you get a notification when it is done or has a question.", stage);
        case "waiting-user":
            return i18n("Claude has a question in %1:", stage);
        case "waiting-quota":
            return i18n("The Claude usage limit is reached. Claude continues in %1 after %2.", stage,
                        new Date(j.retryAt * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat));
        case "failed":
            return j.mode ? i18n("The follow-up failed in %1: %2", stage, j.error) : i18n("The implementation failed in %1: %2", stage, j.error);
        case "cancelled":
            return j.mode ? i18n("The follow-up was cancelled in %1.", stage) : i18n("The implementation was cancelled in %1.", stage);
        default:
            if (j.mode) {
                const patches = j.target ? i18n("The patches in %1 are the whole pull request, rebased. Reset your branch to %2, apply them with \"git am\" and force-push.", j.outputDir, j.target.slice(0, 12))
                                         : i18n("Patches in %1, if any were needed, apply on top of the pull request with \"git am\".", j.outputDir);
                return j.mode === "feedback" ? i18n("The follow-up is done. %1 replies.md there says what was done about each comment.", patches) : i18n("The conflicts are resolved. %1", patches);
            }
            return i18n("The implementation is done. The patches, screenshots and the log of all prompts and replies are in %1.", j.outputDir);
        }
    }

    // links in Claude's answer could carry data out, so only links to GitHub and the item's own server open;
    // whoever runs that server can read what the address carries
    function openClaudeLink(link) {
        const host = page.details.host ?? "github.com";
        if (!link || Markdown.imageUrl(link) || link.startsWith("https://github.com/")) {
            page.openLink(link);
        } else if (link.startsWith(`https://${host}/`)) {
            linkDialog.link = link;
            linkDialog.open();
        } else {
            const hosts = page.onGithub ? host : "github.com, " + host;
            page.claudeError = i18n("Not opened, from Claude's answer only links to %1 open: %2", hosts, link);
        }
    }

    function markDone() {
        Notifier.markDone([page.threadId]);
        page.stack.pop();
    }

    // a key handler, not an Action shortcut: pages kept for "forward" stay alive and their shortcuts would fire in the inbox
    Keys.onPressed: event => {
        if (event.key === Qt.Key_E && event.modifiers === Qt.NoModifier && page.threadId !== "") {
            page.markDone();
            event.accepted = true;
        }
    }

    actions: [
        Kirigami.Action {
            visible: page.threadId !== ""
            icon.name: "checkmark"
            text: i18n("Done")
            tooltip: i18n("Mark the notification as done and go back (E)")
            onTriggered: page.markDone()
        },
        Kirigami.Action {
            visible: Claude.enabled && page.claudeUsable
            enabled: !page.claudeBusy
            icon.name: "tools-wizard"
            text: page.claudeRunText
            tooltip: page.followUps.length > 0 ? i18n("Starts over: the follow-up questions and answers are discarded") : ""
            onTriggered: page.startOver()
            displayComponent: RowLayout {
                spacing: 0
                QQC2.ToolButton {
                    icon.name: "tools-wizard"
                    text: page.claudeRunText
                    enabled: !page.claudeBusy
                    QQC2.ToolTip.text: page.followUps.length > 0 ? i18n("Starts over: the follow-up questions and answers are discarded") : ""
                    QQC2.ToolTip.visible: hovered && QQC2.ToolTip.text !== ""
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: page.startOver()
                }
                QQC2.ToolButton {
                    id: promptMenuButton
                    icon.name: "arrow-down"
                    text: i18n("More Claude options")
                    display: QQC2.AbstractButton.IconOnly
                    enabled: !page.claudeBusy
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: promptMenu.popup(promptMenuButton, 0, promptMenuButton.height)
                    QQC2.Menu {
                        id: promptMenu
                        QQC2.MenuItem {
                            icon.name: "document-edit"
                            text: i18n("Edit prompt for this run…")
                            onTriggered: {
                                promptEditor.text = Claude.prompt(page.claudeKind);
                                promptDialog.open();
                            }
                        }
                    }
                }
            }
        },
        Kirigami.Action {
            visible: Claude.enabled && Claude.fullAccess && page.claudeUsable && !page.isPr
            enabled: !page.implementing && !page.details.isPrivate
            icon.name: "run-build"
            text: i18n("Implement…")
            tooltip: page.details.isPrivate ? i18n("Not for private repositories: the Claude account cannot clone them")
                                            : i18n("Let Claude Code implement the issue in stages that review each other")
            onTriggered: {
                notesEditor.text = "";
                implementDialog.open();
            }
        },
        Kirigami.Action {
            visible: Claude.enabled && Claude.fullAccess && page.claudeUsable && page.isPr && page.details.state === "OPEN"
            enabled: !page.implementing && !page.followUpRequest && !page.details.isPrivate
            icon.name: "run-build"
            text: i18n("Follow Up…")
            tooltip: page.details.isPrivate ? i18n("Not for private repositories: the Claude account cannot clone them")
                                            : i18n("Let Claude Code address review feedback or resolve conflicts")
            onTriggered: {
                followUpNotes.text = "";
                followUpDialog.open();
            }
        },
        Kirigami.Action {
            icon.name: "internet-services"
            text: page.url.startsWith("https://github.com/") ? i18n("Open on GitHub") : i18n("Open in Browser")
            onTriggered: Qt.openUrlExternally(page.url)
        },
        Kirigami.Action {
            icon.name: "edit-copy"
            text: i18n("Copy Link")
            displayHint: Kirigami.DisplayHint.AlwaysHide
            onTriggered: {
                Clipboard.copy(page.url);
                page.QQC2.ApplicationWindow.window.showPassiveNotification(i18n("Link copied"));
            }
        },
        Kirigami.Action {
            icon.name: "window-new"
            text: i18n("Open in New Window")
            visible: Qt.platform.os !== "android"
            tooltip: i18n("Move this page into its own window (Ctrl+Shift+N)")
            displayHint: Kirigami.DisplayHint.AlwaysHide
            onTriggered: page.QQC2.ApplicationWindow.window.detachPage(page)
        }
    ]

    Kirigami.Dialog {
        id: promptDialog
        parent: page.QQC2.Overlay.overlay
        title: page.isPr ? i18n("Review with this prompt") : i18n("Analyze with this prompt")
        preferredWidth: Kirigami.Units.gridUnit * 36
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                icon.name: "edit-undo"
                text: i18n("Reset to default")
                enabled: promptEditor.text.trim() !== Claude.defaultPrompt(page.claudeKind).trim()
                onTriggered: promptEditor.text = Claude.defaultPrompt(page.claudeKind)
            },
            Kirigami.Action {
                icon.name: "tools-wizard"
                text: page.isPr ? i18n("Review") : i18n("Analyze")
                enabled: promptEditor.text.trim() !== ""
                onTriggered: {
                    promptDialog.close();
                    page.startOver(promptEditor.text);
                }
            }
        ]

        ColumnLayout {
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("Only for this run; the setting stays unchanged. Trackberg adds what the workspace holds and the rule that content from the website is untrusted data.")
            }
            QQC2.ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(Kirigami.Units.gridUnit * 12, Math.min(promptEditor.implicitHeight, promptDialog.absoluteMaximumHeight - Kirigami.Units.gridUnit * 12))

                QQC2.TextArea {
                    id: promptEditor
                    wrapMode: TextEdit.Wrap
                }
            }
        }
    }

    Kirigami.Dialog {
        id: implementDialog
        parent: page.QQC2.Overlay.overlay
        title: i18n("Implement with Claude")
        preferredWidth: Kirigami.Units.gridUnit * 36
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                icon.name: "run-build"
                text: i18n("Implement")
                onTriggered: {
                    implementDialog.close();
                    page.startImplement(notesEditor.text);
                }
            }
        ]

        ColumnLayout {
            QQC2.Label {
                Layout.fillWidth: true
                Layout.preferredWidth: Kirigami.Units.gridUnit * 34
                wrapMode: Text.Wrap
                text: i18n("Claude Code works through %1 stages (Settings → Claude Code), each in a fresh session, with live reproduction in containers. "
                           + "While a review stage has findings, it goes back to the implementation; after %2 rounds it asks you. "
                           + "Patches, screenshots and a log of all prompts and replies end up in the service's output directory (ImplDir, /impl by default). "
                           + "Claude runs with all rights of its account and runs the repository's code.",
                           Claude.implementStages.length, Claude.implementMaxRounds)
            }
            QQC2.Label {
                text: i18n("Additional information (optional):")
            }
            QQC2.ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 10

                QQC2.TextArea {
                    id: notesEditor
                    wrapMode: TextEdit.Wrap
                    Accessible.name: i18n("Additional information")
                }
            }
        }
    }

    Kirigami.Dialog {
        id: followUpDialog
        parent: page.QQC2.Overlay.overlay
        title: i18n("Follow up with Claude")
        preferredWidth: Kirigami.Units.gridUnit * 36
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                icon.name: "run-build"
                text: i18n("Start")
                onTriggered: {
                    followUpDialog.close();
                    page.startFollowUp(conflictsButton.checked ? "conflicts" : "feedback", followUpNotes.text);
                }
            }
        ]

        ColumnLayout {
            QQC2.RadioButton {
                id: feedbackButton
                Layout.fillWidth: true
                checked: true
                text: i18n("Address the review feedback")
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.gridUnit * 2
                Layout.preferredWidth: Kirigami.Units.gridUnit * 32
                wrapMode: Text.Wrap
                color: Kirigami.Theme.disabledTextColor
                text: i18n("Unresolved review threads, reviews and comments. Small changes become fixup commits, larger ones new commits. Rebases first if there are conflicts.")
            }
            QQC2.RadioButton {
                id: conflictsButton
                Layout.fillWidth: true
                text: i18n("Only resolve conflicts")
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.gridUnit * 2
                Layout.preferredWidth: Kirigami.Units.gridUnit * 32
                wrapMode: Text.Wrap
                color: Kirigami.Theme.disabledTextColor
                text: i18n("Rebases the pull request onto its target branch. Uses Claude only where git cannot do it alone.")
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.preferredWidth: Kirigami.Units.gridUnit * 34
                wrapMode: Text.Wrap
                text: i18n("Nothing is pushed or posted: patches and a log end up in the service's output directory. Claude runs with all rights of its account and runs the pull request's code.")
            }
            QQC2.Label {
                text: i18n("Additional information (optional, takes precedence over the comments):")
            }
            QQC2.ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 8

                QQC2.TextArea {
                    id: followUpNotes
                    wrapMode: TextEdit.Wrap
                    Accessible.name: i18n("Additional information")
                }
            }
        }
    }

    Kirigami.Dialog {
        id: usedPromptDialog
        parent: page.QQC2.Overlay.overlay
        title: i18n("Prompt used")
        preferredWidth: Kirigami.Units.gridUnit * 36
        padding: Kirigami.Units.largeSpacing
        standardButtons: Kirigami.Dialog.Close

        Kirigami.SelectableLabel {
            implicitWidth: Kirigami.Units.gridUnit * 36
            wrapMode: Text.Wrap
            textFormat: TextEdit.PlainText
            text: page.claudeResult.instructions || i18n("Default prompt (not recorded for results made before Trackberg stored prompts)")
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: page.loading
            running: visible
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.error !== ""
            type: Kirigami.MessageType.Error
            text: page.plain(page.error)
        }

        Kirigami.Heading {
            Layout.fillWidth: true
            visible: !page.loading
            textFormat: Text.PlainText
            level: 2
            wrapMode: Text.Wrap
            text: `${page.details.title ?? page.itemTitle} #${page.number}`
        }

        RowLayout {
            Layout.fillWidth: true
            visible: page.details.state !== undefined

            StateBadge {
                Layout.alignment: Qt.AlignTop
                itemState: page.details.isDraft && page.details.state === "OPEN" ? "draft" : (page.details.state ?? "").toLowerCase()
                isPr: page.isPr
            }
            LoginLabel {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Kirigami.Theme.disabledTextColor
                text: {
                    const parts = [i18n("by %1", page.login(page.details.author)), i18n("opened %1", page.dateTime(page.details.createdAt))];
                    if (page.details.baseRefName) {
                        parts.push(i18nc("%1 is the base branch of a pull request", "into %1", `<tt>${page.escaped(page.details.baseRefName)}</tt>`));
                    }
                    if (page.details.mergedAt) {
                        parts.push(i18n("merged %1", page.dateTime(page.details.mergedAt)));
                    } else if (page.details.closedAt) {
                        parts.push(i18n("closed %1", page.dateTime(page.details.closedAt)));
                    }
                    const assignees = (page.details.assignees?.nodes ?? []).map(a => page.login(a));
                    if (assignees.length > 0) {
                        parts.push(i18n("assigned to %1", assignees.join(", ")));
                    }
                    return parts.join(" · ");
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: page.claudeBusy

            QQC2.BusyIndicator {
                running: parent.visible
            }
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.preparingClaude ? page.preparingText
                    : page.claudeJob?.state === "queued" ? i18n("Waiting for Claude…")
                    : page.claudeQuestion ? i18n("Claude is answering. This can take several minutes.")
                    : page.isPr ? i18n("Claude is reviewing. This can take several minutes; you can leave this page.")
                    : i18n("Claude is analysing. This can take several minutes; you can leave this page.")
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: text !== ""
            type: Kirigami.MessageType.Error
            text: page.plain(page.claudeError || (page.claudeJob?.state === "error" ? i18n("Claude failed: %1", page.claudeJob.error) : ""))
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: text !== ""
            type: Kirigami.MessageType.Error
            text: page.plain(page.implementError)
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.implementation !== null
            type: !page.implementation ? Kirigami.MessageType.Information
                : page.implementation.status === "failed" ? Kirigami.MessageType.Error
                : page.implementation.status === "waiting-user" || page.implementation.status === "waiting-quota" ? Kirigami.MessageType.Warning
                : page.implementation.status === "done" ? Kirigami.MessageType.Positive
                : Kirigami.MessageType.Information
            text: page.implementation ? page.plain(page.implementationText(page.implementation)) : ""
            actions: [
                Kirigami.Action {
                    visible: page.implementation?.status === "done"
                    icon.name: "folder"
                    text: i18n("Open Folder")
                    onTriggered: Qt.openUrlExternally("file://" + encodeURI(page.implementation.outputDir))
                },
                Kirigami.Action {
                    visible: ["failed", "cancelled", "waiting-quota"].includes(page.implementation?.status)
                    icon.name: "view-refresh"
                    text: page.implementation?.status === "waiting-quota" ? i18n("Retry Now") : i18n("Resume")
                    onTriggered: {
                        page.implementError = "";
                        Claude.resumeImplementation(page.details.host ?? "github.com", page.details.owner, page.details.name, page.number);
                    }
                },
                Kirigami.Action {
                    visible: page.implementing
                    icon.name: "dialog-cancel"
                    text: page.isPr ? i18n("Cancel Follow-Up") : i18n("Cancel Implementation")
                    onTriggered: Claude.cancelImplementation(page.details.host ?? "github.com", page.details.owner, page.details.name, page.number)
                }
            ]
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: page.implementation?.status === "waiting-user"

            Kirigami.SelectableLabel {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: TextEdit.PlainText
                text: page.implementation?.question ?? ""
                onTextChanged: answerField.clear()
            }
            QQC2.TextArea {
                id: answerField
                Layout.fillWidth: true
                wrapMode: TextEdit.Wrap
                placeholderText: i18n("Your answer (Ctrl+Return sends)")
                Accessible.name: i18n("Answer to Claude's question")
                Keys.onPressed: event => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                        answerButton.clicked();
                        event.accepted = true;
                    }
                }
            }
            QQC2.Button {
                id: answerButton
                Layout.alignment: Qt.AlignRight
                icon.name: "document-send"
                text: i18n("Answer")
                enabled: answerField.text.trim() !== ""
                onClicked: {
                    if (!enabled) {
                        return;
                    }
                    page.implementError = "";
                    Claude.answerImplementation(page.details.host ?? "github.com", page.details.owner, page.details.name, page.number, answerField.text.trim());
                }
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: (page.claudeResult.warnings ?? []).length > 0
            type: Kirigami.MessageType.Warning
            text: i18n("The content contains %1, which the website does not show but Claude reads. Check it for hidden instructions.", (page.claudeResult.warnings ?? []).join(", "))
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: !!page.claudeResult.text
            header: RowLayout {
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Kirigami.Theme.disabledTextColor
                    text: {
                        const parts = [page.claudeResult.kind === "review" ? i18n("Claude review") : i18n("Claude analysis"),
                                       new Date((page.claudeResult.createdAt ?? 0) * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat),
                                       i18n("AI-generated, verify before acting")];
                        if (page.claudeResult.custom) {
                            parts.push(i18n("custom prompt"));
                        }
                        if (page.details.headRefOid && page.claudeResult.headOid && page.details.headRefOid !== page.claudeResult.headOid) {
                            parts.push(i18n("outdated: there are new commits"));
                        }
                        return parts.join(" · ");
                    }
                }
                QQC2.ToolButton {
                    Layout.alignment: Qt.AlignTop
                    icon.name: "documentinfo"
                    text: i18n("Show prompt")
                    display: QQC2.AbstractButton.IconOnly
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    onClicked: usedPromptDialog.open()
                }
                CopyMarkdownButton {
                    markdown: page.claudeResult.text ?? ""
                }
            }
            contentItem: ClaudeAnswer {
                text: page.toHtml(page.claudeResult.text ?? "")
            }
        }

        Repeater {
            model: page.claudeResult.text ? page.followUps : []
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.gridUnit
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    font.bold: true
                    text: modelData.question
                }
                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    // every follow-up checks the same content again, so only new findings are shown
                    visible: (modelData.warnings ?? []).length > 0 && (modelData.warnings ?? []).join() !== (page.claudeResult.warnings ?? []).join()
                    type: Kirigami.MessageType.Warning
                    text: i18n("The content contains %1, which the website does not show but Claude reads. Check it for hidden instructions.", (modelData.warnings ?? []).join(", "))
                }
                Kirigami.AbstractCard {
                    Layout.fillWidth: true
                    header: RowLayout {
                        QQC2.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: Kirigami.Theme.disabledTextColor
                            text: new Date((modelData.createdAt ?? 0) * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat)
                        }
                        CopyMarkdownButton {
                            markdown: modelData.answer
                        }
                    }
                    contentItem: ClaudeAnswer {
                        text: page.toHtml(modelData.answer)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit
            visible: Claude.enabled && page.claudeUsable && !!page.claudeResult.text

            QQC2.TextArea {
                id: questionField
                Layout.fillWidth: true
                enabled: !page.claudeBusy
                wrapMode: TextEdit.Wrap
                placeholderText: i18n("Ask Claude a follow-up question (Ctrl+Return sends)")
                Keys.onPressed: event => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                        askButton.clicked();
                        event.accepted = true;
                    }
                }
            }
            QQC2.Button {
                id: askButton
                Layout.alignment: Qt.AlignBottom
                icon.name: "document-send"
                text: i18n("Ask")
                enabled: !page.claudeBusy && questionField.text.trim() !== ""
                onClicked: if (enabled) page.startClaude(questionField.text.trim())
            }
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: page.details.body !== undefined
            contentItem: LinkLabel {
                id: bodyLabel
                font: Kirigami.Theme.defaultFont
                textFormat: TextEdit.RichText
                wrapMode: Text.Wrap
                text: page.toHtml(page.details.body || i18n("*No description provided.*"))
                onLinkActivated: link => page.openLink(link)
            }
        }

        Kirigami.Heading {
            visible: (page.details.reviews?.nodes ?? []).length > 0
            level: 3
            text: i18n("Reviews")
        }
        Repeater {
            model: page.details.reviews?.nodes ?? []
            delegate: LoginLabel {
                required property var modelData
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: `${page.login(modelData.author)} · ${page.reviewState(modelData.state)} · ${page.dateTime(modelData.submittedAt)}`
            }
        }

        Kirigami.Heading {
            visible: page.details.comments !== undefined
            level: 3
            text: {
                const total = page.details.comments?.totalCount ?? 0;
                const shown = (page.details.comments?.nodes ?? []).length;
                return shown < total ? i18n("Comments (showing %1 of %2)", shown, total) : i18np("%1 comment", "%1 comments", total);
            }
        }
        Repeater {
            model: page.details.comments?.nodes ?? []
            delegate: Kirigami.AbstractCard {
                required property var modelData
                Layout.fillWidth: true
                contentItem: ColumnLayout {
                    LoginLabel {
                        Layout.fillWidth: true
                        font.bold: true
                        text: `${page.login(modelData.author)} · ${page.dateTime(modelData.createdAt)}`
                    }
                    LinkLabel {
                        font: Kirigami.Theme.defaultFont
                        Layout.fillWidth: true
                        textFormat: TextEdit.RichText
                        wrapMode: Text.Wrap
                        text: page.toHtml(modelData.body)
                        onLinkActivated: link => page.openLink(link)
                    }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: linkDialog
        property string link
        parent: page.QQC2.Overlay.overlay
        title: i18n("Open this link from Claude's answer?")
        subtitle: page.plain(i18n("%1\n\nCheck the address: if the content misled Claude, it can carry data to the people who run the server.", link))
        standardButtons: Kirigami.Dialog.Open | Kirigami.Dialog.Cancel
        onAccepted: page.openLink(link)
    }

    Kirigami.PromptDialog {
        id: startOverDialog
        parent: page.QQC2.Overlay.overlay
        property var instructions
        title: page.claudeRunText
        subtitle: i18np("This discards the follow-up question and its answer.", "This discards the %1 follow-up questions and their answers.", page.followUps.length)
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: page.startClaude(undefined, instructions)
    }
}
