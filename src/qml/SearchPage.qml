// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Nav.js" as Nav

Kirigami.ScrollablePage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view
    property bool outdated: false

    title: i18n("Search")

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

    // the stack moves the focus when the page has slid in; coming back keeps it in the list
    property bool shown: false
    QQC2.StackView.onActivated: {
        if (shown) {
            list.forceActiveFocus();
        } else {
            focusSearch();
        }
        shown = true;
    }

    function focusSearch() {
        searchField.forceActiveFocus();
        searchField.selectAll();
    }

    function detailProps(row) {
        return { threadId: row.threadId, repoId: row.repoId, number: row.number, url: row.url, itemTitle: row.title };
    }

    function open(row) {
        if (row.opensInApp) {
            Nav.open(page.stack, "ItemDetailPage", detailProps(row));
        } else {
            Qt.openUrlExternally(row.url);
        }
    }

    // loading everything is not free: only while the page is shown
    function refresh() {
        outdated = !visible;
        if (visible) {
            results.reload();
        }
    }
    onVisibleChanged: if (visible && outdated) refresh()

    Connections {
        target: Notifier
        function onThreadsChanged() { page.refresh(); }
    }

    SearchModel {
        id: results
        property bool ready: false
        text: searchField.text
        issues: issuesButton.checked
        pullRequests: prsButton.checked
        includeNotifications: notificationsButton.checked
        inDescriptions: descriptionsButton.checked
        onLoaded: ready = true
    }

    header: QQC2.ToolBar {
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            Kirigami.SearchField {
                id: searchField
                Layout.fillWidth: true
                focus: true
                placeholderText: i18n("Search title, #number or author, or filter like repo:name is:open label:bug…")
                Keys.onDownPressed: list.forceActiveFocus()
                // not onAccepted: SearchField also emits it on its own while typing
                Keys.onReturnPressed: list.forceActiveFocus()
                Keys.onEnterPressed: list.forceActiveFocus()
            }
            Flow {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                QQC2.Button {
                    id: issuesButton
                    checkable: true
                    text: i18n("Issues")
                }
                QQC2.Button {
                    id: prsButton
                    checkable: true
                    text: i18n("Pull requests")
                }
                QQC2.Button {
                    id: notificationsButton
                    checkable: true
                    checked: true
                    icon.name: "notifications"
                    text: i18n("Include notifications")
                    QQC2.ToolTip.text: i18n("Also find notifications that are not about an issue or pull request in your buckets, e.g. releases")
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                QQC2.Button {
                    id: descriptionsButton
                    checkable: true
                    checked: true
                    text: i18n("In descriptions")
                    QQC2.ToolTip.text: i18n("Also find words, or their beginnings, in descriptions. These results come after those with a matching title.")
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                QQC2.Label {
                    height: issuesButton.height
                    verticalAlignment: Text.AlignVCenter
                    leftPadding: Kirigami.Units.smallSpacing
                    text: i18n("%1 of %2", list.count, results.totalCount)
                    color: Kirigami.Theme.disabledTextColor
                }
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: text !== ""
                type: Kirigami.MessageType.Warning
                text: results.textError
            }
        }
    }

    ListView {
        id: list
        model: results
        activeFocusOnTab: true
        currentIndex: -1
        onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: results.ready && list.count === 0
            icon.name: "system-search"
            text: i18n("Nothing found")
            explanation: i18n("The search covers the repositories in your buckets and your notifications, but not comments.")
        }

        delegate: QQC2.ItemDelegate {
            id: row
            required property var model
            width: ListView.view.width
            highlighted: ListView.isCurrentItem && list.activeFocus
            leftPadding: Kirigami.Units.largeSpacing * 2
            Accessible.name: model.title
            Keys.onReturnPressed: page.open(model)
            Keys.onEnterPressed: page.open(model)
            onClicked: page.open(model)
            TapHandler {
                acceptedButtons: Qt.MiddleButton
                onTapped: {
                    if (row.model.opensInApp) {
                        row.QQC2.ApplicationWindow.window.openItemWindow("ItemDetailPage", page.detailProps(row.model));
                    } else {
                        Qt.openUrlExternally(row.model.url);
                    }
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.smallSpacing
                width: Kirigami.Units.smallSpacing
                radius: width / 2
                color: info.stateColor
            }

            contentItem: ThreadInfo {
                id: info
                thread: row.model
                highlighted: row.highlighted
                markNotification: true
                snippet: row.model.snippet
                onLabelClicked: label => searchField.text = (searchField.text + ` label:"${label}"`).trim()
            }
        }
    }
}
