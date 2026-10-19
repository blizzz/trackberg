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

    title: i18n("Trackberg")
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
        if (settings.scope === "inbox") {
            scopeName = i18n("Inbox");
            scopeRepoIds = [];
            return;
        }
        const [kind, bucketId, repoId] = settings.scope.split(":");
        const bucket = BucketModel.get(BucketModel.indexOfId(Number(bucketId)));
        const repo = kind === "r" ? (bucket.repos ?? []).find(r => r.id === Number(repoId)) : undefined;
        if (repo) {
            scopeName = repo.name;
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
        Syncer.intervalMinutes = settings.intervalMinutes;
        resolveScope();
    }
    Connections {
        target: PeopleModel
        function onRowsUpdated() { Notifier.reloadCounts(); }
    }
    Connections {
        target: BucketModel
        function onRowsUpdated() {
            root.resolveScope();
            Notifier.reloadCounts();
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
                if (!Nav.forwardable(page)) {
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

    function openSettings() {
        closeLayers();
        pageStack.layers.push(Qt.createComponent("org.kde.trackberg", "SettingsPage"));
    }

    function selectScope(scope) {
        settings.scope = scope;
        resolveScope();
        closeLayers();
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
                id: inboxRow
                Layout.fillWidth: true
                text: i18n("Inbox")
                icon.name: "mail-unread"
                font.bold: true
                highlighted: settings.scope === "inbox"
                onClicked: root.selectScope("inbox")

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
                            highlighted: settings.scope === "b:" + bucketDelegate.model.id
                            onClicked: root.selectScope("b:" + bucketDelegate.model.id)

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
                                highlighted: settings.scope === "r:" + bucketDelegate.model.id + ":" + modelData.id
                                onClicked: root.selectScope("r:" + bucketDelegate.model.id + ":" + modelData.id)

                                QQC2.ToolTip.visible: hovered
                                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                QQC2.ToolTip.text: syncState, Syncer.repoStatusText(modelData.id)

                                contentItem: RowLayout {
                                    spacing: Kirigami.Units.smallSpacing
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
                            onTriggered: root.openSettings()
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
        inboxOnly: settings.scope === "inbox"
        repoIds: root.scopeRepoIds
        layers: root.pageStack.layers
    }
}
