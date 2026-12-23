// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.trackberg

FormCard.FormCardPage {
    id: page

    readonly property QQC2.StackView stack: QQC2.StackView.view

    required property int bucketId
    property var bucket: ({})
    function reload() {
        bucket = BucketModel.get(BucketModel.indexOfId(bucketId));
    }
    Component.onCompleted: {
        reload();
        initialName = bucket.name ?? "";
    }
    // added by "Add bucket": removed again if left without a name or repositories
    property bool isNew
    property string initialName
    Component.onDestruction: if (isNew && (bucket.repos ?? []).length === 0 && bucket.name === initialName) BucketModel.removeBucket(bucketId)
    property string error
    property bool validating: false

    title: bucket.name ?? ""

    Connections {
        target: BucketModel
        function onRowsUpdated() { page.reload(); }
    }

    Connections {
        target: Syncer
        function onRepoValidated(input, ok, address, error) {
            if (input !== repoField.text) {
                return;
            }
            page.validating = false;
            if (ok) {
                BucketModel.addRepo(page.bucketId, address);
                repoField.text = "";
                page.error = "";
                Syncer.syncNow();
            } else {
                page.error = error || i18n("Repository not found");
            }
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormTextFieldDelegate {
            label: i18n("Name")
            text: page.bucket.name ?? ""
            onEditingFinished: if (text.trim().length > 0 && text !== page.bucket.name) BucketModel.renameBucket(page.bucketId, text)
        }
    }

    FormCard.FormHeader {
        title: i18n("Repositories")
    }
    FormCard.FormCard {
        Repeater {
            model: page.bucket.repos ?? []
            delegate: FormCard.AbstractFormDelegate {
                id: repoDelegate
                required property var modelData
                background: null
                contentItem: RowLayout {
                    HostBadge {
                        host: repoDelegate.modelData.host
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        QQC2.Label {
                            text: repoDelegate.modelData.label
                            Layout.fillWidth: true
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: Syncer.repoStates, Syncer.repoStatusText(repoDelegate.modelData.id)
                            color: Syncer.repoStates[repoDelegate.modelData.id]?.state === "error" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
                            font: Kirigami.Theme.smallFont
                            wrapMode: Text.Wrap
                        }
                    }
                    QQC2.ToolButton {
                        icon.name: "list-remove"
                        text: i18n("Remove")
                        display: QQC2.AbstractButton.IconOnly
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: BucketModel.removeRepo(page.bucketId, repoDelegate.modelData.id)
                    }
                }
            }
        }
        FormCard.FormTextFieldDelegate {
            id: repoField
            label: i18n("Add repository")
            placeholderText: i18n("owner/name, or https://codeberg.org/owner/name")
            status: page.error ? Kirigami.MessageType.Error : Kirigami.MessageType.Information
            statusMessage: page.error
            enabled: !page.validating
            onAccepted: addButton.clicked()
        }
        FormCard.FormButtonDelegate {
            id: addButton
            text: page.validating ? i18n("Checking…") : i18n("Add")
            icon.name: "list-add"
            enabled: repoField.text.indexOf("/") > 0 && !page.validating
            onClicked: {
                page.validating = true;
                Syncer.validateRepo(repoField.text);
            }
        }
    }

    FormCard.FormCard {
        Layout.topMargin: Kirigami.Units.largeSpacing
        FormCard.FormButtonDelegate {
            text: i18n("Delete bucket")
            icon.name: "edit-delete"
            onClicked: deleteDialog.open()
        }
    }

    Kirigami.PromptDialog {
        id: deleteDialog
        title: i18n("Delete bucket")
        subtitle: i18n("Delete the bucket \"%1\" and its list of repositories? Synced data is kept.", page.bucket.name ?? "")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            BucketModel.removeBucket(page.bucketId);
            page.stack.pop();
        }
    }
}
