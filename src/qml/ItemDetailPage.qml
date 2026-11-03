// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg

Kirigami.ScrollablePage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    required property int repoId
    required property int number
    // set when opened from a notification: offers "Done" (button and E), then goes back
    property string threadId
    required property string url
    property string itemTitle
    property var details: ({})
    property string error
    property bool loading: true
    property var localImages: ({})
    readonly property bool isPr: details.reviews !== undefined
    readonly property string claudeKey: details.owner ? Claude.key(details.owner, details.name, number) : ""
    readonly property var claudeJob: claudeKey ? (Claude.jobs[claudeKey] ?? null) : null
    readonly property bool claudeBusy: preparingClaude || (claudeJob !== null && claudeJob.state !== "error")
    property var claudeResult: ({})
    property var claudeRequest: null
    property bool preparingClaude: false
    property string claudeError
    property string claudeQuestion
    readonly property var followUps: claudeResult.followUps ?? []

    component ClaudeAnswer: Kirigami.SelectableLabel {
        font: Kirigami.Theme.defaultFont
        textFormat: TextEdit.RichText
        wrapMode: Text.Wrap
        onLinkActivated: link => page.openClaudeLink(link)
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

    function withPlaceholders(markdown) {
        return Markdown.withoutRemoteImages(markdown, localImages, i18nc("placeholder for a remote image, %1 is its description", "Load image: %1", "%1"));
    }

    Connections {
        target: Markdown
        function onImageReady(url, localUrl) {
            const images = Object.assign({}, page.localImages);
            images[url] = localUrl;
            page.localImages = images;
        }
        function onImageFailed(url, error) {
            page.error = i18n("Could not load image: %1", error);
        }
    }

    function openLink(link) {
        if (!link) {
            return;
        }
        const image = Markdown.imageUrl(link);
        if (image) {
            Markdown.fetchImage(image, bodyLabel.width);
        } else {
            Qt.openUrlExternally(link);
        }
    }

    title: details.title || itemTitle || "#" + number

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
            page.error = error;
            page.loading = false;
            page.loadClaudeResult();
        }
        function onPrFilesLoaded(owner, name, number, files, truncated, error) {
            if (!page.claudeRequest || Claude.key(owner, name, number) !== page.claudeKey) {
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
        function onFinished(owner, repo, number) {
            if (Claude.key(owner, repo, number) === page.claudeKey) {
                page.claudeQuestion = "";
                questionField.text = "";
                page.loadClaudeResult();
            }
        }
    }

    function loadClaudeResult() {
        page.claudeResult = page.details.owner ? Claude.result(page.details.owner, page.details.name, page.number) : {};
    }

    function startClaude(question) {
        page.claudeError = "";
        page.claudeQuestion = question ?? "";
        const d = page.details;
        const request = {
            kind: question ? page.claudeResult.kind : (page.isPr ? "review" : "analyze"),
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
            request.question = question;
            request.previous = page.claudeResult.text;
            request.thread = page.followUps.map(f => ({ question: f.question, answer: f.answer }));
        }
        // the Claude account cannot clone private repositories, so the changed files travel with the request
        if (page.isPr && d.isPrivate) {
            page.claudeRequest = request;
            page.preparingClaude = true;
            Syncer.fetchPrFiles(d.owner, d.name, page.number, request.baseOid, request.headOid);
            return;
        }
        page.claudeError = Claude.run(request);
    }

    // links in Claude's answer could carry data out, so only GitHub links open
    function openClaudeLink(link) {
        if (!link || Markdown.imageUrl(link) || link.startsWith("https://github.com/")) {
            page.openLink(link);
        } else {
            page.claudeError = i18n("Not opened, only github.com links from Claude's answer open: %1", link);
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
            visible: Claude.enabled && page.details.owner !== undefined
            enabled: !page.claudeBusy
            icon.name: "tools-wizard"
            text: page.isPr ? (page.claudeResult.text ? i18n("Review again with Claude") : i18n("Review with Claude"))
                            : (page.claudeResult.text ? i18n("Analyze again with Claude") : i18n("Analyze with Claude"))
            tooltip: page.followUps.length > 0 ? i18n("Starts over: the follow-up questions and answers are discarded") : ""
            onTriggered: page.startClaude()
        },
        Kirigami.Action {
            icon.name: "internet-services"
            text: i18n("Open on GitHub")
            onTriggered: Qt.openUrlExternally(page.url)
        }
    ]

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
            text: page.error
        }

        Kirigami.Heading {
            Layout.fillWidth: true
            visible: !page.loading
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
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Kirigami.Theme.disabledTextColor
                text: {
                    const parts = [i18n("by %1", page.details.author?.login ?? "ghost"), i18n("opened %1", page.dateTime(page.details.createdAt))];
                    if (page.details.mergedAt) {
                        parts.push(i18n("merged %1", page.dateTime(page.details.mergedAt)));
                    } else if (page.details.closedAt) {
                        parts.push(i18n("closed %1", page.dateTime(page.details.closedAt)));
                    }
                    const assignees = (page.details.assignees?.nodes ?? []).map(a => a.login);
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
                text: page.preparingClaude ? i18n("Fetching the changed files…")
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
            text: page.claudeError || (page.claudeJob?.state === "error" ? i18n("Claude failed: %1", page.claudeJob.error) : "")
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: (page.claudeResult.warnings ?? []).length > 0
            type: Kirigami.MessageType.Warning
            text: i18n("The content contains %1, which GitHub does not show but Claude reads. Check it for hidden instructions.", (page.claudeResult.warnings ?? []).join(", "))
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
                        if (page.details.headRefOid && page.claudeResult.headOid && page.details.headRefOid !== page.claudeResult.headOid) {
                            parts.push(i18n("outdated: there are new commits"));
                        }
                        return parts.join(" · ");
                    }
                }
                CopyMarkdownButton {
                    markdown: page.claudeResult.text ?? ""
                }
            }
            contentItem: ClaudeAnswer {
                text: Markdown.toHtml(page.withPlaceholders(page.claudeResult.text ?? ""))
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
                    text: i18n("The content contains %1, which GitHub does not show but Claude reads. Check it for hidden instructions.", (modelData.warnings ?? []).join(", "))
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
                        text: Markdown.toHtml(page.withPlaceholders(modelData.answer))
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit
            visible: Claude.enabled && !!page.claudeResult.text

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
            contentItem: Kirigami.SelectableLabel {
                id: bodyLabel
                font: Kirigami.Theme.defaultFont
                textFormat: TextEdit.RichText
                wrapMode: Text.Wrap
                text: Markdown.toHtml(page.details.body ? page.withPlaceholders(page.details.body) : i18n("*No description provided.*"))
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
            delegate: QQC2.Label {
                required property var modelData
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: `${modelData.author?.login ?? "ghost"} · ${modelData.state} · ${page.dateTime(modelData.submittedAt)}`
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
                    QQC2.Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: `${modelData.author?.login ?? "ghost"} · ${page.dateTime(modelData.createdAt)}`
                    }
                    Kirigami.SelectableLabel {
                        font: Kirigami.Theme.defaultFont
                        Layout.fillWidth: true
                        textFormat: TextEdit.RichText
                        wrapMode: Text.Wrap
                        text: Markdown.toHtml(page.withPlaceholders(modelData.body))
                        onLinkActivated: link => page.openLink(link)
                    }
                }
            }
        }
    }
}
