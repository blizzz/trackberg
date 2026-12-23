// SPDX-License-Identifier: GPL-3.0-or-later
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

    required property var repoIds
    required property var filter
    required property double start
    required property double end
    required property int kind
    property string author
    property Component listHeader
    // an extra row at the top of the toolbar
    property Item toolbarExtra: null
    // preselected type filter: "issue" or "pr"
    property string initialType
    // preselected state filter, see Stats::state()
    property string initialState
    readonly property alias itemModel: items
    property string titlesError
    property bool titlesFetching
    property int titlesRequest: -1

    actions: [
        Kirigami.Action {
            icon.name: "window-new"
            text: i18n("Open in New Window")
            visible: Qt.platform.os !== "android"
            tooltip: i18n("Move this page into its own window (Ctrl+Shift+N)")
            displayHint: Kirigami.DisplayHint.AlwaysHide
            onTriggered: page.QQC2.ApplicationWindow.window.detachPage(page)
        }
    ]

    function date(d) {
        return d.toLocaleDateString(Qt.locale(), Locale.ShortFormat);
    }

    function duration(from, to) {
        const h = (to - from) / 3600000;
        return h < 48 ? i18n("%1 h", Math.round(h)) : i18n("%1 d", Math.round(h / 24 * 10) / 10);
    }

    function datesText(item) {
        const parts = [i18n("Opened %1", date(item.created))];
        if (item.isPr && item.firstReview) {
            parts.push(i18n("first review after %1", duration(item.created, item.firstReview)));
        }
        if (item.isPr && item.firstReply) {
            parts.push(i18n("first comment after %1", duration(item.created, item.firstReply)));
        }
        if (!item.isPr) {
            parts.push(item.firstReply ? i18n("first reply after %1", duration(item.created, item.firstReply)) : item.closed ? i18n("closed without reply") : i18n("no reply yet"));
        }
        if (item.merged) {
            parts.push(i18n("merged %1 (after %2)", date(item.merged), duration(item.created, item.merged)));
        } else if (item.closed) {
            parts.push(i18n("closed %1 (after %2)", date(item.closed), duration(item.created, item.closed)));
        }
        return parts.join(" · ");
    }

    ItemListModel {
        id: items
        repoIds: page.repoIds
        filter: page.filter
        start: page.start
        end: page.end
        kind: page.kind
        author: page.author
        itemType: page.initialType
        itemState: page.initialState
        onLoadedChanged: {
            const missing = missingTitles();
            if (missing.length > 0) {
                page.titlesFetching = true;
                page.titlesRequest = Syncer.fetchTitles(missing);
            }
        }
    }

    Connections {
        target: Syncer
        function onTitlesFetched(request, error) {
            if (request !== page.titlesRequest) {
                return;
            }
            page.titlesError = error;
            page.titlesFetching = false;
            items.reloadTitles();
        }
    }

    readonly property bool isPrList: kind === ItemListModel.PrsOpened || kind === ItemListModel.PrsMerged
        || kind === ItemListModel.PrsClosed || kind === ItemListModel.PrsOpenAt || kind === ItemListModel.PrsUnanswered || kind === ItemListModel.PrsUnansweredAt
    readonly property var labelOptions: items.loaded ? items.labelCounts() : []
    readonly property var authorOptions: items.loaded ? [{ name: "", count: items.totalCount }].concat(items.authorCounts()) : []
    readonly property var typeOptions: items.loaded ? [{ name: "", count: items.totalCount }].concat(items.typeCounts())
        .map(o => Object.assign(o, { text: o.name === "" ? i18n("Issues and PRs (%1)", o.count) : `${optionName(o.name)} (${o.count})` })) : []
    readonly property var stateOptions: items.loaded ? [{ name: "", count: items.totalCount }].concat(items.stateCounts())
        .map(o => Object.assign(o, { text: o.name === "" ? i18n("Any state (%1)", o.count) : `${optionName(o.name)} (${o.count})` })) : []

    function optionName(name) {
        switch (name) {
        case "": return "";
        case "issue": return i18n("Issues");
        case "pr": return i18n("Pull requests");
        case "open": return i18nc("item state", "Open");
        case "draft": return i18nc("item state", "Draft");
        case "closed": return i18nc("item state", "Closed");
        case "merged": return i18nc("item state", "Merged");
        }
        return name;
    }
    property bool showAllLabels: false
    readonly property bool filtered: items.searchText !== "" || items.author !== page.author || items.requiredLabels.length > 0
        || items.excludedLabels.length > 0 || items.withoutResponse || items.itemType !== "" || items.itemState !== ""

    function labelState(name) {
        return Array.from(items.requiredLabels).includes(name) ? 1 : Array.from(items.excludedLabels).includes(name) ? -1 : 0;
    }

    // not filtered → required → excluded → not filtered
    function cycleLabel(name) {
        const state = labelState(name);
        const required = Array.from(items.requiredLabels).filter(l => l !== name);
        const excluded = Array.from(items.excludedLabels).filter(l => l !== name);
        if (state === 0) {
            required.push(name);
        } else if (state === 1) {
            excluded.push(name);
        }
        items.requiredLabels = required;
        items.excludedLabels = excluded;
    }

    function clearFilters() {
        searchField.text = "";
        items.author = page.author;
        items.requiredLabels = [];
        items.excludedLabels = [];
        items.withoutResponse = false;
        items.itemType = "";
        items.itemState = "";
    }

    header: QQC2.ToolBar {
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            Item {
                visible: page.toolbarExtra !== null
                Layout.fillWidth: true
                implicitHeight: page.toolbarExtra?.implicitHeight ?? 0
                children: page.toolbarExtra ? [page.toolbarExtra] : []
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: page.titlesError !== ""
                type: Kirigami.MessageType.Warning
                text: i18n("Some titles could not be loaded: %1", page.titlesError)
            }

            RowLayout {
                Layout.fillWidth: true
                Kirigami.SearchField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: i18n("Search title, #number or author…")
                    onTextChanged: items.searchText = text
                }
                QQC2.ComboBox {
                    visible: page.author === ""
                    model: page.authorOptions
                    textRole: "name"
                    valueRole: "name"
                    displayText: items.author === "" ? i18n("All authors") : items.author
                    currentIndex: Math.max(0, page.authorOptions.findIndex(a => a.name === items.author))
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        width: ListView.view ? ListView.view.width : implicitWidth
                        text: modelData.name === "" ? i18n("All authors (%1)", modelData.count) : `${modelData.name} (${modelData.count})`
                    }
                    onActivated: items.author = currentValue
                }
                QQC2.ComboBox {
                    // a list of only one type has nothing to choose
                    visible: page.typeOptions.length > 2
                    model: page.typeOptions
                    textRole: "text"
                    valueRole: "name"
                    displayText: items.itemType === "" ? i18n("Issues and PRs") : page.optionName(items.itemType)
                    currentIndex: Math.max(0, page.typeOptions.findIndex(o => o.name === items.itemType))
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        width: ListView.view ? ListView.view.width : implicitWidth
                        text: modelData.text
                    }
                    onActivated: items.itemType = currentValue
                }
                QQC2.ComboBox {
                    visible: page.stateOptions.length > 2
                    model: page.stateOptions
                    textRole: "text"
                    valueRole: "name"
                    displayText: items.itemState === "" ? i18n("Any state") : page.optionName(items.itemState)
                    currentIndex: Math.max(0, page.stateOptions.findIndex(o => o.name === items.itemState))
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        width: ListView.view ? ListView.view.width : implicitWidth
                        text: modelData.text
                    }
                    onActivated: items.itemState = currentValue
                }
                QQC2.CheckBox {
                    text: page.kind === ItemListModel.AuthorActivity || page.kind === ItemListModel.ItemsOpenAt ? i18n("No reply or review yet") : page.isPrList ? i18n("No review or comment yet") : i18n("No reply yet")
                    checked: items.withoutResponse
                    onToggled: items.withoutResponse = checked
                }
                QQC2.Label {
                    text: i18n("%1 of %2", list.count, page.author === "" ? items.totalCount : (page.authorOptions.find(a => a.name === page.author)?.count ?? 0))
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.ToolButton {
                    visible: page.filtered
                    icon.name: "edit-clear-all"
                    text: i18n("Clear filters")
                    display: QQC2.AbstractButton.IconOnly
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    onClicked: page.clearFilters()
                }
            }

            Flow {
                Layout.fillWidth: true
                visible: page.labelOptions.length > 0
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: page.showAllLabels ? page.labelOptions : page.labelOptions.slice(0, 12)
                    delegate: LabelChip {
                        required property var modelData
                        text: `${modelData.name} (${modelData.count})`
                        filterState: page.labelState(modelData.name)
                        onClicked: page.cycleLabel(modelData.name)
                    }
                }
                QQC2.Button {
                    visible: page.labelOptions.length > 12
                    flat: true
                    height: Kirigami.Units.gridUnit
                    text: page.showAllLabels ? i18n("Fewer") : i18np("%1 more", "%1 more", page.labelOptions.length - 12)
                    onClicked: page.showAllLabels = !page.showAllLabels
                }
            }
        }
    }

    ListView {
        id: list
        model: items
        header: page.listHeader

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: items.loaded && list.count === 0
            icon.name: "edit-none"
            text: i18n("No items")
        }

        delegate: QQC2.ItemDelegate {
            id: row
            required property var model
            width: ListView.view.width
            readonly property var detailProps: ({
                repoId: model.repoId,
                number: model.number,
                url: model.url,
                itemTitle: model.title,
                repoIds: page.repoIds,
                filter: page.filter,
            })
            onClicked: Nav.open(page.stack, "ItemDetailPage", detailProps)
            TapHandler {
                acceptedButtons: Qt.MiddleButton
                onTapped: row.QQC2.ApplicationWindow.window.openItemWindow("ItemDetailPage", row.detailProps)
            }

            leftPadding: Kirigami.Units.largeSpacing * 2

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.smallSpacing
                width: Kirigami.Units.smallSpacing
                radius: width / 2
                color: badge.stateColor
            }

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                RowLayout {
                    Layout.fillWidth: true
                    StateBadge {
                        id: badge
                        itemState: row.model.itemState
                        isPr: row.model.isPr
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: row.model.title || (page.titlesFetching ? i18n("#%1 (loading title…)", row.model.number) : "#" + row.model.number)
                        font.bold: true
                        elide: Text.ElideRight
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    CategoryBadge {
                        login: page.author === "" ? row.model.author : ""
                        isBot: row.model.isBot
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: `#${row.model.number} · ${row.model.repo} · ${Login.bare(row.model.author)}` + (row.model.isBot ? " " + i18n("(bot)") : "")
                        color: Kirigami.Theme.disabledTextColor
                        elide: Text.ElideRight
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: page.datesText(row.model)
                    font: Kirigami.Theme.smallFont
                    wrapMode: Text.Wrap
                }
                Flow {
                    Layout.fillWidth: true
                    visible: row.model.labels.length > 0
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: row.model.labels
                        delegate: LabelChip {
                            required property string modelData
                            text: modelData
                            filterState: page.labelState(modelData)
                            onClicked: page.cycleLabel(modelData)
                        }
                    }
                }
            }
        }
    }
}
