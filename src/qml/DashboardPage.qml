// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Nav.js" as Nav
import "Login.js" as Login

Kirigami.Page {
    id: page

    property string scopeName
    property var repoIds: []
    property QQC2.StackView layers
    property bool inboxOnly: false
    readonly property bool showInbox: inboxOnly || (settings.tab === 1 && repoIds.length > 0)

    padding: 0

    function openItems(card, period, series) {
        const row = stats.row(period);
        const label = card.line || card.series[series].line ? i18nc("backlog at the end of a period", "as of %1", new Date((row.end - 86400) * 1000).toLocaleDateString(Qt.locale(), Locale.ShortFormat))
            : settings.monthly ? row.label : i18n("Week of %1", row.label);
        const kind = card.series[series].kind;
        const backlog = kind === ItemListModel.IssuesOpenAt || kind === ItemListModel.PrsOpenAt;
        Nav.open(layers, "ItemListPage", {
            title: backlog ? i18nc("chart · period", "%1 · %2", card.title, label) : i18nc("chart: series · period", "%1: %2 · %3", card.title, card.series[series].name, label),
            repoIds: page.repoIds,
            filter: page.currentView,
            start: row.start,
            end: row.end,
            kind: backlog ? ItemListModel.ItemsOpenAt : kind,
            initialType: backlog ? (kind === ItemListModel.PrsOpenAt ? "pr" : "issue") : "",
        });
    }

    function openDrafts() {
        const now = Math.floor(Date.now() / 1000);
        Nav.open(layers, "ItemListPage", {
            title: i18n("Draft PRs"),
            repoIds: page.repoIds,
            filter: page.currentView,
            start: now,
            end: now,
            kind: ItemListModel.ItemsOpenAt,
            initialType: "pr",
            initialState: "draft",
        });
    }

    component ContributorRow: RowLayout {
        id: contributorRow
        property alias author: authorLabel.text
        property string login
        property var values: []
        property bool bold
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: Kirigami.Units.gridUnit * 6
            Layout.minimumWidth: Kirigami.Units.gridUnit * 2
            CategoryBadge {
                login: contributorRow.login
            }
            HostBadge {
                host: Login.host(contributorRow.login)
            }
            QQC2.Label {
                id: authorLabel
                textFormat: Text.PlainText
                Layout.fillWidth: true
                font.bold: contributorRow.bold
                elide: Text.ElideRight
            }
        }
        Repeater {
            model: parent.values
            delegate: QQC2.Label {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: Kirigami.Units.gridUnit * 6
                Layout.maximumWidth: Kirigami.Units.gridUnit * 6
                Layout.minimumWidth: Kirigami.Units.gridUnit * 2
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                font.bold: parent.bold
                text: modelData
            }
        }
    }

    function openAuthor(login) {
        Nav.open(layers, "AuthorPage", {
            login: login,
            repoIds: page.repoIds,
            filter: page.currentView,
            initialRangeIndex: settings.rangeIndex,
            initialCustomFrom: settings.customFrom,
            initialCustomTo: settings.customTo,
            initialMonthly: settings.monthly,
        });
    }

    title: scopeName || i18n("Trackberg")

    property var viewOptions: []
    function rebuildViews() {
        const list = [{ id: 0, name: i18n("No filter") }];
        for (let i = 0; i < ViewModel.rowCount(); ++i) {
            list.push(ViewModel.get(i));
        }
        viewOptions = list;
    }
    Component.onCompleted: rebuildViews()
    Connections {
        target: ViewModel
        function onRowsUpdated() { page.rebuildViews(); }
    }
    readonly property var currentView: viewOptions.find(v => v.id === settings.viewId) ?? viewOptions[0] ?? {}

    Settings {
        id: settings
        category: "Dashboard"
        property int viewId: 0
        property bool monthly: false
        property int rangeIndex: 3
        property string customFrom: Qt.formatDate(new Date(Date.now() - 365 * 86400000), "yyyy-MM-dd")
        property string customTo: Qt.formatDate(new Date(), "yyyy-MM-dd")
        property int tab: 0
    }

    StatsModel {
        id: stats
        repoIds: page.repoIds
        filter: page.currentView
        monthly: rangeBar.monthly
        from: rangeBar.from
        to: rangeBar.to
    }

    Connections {
        target: Syncer
        function onDataChanged() { stats.refresh(); }
    }
    Connections {
        target: PeopleModel
        function onRowsUpdated() { stats.refresh(); }
    }

    actions: [
        Kirigami.Action {
            icon.name: "view-refresh"
            text: Syncer.running ? i18n("Syncing…") : i18n("Sync now")
            visible: !Kirigami.Settings.isMobile
            enabled: Syncer.canSync
            onTriggered: Syncer.syncNow()
        }
    ]

    header: QQC2.ToolBar {
        contentItem: Flow {
            spacing: Kirigami.Units.smallSpacing

            QQC2.TabBar {
                visible: !page.inboxOnly && page.repoIds.length > 0
                currentIndex: settings.tab
                QQC2.TabButton {
                    text: i18n("Statistics")
                    width: implicitWidth
                    onClicked: settings.tab = 0
                }
                QQC2.TabButton {
                    readonly property int unread: (Notifier.repoCounts, Notifier.count(page.repoIds))
                    text: unread > 0 ? i18n("Inbox (%1)", unread) : i18n("Inbox")
                    width: implicitWidth
                    onClicked: settings.tab = 1
                }
            }
            QQC2.ComboBox {
                model: page.viewOptions
                textRole: "name"
                valueRole: "id"
                currentIndex: Math.max(0, page.viewOptions.findIndex(v => v.id === settings.viewId))
                onActivated: settings.viewId = currentValue
            }
            RangeBar {
                id: rangeBar
                visible: !page.showInbox
                rangeIndex: settings.rangeIndex
                customFrom: settings.customFrom
                customTo: settings.customTo
                monthly: settings.monthly
                onRangeIndexChanged: settings.rangeIndex = rangeIndex
                onCustomFromChanged: settings.customFrom = customFrom
                onCustomToChanged: settings.customTo = customTo
                onMonthlyChanged: settings.monthly = monthly
            }
        }
    }

    readonly property var summaryValues: [
        stats.summary.issuesOpened,
        stats.summary.issuesClosed,
        stats.summary.openIssues,
        page.hours(stats.summary.reply.median) + " / " + page.hours(stats.summary.reply.p90),
        stats.summary.waitingForReply,
        stats.summary.prsOpened,
        stats.summary.prsMerged,
        stats.summary.openPrs,
        stats.summary.draftPrs,
        page.hours(stats.summary.review.median) + " / " + page.hours(stats.summary.review.p90),
        page.hours(stats.summary.merge.median) + " / " + page.hours(stats.summary.merge.p90),
    ]

    function hours(h) {
        if (h < 0) return "–";
        if (h < 48) return i18n("%1 h", Math.round(h));
        return i18n("%1 d", Math.round(h / 24 * 10) / 10);
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: page.showInbox ? 1 : 0

        QQC2.ScrollView {
            id: statsScroll
            contentWidth: availableWidth
            contentHeight: statsColumn.implicitHeight + Kirigami.Units.largeSpacing * 2

            PullToRefresh {
                flickable: statsScroll.contentItem
                onTriggered: if (Syncer.canSync) Syncer.syncNow()
            }

            ColumnLayout {
                id: statsColumn
                x: Kirigami.Units.largeSpacing
                y: Kirigami.Units.largeSpacing
                width: statsScroll.availableWidth - Kirigami.Units.largeSpacing * 2
                spacing: Kirigami.Units.largeSpacing

                Kirigami.PlaceholderMessage {
                    Layout.fillWidth: true
                    visible: page.repoIds.length === 0
                    icon.name: "folder-git"
                    text: Syncer.hasToken || Syncer.forgejoHosts.length > 0 ? i18n("Select a bucket or repository") : i18n("Set a GitHub token in the settings, or add a repository from a Forgejo server like Codeberg to a bucket")
                }

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: Syncer.status !== ""
                    type: Syncer.failed ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
                    text: Syncer.status
                }

                Flow {
                    Layout.fillWidth: true
                    visible: page.repoIds.length > 0
                    spacing: Kirigami.Units.largeSpacing

                    Repeater {
                        model: [
                            i18n("Issues opened"),
                            i18n("Issues closed"),
                            i18n("Open issues"),
                            i18n("First reply (median / p90)"),
                            i18n("Waiting for reply"),
                            i18n("PRs opened"),
                            i18n("PRs merged"),
                            i18n("Open PRs"),
                            i18n("Draft PRs (now)"),
                            i18n("First review (median / p90)"),
                            i18n("Time to merge (median / p90)"),
                        ]
                        delegate: Kirigami.AbstractCard {
                            required property var modelData
                            required property int index
                            width: Kirigami.Units.gridUnit * 11
                            readonly property bool drafts: index === 8
                            hoverEnabled: drafts
                            showClickFeedback: drafts
                            onClicked: if (drafts) page.openDrafts()
                            contentItem: ColumnLayout {
                                QQC2.Label {
                                    text: modelData
                                    color: Kirigami.Theme.disabledTextColor
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Kirigami.Heading {
                                    text: page.summaryValues[index] ?? "–"
                                    level: 2
                                }
                            }
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    visible: page.repoIds.length > 0
                    columns: page.width > Kirigami.Units.gridUnit * 50 ? 2 : 1
                    uniformCellWidths: true
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.largeSpacing

                    ChartCard {
                        id: issuesCard
                        title: i18n("Issues")
                        model: stats
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(issuesCard, period, series)
                        series: [
                            { role: "issuesOpened", name: i18n("Opened"), color: Kirigami.Theme.positiveTextColor, kind: ItemListModel.IssuesOpened },
                            { role: "issuesClosed", name: i18n("Closed"), color: Kirigami.Theme.negativeTextColor, kind: ItemListModel.IssuesClosed },
                        ]
                    }
                    ChartCard {
                        id: prsCard
                        title: i18n("Pull requests")
                        model: stats
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(prsCard, period, series)
                        series: [
                            { role: "prsOpened", name: i18n("Opened"), color: Kirigami.Theme.positiveTextColor, kind: ItemListModel.PrsOpened },
                            { role: "prsMerged", name: i18n("Merged"), color: Kirigami.Theme.highlightColor, kind: ItemListModel.PrsMerged },
                            { role: "prsClosed", name: i18n("Closed unmerged"), color: Kirigami.Theme.negativeTextColor, kind: ItemListModel.PrsClosed },
                        ]
                    }
                    ChartCard {
                        id: backlogCard
                        title: i18n("Open backlog")
                        model: stats
                        line: true
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(backlogCard, period, series)
                        series: [
                            { role: "openIssues", name: i18n("Open issues"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.IssuesOpenAt },
                            { role: "openPrs", name: i18n("Open PRs"), color: Kirigami.Theme.highlightColor, kind: ItemListModel.PrsOpenAt },
                        ]
                    }
                    ChartCard {
                        title: i18n("Time to first reply (median, by when the issue was opened)")
                        model: stats
                        formatValue: v => page.hours(v)
                        series: [
                            { role: "replyMedian", name: i18n("First reply"), color: Kirigami.Theme.positiveTextColor },
                        ]
                    }
                    ChartCard {
                        title: i18n("Time to first review (median, by when the PR was opened)")
                        model: stats
                        formatValue: v => page.hours(v)
                        series: [
                            { role: "reviewMedian", name: i18n("First review"), color: Kirigami.Theme.neutralTextColor },
                        ]
                    }
                    ChartCard {
                        title: i18n("Time to merge (median, by when the PR was merged)")
                        model: stats
                        formatValue: v => page.hours(v)
                        series: [
                            { role: "mergeMedian", name: i18n("Merge"), color: Kirigami.Theme.highlightColor },
                        ]
                    }
                    ChartCard {
                        id: unansweredIssuesCard
                        title: i18n("Unanswered issues")
                        model: stats
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(unansweredIssuesCard, period, series)
                        series: [
                            { role: "issuesUnanswered", name: i18n("Opened, still without reply"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.IssuesUnanswered },
                            { role: "unansweredIssuesAt", name: i18n("Open without reply"), color: Kirigami.Theme.negativeTextColor, kind: ItemListModel.IssuesUnansweredAt, line: true },
                        ]
                    }
                    ChartCard {
                        id: unansweredPrsCard
                        title: i18n("Unanswered pull requests")
                        model: stats
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(unansweredPrsCard, period, series)
                        series: [
                            { role: "prsUnanswered", name: i18n("Opened, still without review or comment"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.PrsUnanswered },
                            { role: "unansweredPrsAt", name: i18n("Open without review or comment"), color: Kirigami.Theme.negativeTextColor, kind: ItemListModel.PrsUnansweredAt, line: true },
                        ]
                    }
                    ChartCard {
                        id: reviewsCard
                        title: i18n("Reviews (PRs by strongest review in the period)")
                        model: stats
                        clickable: true
                        onBarClicked: (period, series) => page.openItems(reviewsCard, period, series)
                        series: [
                            { role: "prsApproved", name: i18n("Approved"), color: Kirigami.Theme.positiveTextColor, kind: ItemListModel.PrsApproved },
                            { role: "prsChangesRequested", name: i18n("Changes requested"), color: Kirigami.Theme.negativeTextColor, kind: ItemListModel.PrsChangesRequested },
                            { role: "prsReviewComment", name: i18n("Comment only"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.PrsReviewComment },
                        ]
                        QQC2.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.disabledTextColor
                            text: i18n("Reviews by others than the author, bots excluded. Only the first and last 20 reviews per PR are synced.")
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: page.repoIds.length > 0
                    spacing: Kirigami.Units.largeSpacing

                    Card {
                        Kirigami.Heading {
                            level: 3
                            text: i18n("By category")
                        }
                        ContributorRow {
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            Layout.rightMargin: Kirigami.Units.largeSpacing
                            bold: true
                            author: i18n("Category")
                            values: [i18n("Issues opened"), i18n("First reply"), i18n("PRs opened"), i18n("First review"), i18n("PRs merged")]
                        }
                        Repeater {
                            model: ["team", "company", "partner", "contributor", "bot"]
                            delegate: ContributorRow {
                                id: categoryRow
                                required property string modelData
                                required property int index
                                readonly property var row: stats.byCategory[index] ?? { issuesOpened: 0, prsOpened: 0, prsMerged: 0, reply: { median: -1 }, review: { median: -1 } }
                                Layout.fillWidth: true
                                Layout.leftMargin: Kirigami.Units.largeSpacing
                                Layout.rightMargin: Kirigami.Units.largeSpacing
                                visible: modelData === "bot" ? !page.currentView.hideBots : !(page.currentView.hiddenCategories ?? []).includes(modelData)
                                author: PeopleModel.categoryName(modelData)
                                values: [row.issuesOpened, page.hours(row.reply.median), row.prsOpened, page.hours(row.review.median), row.prsMerged]
                            }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            text: i18n("First reply and first review are medians. Assign people under Settings → People or on an author's page.")
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.disabledTextColor
                            wrapMode: Text.Wrap
                        }
                    }

                    Card {
                        Kirigami.Heading {
                            level: 3
                            text: i18n("Top contributors")
                        }
                        ContributorRow {
                            Layout.fillWidth: true
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            Layout.rightMargin: Kirigami.Units.largeSpacing
                            bold: true
                            author: i18n("Author")
                            values: [i18n("PRs merged"), i18n("PRs opened"), i18n("Issues opened")]
                        }
                        Repeater {
                            model: stats.contributors
                            delegate: QQC2.ItemDelegate {
                                required property var modelData
                                Layout.fillWidth: true
                                onClicked: page.openAuthor(modelData.author)
                                contentItem: ContributorRow {
                                    author: Login.bare(modelData.author)
                                    login: modelData.author
                                    values: [modelData.prsMerged, modelData.prsOpened, modelData.issuesOpened]
                                }
                            }
                        }
                    }

                    Card {
                        Kirigami.Heading {
                            level: 3
                            text: i18np("%1 new contributor", "%1 new contributors", stats.newContributors.length)
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing
                            Repeater {
                                model: stats.newContributors
                                delegate: RowLayout {
                                    id: newContributor
                                    required property string modelData
                                    spacing: 0
                                    CategoryBadge {
                                        login: newContributor.modelData
                                    }
                                    HostBadge {
                                        host: Login.host(newContributor.modelData)
                                    }
                                    QQC2.Button {
                                        flat: true
                                        text: Login.bare(newContributor.modelData)
                                        onClicked: page.openAuthor(newContributor.modelData)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        InboxView {
            repoIds: page.repoIds
            filter: page.currentView
            layers: page.layers
        }
    }
}
