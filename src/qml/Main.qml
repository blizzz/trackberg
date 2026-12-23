// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg
import "Nav.js" as Nav

Kirigami.ApplicationWindow {
    id: root

    // extra windows ("Open in New Window") share everything but don't persist their scope
    property bool primary: true
    property string scope
    property Kirigami.ApplicationWindow owner
    readonly property string layerTitle: pageStack.layers.depth > 1 ? (pageStack.layers.currentItem?.title ?? "") : ""

    title: primary || !(layerTitle || scopeName) ? i18n("Trackberg") : i18nc("window title", "%1 — Trackberg", layerTitle || scopeName)
    width: Kirigami.Units.gridUnit * 70
    height: Kirigami.Units.gridUnit * 50
    minimumWidth: Kirigami.Units.gridUnit * 25

    Settings {
        id: settings
        property int intervalMinutes: 15
        // "b:<bucketId>" or "r:<bucketId>:<repoId>"
        property string scope: ""
    }

    Connections {
        target: Syncer
        enabled: root.primary
        function onIntervalMinutesChanged() { settings.intervalMinutes = Syncer.intervalMinutes; }
        function onRunningChanged() {
            if (!Syncer.running) {
                Notifier.reloadCounts();
            }
        }
    }

    property string scopeName
    property var scopeRepoIds: []

    function resolveScope() {
        if (scope === "inbox") {
            scopeName = i18n("Inbox");
            scopeRepoIds = [];
            return;
        }
        const [kind, bucketId, repoId] = scope.split(":");
        const bucket = BucketModel.get(BucketModel.indexOfId(Number(bucketId)));
        const repo = kind === "r" ? (bucket.repos ?? []).find(r => r.id === Number(repoId)) : undefined;
        if (repo) {
            scopeName = repo.label;
            scopeRepoIds = [repo.id];
        } else if (bucket.id !== undefined) {
            scopeName = bucket.name;
            scopeRepoIds = bucket.repoIds;
        } else {
            scopeName = "";
            scopeRepoIds = [];
        }
    }

    Component.onCompleted: {
        disableColumnForward();
        if (primary) {
            scope = settings.scope;
            Syncer.intervalMinutes = settings.intervalMinutes;
        }
        resolveScope();
    }
    Connections {
        target: Claude
        enabled: root.primary
        function onOpenRequested(owner, repo, number) {
            const onGithub = !owner.includes("/");
            const url = `https://${onGithub ? "github.com/" : ""}${owner}/${repo}/issues/${number}`;
            const id = Claude.repoId(owner, repo);
            if (id < 0) {
                // the address comes from the Claude account: no unknown servers
                if (onGithub) {
                    Qt.openUrlExternally(url);
                } else {
                    root.showPassiveNotification(i18n("%1/%2 is not in Trackberg", owner, repo));
                }
                return;
            }
            Nav.open(root.pageStack.layers, "ItemDetailPage", { repoId: id, number: number, url: url });
        }
    }
    Connections {
        target: Syncer
        enabled: root.primary
        function onForgejoHostMoved(from, error) {
            if (!error) {
                PeopleModel.reload();
                ViewModel.reload();
                BucketModel.reload();
            }
        }
    }
    Connections {
        target: PeopleModel
        enabled: root.primary
        function onRowsUpdated() { Notifier.reloadCounts(); }
    }
    Connections {
        target: BucketModel
        function onRowsUpdated() {
            root.resolveScope();
            if (root.primary) {
                Notifier.reloadCounts();
            }
        }
    }

    function closeLayers() {
        closingLayers = true;
        while (pageStack.layers.depth > 1) {
            pageStack.layers.pop();
        }
        closingLayers = false;
        clearForward();
    }

    // browser-like forward: pages left with "back" are kept until something new is opened
    property var layerTrail: []
    property var forwardPages: []
    property bool closingLayers: false
    property bool goingForward: false
    property bool detaching: false

    function clearForward() {
        forwardPages.forEach(p => Nav.release(p));
        forwardPages = [];
    }

    // Kirigami's own Forward shortcut only moves between columns (Trackberg has one) and would make ours ambiguous
    function disableColumnForward() {
        for (const child of pageStack.data) {
            if (String(child).startsWith("QQuickShortcut") && Array.from(child.sequences ?? []).includes(StandardKey.Forward)) {
                child.enabled = false;
            }
        }
    }

    function navigateForward() {
        if (forwardPages.length === 0) {
            return;
        }
        goingForward = true;
        pageStack.layers.push(forwardPages.pop());
        goingForward = false;
    }

    Connections {
        target: root.pageStack.layers
        function onDepthChanged() {
            const layers = root.pageStack.layers;
            const current = [];
            for (let i = 1; i < layers.depth; ++i) {
                current.push(layers.get(i, QQC2.StackView.DontLoad));
            }
            const removed = root.layerTrail.filter(p => !current.includes(p)).reverse();
            for (const page of removed) {
                if (!Nav.forwardable(page) || root.detaching) {
                    continue;
                }
                if (root.closingLayers) {
                    Nav.release(page);
                } else {
                    root.forwardPages.push(page);
                }
            }
            if (!root.goingForward && current.some(p => !root.layerTrail.includes(p))) {
                root.clearForward();
            }
            root.layerTrail = current;
        }
    }

    Shortcut {
        sequences: [StandardKey.Forward]
        onActivated: root.navigateForward()
    }

    Shortcut {
        sequence: "Ctrl+Shift+N"
        onActivated: {
            const top = root.pageStack.layers.currentItem;
            if (root.pageStack.layers.depth > 1 && Nav.forwardable(top)) {
                root.detachPage(top);
            } else {
                root.openWindow(root.scope);
            }
        }
    }

    function openWindow(scope) {
        // owned by the main window so they are torn down in order on quit; a window parent would hide them with it
        const main = primary ? root : owner;
        const window = Qt.createComponent("org.kde.trackberg", "Main").createObject(main.windowOwner, { primary: false, owner: main, scope: scope, transientParent: null });
        window.show();
        window.requestActivate();
        return window;
    }

    function openItemWindow(name, props) {
        Nav.open(openWindow(scope).pageStack.layers, name, props);
    }

    // moves the top layer page with its state into a new window
    function detachPage(page) {
        const layers = pageStack.layers;
        if (layers.depth < 2 || layers.currentItem !== page || !Nav.forwardable(page)) {
            return;
        }
        detaching = true;
        layers.popCurrentItem(QQC2.StackView.Immediate);
        detaching = false;
        openWindow(scope).pageStack.layers.push(page);
    }

    onClosing: {
        if (!primary) {
            closeLayers();
            root.destroy();
        }
    }

    function openSettings() {
        closeLayers();
        pageStack.layers.push(Qt.createComponent("org.kde.trackberg", "SettingsPage"));
    }

    function openSearch() {
        const top = pageStack.layers.currentItem;
        const page = pageStack.layers.depth > 1 && top.focusSearch ? top : Nav.open(pageStack.layers, "SearchPage");
        page.focusSearch();
    }

    Shortcut {
        sequence: "Ctrl+K"
        onActivated: root.openSearch()
    }

    function addBucket() {
        closeLayers();
        pageStack.layers.push(Qt.createComponent("org.kde.trackberg", "BucketPage"), { bucketId: BucketModel.addBucket(i18n("New bucket")), isNew: true });
    }

    function selectScope(newScope) {
        scope = newScope;
        if (primary) {
            settings.scope = newScope;
        }
        resolveScope();
        closeLayers();
    }

    readonly property QtObject windowOwner: QtObject {}

    QQC2.Menu {
        id: scopeMenu
        property string scope
        function openFor(s) {
            scope = s;
            popup();
        }
        QQC2.MenuItem {
            icon.name: "window-new"
            text: i18n("Open in New Window")
            onTriggered: root.openWindow(scopeMenu.scope)
        }
    }

    globalDrawer: Kirigami.OverlayDrawer {
        edge: Qt.application.layoutDirection === Qt.RightToLeft ? Qt.RightEdge : Qt.LeftEdge
        modal: !root.wideScreen
        handleVisible: modal
        width: Kirigami.Units.gridUnit * 14
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0

        contentItem: ColumnLayout {
            spacing: 0

            QQC2.ToolBar {
                Layout.fillWidth: true
                Layout.preferredHeight: root.pageStack.globalToolBar.preferredHeight
                contentItem: Kirigami.Heading {
                    level: 2
                    text: i18n("Buckets")
                    leftPadding: Kirigami.Units.largeSpacing
                }
            }

            QQC2.ItemDelegate {
                Layout.fillWidth: true
                text: i18n("Search")
                icon.name: "system-search"
                font.bold: true
                onClicked: root.openSearch()
                QQC2.ToolTip.text: i18n("Search all buckets and notifications (Ctrl+K)")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            QQC2.ItemDelegate {
                id: inboxRow
                Layout.fillWidth: true
                text: i18n("Inbox")
                icon.name: "mail-unread"
                font.bold: true
                highlighted: root.scope === "inbox"
                onClicked: root.selectScope("inbox")
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: scopeMenu.openFor("inbox")
                }

                CountLabel {
                    anchors.right: parent.right
                    anchors.rightMargin: inboxRow.rightPadding
                    anchors.verticalCenter: parent.verticalCenter
                    count: Notifier.total
                    highlighted: inboxRow.highlighted
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
            }

            QQC2.ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    model: BucketModel
                    delegate: ColumnLayout {
                        id: bucketDelegate
                        required property var model
                        required property string name
                        required property var repos
                        width: ListView.view.width
                        spacing: 0

                        QQC2.ItemDelegate {
                            id: bucketRow
                            Layout.fillWidth: true
                            text: bucketDelegate.name
                            icon.name: "folder"
                            font.bold: true
                            highlighted: root.scope === "b:" + bucketDelegate.model.id
                            onClicked: root.selectScope("b:" + bucketDelegate.model.id)
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: scopeMenu.openFor("b:" + bucketDelegate.model.id)
                            }

                            RowLayout {
                                anchors.right: parent.right
                                anchors.rightMargin: bucketRow.rightPadding
                                anchors.verticalCenter: parent.verticalCenter
                                CountLabel {
                                    count: (Notifier.repoCounts, Notifier.count(bucketDelegate.repos.map(r => r.id)))
                                    highlighted: bucketRow.highlighted
                                }
                                QQC2.BusyIndicator {
                                    implicitWidth: Kirigami.Units.iconSizes.small
                                    implicitHeight: Kirigami.Units.iconSizes.small
                                    padding: 0
                                    running: visible
                                    visible: bucketDelegate.repos.some(r => Syncer.repoStates[r.id]?.state === "syncing")
                                }
                            }
                        }
                        Repeater {
                            model: bucketDelegate.repos
                            delegate: QQC2.ItemDelegate {
                                id: repoRow
                                required property var modelData
                                readonly property var syncState: Syncer.repoStates[modelData.id] ?? {}
                                Layout.fillWidth: true
                                leftPadding: Kirigami.Units.gridUnit * 2
                                text: modelData.name
                                highlighted: root.scope === "r:" + bucketDelegate.model.id + ":" + modelData.id
                                onClicked: root.selectScope("r:" + bucketDelegate.model.id + ":" + modelData.id)
                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: scopeMenu.openFor("r:" + bucketDelegate.model.id + ":" + repoRow.modelData.id)
                                }

                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                QQC2.ToolTip.text: (syncState, modelData.host === "github.com" ? "" : modelData.label + "\n") + Syncer.repoStatusText(modelData.id)

                                contentItem: RowLayout {
                                    spacing: Kirigami.Units.smallSpacing
                                    HostBadge {
                                        host: repoRow.modelData.host
                                        textColor: repoRow.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                    }
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        text: repoRow.text
                                        elide: Text.ElideMiddle
                                        color: repoRow.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                    }
                                    CountLabel {
                                        count: Notifier.repoCounts[repoRow.modelData.id] ?? 0
                                        highlighted: repoRow.highlighted
                                    }
                                    QQC2.Label {
                                        visible: repoRow.syncState.state === "syncing" && !repoRow.syncState.fullDone && repoRow.syncState.total > 0
                                        text: i18nc("first sync progress", "%1 %", Math.floor(100 * repoRow.syncState.fetched / Math.max(repoRow.syncState.total, 1)))
                                        font: Kirigami.Theme.smallFont
                                        color: repoRow.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                                    }
                                    QQC2.BusyIndicator {
                                        visible: repoRow.syncState.state === "syncing"
                                        running: visible
                                        implicitWidth: Kirigami.Units.iconSizes.small
                                        implicitHeight: Kirigami.Units.iconSizes.small
                                        padding: 0
                                    }
                                    Kirigami.Icon {
                                        visible: repoRow.syncState.state === "error"
                                        source: "dialog-warning"
                                        implicitWidth: Kirigami.Units.iconSizes.small
                                        implicitHeight: Kirigami.Units.iconSizes.small
                                    }
                                }
                            }
                        }
                    }

                    Kirigami.PlaceholderMessage {
                        anchors.centerIn: parent
                        width: parent.width - Kirigami.Units.gridUnit * 2
                        visible: parent.count === 0
                        text: i18n("No buckets yet")
                        helpfulAction: Kirigami.Action {
                            icon.name: "list-add"
                            text: i18n("Add bucket…")
                            onTriggered: root.addBucket()
                        }
                    }
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
            }

            QQC2.ItemDelegate {
                Layout.fillWidth: true
                text: i18n("Settings")
                icon.name: "settings-configure"
                onClicked: root.openSettings()
            }
        }
    }

    pageStack.initialPage: DashboardPage {
        scopeName: root.scopeName
        inboxOnly: root.scope === "inbox"
        repoIds: root.scopeRepoIds
        layers: root.pageStack.layers
    }
}
