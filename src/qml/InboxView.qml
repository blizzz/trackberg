// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg

ColumnLayout {
    id: view

    // empty = all notifications
    property var repoIds: []
    property var filter: ({})
    property QQC2.StackView layers

    spacing: 0

    readonly property var reasons: ({
        review_requested: i18nc("notification reason", "Review requested"),
        mention: i18nc("notification reason", "Mentioned"),
        team_mention: i18nc("notification reason", "Team mentioned"),
        assign: i18nc("notification reason", "Assigned"),
        author: i18nc("notification reason", "Author"),
        comment: i18nc("notification reason", "Commented"),
        subscribed: i18nc("notification reason", "Subscribed"),
        manual: i18nc("notification reason", "Manual"),
        state_change: i18nc("notification reason", "State changed"),
        security_alert: i18nc("notification reason", "Security alert"),
        ci_activity: i18nc("notification reason", "CI activity"),
        approval_requested: i18nc("notification reason", "Approval requested"),
        invitation: i18nc("notification reason", "Invitation"),
    })

    readonly property var types: ({
        Release: i18nc("notification subject", "Release"),
        Discussion: i18nc("notification subject", "Discussion"),
        RepositoryDependabotAlertsThread: i18nc("notification subject", "Dependabot"),
        RepositoryAdvisory: i18nc("notification subject", "Advisory"),
        CheckSuite: i18nc("notification subject", "CI"),
        Commit: i18nc("notification subject", "Commit"),
    })

    function ago(date) {
        const minutes = Math.max(0, Math.round((Date.now() - date.getTime()) / 60000));
        if (minutes < 60) return i18np("%1 minute ago", "%1 minutes ago", minutes);
        const hours = Math.round(minutes / 60);
        if (hours < 48) return i18np("%1 hour ago", "%1 hours ago", hours);
        return i18np("%1 day ago", "%1 days ago", Math.round(hours / 24));
    }

    function open(row) {
        if ((row.type === "PullRequest" || row.type === "Issue") && row.repoId > 0 && row.number > 0) {
            view.layers.push(Qt.createComponent("org.kde.trackberg", "ItemDetailPage"), {
                repoId: row.repoId,
                number: row.number,
                url: row.url,
                itemTitle: row.title,
            });
        } else {
            Qt.openUrlExternally(row.url);
        }
    }

    function copyLink(url) {
        Clipboard.copy(url);
        applicationWindow().showPassiveNotification(i18n("Link copied"));
    }

    function currentId() {
        return list.currentItem ? list.currentItem.model.threadId : "";
    }

    property var filterOptions: []
    function rebuildFilters() {
        const options = [{ id: 0, name: i18n("All notifications"), query: "" }];
        for (let i = 0; i < InboxFilterModel.rowCount(); ++i) {
            options.push(InboxFilterModel.get(i));
        }
        filterOptions = options;
    }
    Component.onCompleted: rebuildFilters()
    Connections {
        target: InboxFilterModel
        function onRowsUpdated() { view.rebuildFilters(); }
    }
    readonly property var currentFilter: filterOptions.find(f => f.id === settings.filterId) ?? filterOptions[0] ?? { query: "" }

    Settings {
        id: settings
        category: "Inbox"
        property int filterId: 0
    }

    InboxModel {
        id: inbox
        repoIds: view.repoIds
        filter: view.filter
        query: view.currentFilter.query
        searchText: searchField.text
    }

    Connections {
        target: Notifier
        function onThreadsChanged() { inbox.reload(); }
    }
    Connections {
        target: inbox
        function onLoaded() { Syncer.fetchInboxItems(inbox.missingItems()); }
    }
    Connections {
        target: Syncer
        function onInboxItemsFetched() { inbox.reload(); }
    }

    QQC2.ToolBar {
        Layout.fillWidth: true
        position: QQC2.ToolBar.Header
        contentItem: RowLayout {
            QQC2.ComboBox {
                model: view.filterOptions
                textRole: "name"
                valueRole: "id"
                currentIndex: Math.max(0, view.filterOptions.findIndex(f => f.id === settings.filterId))
                onActivated: settings.filterId = currentValue
                QQC2.ToolTip.text: view.currentFilter.query
                QQC2.ToolTip.visible: hovered && view.currentFilter.query !== ""
            }
            Kirigami.SearchField {
                id: searchField
                Layout.fillWidth: true
                placeholderText: i18n("Search, or filter like reason:mention org:nextcloud…")
                Keys.onDownPressed: list.forceActiveFocus()
            }
            QQC2.Label {
                text: i18n("%1 of %2", list.count, inbox.totalCount)
                color: Kirigami.Theme.disabledTextColor
            }
            QQC2.ToolButton {
                icon.name: "view-refresh"
                text: i18n("Refresh notifications")
                display: QQC2.AbstractButton.IconOnly
                enabled: Notifier.hasToken && !Notifier.running
                QQC2.ToolTip.text: Notifier.status || text
                QQC2.ToolTip.visible: hovered
                onClicked: Notifier.refresh()
            }
            QQC2.ToolButton {
                icon.name: "checkmark"
                text: i18n("Mark all shown as done…")
                display: QQC2.AbstractButton.IconOnly
                enabled: list.count > 0
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered
                onClicked: doneAllDialog.open()
            }
        }
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        visible: text !== ""
        type: Kirigami.MessageType.Error
        text: Notifier.error
        showCloseButton: true
    }
    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        visible: text !== ""
        type: Kirigami.MessageType.Warning
        text: inbox.queryError
    }
    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        visible: inbox.uncheckedCount > 0 && inbox.queryError === ""
        type: Kirigami.MessageType.Information
        text: i18np("%1 notification could not be checked for author, labels or state, so this result may be incomplete. Usually the read-only GitHub token has no access to its repository (e.g. a private one).",
                    "%1 notifications could not be checked for author, labels or state, so this result may be incomplete. Usually the read-only GitHub token has no access to their repositories (e.g. private ones).",
                    inbox.uncheckedCount)
    }

    QQC2.ScrollView {
        Layout.fillWidth: true
        Layout.fillHeight: true

        ListView {
            id: list
            model: inbox
            clip: true
            focus: true
            activeFocusOnTab: true
            keyNavigationEnabled: true
            currentIndex: -1
            onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0

            Keys.onPressed: event => {
                if (event.key === Qt.Key_J) {
                    incrementCurrentIndex();
                } else if (event.key === Qt.Key_K) {
                    decrementCurrentIndex();
                } else if (event.key === Qt.Key_E && currentItem) {
                    Notifier.markDone([view.currentId()]);
                } else if (event.key === Qt.Key_I && (event.modifiers & Qt.ShiftModifier) && currentItem) {
                    Notifier.markRead([view.currentId()]);
                } else if (event.key === Qt.Key_M && currentItem) {
                    Notifier.mute([view.currentId()]);
                } else if (event.key === Qt.Key_C && currentItem) {
                    view.copyLink(currentItem.model.url);
                } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && currentItem) {
                    view.open(currentItem.model);
                } else {
                    return;
                }
                event.accepted = true;
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0
                icon.name: Notifier.hasToken ? "checkmark" : "notifications"
                text: !Notifier.hasToken ? i18n("Set a notifications token in the settings")
                    : inbox.totalCount > 0 ? i18n("No notifications match")
                    : i18n("No unread notifications")
            }

            delegate: QQC2.ItemDelegate {
                id: row
                required property var model
                required property int index
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                leftPadding: Kirigami.Units.largeSpacing * 2
                onClicked: {
                    list.currentIndex = index;
                    list.forceActiveFocus();
                    view.open(model);
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.margins: Kirigami.Units.smallSpacing
                    width: Kirigami.Units.smallSpacing
                    radius: width / 2
                    color: row.model.known ? badge.stateColor : Kirigami.Theme.disabledTextColor
                }

                contentItem: RowLayout {
                    spacing: Kirigami.Units.largeSpacing

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        RowLayout {
                            Layout.fillWidth: true
                            StateBadge {
                                id: badge
                                visible: row.model.known
                                itemState: row.model.itemState
                                isPr: row.model.isPr
                            }
                            LabelChip {
                                visible: !row.model.known && view.types[row.model.type] !== undefined
                                text: view.types[row.model.type] ?? ""
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: row.model.title
                                font.bold: true
                                elide: Text.ElideRight
                            }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: [row.model.repo + (row.model.number > 0 ? "#" + row.model.number : ""),
                                   view.reasons[row.model.reason] ?? row.model.reason,
                                   row.model.author + (row.model.isBot ? " " + i18n("(bot)") : ""),
                                   view.ago(row.model.updated)].filter(s => s.trim() !== "").join(" · ")
                            color: row.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                            elide: Text.ElideRight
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
                                    onClicked: searchField.text = (searchField.text + ` label:"${modelData}"`).trim()
                                }
                            }
                        }
                    }

                    QQC2.ToolButton {
                        focusPolicy: Qt.NoFocus
                        icon.name: "internet-services"
                        text: i18n("Open on GitHub")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: Qt.openUrlExternally(row.model.url)
                    }
                    QQC2.ToolButton {
                        focusPolicy: Qt.NoFocus
                        icon.name: "edit-copy"
                        text: i18n("Copy link (C)")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: view.copyLink(row.model.url)
                    }
                    QQC2.ToolButton {
                        focusPolicy: Qt.NoFocus
                        icon.name: "mail-mark-read"
                        text: i18n("Mark as read (Shift+I)")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: Notifier.markRead([row.model.threadId])
                    }
                    QQC2.ToolButton {
                        focusPolicy: Qt.NoFocus
                        icon.name: "checkmark"
                        text: i18n("Done (E)")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: Notifier.markDone([row.model.threadId])
                    }
                    QQC2.ToolButton {
                        focusPolicy: Qt.NoFocus
                        icon.name: "overflow-menu"
                        text: i18n("More")
                        display: QQC2.AbstractButton.IconOnly
                        onClicked: moreMenu.popup()
                        QQC2.Menu {
                            id: moreMenu
                            QQC2.MenuItem {
                                icon.name: "notifications-disabled"
                                text: i18n("Mute thread (M)")
                                onTriggered: Notifier.mute([row.model.threadId])
                            }
                            QQC2.MenuItem {
                                icon.name: "list-remove"
                                text: i18n("Unsubscribe")
                                onTriggered: Notifier.unsubscribe([row.model.threadId])
                            }
                        }
                    }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: doneAllDialog
        title: i18n("Mark as done")
        subtitle: i18np("Mark the shown notification as done on GitHub?", "Mark all %1 shown notifications as done on GitHub?", list.count)
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: Notifier.markDone(inbox.threadIds())
    }
}
