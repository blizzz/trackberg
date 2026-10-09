// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami
import org.kde.trackberg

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
    }

    property string scopeName
    property var scopeRepoIds: []

    function resolveScope() {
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
        Syncer.intervalMinutes = settings.intervalMinutes;
        resolveScope();
    }
    Connections {
        target: BucketModel
        function onRowsUpdated() { root.resolveScope(); }
    }

    function closeLayers() {
        while (pageStack.layers.depth > 1) {
            pageStack.layers.pop();
        }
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
                            Layout.fillWidth: true
                            text: bucketDelegate.name
                            icon.name: "folder"
                            font.bold: true
                            highlighted: settings.scope === "b:" + bucketDelegate.model.id
                            onClicked: root.selectScope("b:" + bucketDelegate.model.id)
                        }
                        Repeater {
                            model: bucketDelegate.repos
                            delegate: QQC2.ItemDelegate {
                                required property var modelData
                                Layout.fillWidth: true
                                leftPadding: Kirigami.Units.gridUnit * 2
                                text: modelData.name
                                highlighted: settings.scope === "r:" + bucketDelegate.model.id + ":" + modelData.id
                                onClicked: root.selectScope("r:" + bucketDelegate.model.id + ":" + modelData.id)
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
        repoIds: root.scopeRepoIds
    }
}
