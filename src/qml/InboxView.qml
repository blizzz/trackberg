// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Login.js" as Login
import "Nav.js" as Nav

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
        Repository: i18nc("notification subject", "Repository"),
    })

    function ago(date) {
        const minutes = Math.max(0, Math.round((Date.now() - date.getTime()) / 60000));
        if (minutes < 60) return i18np("%1 minute ago", "%1 minutes ago", minutes);
        const hours = Math.round(minutes / 60);
        if (hours < 48) return i18np("%1 hour ago", "%1 hours ago", hours);
        return i18np("%1 day ago", "%1 days ago", Math.round(hours / 24));
    }

    function opensInApp(row) {
        return (row.type === "PullRequest" || row.type === "Issue") && row.repoId > 0 && row.number > 0;
    }

    // layers depth to return to with the keyboard still in the list
    property int refocusDepth: -1

    function restoreFocus() {
        if (view.layers && view.layers.depth === view.refocusDepth && !view.layers.busy) {
            list.forceActiveFocus();
        }
    }

    Connections {
        target: view.layers
        function onDepthChanged() { view.restoreFocus(); }
        function onBusyChanged() { view.restoreFocus(); }
    }

    function detailProps(row) {
        return {
            threadId: row.threadId,
            repoId: row.repoId,
            number: row.number,
            url: row.url,
            itemTitle: row.title,
            repoIds: view.repoIds,
            filter: view.filter,
        };
    }

    function open(row) {
        if (view.opensInApp(row)) {
            view.refocusDepth = list.activeFocus ? view.layers.depth : -1;
            Nav.open(view.layers, "ItemDetailPage", view.detailProps(row));
        } else {
            Qt.openUrlExternally(row.url);
        }
    }

    function openInWindow(row) {
        if (view.opensInApp(row)) {
            applicationWindow().openItemWindow("ItemDetailPage", view.detailProps(row));
        } else {
            Qt.openUrlExternally(row.url);
        }
    }

    function copyLink(url) {
        Clipboard.copy(url);
        applicationWindow().showPassiveNotification(i18n("Link copied"));
    }

    function focusRow(index) {
        list.forceActiveFocus();
        list.moveTo(index);
    }

    // Home/End from anywhere in the view; a focused text field keeps them for its cursor
    Shortcut {
        sequence: "Home"
        enabled: view.visible && !list.activeFocus && (!view.layers || view.layers.depth <= 1)
        onActivated: view.focusRow(0)
    }
    Shortcut {
        sequence: "End"
        enabled: view.visible && !list.activeFocus && (!view.layers || view.layers.depth <= 1)
        onActivated: view.focusRow(list.count - 1)
    }

    function currentId() {
        return list.currentItem ? list.currentItem.model.threadId : "";
    }

    // selected thread ids as object keys; always replaced, never mutated, so bindings update
    property var selected: ({})
    readonly property int selectedCount: Object.keys(selected).length
    property int anchorIndex: -1

    function toggle(id, index) {
        const next = Object.assign({}, selected);
        if (next[id]) {
            delete next[id];
        } else {
            next[id] = true;
        }
        selected = next;
        anchorIndex = index;
    }

    function selectRange(index) {
        const ids = inbox.threadIds();
        const from = anchorIndex < 0 ? index : Math.min(anchorIndex, index);
        const to = anchorIndex < 0 ? index : Math.max(anchorIndex, index);
        const next = Object.assign({}, selected);
        ids.slice(from, to + 1).forEach(id => next[id] = true);
        selected = next;
    }

    function selectAll() {
        const next = {};
        inbox.threadIds().forEach(id => next[id] = true);
        selected = next;
    }

    function clearSelection() {
        selected = {};
        anchorIndex = -1;
    }

    function pruneSelection() {
        const shown = inbox.threadIds();
        const next = {};
        Object.keys(selected).filter(id => shown.includes(id)).forEach(id => next[id] = true);
        if (Object.keys(next).length !== selectedCount) {
            selected = next;
        }
    }

    // in display order (Object.keys would sort numeric ids ascending), so rows go away top down
    readonly property bool canMuteSelection: (selected, inbox.totalCount, Notifier.canMute(selectedIds()))

    function selectedIds() {
        return inbox.threadIds().filter(id => selected[id] === true);
    }

    // the selection if there is one, else the current row
    function targets() {
        return selectedCount > 0 ? selectedIds() : (currentId() ? [currentId()] : []);
    }

    function copyLinks(ids) {
        Clipboard.copy(inbox.urlsOf(ids).join("\n"));
        applicationWindow().showPassiveNotification(i18np("Link copied", "%1 links copied", ids.length));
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
        function onLoaded() {
            view.pruneSelection();
            Syncer.fetchInboxItems(inbox.missingItems());
        }
    }
    Connections {
        target: Syncer
        function onInboxItemsFetched() { inbox.reload(); }
    }

    // one toolbar for filtering and for the selection: a second row would shift the list
    QQC2.ToolBar {
        Layout.fillWidth: true
        position: QQC2.ToolBar.Header
        contentItem: Item {
            implicitHeight: Math.max(filterRow.implicitHeight, selectionRow.implicitHeight)

            RowLayout {
                id: filterRow
                anchors.fill: parent
                visible: view.selectedCount === 0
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
                    placeholderText: i18n("Search, or filter like reason:mention org:owner…")
                    Keys.onDownPressed: list.forceActiveFocus()
                    Keys.onPressed: event => {
                        if (text === "" && (event.key === Qt.Key_Home || event.key === Qt.Key_End)) {
                            view.focusRow(event.key === Qt.Key_Home ? 0 : list.count - 1);
                            event.accepted = true;
                        }
                    }
                }
                QQC2.Label {
                    text: i18n("%1 of %2", list.count, inbox.totalCount)
                    color: Kirigami.Theme.disabledTextColor
                }
                QQC2.ToolButton {
                    icon.name: "view-refresh"
                    text: i18n("Refresh notifications")
                    display: QQC2.AbstractButton.IconOnly
                    enabled: Notifier.active && !Notifier.running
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
            RowLayout {
                id: selectionRow
                anchors.fill: parent
                visible: view.selectedCount > 0
                QQC2.Label {
                    text: i18np("%1 selected", "%1 selected", view.selectedCount)
                    font.bold: true
                }
                QQC2.ToolButton {
                    icon.name: "checkmark"
                    text: i18n("Done")
                    onClicked: Notifier.markDone(view.selectedIds())
                }
                QQC2.ToolButton {
                    icon.name: "notifications-disabled"
                    text: i18n("Mute")
                    enabled: view.canMuteSelection
                    onClicked: Notifier.mute(view.selectedIds())
                }
                QQC2.ToolButton {
                    icon.name: "list-remove"
                    text: i18n("Unsubscribe")
                    enabled: view.canMuteSelection
                    onClicked: {
                        unsubscribeDialog.ids = view.selectedIds();
                        if (unsubscribeDialog.ids.length > 1) {
                            unsubscribeDialog.open();
                        } else {
                            Notifier.unsubscribe(unsubscribeDialog.ids);
                        }
                    }
                }
                QQC2.ToolButton {
                    icon.name: "edit-copy"
                    text: i18n("Copy links")
                    onClicked: view.copyLinks(view.selectedIds())
                }
                Item {
                    Layout.fillWidth: true
                }
                QQC2.ToolButton {
                    icon.name: "edit-select-all"
                    text: i18n("Select all")
                    onClicked: view.selectAll()
                }
                QQC2.ToolButton {
                    icon.name: "edit-select-none"
                    text: i18n("Clear")
                    onClicked: view.clearSelection()
                }
            }
        }
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        visible: text !== ""
        type: Kirigami.MessageType.Error
        text: Notifier.error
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
        text: i18np("%1 notification could not be checked for author, labels or state, so this result may be incomplete. Usually the read-only token has no access to its repository (e.g. a private one).",
                    "%1 notifications could not be checked for author, labels or state, so this result may be incomplete. Usually the read-only token has no access to their repositories (e.g. private ones).",
                    inbox.uncheckedCount)
    }

    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true

        QQC2.ScrollView {
            id: scroller
            anchors.fill: parent

            ListView {
                id: list
                model: inbox

                PullToRefresh {
                    flickable: list
                    onTriggered: if (Notifier.active && !Notifier.running) Notifier.refresh()
                }
                clip: true
                focus: true
                activeFocusOnTab: true
                keyNavigationEnabled: true
                currentIndex: -1
                onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0

                function moveTo(index) {
                    if (count === 0) {
                        return;
                    }
                    currentIndex = Math.max(0, Math.min(count - 1, index));
                    positionViewAtIndex(currentIndex, ListView.Contain);
                }
                function pageRows() {
                    return Math.max(1, Math.floor(height / (currentItem ? currentItem.height : Kirigami.Units.gridUnit * 3)));
                }

                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Home) {
                        moveTo(0);
                    } else if (event.key === Qt.Key_End) {
                        moveTo(count - 1);
                    } else if (event.key === Qt.Key_PageDown) {
                        moveTo(currentIndex + pageRows());
                    } else if (event.key === Qt.Key_PageUp) {
                        moveTo(currentIndex - pageRows());
                    } else if (event.key === Qt.Key_J) {
                        incrementCurrentIndex();
                    } else if (event.key === Qt.Key_K) {
                        decrementCurrentIndex();
                    } else if ((event.key === Qt.Key_X || event.key === Qt.Key_Space) && currentItem) {
                        view.toggle(view.currentId(), currentIndex);
                    } else if (event.key === Qt.Key_A && (event.modifiers & Qt.ControlModifier)) {
                        view.selectAll();
                    } else if (event.key === Qt.Key_Escape && view.selectedCount > 0) {
                        view.clearSelection();
                    } else if (event.key === Qt.Key_E && view.targets().length > 0) {
                        Notifier.markDone(view.targets());
                    } else if (event.key === Qt.Key_M && view.targets().length > 0) {
                        if (Notifier.canMute(view.targets())) {
                            Notifier.mute(view.targets());
                        } else {
                            applicationWindow().showPassiveNotification(i18n("Notifications from Forgejo servers cannot be muted"));
                        }
                    } else if (event.key === Qt.Key_C && view.targets().length > 0) {
                        view.copyLinks(view.targets());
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
                    icon.name: Notifier.active ? "checkmark" : "notifications"
                    text: !Notifier.active ? i18n("Set a notifications token in the settings")
                        : inbox.totalCount > 0 ? i18n("No notifications match")
                        : i18n("No notifications")
                }

                delegate: QQC2.ItemDelegate {
                    id: row
                    required property var model
                    required property int index
                    readonly property bool isSelected: view.selected[model.threadId] === true
                    readonly property bool pending: Notifier.pendingIds.includes(model.threadId)
                    width: ListView.view.width
                    focusPolicy: Qt.NoFocus
                    highlighted: isSelected || (ListView.isCurrentItem && view.selectedCount === 0)
                    opacity: pending ? 0.5 : 1
                    Accessible.name: model.unread ? i18nc("@info:accessible inbox row", "Unread: %1", model.title) : model.title
                    leftPadding: Kirigami.Units.largeSpacing * 2

                    // the current row gets focus from the ListView; as a button it would turn Space/Return into a click
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Space) {
                            view.toggle(model.threadId, index);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            view.open(model);
                            event.accepted = true;
                        }
                    }
                    property int pressModifiers: Qt.NoModifier
                    onClicked: {
                        list.currentIndex = index;
                        list.forceActiveFocus();
                        if (pressModifiers & Qt.ControlModifier) {
                            view.toggle(model.threadId, index);
                        } else if (pressModifiers & Qt.ShiftModifier) {
                            view.selectRange(index);
                        } else {
                            view.open(model);
                        }
                    }
                    // clicked() carries no modifiers; a passive handler records them without taking the click away
                    TapHandler {
                        onPressedChanged: if (pressed) row.pressModifiers = point.modifiers
                    }
                    TapHandler {
                        acceptedButtons: Qt.MiddleButton
                        onTapped: view.openInWindow(row.model)
                    }

                    Rectangle {
                        anchors.fill: parent
                        visible: row.ListView.isCurrentItem && view.selectedCount > 0 && list.activeFocus
                        color: "transparent"
                        border.color: Kirigami.Theme.highlightColor
                        border.width: 1
                        radius: Kirigami.Units.cornerRadius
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

                        QQC2.CheckBox {
                            focusPolicy: Qt.NoFocus
                            opacity: row.hovered || view.selectedCount > 0 ? 1 : 0
                            checked: row.isSelected
                            onToggled: view.toggle(row.model.threadId, row.index)
                            QQC2.ToolTip.text: i18n("Select (X), Ctrl+Click, Shift+Click for a range")
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing

                            RowLayout {
                                id: titleRow
                                Layout.fillWidth: true
                                Rectangle {
                                    id: unreadDot
                                    implicitWidth: Kirigami.Units.smallSpacing * 3
                                    implicitHeight: implicitWidth
                                    radius: width / 2
                                    color: row.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.linkColor
                                    opacity: row.model.unread ? 1 : 0
                                }
                                StateBadge {
                                    id: badge
                                    visible: row.model.known
                                    itemState: row.model.itemState
                                    isPr: row.model.isPr
                                }
                                LabelChip {
                                    id: typeChip
                                    visible: !row.model.known && view.types[row.model.type] !== undefined
                                    text: view.types[row.model.type] ?? ""
                                }
                                // as wide as the title, at most what is left, so the icon follows the text
                                QQC2.Label {
                                    Layout.maximumWidth: titleRow.width - opensIcon.width - titleRow.spacing
                                        - unreadDot.width - titleRow.spacing
                                        - (badge.visible ? badge.width + titleRow.spacing : 0)
                                        - (typeChip.visible ? typeChip.width + titleRow.spacing : 0)
                                    textFormat: Text.PlainText
                                    text: row.model.title
                                    color: row.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                    font.bold: row.model.unread
                                    elide: Text.ElideRight
                                }
                                Kirigami.Icon {
                                    id: opensIcon
                                    readonly property bool inApp: view.opensInApp(row.model)
                                    source: inApp ? "org.kde.trackberg" : "internet-services"
                                    implicitWidth: Kirigami.Units.iconSizes.small
                                    implicitHeight: Kirigami.Units.iconSizes.small
                                    opacity: inApp ? 1 : 0.6
                                    HoverHandler {
                                        id: opensHover
                                    }
                                    QQC2.ToolTip.text: opensIcon.inApp ? i18n("A click opens it in Trackberg") : i18n("A click opens it in the browser")
                                    QQC2.ToolTip.visible: opensHover.hovered
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                }
                                Item {
                                    Layout.fillWidth: true
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                CategoryBadge {
                                    login: row.model.author
                                    isBot: row.model.isBot
                                }
                                HostBadge {
                                    host: row.model.host
                                    textColor: row.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: [row.model.repo + (row.model.number > 0 ? "#" + row.model.number : ""),
                                           view.reasons[row.model.reason] ?? row.model.reason,
                                           Login.bare(row.model.author) + (row.model.isBot ? " " + i18n("(bot)") : ""),
                                           view.ago(row.model.updated)].filter(s => s.trim() !== "").join(" · ")
                                    color: row.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                                    elide: Text.ElideRight
                                }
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
                            text: i18n("Open in browser")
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
                            enabled: !row.pending
                            icon.name: "checkmark"
                            text: i18n("Done (E)")
                            display: QQC2.AbstractButton.IconOnly
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            onClicked: Notifier.markDone([row.model.threadId])
                        }
                        QQC2.ToolButton {
                            focusPolicy: Qt.NoFocus
                            enabled: !row.pending
                            icon.name: "overflow-menu"
                            text: i18n("More")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: moreMenu.popup()
                            QQC2.Menu {
                                id: moreMenu
                                QQC2.MenuItem {
                                    icon.name: "notifications-disabled"
                                    text: i18n("Mute thread (M)")
                                    enabled: Notifier.canMute([row.model.threadId])
                                    onTriggered: Notifier.mute([row.model.threadId])
                                }
                                QQC2.MenuItem {
                                    icon.name: "list-remove"
                                    text: i18n("Unsubscribe")
                                    enabled: Notifier.canMute([row.model.threadId])
                                    onTriggered: Notifier.unsubscribe([row.model.threadId])
                                }
                            }
                        }
                    }
                }
            }
        }

        // floats over the list instead of pushing it down; single actions are too quick to need it
        QQC2.Pane {
            z: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Kirigami.Units.largeSpacing
            visible: Notifier.actionTotal > 1
            Kirigami.Theme.colorSet: Kirigami.Theme.Window
            background: Rectangle {
                color: Kirigami.Theme.backgroundColor
                border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)
                radius: Kirigami.Units.cornerRadius
            }
            contentItem: RowLayout {
                QQC2.Label {
                    text: i18n("Updating notifications… %1 of %2", Notifier.actionDone, Notifier.actionTotal)
                }
                QQC2.ProgressBar {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(Notifier.actionTotal, 1)
                    value: Notifier.actionDone
                }
                QQC2.Button {
                    icon.name: "dialog-cancel"
                    text: i18n("Cancel")
                    enabled: Notifier.pendingIds.length > 0
                    onClicked: Notifier.cancelActions()
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: doneAllDialog
        title: i18n("Mark as done")
        subtitle: i18np("Mark the shown notification as done?", "Mark all %1 shown notifications as done?", list.count)
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: Notifier.markDone(inbox.threadIds())
    }
    Kirigami.PromptDialog {
        id: unsubscribeDialog
        property var ids: []
        title: i18n("Unsubscribe")
        subtitle: i18np("Unsubscribe from %1 thread on GitHub?", "Unsubscribe from %1 threads on GitHub? Trackberg cannot undo this.", ids.length)
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: Notifier.unsubscribe(ids)
    }
}
