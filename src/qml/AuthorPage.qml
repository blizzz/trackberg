// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Nav.js" as Nav
import "Login.js" as Login

ItemListPage {
    id: page

    required property string login
    property var user: ({})
    property string error
    property bool loading
    property bool bot
    property bool profileRequested
    property string avatar
    readonly property bool ghost: login === "ghost"
    readonly property string host: Login.host(login)
    readonly property string profileUrl: ghost ? "" : host !== "github.com" ? (bot ? "" : `https://${host}/${encodeURIComponent(Login.bare(login))}`) : bot ? "https://github.com/apps/" + login.replace(/\[bot\]$/, "") : "https://github.com/" + login

    // seeded from the dashboard, never written back
    property int initialRangeIndex: 3
    property string initialCustomFrom
    property string initialCustomTo
    property bool initialMonthly
    readonly property var authorFilter: Object.assign({}, filter, { author: login, participant: login })
    readonly property var participantFilter: Object.assign({}, filter, { participant: login })

    title: Login.bare(login)
    kind: ItemListModel.AuthorActivity
    author: login
    start: authorStats.rangeStart
    end: authorStats.rangeEnd

    toolbarExtra: RangeBar {
        id: range
        rangeIndex: page.initialRangeIndex
        customFrom: page.initialCustomFrom
        customTo: page.initialCustomTo
        monthly: page.initialMonthly
    }

    StatsModel {
        id: authorStats
        repoIds: page.repoIds
        filter: page.authorFilter
        from: range.from
        to: range.to
        monthly: range.monthly
    }

    function openPeriod(card, period, series) {
        const row = authorStats.row(period);
        Nav.open(page.stack, "ItemListPage", {
            title: i18nc("author: series · period", "%1: %2 · %3", page.login, card.series[series].name, range.monthly ? row.label : i18n("Week of %1", row.label)),
            repoIds: page.repoIds,
            filter: card.participation ? page.participantFilter : page.authorFilter,
            start: row.start,
            end: row.end,
            kind: card.series[series].kind,
        });
    }

    Connections {
        target: page.itemModel
        function onLoadedChanged() {
            if (!page.itemModel.loaded || page.profileRequested) {
                return;
            }
            page.profileRequested = true;
            page.bot = page.itemModel.isBot(page.login) || page.login.endsWith("[bot]");
            if (!page.bot && !page.ghost) {
                page.loading = true;
                Syncer.fetchUser(page.login);
            }
        }
    }

    Connections {
        target: Syncer
        function onUserLoaded(login, user, error) {
            if (login !== page.login) {
                return;
            }
            page.user = user;
            page.error = error;
            page.loading = false;
            if (user.avatarUrl) {
                Markdown.fetchImage(user.avatarUrl, Kirigami.Units.gridUnit * 5, page.host !== "github.com");
            }
        }
    }

    Connections {
        target: Markdown
        function onImageReady(url, localUrl) {
            if (url === page.user.avatarUrl) {
                page.avatar = localUrl;
            }
        }
        function onImageFailed(url, error) {
            if (url === page.user.avatarUrl) {
                page.error = i18n("Could not load avatar: %1", error);
            }
        }
    }

    actions: [
        Kirigami.Action {
            visible: page.profileUrl !== ""
            icon.name: "internet-services"
            text: page.host === "github.com" ? i18n("Open on GitHub") : i18n("Open in Browser")
            onTriggered: Qt.openUrlExternally(page.profileUrl)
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

    listHeader: Component {
        ColumnLayout {
            width: ListView.view.width
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.largeSpacing

                Item {
                    Layout.margins: Kirigami.Units.largeSpacing
                    Layout.alignment: Qt.AlignTop
                    visible: !!page.user.avatarUrl
                    implicitWidth: Kirigami.Units.gridUnit * 5
                    implicitHeight: implicitWidth

                    Image {
                        anchors.fill: parent
                        visible: page.avatar !== ""
                        source: page.avatar
                        fillMode: Image.PreserveAspectFit
                    }
                    QQC2.BusyIndicator {
                        anchors.centerIn: parent
                        visible: page.avatar === "" && page.error === ""
                        running: visible
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: Kirigami.Units.largeSpacing
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Heading {
                        level: 2
                        textFormat: Text.PlainText
                        text: page.user.name || Login.bare(page.login)
                    }
                    RowLayout {
                        visible: !!page.user.name || page.host !== "github.com"
                        HostBadge {
                            host: page.host
                        }
                        QQC2.Label {
                            textFormat: Text.PlainText
                            text: page.login
                            color: Kirigami.Theme.disabledTextColor
                        }
                    }
                    QQC2.Label {
                        visible: page.bot || page.ghost
                        text: page.ghost ? i18n("Deleted account") : i18n("Bot account")
                        color: Kirigami.Theme.disabledTextColor
                    }
                    RowLayout {
                        visible: !page.bot && !page.ghost
                        QQC2.Label {
                            text: i18n("Category:")
                        }
                        QQC2.ComboBox {
                            id: categoryCombo
                            readonly property var categories: ["contributor", "team", "company", "partner"]
                            model: categories.map(c => ({ value: c, text: PeopleModel.categoryName(c, false) }))
                            textRole: "text"
                            valueRole: "value"
                            currentIndex: Math.max(0, categories.indexOf(PeopleModel.categories[page.login.toLowerCase()] ?? "contributor"))
                            onActivated: PeopleModel.setCategory(page.login, currentValue)
                        }
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        visible: !!page.user.bio
                        text: page.user.bio ?? ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: [page.user.company, page.user.location,
                            page.user.createdAt ? i18n("on %1 since %2", page.host === "github.com" ? "GitHub" : page.host, new Date(page.user.createdAt).toLocaleDateString(Qt.locale(), Locale.ShortFormat)) : ""]
                            .filter(t => !!t).join(" · ")
                        visible: text !== ""
                    }
                    QQC2.BusyIndicator {
                        visible: page.loading
                        running: visible
                    }
                    Kirigami.InlineMessage {
                        Layout.fillWidth: true
                        visible: page.error !== ""
                        type: Kirigami.MessageType.Warning
                        text: page.error
                    }
                }
            }
            ChartCard {
                id: activityCard
                Layout.margins: Kirigami.Units.largeSpacing
                title: i18n("Activity")
                model: authorStats
                clickable: true
                onBarClicked: (period, series) => page.openPeriod(activityCard, period, series)
                series: [
                    { role: "issuesOpened", name: i18n("Issues opened"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.IssuesOpened },
                    { role: "prsOpened", name: i18n("PRs opened"), color: Kirigami.Theme.positiveTextColor, kind: ItemListModel.PrsOpened },
                    { role: "prsMerged", name: i18n("PRs merged"), color: Kirigami.Theme.highlightColor, kind: ItemListModel.PrsMerged },
                ]
            }
            ChartCard {
                id: discussionCard
                readonly property bool participation: true
                Layout.margins: Kirigami.Units.largeSpacing
                title: i18n("Discussion (items commented on)")
                model: authorStats
                clickable: true
                onBarClicked: (period, series) => page.openPeriod(discussionCard, period, series)
                series: [
                    { role: "issuesCommented", name: i18n("Issues commented on"), color: Kirigami.Theme.neutralTextColor, kind: ItemListModel.IssuesCommented },
                    { role: "prsCommented", name: i18n("PRs commented on"), color: Kirigami.Theme.positiveTextColor, kind: ItemListModel.PrsCommented },
                ]
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("On others' issues and pull requests. Only the first and last 20 comments and reviews per item are synced.")
                }
            }
            ChartCard {
                id: reviewsCard
                readonly property bool participation: true
                Layout.margins: Kirigami.Units.largeSpacing
                title: i18n("Reviews (PRs by strongest review in the period)")
                model: authorStats
                clickable: true
                onBarClicked: (period, series) => page.openPeriod(reviewsCard, period, series)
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
                    text: i18n("On others' issues and pull requests. Only the first and last 20 comments and reviews per item are synced.")
                }
            }
        }
    }
}
