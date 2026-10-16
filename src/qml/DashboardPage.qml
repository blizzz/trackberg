// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg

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
        const label = card.line ? i18nc("backlog at the end of a period", "as of %1", new Date((row.end - 86400) * 1000).toLocaleDateString(Qt.locale(), Locale.ShortFormat))
            : settings.monthly ? row.label : i18n("Week of %1", row.label);
        layers.push(Qt.createComponent("org.kde.trackberg", "ItemListPage"), {
            title: i18nc("chart: series · period", "%1: %2 · %3", card.title, card.series[series].name, label),
            repoIds: page.repoIds,
            filter: page.currentView,
            start: row.start,
            end: row.end,
            kind: card.series[series].kind,
        });
    }

    component ContributorRow: RowLayout {
        id: contributorRow
        property alias author: authorLabel.text
        property string login
        property var values: []
        property bool bold
        CategoryBadge {
            login: contributorRow.login
        }
        QQC2.Label {
            id: authorLabel
            Layout.fillWidth: true
            font.bold: contributorRow.bold
            elide: Text.ElideRight
        }
        Repeater {
            model: parent.values
            delegate: QQC2.Label {
                required property var modelData
                Layout.preferredWidth: Kirigami.Units.gridUnit * 6
                horizontalAlignment: Text.AlignRight
                font.bold: parent.bold
                text: modelData
            }
        }
    }

    function openAuthor(login) {
        layers.push(Qt.createComponent("org.kde.trackberg", "AuthorPage"), {
            login: login,
            repoIds: page.repoIds,
            filter: page.currentView,
            start: stats.row(0).start,
            end: stats.row(stats.rowCount() - 1).end,
        });
    }

    title: scopeName || i18n("Trackberg")

    readonly property var ranges: [
        { text: i18n("Last 4 weeks"), days: 28 },
        { text: i18n("Last 12 weeks"), days: 84 },
        { text: i18n("Last 6 months"), days: 182 },
        { text: i18n("Last 12 months"), days: 365 },
        { text: i18n("Last 2 years"), days: 730 },
        { text: i18n("Last 5 years"), days: 1826 },
        { text: i18n("Custom"), days: -1 },
    ]
    readonly property bool custom: ranges[settings.rangeIndex].days < 0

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

    function isoDate(d) {
        return Qt.formatDate(d, "yyyy-MM-dd");
    }
    function parseDate(text) {
        const d = new Date(text + "T00:00:00Z");
        return isNaN(d.getTime()) ? null : d;
    }

    Settings {
        id: settings
        category: "Dashboard"
        property int viewId: 0
        property bool monthly: false
        property int rangeIndex: 3
        property string customFrom: page.isoDate(new Date(Date.now() - 365 * 86400000))
        property string customTo: page.isoDate(new Date())
        property int tab: 0
    }

    StatsModel {
        id: stats
        repoIds: page.repoIds
        filter: page.currentView
        monthly: settings.monthly
        from: page.custom ? (page.parseDate(settings.customFrom) ?? new Date()) : new Date(Date.now() - page.ranges[settings.rangeIndex].days * 86400000)
        to: page.custom ? (page.parseDate(settings.customTo) ?? new Date()) : new Date()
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
            enabled: Syncer.hasToken && !Syncer.running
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
            QQC2.ComboBox {
                visible: !page.showInbox
                model: page.ranges
                textRole: "text"
                currentIndex: settings.rangeIndex
                onActivated: index => settings.rangeIndex = index
            }
            QQC2.TextField {
                visible: page.custom && !page.showInbox
                placeholderText: "YYYY-MM-DD"
                text: settings.customFrom
                inputMask: "9999-99-99"
                onEditingFinished: if (page.parseDate(text)) settings.customFrom = text
            }
            QQC2.TextField {
                visible: page.custom && !page.showInbox
                placeholderText: "YYYY-MM-DD"
                text: settings.customTo
                inputMask: "9999-99-99"
                onEditingFinished: if (page.parseDate(text)) settings.customTo = text
            }
            QQC2.ComboBox {
                visible: !page.showInbox
                model: [i18n("Weekly"), i18n("Monthly")]
                currentIndex: settings.monthly ? 1 : 0
                onActivated: index => settings.monthly = index === 1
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
                    text: Syncer.hasToken ? i18n("Select a bucket or repository") : i18n("Set a GitHub token in the settings")
                }

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: Syncer.status !== ""
                    type: Kirigami.MessageType.Information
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
                            i18n("First review (median / p90)"),
                            i18n("Time to merge (median / p90)"),
                        ]
                        delegate: Kirigami.AbstractCard {
                            required property var modelData
                            required property int index
                            width: Kirigami.Units.gridUnit * 11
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
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: page.repoIds.length > 0
                    spacing: Kirigami.Units.largeSpacing

                    Kirigami.AbstractCard {
                        Layout.fillWidth: true
                        contentItem: ColumnLayout {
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
                    }

                    Kirigami.AbstractCard {
                        Layout.fillWidth: true
                        contentItem: ColumnLayout {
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
                                        author: modelData.author
                                        login: modelData.author
                                        values: [modelData.prsMerged, modelData.prsOpened, modelData.issuesOpened]
                                    }
                                }
                            }
                        }
                    }

                    Kirigami.AbstractCard {
                        Layout.fillWidth: true
                        contentItem: ColumnLayout {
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
                                        QQC2.Button {
                                            flat: true
                                            text: newContributor.modelData
                                            onClicked: page.openAuthor(newContributor.modelData)
                                        }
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
